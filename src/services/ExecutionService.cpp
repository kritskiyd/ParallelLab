#include "ExecutionService.h"
#include "ExperimentService.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTimer>
#include <algorithm>
namespace pl {
Q_LOGGING_CATEGORY(executionLog, "parallellab.execution")
namespace {
constexpr qint64 sourceLimit = 4 * 1024 * 1024;
const Implementation *findImplementation(const Experiment &experiment, const QString &id) {
    if (id.isEmpty())
        return experiment.implementations.isEmpty() ? nullptr : &experiment.implementations.first();
    const auto match =
        std::find_if(experiment.implementations.cbegin(), experiment.implementations.cend(),
                     [&](const Implementation &implementation) { return implementation.id == id; });
    return match == experiment.implementations.cend() ? nullptr : &*match;
}
} // namespace
ExecutionService::ExecutionService(RunRepository &repository, QString directory,
                                   std::unique_ptr<IExecutionBackend> backend, QObject *parent)
    : QObject(parent), repository_(repository), runDirectory_(std::move(directory)) {
    addBackend(std::move(backend));
    connect(&runner_, &ProcessRunner::finished, this, &ExecutionService::processFinished);
    nextRun_.setSingleShot(true);
    connect(&nextRun_, &QTimer::timeout, this, &ExecutionService::runNext);
    connect(&runner_, &ProcessRunner::output, this, [this](const QByteArray &data, bool error) {
        const QString text = error ? stderrDecoder_(data) : stdoutDecoder_(data);
        emit output(text, state_ == ExecutionState::Compiling ? 2 : (error ? 1 : 0));
    });
}
void ExecutionService::addBackend(std::unique_ptr<IExecutionBackend> backend) {
    const auto technology = backend->technology();
    backends_.try_emplace(technology, std::move(backend));
}
bool ExecutionService::canExecute(Technology technology, const ToolchainConfiguration &toolchain) const {
    const auto backend = backends_.find(technology);
    return backend != backends_.end() && backend->second->toolchainAvailable(toolchain);
}
void ExecutionService::setState(ExecutionState state) {
    state_ = state;
    qCDebug(executionLog) << "Execution state:" << static_cast<int>(state);
    emit stateChanged(state);
}
QString ExecutionService::validate(const Experiment &e, const RunConfiguration &c,
                                   const ToolchainConfiguration &toolchain,
                                   const QString &implementationId) const {
    if (c.environment != ExecutionEnvironment::Native)
        return QStringLiteral("Выполнение экспериментов в Docker ещё не реализовано. Используйте Native.");
    if (!c.hasValidSize() || !c.hasValidRepetitions() || c.timeoutMs < 100 || c.timeoutMs > 300000 ||
        c.arguments.join(' ').size() > 8192)
        return QStringLiteral("Параметры запуска вне допустимого диапазона.");
    const auto *selected = findImplementation(e, implementationId);
    if (!selected)
        return QStringLiteral("Реализация не поддерживается.");
    const auto backendEntry = backends_.find(selected->technology);
    if (backendEntry == backends_.end())
        return QStringLiteral("Реализация не поддерживается.");
    if (selected->technology != Technology::CudaNative && !toolchain.available)
        return QStringLiteral("Сначала проверьте компилятор в разделе «Окружение».");
    if (!backendEntry->second->toolchainAvailable(toolchain))
        return QStringLiteral("Проверьте окружение для %1.").arg(technologyName(selected->technology));
    if (!c.hasValidParallelism(selected->technology))
        return selected->technology == Technology::CudaTranslator
                   ? QStringLiteral("Проверьте размеры Grid и Block для CPU-режима.")
                   : QStringLiteral("Число потоков или процессов должно быть положительным целым.");
    return {};
}
bool ExecutionService::start(const Experiment &e, const RunConfiguration &c,
                             const ToolchainConfiguration &toolchain, QString *error,
                             const QString &implementationId, const QString &seriesId) {
    return startOperation(e, c, toolchain, error, implementationId, seriesId, Operation::Run);
}
bool ExecutionService::compile(const Experiment &e, const RunConfiguration &c,
                               const ToolchainConfiguration &toolchain, QString *error,
                               const QString &implementationId) {
    return startOperation(e, c, toolchain, error, implementationId, {}, Operation::CompileOnly);
}
bool ExecutionService::startOperation(const Experiment &e, const RunConfiguration &c,
                                      const ToolchainConfiguration &toolchain, QString *error,
                                      const QString &implementationId, const QString &seriesId,
                                      Operation operation) {
    auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (busy())
        return fail(QStringLiteral("Выполнение уже идёт."));
    const auto diagnostic = validate(e, c, toolchain, implementationId);
    if (!diagnostic.isEmpty())
        return fail(diagnostic);
    const auto *selected = findImplementation(e, implementationId);
    const auto *backend = backends_.at(selected->technology).get();
    result_ = {};
    result_.id = newId();
    result_.experimentId = e.id;
    result_.experimentName = e.name;
    result_.implementationId = selected->id;
    result_.seriesId = seriesId;
    result_.technology = selected->technology;
    result_.configuration = c;
    if (selected->technology != Technology::OpenMP)
        result_.configuration.openMpThreads.reset();
    if (selected->technology != Technology::MPI)
        result_.configuration.mpiProcesses.reset();
    if (selected->technology != Technology::CudaTranslator)
        result_.configuration.cudaLaunch.reset();
    result_.snapshot = captureSystem();
    if (!toolchain.compilerVersion.isEmpty())
        result_.snapshot.toolVersions["gcc"] = toolchain.compilerVersion;
    if (selected->technology == Technology::OpenMP && !toolchain.openMp.version.isEmpty())
        result_.snapshot.toolVersions["openMp"] = toolchain.openMp.version;
    if (selected->technology == Technology::MPI && !toolchain.mpi.version.isEmpty())
        result_.snapshot.toolVersions["mpiRuntime"] = toolchain.mpi.version;
    if (selected->technology == Technology::CudaTranslator && !toolchain.cudaCpu.version.isEmpty())
        result_.snapshot.toolVersions["cudaCpu"] = toolchain.cudaCpu.version;
    if (selected->technology == Technology::CudaNative) {
        result_.snapshot.toolVersions["nvcc"] = toolchain.cudaNative.version;
        result_.snapshot.toolVersions["cudaDevice"] = toolchain.cudaNativeDevice;
    }
    result_.createdAt = QDateTime::currentDateTimeUtc();
    result_.compilerVersion = selected->technology == Technology::CudaNative ? toolchain.cudaNative.version
                                                                             : toolchain.compilerVersion;
    result_.compilerFlags = backend->compilerFlags(toolchain);
    if (!QDir().mkpath(runDirectory_))
        return fail(QStringLiteral("Не удалось создать каталог запуска."));
    std::unique_ptr<QTemporaryDir> compilation;
    QString runRoot;
    if (operation == Operation::CompileOnly) {
        compilation = std::make_unique<QTemporaryDir>(QDir(runDirectory_).filePath("compile-XXXXXX"));
        if (!compilation->isValid())
            return fail(QStringLiteral("Не удалось создать временный каталог компиляции."));
        runRoot = compilation->path();
    } else {
        if (!QDir(runDirectory_).mkdir(result_.id))
            return fail(QStringLiteral("Не удалось создать каталог запуска."));
        runRoot = QDir(runDirectory_).filePath(result_.id);
    }
    auto removeIncompleteSnapshot = qScopeGuard([&] {
        if (!compilation)
            QDir(runRoot).removeRecursively();
    });
    workingDirectory_ = QDir(runRoot).filePath("source");
    result_.sourceDirectory = workingDirectory_;
    if (!QDir().mkpath(workingDirectory_))
        return fail(QStringLiteral("Не удалось создать каталог запуска."));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto &relative : selected->sourceFiles) {
        const QString path = ExperimentService::checkedSourcePath(e, relative);
        QFile f(path);
        if (path.isEmpty() || !f.open(QIODevice::ReadOnly) || f.size() > sourceLimit)
            return fail(
                QStringLiteral("Не удалось открыть исходный файл «%1» в пределах 4 МиБ.").arg(relative));
        const QByteArray data = f.read(sourceLimit + 1);
        if (f.error() != QFileDevice::NoError || data.size() > sourceLimit || !f.atEnd())
            return fail(
                QStringLiteral("Не удалось прочитать исходный файл «%1» в пределах 4 МиБ.").arg(relative));
        const QString destination = QDir(workingDirectory_).filePath(relative);
        if (!QDir().mkpath(QFileInfo(destination).absolutePath()))
            return fail(QStringLiteral("Не удалось создать каталог снимка."));
        QSaveFile copy(destination);
        if (!copy.open(QIODevice::WriteOnly) || copy.write(data) != data.size() || !copy.commit())
            return fail(QStringLiteral("Не удалось сохранить снимок исходников."));
        hash.addData(relative.toUtf8());
        hash.addData(QByteArray(1, '\0'));
        hash.addData(QByteArray::number(data.size()));
        hash.addData(QByteArray(1, '\0'));
        hash.addData(data);
    }
    const auto build = backend->prepareBuild(workingDirectory_, selected->sourceFiles, result_.configuration);
    if (!build.error.isEmpty())
        return fail(build.error);
    if (build.files.isEmpty())
        return fail(QStringLiteral("Нет файлов C++ для компиляции."));
    result_.sourceHash = QString::fromLatin1(hash.result().toHex());
    const auto command = backend->compileCommand(toolchain, build.files, workingDirectory_);
    result_.compilerName = command.program;
    QStringList invocation{command.program};
    invocation.append(command.arguments);
    result_.buildOutput =
        QStringLiteral("Команда сборки (программа и аргументы)\n") +
        QString::fromUtf8(
            QJsonDocument(QJsonArray::fromStringList(invocation)).toJson(QJsonDocument::Compact)) +
        '\n' + build.log;
    removeIncompleteSnapshot.dismiss();
    compilationDirectory_ = std::move(compilation);
    qCInfo(executionLog) << "Starting run" << result_.id << "with" << c.repetitions << "repetitions";
    repetition_ = 0;
    activeBackend_ = backend;
    activeToolchain_ = toolchain;
    setState(ExecutionState::Compiling);
    if (!build.log.isEmpty())
        emit output(build.log, 2);
    emit output(QStringLiteral("Начало компиляции\n"), 2);
    launch(command, 30000);
    return true;
}
void ExecutionService::launch(const ProcessCommand &c, int timeoutMs) {
    stdoutDecoder_.resetState();
    stderrDecoder_.resetState();
    QStringList quoted;
    for (const auto &a : c.arguments)
        quoted.append('"' + QString(a).replace('"', "\\\"") + '"');
    const bool compiling = state_ == ExecutionState::Compiling;
    const auto origin = compiling                               ? QStringLiteral("Компилятор")
                        : result_.technology == Technology::MPI ? QStringLiteral("Средство запуска MPI")
                                                                : QStringLiteral("Запуск программы");
    emit output(origin + QStringLiteral(": \"%1\" %2\n").arg(c.program, quoted.join(' ')), compiling ? 2 : 0);
    auto environment = result_.technology == Technology::CudaNative
                           ? QProcessEnvironment::systemEnvironment()
                           : toolchainEnvironment(activeToolchain_.compilerPath);
    for (auto it = c.environmentOverrides.cbegin(); it != c.environmentOverrides.cend(); ++it)
        environment.insert(it.key(), it.value());
    int gracefulStopMs = 0;
#ifdef Q_OS_UNIX
    if (!compiling && result_.technology == Technology::MPI)
        gracefulStopMs = 3000;
#endif
    runner_.start(c.program, c.arguments, c.workingDirectory, timeoutMs, environment, gracefulStopMs);
}
void ExecutionService::runNext() {
    if (!busy())
        return;
    setState(ExecutionState::Running);
    ++repetition_;
    emit output(QStringLiteral("\nПовтор %1 / %2\n").arg(repetition_).arg(result_.configuration.repetitions),
                0);
    launch(activeBackend_->runCommand(workingDirectory_, result_.configuration, activeToolchain_),
           result_.configuration.timeoutMs);
    if (!result_.seriesId.isEmpty())
        emit repetitionStarted(result_.seriesId, repetition_);
}
void ExecutionService::processFinished(const ProcessOutcome &o) {
    const bool compiling = state_ == ExecutionState::Compiling;
    QString out = QString::fromUtf8(o.standardOutput), err = QString::fromUtf8(o.standardError);
    if (o.truncated)
        err += QStringLiteral("\nВывод усечён: лимит 256 КиБ на процесс.\n");
    QString diagnostic;
    if (!o.started && !o.cancelled && !o.timedOut)
        diagnostic = compiling ? QStringLiteral("Не удалось запустить компилятор.")
                     : result_.technology == Technology::MPI
                         ? QStringLiteral("Не удалось запустить MPI Runtime.")
                         : QStringLiteral("Не удалось запустить программу.");
    else if (!compiling && o.started && !o.cancelled && !o.timedOut && o.exitCode != 0)
        diagnostic = (result_.technology == Technology::MPI
                          ? QStringLiteral("Средство запуска MPI завершилось с кодом %1.")
                          : QStringLiteral("Программа завершилась с кодом %1."))
                         .arg(o.exitCode);
    if (!o.error.isEmpty())
        diagnostic += '\n' + o.error;
    if (!diagnostic.isEmpty()) {
        const auto message = '\n' + diagnostic + '\n';
        err += message;
        emit output(message, compiling ? 2 : 1);
    }
    if (compiling) {
        const auto exit = QStringLiteral("Код завершения компиляции: %1\n").arg(o.exitCode);
        result_.buildOutput += exit + out + err;
        emit output(exit, 2);
    } else {
        if (result_.standardOutput.size() < 256 * 1024)
            result_.standardOutput += (QStringLiteral("\n[Повтор %1]\n").arg(repetition_) + out)
                                          .left(256 * 1024 - result_.standardOutput.size());
        if (result_.standardError.size() < 256 * 1024)
            result_.standardError += err.left(256 * 1024 - result_.standardError.size());
    }
    ExecutionState outcome = ExecutionState::Completed;
    if (o.cancelled)
        outcome = ExecutionState::Cancelled;
    else if (o.timedOut)
        outcome = ExecutionState::TimedOut;
    else if (o.crashed || o.exitCode != 0 || !o.started || !o.error.isEmpty())
        outcome = ExecutionState::Failed;
    result_.exitCode = o.exitCode;
    if (!compiling) {
        RunSample sample;
        sample.repetitionIndex = repetition_;
        sample.status = outcome;
        sample.exitCode = o.exitCode;
        if (o.started)
            sample.processElapsedMs = o.elapsedMs;
        if (outcome == ExecutionState::Completed)
            sample.executionTimeMs = o.elapsedMs;
        result_.samples.append(sample);
        if (!result_.seriesId.isEmpty())
            emit repetitionFinished(result_.seriesId, sample);
    }
    if (outcome != ExecutionState::Completed || compilationDirectory_) {
        finish(outcome);
        return;
    }
    if (compiling || repetition_ < result_.configuration.repetitions)
        nextRun_.start(0);
    else
        finish(ExecutionState::Completed);
}
void ExecutionService::finish(ExecutionState state) {
    nextRun_.stop();
    result_.status = state;
    if (compilationDirectory_) {
        compilationDirectory_.reset();
        setState(state);
        emit output(QStringLiteral("Компиляция: %1.\n").arg(stateName(state)), 2);
        emit compilationFinished(state);
        return;
    }
    if (state == ExecutionState::Completed) {
        QVector<double> times;
        for (const auto &s : result_.samples)
            if (s.executionTimeMs)
                times.append(*s.executionTimeMs);
        std::sort(times.begin(), times.end());
        const auto n = times.size();
        if (n > 0)
            result_.representativeTimeMs = n % 2 ? times[n / 2] : (times[n / 2 - 1] + times[n / 2]) / 2;
    }
    QString error;
    const bool saved = repository_.save(result_, &error);
    result_.savedInHistory = saved;
    qCInfo(executionLog) << "Finished run" << result_.id << "state" << static_cast<int>(state) << "exit code"
                         << result_.exitCode << "persisted" << saved;
    setState(state);
    emit output(QStringLiteral("\n%1; код завершения: %2\n").arg(stateName(state)).arg(result_.exitCode),
                state == ExecutionState::Completed ? 0 : 1);
    if (!saved)
        emit storageError(QStringLiteral("Результат не сохранён в SQLite: ") + error);
    emit finished(result_);
}
void ExecutionService::cancel() {
    if (!busy())
        return;
    if (runner_.busy())
        runner_.cancel();
    else
        finish(ExecutionState::Cancelled);
}
} // namespace pl

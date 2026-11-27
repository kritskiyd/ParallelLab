#include "CompilerDetector.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
namespace pl {
CompilerDetector::CompilerDetector(QObject *parent) : QObject(parent) {
    connect(&runner_, &ProcessRunner::finished, this, &CompilerDetector::step);
}
void CompilerDetector::check(const QString &configuredPath) {
    if (busy())
        return;
    configuration_ = {};
    configuration_.compilerPath = configuredPath.isEmpty() ? QStandardPaths::findExecutable("g++")
                                                           : QFileInfo(configuredPath).absoluteFilePath();
    if (configuration_.compilerPath.isEmpty() || !QFileInfo(configuration_.compilerPath).isExecutable()) {
        finish(false, QStringLiteral("GCC не найден. Укажите путь к g++ в настройках."));
        return;
    }
    phase_ = 1;
    environment_ = toolchainEnvironment(configuration_.compilerPath);
    runner_.start(configuration_.compilerPath, {"--version"},
                  QFileInfo(configuration_.compilerPath).absolutePath(), 5000, environment_);
}
void CompilerDetector::finish(bool available, const QString &diagnostic) {
    phase_ = 0;
    configuration_.available = available;
    configuration_.diagnostic = diagnostic;
    emit finished(configuration_);
}
void CompilerDetector::step(const ProcessOutcome &o) {
    if (o.exitCode != 0 || o.crashed || o.timedOut || !o.error.isEmpty()) {
        finish(false, QStringLiteral("Проверка GCC не пройдена: ") + o.error +
                          QString::fromLocal8Bit(o.standardError));
        return;
    }
    if (phase_ == 1) {
        configuration_.compilerVersion =
            QString::fromLocal8Bit(o.standardOutput).section('\n', 0, 0).trimmed();
        if (!configuration_.compilerVersion.contains("g++", Qt::CaseInsensitive) &&
            !configuration_.compilerVersion.contains("GCC")) {
            finish(false, QStringLiteral("Выбранный инструмент не идентифицирован как GCC."));
            return;
        }
        temporary_ = std::make_unique<QTemporaryDir>();
        QFile f(temporary_->filePath("probe.cpp"));
        if (!temporary_->isValid() || !f.open(QIODevice::WriteOnly)) {
            finish(false, QStringLiteral("Не удалось создать тест C++20."));
            return;
        }
        f.write("#include <span>\n#include <concepts>\nstatic_assert(std::integral<int>);\nint main(){int "
                "a[]{1,2};return std::span(a).size()==2?0:1;}\n");
        f.close();
        phase_ = 2;
        runner_.start(configuration_.compilerPath, {"-std=c++20", "probe.cpp", "-o", "probe.exe"},
                      temporary_->path(), 20000, environment_);
    } else if (phase_ == 2) {
        phase_ = 3;
        runner_.start(temporary_->filePath("probe.exe"), {}, temporary_->path(), 5000, environment_);
    } else
        finish(true, QStringLiteral("GCC: компиляция и выполнение C++20 проверены."));
}
} // namespace pl

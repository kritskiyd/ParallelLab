#include "RunSeriesService.h"
#include <QSet>
#include <algorithm>

namespace pl {
RunSeriesService::RunSeriesService(ExecutionService &execution, QObject *parent)
    : QObject(parent), execution_(execution) {
    next_.setSingleShot(true);
    connect(&next_, &QTimer::timeout, this, &RunSeriesService::advance);
    connect(&execution_, &ExecutionService::finished, this, &RunSeriesService::runFinished);
    connect(&execution_, &ExecutionService::repetitionStarted, this,
            [this](const QString &seriesId, int index) {
                if (!busy() || id_ != seriesId)
                    return;
                steps_[current_].activeRepetition = index;
                emit changed();
            });
    connect(&execution_, &ExecutionService::repetitionFinished, this,
            [this](const QString &seriesId, const RunSample &sample) {
                if (!busy() || id_ != seriesId)
                    return;
                auto &step = steps_[current_];
                step.activeRepetition = 0;
                step.samples.append(sample);
                ++finishedRepetitions_;
                emit changed();
            });
    connect(&execution_, &ExecutionService::storageError, this, [this](const QString &error) {
        if (busy())
            storageError_ = error;
    });
}

QVector<SeriesStep> RunSeriesService::sweep(const Experiment &experiment, const QVector<SeriesStep> &basePlan,
                                            SeriesParameter parameter, const QList<int> &values,
                                            QString &error) {
    error.clear();
    if (parameter == SeriesParameter::Fixed)
        return basePlan;
    auto fail = [&](const QString &message) {
        error = message;
        return QVector<SeriesStep>{};
    };
    if (values.isEmpty())
        return fail(QStringLiteral("Введите значения параметра через запятую."));
    if (values.size() > maxExecutions)
        return fail(QStringLiteral("В серии допускается до %1 выполнений.").arg(maxExecutions));
    QSet<int> seen;
    for (const int value : values) {
        if (value < 1)
            return fail(QStringLiteral("Значения параметра должны быть положительными целыми числами."));
        if (parameter == SeriesParameter::ProblemSize && value > RunConfiguration::maxSize)
            return fail(
                QStringLiteral("Размер задачи N должен быть от 1 до %1.").arg(RunConfiguration::maxSize));
        if (seen.contains(value))
            return fail(QStringLiteral("Значение %1 указано несколько раз.").arg(value));
        seen.insert(value);
    }
    QVector<SeriesStep> plan;
    int count = 0;
    for (const auto &base : basePlan) {
        const auto implementation =
            std::find_if(experiment.implementations.cbegin(), experiment.implementations.cend(),
                         [&](const Implementation &item) { return item.id == base.implementationId; });
        if (implementation == experiment.implementations.cend())
            return fail(QStringLiteral("Реализация отсутствует в эксперименте."));
        if (parameter == SeriesParameter::OpenMpThreads && implementation->technology != Technology::OpenMP)
            return fail(QStringLiteral("Для перебора потоков выберите только реализацию OpenMP."));
        if (parameter == SeriesParameter::MpiProcesses && implementation->technology != Technology::MPI)
            return fail(QStringLiteral("Для перебора процессов выберите только реализацию MPI."));
        if (!base.configuration.hasValidRepetitions())
            return fail(QStringLiteral("Число повторов должно быть от 1 до %1.")
                            .arg(RunConfiguration::maxRepetitions));
        for (const int value : values) {
            count += base.configuration.repetitions;
            if (count > maxExecutions)
                return fail(QStringLiteral("В серии допускается до %1 выполнений.").arg(maxExecutions));
            auto step = base;
            switch (parameter) {
            case SeriesParameter::ProblemSize:
                step.configuration.size = value;
                break;
            case SeriesParameter::OpenMpThreads:
                step.configuration.openMpThreads = value;
                break;
            case SeriesParameter::MpiProcesses:
                step.configuration.mpiProcesses = value;
                break;
            case SeriesParameter::Fixed:
                break;
            }
            plan.append(std::move(step));
        }
    }
    return plan;
}

QString RunSeriesService::validate(const Experiment &experiment, const QVector<SeriesStep> &plan,
                                   const ToolchainConfiguration &toolchain) const {
    if (plan.isEmpty())
        return QStringLiteral("Добавьте хотя бы одну конфигурацию в план.");
    int count = 0;
    for (qsizetype i = 0; i < plan.size(); ++i) {
        const auto &step = plan.at(i);
        if (step.implementationId.isEmpty())
            return QStringLiteral("Выберите реализацию для конфигурации %1.").arg(i + 1);
        const auto error =
            execution_.validate(experiment, step.configuration, toolchain, step.implementationId);
        if (!error.isEmpty())
            return QStringLiteral("Конфигурация %1. %2").arg(i + 1).arg(error);
        count += step.configuration.repetitions;
        if (count > maxExecutions)
            return QStringLiteral("В серии допускается до %1 выполнений.").arg(maxExecutions);
    }
    return {};
}

bool RunSeriesService::start(const Experiment &experiment, const QVector<SeriesStep> &plan,
                             const ToolchainConfiguration &toolchain, QString *error) {
    const auto diagnostic = busy() || execution_.busy() ? QStringLiteral("Дождитесь завершения выполнения.")
                                                        : validate(experiment, plan, toolchain);
    if (!diagnostic.isEmpty()) {
        if (error)
            *error = diagnostic;
        return false;
    }
    experiment_ = experiment;
    toolchain_ = toolchain;
    plan_ = plan;
    steps_ = QVector<SeriesStepProgress>(plan.size());
    id_ = newId();
    storageError_.clear();
    state_ = SeriesState::Running;
    current_ = -1;
    successful_ = 0;
    finishedConfigurations_ = 0;
    finishedRepetitions_ = 0;
    cancelling_ = false;
    next_.start(0);
    emit changed();
    return true;
}

void RunSeriesService::advance() {
    ++current_;
    if (current_ == plan_.size()) {
        finish(completionState());
        return;
    }
    auto &progress = steps_[current_];
    const auto &step = plan_.at(current_);
    progress.state = SeriesStepState::Running;
    if (!execution_.start(experiment_, step.configuration, toolchain_, &progress.diagnostic,
                          step.implementationId, id_)) {
        progress.state = SeriesStepState::Failed;
        ++finishedConfigurations_;
        next_.start(0);
    }
    emit changed();
}

void RunSeriesService::runFinished(const RunResult &result) {
    if (!busy() || result.seriesId != id_)
        return;
    auto &progress = steps_[current_];
    ++finishedConfigurations_;
    progress.activeRepetition = 0;
    if (result.status == ExecutionState::Cancelled) {
        progress.state = SeriesStepState::Cancelled;
    } else if (result.status == ExecutionState::Completed && result.savedInHistory) {
        progress.state = SeriesStepState::Completed;
        ++successful_;
    } else {
        progress.state = SeriesStepState::Failed;
        progress.diagnostic =
            result.savedInHistory
                ? QStringLiteral("%1. Код завершения: %2.").arg(stateName(result.status)).arg(result.exitCode)
                : storageError_;
    }
    if (cancelling_ || result.status == ExecutionState::Cancelled) {
        finish(SeriesState::Cancelled);
        return;
    }
    if (!result.savedInHistory) {
        finish(completionState());
        return;
    }
    next_.start(0);
    emit changed();
}

void RunSeriesService::cancel() {
    if (!busy() || cancelling_)
        return;
    cancelling_ = true;
    if (execution_.busy())
        execution_.cancel();
    else
        finish(SeriesState::Cancelled);
}

SeriesState RunSeriesService::completionState() const {
    if (successful_ == steps_.size())
        return SeriesState::Completed;
    return successful_ > 0 ? SeriesState::PartialFailure : SeriesState::Failed;
}

void RunSeriesService::finish(SeriesState state) {
    next_.stop();
    for (auto &progress : steps_) {
        if (progress.state == SeriesStepState::Planned)
            progress.state = SeriesStepState::Skipped;
    }
    state_ = state;
    emit changed();
}
} // namespace pl

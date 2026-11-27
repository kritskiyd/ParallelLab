#include "ProcessRunner.h"
#include <QDir>
#include <QFileInfo>
#include <algorithm>
namespace pl {
QProcessEnvironment toolchainEnvironment(const QString &compilerPath) {
    auto environment = QProcessEnvironment::systemEnvironment();
    const QString compilerDirectory = QFileInfo(compilerPath).absolutePath();
    environment.insert("PATH", compilerDirectory + QDir::listSeparator() + environment.value("PATH"));
    return environment;
}
ProcessRunner::ProcessRunner(QObject *parent) : QObject(parent) {
    timeout_.setSingleShot(true);
    forceStop_.setSingleShot(true);
    connect(&timeout_, &QTimer::timeout, this, [this] { stop(true); });
    connect(&forceStop_, &QTimer::timeout, this, &ProcessRunner::killTree);
    connect(&process_, &QProcess::started, this, [this] {
        outcome_.started = true;
        if (!tree_.attach(process_.processId())) {
            outcome_.error = QStringLiteral("Не удалось включить контроль дочерних процессов.");
            process_.kill();
        }
        if (outcome_.cancelled || outcome_.timedOut)
            killTree();
    });
    connect(&process_, &QProcess::readyReadStandardOutput, this, [this] { drain(false); });
    connect(&process_, &QProcess::readyReadStandardError, this, [this] { drain(true); });
    connect(&process_, &QProcess::finished, this, &ProcessRunner::complete);
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            outcome_.error = process_.errorString();
            complete(-1, QProcess::CrashExit);
        }
    });
}
ProcessRunner::~ProcessRunner() {
    disconnect(&process_, nullptr, this, nullptr);
    timeout_.stop();
    forceStop_.stop();
    killTree();
}
bool ProcessRunner::start(const QString &program, const QStringList &arguments, const QString &directory,
                          int timeoutMs, QProcessEnvironment environment, int gracefulStopMs) {
    if (active_)
        return false;
    outcome_ = {};
    outputBytes_ = 0;
    gracefulStopMs_ = gracefulStopMs;
    active_ = true;
    process_.setProgram(program);
    process_.setArguments(arguments);
    process_.setWorkingDirectory(directory);
    process_.setProcessEnvironment(environment);
    process_.setProcessChannelMode(QProcess::SeparateChannels);
    configureChildProcess(process_);
    elapsed_.start();
    timeout_.start(std::max(timeoutMs, 1));
    process_.start();
    return true;
}
void ProcessRunner::drain(bool error) {
    const QByteArray data = error ? process_.readAllStandardError() : process_.readAllStandardOutput();
    const qsizetype remaining = std::max<qsizetype>(0, outputLimit_ - outputBytes_);
    const QByteArray accepted = data.first(std::min(data.size(), remaining));
    outputBytes_ += accepted.size();
    if (error)
        outcome_.standardError += accepted;
    else
        outcome_.standardOutput += accepted;
    if (!accepted.isEmpty())
        emit output(accepted, error);
    if (data.size() > accepted.size() && !outcome_.truncated) {
        outcome_.truncated = true;
        emit output("\n[Output truncated at 256 KiB]\n", true);
    }
}
void ProcessRunner::complete(int code, QProcess::ExitStatus status) {
    if (!active_)
        return;
    drain(false);
    drain(true);
    timeout_.stop();
    forceStop_.stop();
    tree_.release();
    outcome_.exitCode = code;
    outcome_.crashed = status == QProcess::CrashExit;
    outcome_.elapsedMs = elapsed_.nsecsElapsed() / 1e6;
    active_ = false;
    emit finished(outcome_);
}
void ProcessRunner::stop(bool timeout) {
    if (!active_ || outcome_.timedOut || outcome_.cancelled)
        return;
    if (timeout)
        outcome_.timedOut = true;
    else
        outcome_.cancelled = true;
    timeout_.stop();
    if (gracefulStopMs_ > 0 && process_.state() == QProcess::Running) {
        forceStop_.start(gracefulStopMs_);
        process_.terminate();
    } else {
        killTree();
    }
}
void ProcessRunner::killTree() {
    if (!active_)
        return;
    tree_.terminate(process_.processId());
    process_.kill();
}
void ProcessRunner::cancel() {
    stop(false);
}
} // namespace pl

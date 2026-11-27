#pragma once
#include "platform/PlatformService.h"
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
namespace pl {
QProcessEnvironment toolchainEnvironment(const QString &compilerPath);
struct ProcessOutcome {
    int exitCode = -1;
    bool started = false, crashed = false, cancelled = false, timedOut = false, truncated = false;
    double elapsedMs = 0;
    QByteArray standardOutput, standardError;
    QString error;
};
class ProcessRunner : public QObject {
    Q_OBJECT
  public:
    explicit ProcessRunner(QObject *parent = nullptr);
    ~ProcessRunner() override;
    bool start(const QString &program, const QStringList &arguments, const QString &directory, int timeoutMs,
               QProcessEnvironment environment = QProcessEnvironment::systemEnvironment(),
               int gracefulStopMs = 0);
    bool busy() const { return active_; }
    void cancel();
  signals:
    void output(const QByteArray &data, bool standardError);
    void finished(const pl::ProcessOutcome &outcome);

  private:
    void drain(bool standardError);
    void complete(int code, QProcess::ExitStatus status);
    void stop(bool timeout);
    void killTree();
    QProcess process_;
    QTimer timeout_;
    QTimer forceStop_;
    QElapsedTimer elapsed_;
    ProcessTree tree_;
    ProcessOutcome outcome_;
    bool active_ = false;
    qsizetype outputBytes_ = 0;
    int gracefulStopMs_ = 0;
    static constexpr qsizetype outputLimit_ = 256 * 1024;
};
} // namespace pl
Q_DECLARE_METATYPE(pl::ProcessOutcome)

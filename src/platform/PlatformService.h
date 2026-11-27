#pragma once
#include "domain/Models.h"
#include <QProcess>
namespace pl {
SystemSnapshot captureSystem();
void configureChildProcess(QProcess &process);
class ProcessTree {
  public:
    ProcessTree() = default;
    ~ProcessTree();
    bool attach(qint64 pid);
    void terminate(qint64 pid);
    void release();

  private:
    void *job_ = nullptr;
};
} // namespace pl

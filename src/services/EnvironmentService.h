#pragma once
#include "execution/CompilerDetector.h"
namespace pl {
class EnvironmentService : public QObject {
    Q_OBJECT
  public:
    explicit EnvironmentService(QObject *parent = nullptr);
    const ToolchainConfiguration &toolchain() const { return toolchain_; }
    bool checking() const { return detector_.busy(); }
    void check(const QString &path = {});
  signals:
    void changed();

  private:
    CompilerDetector detector_;
    ToolchainConfiguration toolchain_;
};
} // namespace pl

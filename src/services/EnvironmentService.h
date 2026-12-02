#pragma once
#include "execution/CompilerDetector.h"
#include "execution/cuda/CudaNativeDetector.h"
#include <QFutureWatcher>
namespace pl {
class EnvironmentService : public QObject {
    Q_OBJECT
  public:
    explicit EnvironmentService(QObject *parent = nullptr);
    ~EnvironmentService() override;
    const ToolchainConfiguration &toolchain() const { return toolchain_; }
    bool checking() const { return checking_; }
    void check(const QString &path = {}, const QString &nvccPath = {},
               CudaCppStandard cudaStandard = CudaCppStandard::Cpp17,
               CppStandard gccStandard = CppStandard::Cpp20);
  signals:
    void changed();

  private:
    void finishIfReady();
    CompilerDetector detector_;
    QFutureWatcher<CudaNativeDetection> cudaDetector_;
    ToolchainConfiguration toolchain_;
    std::optional<CudaNativeDetection> cudaResult_;
    bool compilerReady_ = false;
    bool checking_ = false;
};
} // namespace pl

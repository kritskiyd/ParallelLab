#include "EnvironmentService.h"
#include <QtConcurrentRun>
namespace pl {
EnvironmentService::EnvironmentService(QObject *parent) : QObject(parent) {
    connect(&detector_, &CompilerDetector::finished, this, [this](const ToolchainConfiguration &c) {
        toolchain_ = c;
        compilerReady_ = true;
        finishIfReady();
    });
    connect(&cudaDetector_, &QFutureWatcher<CudaNativeDetection>::finished, this, [this] {
        cudaResult_ = cudaDetector_.result();
        finishIfReady();
    });
}
EnvironmentService::~EnvironmentService() {
    cudaDetector_.cancel();
    cudaDetector_.waitForFinished();
}
void EnvironmentService::check(const QString &path, const QString &nvccPath, CudaCppStandard cudaStandard,
                               CppStandard gccStandard) {
    if (checking())
        return;
    checking_ = true;
    compilerReady_ = false;
    cudaResult_.reset();
    toolchain_ = {};
    toolchain_.gccCppStandard = gccStandard;
    emit changed();
    cudaDetector_.setFuture(QtConcurrent::run(detectCudaNative, nvccPath, cudaStandard));
    detector_.check(path, gccStandard);
}
void EnvironmentService::finishIfReady() {
    if (!compilerReady_ || !cudaResult_)
        return;
    toolchain_.cudaNative = cudaResult_->capability;
    toolchain_.cudaNativeEnvironment = std::move(cudaResult_->environment);
    toolchain_.cudaNativeDevice = std::move(cudaResult_->device);
    toolchain_.cudaCppStandard = cudaResult_->standard;
    checking_ = false;
    emit changed();
}
} // namespace pl

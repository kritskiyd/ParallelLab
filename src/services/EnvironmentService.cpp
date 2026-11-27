#include "EnvironmentService.h"
namespace pl {
EnvironmentService::EnvironmentService(QObject *parent) : QObject(parent) {
    connect(&detector_, &CompilerDetector::finished, this, [this](const ToolchainConfiguration &c) {
        toolchain_ = c;
        emit changed();
    });
}
void EnvironmentService::check(const QString &path) {
    if (checking())
        return;
    toolchain_.available = false;
    detector_.check(path);
    emit changed();
}
} // namespace pl

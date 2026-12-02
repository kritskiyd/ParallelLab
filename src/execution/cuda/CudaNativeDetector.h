#pragma once
#include "domain/Models.h"
#include <QPromise>

namespace pl {
struct CudaNativeDetection {
    ToolchainConfiguration::Capability capability;
    QHash<QString, QString> environment;
    QString device;
    CudaCppStandard standard = CudaCppStandard::Cpp17;
};

QStringList installedCudaToolkitCompilers();
void detectCudaNative(QPromise<CudaNativeDetection> &promise, const QString &configuredPath,
                      CudaCppStandard standard);
} // namespace pl

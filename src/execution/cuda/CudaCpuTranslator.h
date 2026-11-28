#pragma once
#include "domain/Models.h"
#include <QString>

namespace pl {
struct CudaTranslation {
    QString source;
    QString error;
};

class ICudaTranslator {
  public:
    virtual ~ICudaTranslator() = default;
    virtual QString version() const = 0;
    virtual CudaTranslation translate(const QString &source,
                                      const std::optional<CudaLaunchDimensions> &launch = {}) const = 0;
};

class CudaCpuTranslator final : public ICudaTranslator {
  public:
    QString version() const override;
    CudaTranslation translate(const QString &source,
                              const std::optional<CudaLaunchDimensions> &launch = {}) const override;
};
bool writeCudaTranslation(const QString &directory, const QString &filename, const QString &source,
                          QString &error);
} // namespace pl

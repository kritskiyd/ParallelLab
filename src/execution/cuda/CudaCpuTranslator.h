#pragma once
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
    virtual CudaTranslation translate(const QString &source) const = 0;
};

class CudaCpuTranslator final : public ICudaTranslator {
  public:
    QString version() const override;
    CudaTranslation translate(const QString &source) const override;
};
} // namespace pl

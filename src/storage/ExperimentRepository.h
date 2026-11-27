#pragma once
#include "domain/Models.h"
#include <QHash>
#include <QSqlDatabase>
namespace pl {
class ExperimentRepository {
  public:
    explicit ExperimentRepository(QSqlDatabase database) : database_(database) {}
    bool upsert(const Experiment &experiment, QString *error,
                const QHash<QString, QByteArray> &validatedHashes = {});
    QVector<Experiment> list(QString *error = nullptr) const;

  private:
    QSqlDatabase database_;
};
} // namespace pl

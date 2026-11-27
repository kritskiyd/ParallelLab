#pragma once
#include "domain/Models.h"
#include <QSqlDatabase>
namespace pl {
class RunRepository {
  public:
    explicit RunRepository(QSqlDatabase database) : database_(database) {}
    bool save(const RunResult &result, QString *error);
    QVector<RunResult> list(const QString &experimentId = {}, QString *error = nullptr) const;
    int count() const;

  private:
    QSqlDatabase database_;
};
} // namespace pl

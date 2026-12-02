#pragma once
#include "domain/Models.h"
#include <QSqlDatabase>
namespace pl {
class RunRepository {
  public:
    explicit RunRepository(QSqlDatabase database) : database_(database) {}
    bool save(const RunResult &result, QString *error);
    QVector<RunResult> list(const QString &experimentId = {}, QString *error = nullptr) const;
    int count(const QString &experimentId = {}) const;
    bool removeRun(const QString &runId, QString *error);
    bool clearHistory(const QString &experimentId, QString *error);

  private:
    bool eraseRuns(const QString &filter, const QString &value, QString *error);
    QSqlDatabase database_;
};
} // namespace pl

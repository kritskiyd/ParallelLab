#pragma once
#include <QSqlDatabase>
#include <QString>
namespace pl {
class DatabaseManager {
  public:
    DatabaseManager();
    ~DatabaseManager();
    DatabaseManager(const DatabaseManager &) = delete;
    DatabaseManager &operator=(const DatabaseManager &) = delete;
    bool open(const QString &path, QString *error);
    QSqlDatabase database() const { return database_; }

  private:
    QString connectionName_;
    QSqlDatabase database_;
};
} // namespace pl

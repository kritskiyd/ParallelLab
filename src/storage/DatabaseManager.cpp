#include "DatabaseManager.h"
#include "domain/Models.h"
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
namespace pl {
DatabaseManager::DatabaseManager() : connectionName_(newId()) {}
DatabaseManager::~DatabaseManager() {
    database_.close();
    database_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName_);
}
bool DatabaseManager::open(const QString &path, QString *error) {
    auto fail = [&](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return fail(QStringLiteral("Не удалось создать каталог базы данных."));
    database_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
    database_.setDatabaseName(path);
    if (!database_.open())
        return fail(database_.lastError().text());
    QSqlQuery q(database_);
    if (!q.exec("PRAGMA foreign_keys=ON") || !q.exec("PRAGMA busy_timeout=3000"))
        return fail(q.lastError().text());
    if (!q.exec("PRAGMA user_version") || !q.next())
        return fail(q.lastError().text());
    const int version = q.value(0).toInt();
    q.finish();
    if (version > 2)
        return fail(QStringLiteral("База создана более новой версией приложения."));
    if (version == 2)
        return true;
    const QStringList schema{
        "CREATE TABLE experiments(id TEXT PRIMARY KEY,name TEXT NOT NULL,description TEXT,directory_path "
        "TEXT NOT NULL UNIQUE,created_at TEXT NOT NULL,updated_at TEXT NOT NULL,format_version INTEGER NOT "
        "NULL)",
        "CREATE TABLE implementations(id TEXT PRIMARY KEY,experiment_id TEXT NOT NULL REFERENCES "
        "experiments(id),technology INTEGER NOT NULL,source_path TEXT NOT NULL,source_hash TEXT,updated_at "
        "TEXT NOT NULL)",
        "CREATE TABLE system_snapshots(id TEXT PRIMARY KEY,cpu_model TEXT,logical_cores "
        "INTEGER,physical_cores INTEGER,ram_bytes INTEGER,gpu_model TEXT,os_name TEXT,os_version "
        "TEXT,architecture TEXT,captured_at TEXT NOT NULL,payload_json TEXT NOT NULL)",
        "CREATE TABLE runs(id TEXT PRIMARY KEY,experiment_id TEXT NOT NULL REFERENCES "
        "experiments(id),implementation_id TEXT NOT NULL REFERENCES implementations(id),technology INTEGER "
        "NOT NULL,configuration_json TEXT NOT NULL,source_hash TEXT NOT NULL,source_directory TEXT NOT "
        "NULL,compiler_name TEXT,compiler_version TEXT,compiler_flags TEXT,system_snapshot_id TEXT "
        "REFERENCES system_snapshots(id),status INTEGER NOT NULL,representative_time_ms REAL,exit_code "
        "INTEGER,created_at TEXT NOT NULL,stdout TEXT,stderr TEXT,build_output TEXT)",
        "CREATE TABLE run_samples(id INTEGER PRIMARY KEY,run_id TEXT NOT NULL REFERENCES "
        "runs(id),repetition_index INTEGER NOT NULL,execution_time_ms REAL,status INTEGER NOT NULL,exit_code "
        "INTEGER,UNIQUE(run_id,repetition_index))",
        "CREATE INDEX idx_implementations_experiment ON implementations(experiment_id)",
        "CREATE INDEX idx_runs_experiment_created ON runs(experiment_id,created_at)",
        "CREATE INDEX idx_runs_implementation ON runs(implementation_id)",
        "CREATE INDEX idx_runs_snapshot ON runs(system_snapshot_id)",
        "CREATE INDEX idx_samples_run ON run_samples(run_id)"};
    QStringList updates;
    if (version == 0)
        updates = schema;
    updates << "ALTER TABLE run_samples ADD COLUMN process_elapsed_ms REAL" << "PRAGMA user_version=2";
    if (!database_.transaction())
        return fail(database_.lastError().text());
    for (const QString &sql : updates)
        if (!q.exec(sql)) {
            const QString message = q.lastError().text();
            database_.rollback();
            return fail(message);
        }
    if (!database_.commit()) {
        const QString message = database_.lastError().text();
        database_.rollback();
        return fail(message);
    }
    return true;
}
} // namespace pl

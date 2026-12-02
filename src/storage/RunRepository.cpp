#include "RunRepository.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
namespace pl {
namespace {
QString json(const QJsonObject &o) {
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
} // namespace
bool RunRepository::save(const RunResult &r, QString *error) {
    auto fail = [&](const QString &message) {
        database_.rollback();
        if (error)
            *error = message;
        return false;
    };
    if (!database_.transaction()) {
        if (error)
            *error = database_.lastError().text();
        return false;
    }
    QSqlQuery q(database_);
    const auto &s = r.snapshot;
    q.prepare("INSERT INTO system_snapshots VALUES(?,?,?,?,?,?,?,?,?,?,?)");
    const QVariantList snapshot{s.id,
                                s.cpuModel,
                                s.logicalCores,
                                s.physicalCores ? QVariant(*s.physicalCores) : QVariant{},
                                s.ramBytes ? QVariant(*s.ramBytes) : QVariant{},
                                s.gpuModel,
                                s.osName,
                                s.osVersion,
                                s.architecture,
                                s.capturedAt.toString(Qt::ISODateWithMs),
                                json(s.toJson())};
    for (const auto &v : snapshot)
        q.addBindValue(v);
    if (!q.exec())
        return fail(q.lastError().text());
    q.prepare("INSERT INTO runs VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    auto configuration = r.configuration.toJson();
    if (!r.seriesId.isEmpty())
        configuration["seriesId"] = r.seriesId;
    const QVariantList values{r.id,
                              r.experimentId,
                              r.implementationId,
                              int(r.technology),
                              json(configuration),
                              r.sourceHash,
                              r.sourceDirectory,
                              r.compilerName,
                              r.compilerVersion,
                              r.compilerFlags.join(' '),
                              s.id,
                              int(r.status),
                              r.representativeTimeMs ? QVariant(*r.representativeTimeMs) : QVariant{},
                              r.exitCode,
                              r.createdAt.toString(Qt::ISODateWithMs),
                              r.standardOutput,
                              r.standardError,
                              r.buildOutput};
    for (const auto &v : values)
        q.addBindValue(v);
    if (!q.exec())
        return fail(q.lastError().text());
    for (const auto &sample : r.samples) {
        q.prepare("INSERT INTO run_samples(run_id,repetition_index,execution_time_ms,status,exit_code,"
                  "process_elapsed_ms) VALUES(?,?,?,?,?,?)");
        for (const auto &v : QVariantList{
                 r.id, sample.repetitionIndex,
                 sample.executionTimeMs ? QVariant(*sample.executionTimeMs) : QVariant{}, int(sample.status),
                 sample.exitCode, sample.processElapsedMs ? QVariant(*sample.processElapsedMs) : QVariant{}})
            q.addBindValue(v);
        if (!q.exec())
            return fail(q.lastError().text());
    }
    if (!database_.commit())
        return fail(database_.lastError().text());
    return true;
}
int RunRepository::count(const QString &experimentId) const {
    QSqlQuery q(database_);
    if (experimentId.isEmpty())
        return q.exec("SELECT count(*) FROM runs") && q.next() ? q.value(0).toInt() : 0;
    q.prepare("SELECT count(*) FROM runs WHERE experiment_id = ?");
    q.addBindValue(experimentId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

bool RunRepository::removeRun(const QString &runId, QString *error) {
    if (runId.isEmpty()) {
        if (error)
            *error = QStringLiteral("Не указан идентификатор запуска.");
        return false;
    }
    return eraseRuns(QStringLiteral(" WHERE id = ?"), runId, error);
}

bool RunRepository::clearHistory(const QString &experimentId, QString *error) {
    const auto filter = experimentId.isEmpty() ? QString{} : QStringLiteral(" WHERE experiment_id = ?");
    return eraseRuns(filter, experimentId, error);
}

bool RunRepository::eraseRuns(const QString &filter, const QString &value, QString *error) {
    if (error)
        error->clear();
    if (!database_.transaction()) {
        if (error)
            *error = database_.lastError().text();
        return false;
    }

    QSqlQuery q(database_);
    const auto remove = [&](const QString &sql) {
        if (!q.prepare(sql))
            return false;
        if (!value.isEmpty())
            q.addBindValue(value);
        return q.exec();
    };
    const auto fail = [&](const QSqlError &failure) {
        if (error)
            *error = failure.text();
        q.finish();
        database_.rollback();
        return false;
    };
    if (!remove(QStringLiteral("DELETE FROM run_samples WHERE run_id IN (SELECT id FROM runs%1)").arg(filter)) ||
        !remove(QStringLiteral("DELETE FROM runs") + filter) ||
        !q.exec("DELETE FROM system_snapshots WHERE NOT EXISTS "
                "(SELECT 1 FROM runs WHERE system_snapshot_id = system_snapshots.id)"))
        return fail(q.lastError());
    q.finish();
    if (!database_.commit())
        return fail(database_.lastError());
    return true;
}
QVector<RunResult> RunRepository::list(const QString &experimentId, QString *error) const {
    if (error)
        error->clear();
    const auto reportUnreadable = [error](const QString &id) {
        if (error && error->isEmpty())
            *error = QStringLiteral("Недоступны сохранённые данные запуска %1.").arg(id);
    };
    QSqlQuery q(database_);
    QString sql =
        "SELECT r.*,e.name,s.payload_json FROM runs r LEFT JOIN experiments e ON r.experiment_id=e.id "
        "LEFT JOIN system_snapshots s ON s.id=r.system_snapshot_id";
    if (!experimentId.isEmpty())
        sql += " WHERE r.experiment_id=?";
    sql += " ORDER BY r.created_at DESC LIMIT 200";
    q.prepare(sql);
    if (!experimentId.isEmpty())
        q.addBindValue(experimentId);
    if (!q.exec()) {
        if (error)
            *error = q.lastError().text();
        return {};
    }
    QVector<RunResult> result;
    while (q.next()) {
        RunResult r;
        r.savedInHistory = true;
        r.id = q.value(0).toString();
        r.experimentId = q.value(1).toString();
        r.implementationId = q.value(2).toString();
        r.technology = static_cast<Technology>(q.value(3).toInt());
        const auto configuration = QJsonDocument::fromJson(q.value(4).toByteArray());
        const auto snapshot = QJsonDocument::fromJson(q.value(19).toByteArray());
        if (!configuration.isObject() || !snapshot.isObject() || q.value(18).isNull()) {
            reportUnreadable(r.id);
            continue;
        }
        const auto c = configuration.object();
        r.seriesId = c.value("seriesId").toString();
        const auto environmentValue = c.value("executionEnvironment");
        const QString environment =
            environmentValue.isUndefined() ? QStringLiteral("native") : environmentValue.toString();
        if (environment != "native" && environment != "docker") {
            reportUnreadable(r.id);
            continue;
        }
        r.configuration.environment =
            environment == "docker" ? ExecutionEnvironment::Docker : ExecutionEnvironment::Native;
        r.configuration.size = c["size"].toInt();
        r.configuration.repetitions = c["repetitions"].toInt();
        r.configuration.timeoutMs = c["timeoutMs"].toInt();
        if (!r.configuration.hasValidSize() || !r.configuration.hasValidRepetitions() ||
            r.configuration.timeoutMs <= 0) {
            reportUnreadable(r.id);
            continue;
        }
        for (const auto &a : c["arguments"].toArray())
            r.configuration.arguments.append(a.toString());
        if (r.technology == Technology::OpenMP && c.contains("openMpThreads"))
            r.configuration.openMpThreads = c["openMpThreads"].toInt();
        if (r.technology == Technology::MPI && c.contains("mpiProcesses"))
            r.configuration.mpiProcesses = c["mpiProcesses"].toInt();
        if (r.technology == Technology::CudaTranslator && c.contains("cudaLaunch")) {
            r.configuration.cudaLaunch = CudaLaunchDimensions::fromJson(c["cudaLaunch"].toObject());
            if (!r.configuration.cudaLaunch) {
                reportUnreadable(r.id);
                continue;
            }
        }
        r.sourceHash = q.value(5).toString();
        r.sourceDirectory = q.value(6).toString();
        r.compilerName = q.value(7).toString();
        r.compilerVersion = q.value(8).toString();
        r.compilerFlags = q.value(9).toString().split(' ');
        r.snapshot.id = q.value(10).toString();
        r.status = static_cast<ExecutionState>(q.value(11).toInt());
        if (!q.value(12).isNull())
            r.representativeTimeMs = q.value(12).toDouble();
        r.exitCode = q.value(13).toInt();
        r.createdAt = QDateTime::fromString(q.value(14).toString(), Qt::ISODateWithMs);
        r.standardOutput = q.value(15).toString();
        r.standardError = q.value(16).toString();
        r.buildOutput = q.value(17).toString();
        r.experimentName = q.value(18).toString();
        const auto s = snapshot.object();
        r.snapshot.cpuModel = s["cpuModel"].toString();
        r.snapshot.logicalCores = s["logicalCores"].toInt();
        r.snapshot.osName = s["osName"].toString();
        r.snapshot.osVersion = s["osVersion"].toString();
        r.snapshot.architecture = s["architecture"].toString();
        r.snapshot.gpuModel = s["gpuModel"].toString();
        if (s["nvidiaGpuDetected"].isBool())
            r.snapshot.nvidiaGpuDetected = s["nvidiaGpuDetected"].toBool();
        r.snapshot.toolVersions = s["toolVersions"].toObject();
        r.snapshot.capturedAt = QDateTime::fromString(s["capturedAt"].toString(), Qt::ISODateWithMs);
        if (s.contains("ramBytes"))
            r.snapshot.ramBytes = static_cast<qint64>(s["ramBytes"].toDouble());
        if (s.contains("physicalCores"))
            r.snapshot.physicalCores = s["physicalCores"].toInt();
        QSqlQuery samples(database_);
        samples.prepare("SELECT repetition_index,execution_time_ms,status,exit_code,process_elapsed_ms "
                        "FROM run_samples WHERE run_id=? ORDER BY repetition_index");
        samples.addBindValue(r.id);
        if (!samples.exec()) {
            reportUnreadable(r.id);
            continue;
        }
        while (samples.next()) {
            RunSample sample;
            sample.repetitionIndex = samples.value(0).toInt();
            if (!samples.value(1).isNull())
                sample.executionTimeMs = samples.value(1).toDouble();
            sample.status = static_cast<ExecutionState>(samples.value(2).toInt());
            sample.exitCode = samples.value(3).toInt();
            if (!samples.value(4).isNull())
                sample.processElapsedMs = samples.value(4).toDouble();
            r.samples.append(sample);
        }
        result.append(r);
    }
    return result;
}
} // namespace pl

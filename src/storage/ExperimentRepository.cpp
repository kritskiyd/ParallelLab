#include "ExperimentRepository.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSqlError>
#include <QSqlQuery>
namespace pl {
bool ExperimentRepository::upsert(const Experiment &e, QString *error,
                                  const QHash<QString, QByteArray> &validatedHashes) {
    auto fail = [&](const QString &text) {
        database_.rollback();
        if (error)
            *error = text;
        return false;
    };
    if (!database_.transaction()) {
        if (error)
            *error = database_.lastError().text();
        return false;
    }
    QSqlQuery q(database_);
    q.prepare("INSERT INTO experiments VALUES(?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
              "name=excluded.name,description=excluded.description,directory_path=excluded.directory_path,"
              "updated_at=excluded.updated_at,format_version=excluded.format_version");
    for (const QVariant &v :
         QVariantList{e.id, e.name, e.description, e.directory, e.createdAt.toString(Qt::ISODateWithMs),
                      e.updatedAt.toString(Qt::ISODateWithMs), e.formatVersion})
        q.addBindValue(v);
    if (!q.exec())
        return fail(q.lastError().text());
    for (const auto &i : e.implementations) {
        auto sourceHash = validatedHashes.value(i.id);
        if (sourceHash.isEmpty()) {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            for (const auto &path : i.sourceFiles) {
                QFile f(QDir(e.directory).filePath(path));
                if (f.open(QIODevice::ReadOnly))
                    hash.addData(f.readAll());
            }
            sourceHash = hash.result().toHex();
        }
        q.prepare("INSERT INTO implementations VALUES(?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
                  "source_path=excluded.source_path,source_hash=excluded.source_hash,updated_at=excluded."
                  "updated_at WHERE implementations.experiment_id=excluded.experiment_id "
                  "AND implementations.technology=excluded.technology");
        for (const QVariant &v :
             QVariantList{i.id, e.id, int(i.technology), i.sourceFiles.join('\n'),
                          QString::fromLatin1(sourceHash), e.updatedAt.toString(Qt::ISODateWithMs)})
            q.addBindValue(v);
        if (!q.exec())
            return fail(q.lastError().text());
        if (q.numRowsAffected() == 0)
            return fail(QStringLiteral("Идентификатор реализации уже принадлежит другому эксперименту "
                                       "или другой технологии: %1")
                            .arg(i.id));
    }
    if (!database_.commit())
        return fail(database_.lastError().text());
    return true;
}
QVector<Experiment> ExperimentRepository::list(QString *error) const {
    QVector<Experiment> result;
    QSqlQuery q(database_);
    if (!q.exec("SELECT id,name,description,directory_path,created_at,updated_at,format_version FROM "
                "experiments ORDER BY updated_at DESC")) {
        if (error)
            *error = q.lastError().text();
        return {};
    }
    while (q.next()) {
        Experiment e;
        e.id = q.value(0).toString();
        e.name = q.value(1).toString();
        e.description = q.value(2).toString();
        e.directory = q.value(3).toString();
        e.createdAt = QDateTime::fromString(q.value(4).toString(), Qt::ISODateWithMs);
        e.updatedAt = QDateTime::fromString(q.value(5).toString(), Qt::ISODateWithMs);
        e.formatVersion = q.value(6).toInt();
        result.append(e);
    }
    return result;
}
} // namespace pl

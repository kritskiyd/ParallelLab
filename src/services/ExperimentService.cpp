#include "ExperimentService.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
namespace pl {
namespace {
constexpr qint64 manifestLimit = 1024 * 1024;
constexpr qint64 sourceLimit = 4 * 1024 * 1024;

struct PreparedExperiment {
    Experiment experiment;
    QString firstSourceText;
    QHash<QString, QByteArray> sourceHashes;
};

std::optional<QByteArray> readFile(const QString &path, qint64 limit, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return std::nullopt;
    }
    if (file.size() > limit) {
        if (error)
            *error = QStringLiteral("Файл превышает допустимый размер (%1 МиБ).").arg(limit / (1024 * 1024));
        return std::nullopt;
    }
    auto bytes = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > limit || !file.atEnd()) {
        if (error)
            *error = QStringLiteral("Не удалось прочитать файл в пределах допустимого размера.");
        return std::nullopt;
    }
    return bytes;
}

std::optional<PreparedExperiment> prepareExperiment(const QString &path, QString *error) {
    const auto fail = [&](const QString &message) -> std::optional<PreparedExperiment> {
        if (error)
            *error = message;
        return std::nullopt;
    };
    const auto invalidField = [&](const QString &field) {
        return fail(QStringLiteral("Некорректное или отсутствующее поле «%1» в experiment.json.").arg(field));
    };
    const QFileInfo manifest(path);
    if (!manifest.isFile())
        return fail(
            QStringLiteral("Файл эксперимента не найден или не является обычным файлом: %1").arg(path));
    QString readError;
    const auto bytes = readFile(path, manifestLimit, &readError);
    if (!bytes)
        return fail(QStringLiteral("Не удалось прочитать манифест эксперимента: %1").arg(readError));
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(*bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return fail(QStringLiteral("Некорректный JSON эксперимента (байт %1): %2")
                        .arg(parseError.offset)
                        .arg(parseError.errorString()));
    if (!document.isObject())
        return fail(QStringLiteral("Манифест experiment.json должен содержать объект JSON."));
    if (manifest.fileName() != "experiment.json")
        return fail(QStringLiteral("Выберите файл с именем experiment.json."));

    const auto object = document.object();
    const auto versionValue = object.value("formatVersion");
    const int version = versionValue.toInt();
    if (!versionValue.isDouble() || versionValue.toDouble() != version)
        return invalidField(QStringLiteral("formatVersion"));
    if (version != 1 && version != 2)
        return fail(
            QStringLiteral("Версия формата %1 не поддерживается. Поддерживаются версии 1 и 2.").arg(version));

    PreparedExperiment prepared;
    auto &experiment = prepared.experiment;
    experiment.formatVersion = version;
    experiment.directory = manifest.canonicalPath();
    experiment.id = object.value("id").toString();
    if (QUuid(experiment.id).isNull())
        return invalidField(QStringLiteral("id"));
    experiment.name = object.value("name").toString();
    if (experiment.name.trimmed().isEmpty() || experiment.name.size() > 200)
        return invalidField(QStringLiteral("name"));
    const auto description = object.value("description");
    if (!description.isUndefined() && !description.isString())
        return invalidField(QStringLiteral("description"));
    experiment.description = description.toString();
    experiment.task = object.value("task").toString();
    if (experiment.task != "matrix_multiplication")
        return invalidField(QStringLiteral("task"));
    experiment.createdAt = QDateTime::fromString(object.value("createdAt").toString(), Qt::ISODateWithMs);
    if (!experiment.createdAt.isValid())
        return invalidField(QStringLiteral("createdAt"));
    experiment.updatedAt = QDateTime::fromString(object.value("updatedAt").toString(), Qt::ISODateWithMs);
    if (!experiment.updatedAt.isValid())
        return invalidField(QStringLiteral("updatedAt"));

    const auto implementations = object.value("implementations").toArray();
    if (implementations.isEmpty() || implementations.size() > (version == 1 ? 1 : 4))
        return invalidField(QStringLiteral("implementations"));
    QSet<QString> canonicalPaths;
    QSet<int> technologies;
    QSet<QUuid> ids;
    for (qsizetype index = 0; index < implementations.size(); ++index) {
        const auto field = QStringLiteral("implementations[%1]").arg(index);
        if (!implementations[index].isObject())
            return invalidField(field);
        const auto item = implementations[index].toObject();
        Implementation implementation;
        implementation.id = item.value("id").toString();
        const QUuid id(implementation.id);
        if (id.isNull() || ids.contains(id))
            return invalidField(field + ".id");
        ids.insert(id);
        const int technology = item.value("technology").toInt(-1);
        const int lastTechnology = version == 1 ? 0 : static_cast<int>(Technology::CudaTranslator);
        if (technology < 0 || technology > lastTechnology || technologies.contains(technology))
            return invalidField(field + ".technology");
        technologies.insert(technology);
        implementation.technology = static_cast<Technology>(technology);
        const auto files = item.value("sourceFiles").toArray();
        if (files.isEmpty() || files.size() > 64)
            return invalidField(field + ".sourceFiles");

        QCryptographicHash hash(QCryptographicHash::Sha256);
        for (const auto &file : files) {
            if (!file.isString() || file.toString().isEmpty())
                return invalidField(field + ".sourceFiles");
            const QString relative = file.toString();
            const QString sourcePath = ExperimentService::checkedSourcePath(experiment, relative);
            if (sourcePath.isEmpty() || sourcePath == manifest.canonicalFilePath())
                return fail(QStringLiteral("Исходный файл отсутствует или находится вне эксперимента: %1")
                                .arg(relative));
            if (canonicalPaths.contains(sourcePath))
                return fail(QStringLiteral("Исходный файл указан дважды: %1").arg(relative));
            const auto source = readFile(sourcePath, sourceLimit, &readError);
            if (!source)
                return fail(
                    QStringLiteral("Не удалось прочитать исходный файл «%1»: %2").arg(relative, readError));
            if (!source->isValidUtf8())
                return fail(
                    QStringLiteral("Исходный файл «%1» должен быть в кодировке UTF-8.").arg(relative));
            if (index == 0 && implementation.sourceFiles.isEmpty())
                prepared.firstSourceText = QString::fromUtf8(*source);
            canonicalPaths.insert(sourcePath);
            implementation.sourceFiles.append(relative);
            hash.addData(*source);
        }
        prepared.sourceHashes.insert(implementation.id, hash.result().toHex());
        experiment.implementations.append(std::move(implementation));
    }
    return prepared;
}

bool writeFile(const QString &path, const QByteArray &bytes, QString *error) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
        if (error)
            *error = QStringLiteral("Не удалось сохранить файл: ") + f.errorString();
        return false;
    }
    return true;
}
} // namespace
ExperimentService::ExperimentService(ExperimentRepository &repository, QObject *parent)
    : QObject(parent), repository_(repository) {}
QString ExperimentService::checkedSourcePath(const Experiment &e, const QString &relative) {
    if (relative.isEmpty() || relative.contains(QChar(u'\0')) || QDir::isAbsolutePath(relative) ||
        relative.contains('\\') || relative.contains(':'))
        return {};
    const QString clean = QDir::cleanPath(relative);
    if (clean == ".." || clean.startsWith("../"))
        return {};
    const QString root = QFileInfo(e.directory).canonicalFilePath();
    const QString actual = QFileInfo(QDir(e.directory).filePath(clean)).canonicalFilePath();
    if (root.isEmpty() || actual.isEmpty() || !actual.startsWith(root + '/', Qt::CaseSensitive) ||
        !QFileInfo(actual).isFile())
        return {};
    return actual;
}
bool ExperimentService::create(const QString &name, const QString &description,
                               const QString &parentDirectory, QString *error) {
    auto fail = [&](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    if (name.trimmed().isEmpty() || name.size() > 200)
        return fail(QStringLiteral("Введите название от 1 до 200 символов."));
    const QFileInfo parent(parentDirectory);
    if (!parent.isDir() || !parent.isWritable())
        return fail(QStringLiteral("Выберите существующий доступный для записи каталог."));
    Experiment e;
    e.id = newId();
    e.name = name.trimmed();
    e.description = description;
    e.createdAt = e.updatedAt = QDateTime::currentDateTimeUtc();
    e.directory = QDir(parent.canonicalFilePath()).filePath(e.id);
    if (!QDir().mkdir(e.directory))
        return fail(QStringLiteral("Не удалось создать каталог эксперимента."));
    auto rollback = [&]() {
        QDir(e.directory).removeRecursively();
        return false;
    };
    if (!QDir(e.directory).mkpath("src/sequential")) {
        fail(QStringLiteral("Не удалось создать каталог исходников."));
        return rollback();
    }
    QFile example(":/examples/matrix_multiplication/sequential.cpp");
    if (!example.open(QIODevice::ReadOnly)) {
        fail(QStringLiteral("Пример задачи недоступен."));
        return rollback();
    }
    const auto source = example.readAll();
    if (!writeFile(QDir(e.directory).filePath("src/sequential/main.cpp"), source, error))
        return rollback();
    Implementation i{newId(), Technology::Sequential, {QStringLiteral("src/sequential/main.cpp")}};
    e.implementations.append(i);
    const QJsonObject json{
        {"formatVersion", 1},
        {"id", e.id},
        {"name", e.name},
        {"description", e.description},
        {"task", e.task},
        {"createdAt", e.createdAt.toString(Qt::ISODateWithMs)},
        {"updatedAt", e.updatedAt.toString(Qt::ISODateWithMs)},
        {"implementations",
         QJsonArray{QJsonObject{
             {"id", i.id}, {"technology", 0}, {"sourceFiles", QJsonArray::fromStringList(i.sourceFiles)}}}}};
    if (!writeFile(QDir(e.directory).filePath("experiment.json"), QJsonDocument(json).toJson(), error))
        return rollback();
    if (!repository_.upsert(e, error))
        return rollback();
    current_ = e;
    emit changed(QString::fromUtf8(source));
    return true;
}
bool ExperimentService::open(const QString &path, QString *error,
                             const std::function<bool()> &confirmSwitch) {
    if (error)
        error->clear();
    auto prepared = prepareExperiment(path, error);
    if (!prepared)
        return false;
    if (confirmSwitch) {
        if (!confirmSwitch())
            return false;
        // За время диалога файлы могли измениться, в том числе при сохранении текущего эксперимента.
        prepared = prepareExperiment(path, error);
        if (!prepared)
            return false;
    }
    if (!repository_.upsert(prepared->experiment, error, prepared->sourceHashes))
        return false;
    current_ = std::move(prepared->experiment);
    emit changed(prepared->firstSourceText);
    return true;
}
void ExperimentService::closeCurrent() {
    if (!current_)
        return;
    current_.reset();
    emit changed(QString{});
}
QString ExperimentService::readSource(const QString &relative, QString *error) const {
    if (!current_) {
        if (error)
            *error = QStringLiteral("Эксперимент не открыт.");
        return {};
    }
    const QString path = checkedSourcePath(*current_, relative);
    if (path.isEmpty()) {
        if (error)
            *error =
                QStringLiteral("Исходный файл отсутствует или находится вне эксперимента: %1").arg(relative);
        return {};
    }
    const auto source = readFile(path, sourceLimit, error);
    if (!source)
        return {};
    if (!source->isValidUtf8()) {
        if (error)
            *error = QStringLiteral("Исходный файл «%1» должен быть в кодировке UTF-8.").arg(relative);
        return {};
    }
    return QString::fromUtf8(*source);
}
bool ExperimentService::saveSource(const QString &relative, const QString &text, QString *error,
                                   bool *sourceWritten) {
    if (sourceWritten)
        *sourceWritten = false;
    if (!current_) {
        if (error)
            *error = QStringLiteral("Эксперимент не открыт.");
        return false;
    }
    const QString path = checkedSourcePath(*current_, relative);
    const QString metadataPath = QDir(current_->directory).filePath("experiment.json");
    if (path.isEmpty() || path == QFileInfo(metadataPath).canonicalFilePath()) {
        if (error)
            *error = QStringLiteral("Недопустимый путь исходника.");
        return false;
    }
    bool listed = false;
    for (const auto &implementation : current_->implementations) {
        listed |= implementation.sourceFiles.contains(relative);
        for (const auto &other : implementation.sourceFiles) {
            if (other != relative && checkedSourcePath(*current_, other) == path) {
                if (error)
                    *error = QStringLiteral(
                        "Несколько исходников указывают на этот файл. Откройте эксперимент заново.");
                return false;
            }
        }
    }
    if (!listed) {
        if (error)
            *error = QStringLiteral("Исходник не указан в манифесте эксперимента.");
        return false;
    }
    const auto bytes = text.toUtf8();
    if (bytes.size() > sourceLimit) {
        if (error)
            *error = QStringLiteral("Исходник превышает лимит 4 МиБ.");
        return false;
    }
    Experiment updated = *current_;
    updated.updatedAt = QDateTime::currentDateTimeUtc();
    QFile metadata(metadataPath);
    if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > manifestLimit) {
        if (error)
            *error = QStringLiteral("Метаданные недоступны. Исходник не изменён.");
        return false;
    }
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(metadata.readAll(), &parse);
    metadata.close();
    if (parse.error != QJsonParseError::NoError || !document.isObject() ||
        document.object()["id"].toString() != updated.id ||
        document.object()["formatVersion"].toInt() != updated.formatVersion) {
        if (error)
            *error = QStringLiteral("Метаданные изменены или повреждены. Откройте эксперимент заново.");
        return false;
    }
    auto object = document.object();
    if (!writeFile(path, bytes, error))
        return false;
    if (sourceWritten)
        *sourceWritten = true;
    object["updatedAt"] = updated.updatedAt.toString(Qt::ISODateWithMs);
    if (!writeFile(metadata.fileName(), QJsonDocument(object).toJson(), error))
        return false;
    if (!repository_.upsert(updated, error))
        return false;
    current_ = updated;
    return true;
}
} // namespace pl

#include "ExperimentService.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QUuid>
#include <algorithm>
namespace pl {
namespace {
constexpr qint64 manifestLimit = 1024 * 1024;
constexpr qint64 sourceLimit = 4 * 1024 * 1024;
constexpr qsizetype implementationEntryLimit = 64;
constexpr qsizetype projectLimit = 32;

bool validProjectName(const QString &name) {
    static const QRegularExpression controls(QStringLiteral("\\p{Cc}"));
    return !name.isEmpty() && name.size() <= 100 && name == name.trimmed() && !controls.match(name).hasMatch();
}

struct PreparedExperiment {
    Experiment experiment;
    QString firstSourceText;
    QHash<QString, QByteArray> sourceHashes;
    QByteArray manifestBytes;
};

QString checkedDirectoryPath(const Experiment &experiment, const QString &relative) {
    if (QDir::isAbsolutePath(relative) || relative.contains(QChar(u'\0')) ||
        relative.contains('\\') || relative.contains(':') || relative.split('/').contains(".."))
        return {};
    const QString root = QFileInfo(experiment.directory).canonicalFilePath();
    const QFileInfo directory(QDir(root).filePath(relative.isEmpty() ? QStringLiteral(".") : relative));
    const auto actual = directory.canonicalFilePath();
    if (root.isEmpty() || !directory.isDir() ||
        (actual != root && !actual.startsWith(root + '/')))
        return {};
    return actual;
}

bool validEntryName(const QString &name) {
    static const QRegularExpression forbidden(QStringLiteral(R"([\\/:*?"<>|\p{Cc}])"));
    static const QRegularExpression reserved(QStringLiteral(R"(^(CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³])$)"),
                                             QRegularExpression::CaseInsensitiveOption);
    return !name.isEmpty() && name.size() <= 255 && name == name.trimmed() && !name.endsWith('.') &&
           !forbidden.match(name).hasMatch() && !reserved.match(name.section('.', 0, 0).trimmed()).hasMatch();
}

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
    prepared.manifestBytes = *bytes;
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
    if (implementations.isEmpty() || implementations.size() > (version == 1 ? 1 : projectLimit))
        return invalidField(QStringLiteral("implementations"));
    QSet<QString> canonicalPaths;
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
        const int lastTechnology = version == 1 ? 0 : static_cast<int>(Technology::CudaNative);
        if (technology < 0 || technology > lastTechnology)
            return invalidField(field + ".technology");
        implementation.technology = static_cast<Technology>(technology);
        const auto projectName = item.value("name");
        if (!projectName.isUndefined()) {
            if (!projectName.isString() || !validProjectName(projectName.toString()))
                return invalidField(field + ".name");
            implementation.name = projectName.toString();
        }
        const auto files = item.value("sourceFiles").toArray();
        if (files.isEmpty() || files.size() > implementationEntryLimit)
            return invalidField(field + ".sourceFiles");

        QCryptographicHash hash(QCryptographicHash::Sha256);
        bool hasCudaSource = false;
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
            hasCudaSource |= relative.endsWith(".cu", Qt::CaseInsensitive);
            hash.addData(*source);
        }
        if (implementation.technology == Technology::CudaNative && !hasCudaSource)
            return fail(QStringLiteral("CUDA Native требует хотя бы один исходный файл .cu."));
        const auto directories = item.value("sourceDirectories");
        const auto entries = directories.toArray();
        if (!directories.isUndefined() && (!directories.isArray() || entries.size() > implementationEntryLimit))
            return invalidField(field + ".sourceDirectories");
        QSet<QString> registeredDirectories;
        for (const auto &entry : entries) {
            const auto relative = entry.toString();
            const auto actual = checkedDirectoryPath(experiment, relative);
            if (relative.isEmpty() || actual.isEmpty() || actual == experiment.directory ||
                registeredDirectories.contains(actual))
                return invalidField(field + ".sourceDirectories");
            registeredDirectories.insert(actual);
            implementation.sourceDirectories.append(relative);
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

std::optional<PreparedExperiment> prepareStructureEdit(const Experiment &current, QString *error) {
    const auto path = QDir(current.directory).filePath("experiment.json");
    if (QFileInfo(path).canonicalFilePath() != path) {
        if (error)
            *error = QStringLiteral("Манифест недоступен. Откройте решение заново.");
        return std::nullopt;
    }
    auto prepared = prepareExperiment(path, error);
    if (prepared && (prepared->experiment.id != current.id ||
                     prepared->experiment.formatVersion != current.formatVersion ||
                     prepared->experiment.implementations != current.implementations)) {
        if (error)
            *error = QStringLiteral("Структура решения изменилась на диске. Откройте решение заново.");
        return std::nullopt;
    }
    return prepared;
}

bool commitStructureEdit(ExperimentRepository &repository, PreparedExperiment &prepared, QJsonObject manifest,
                         QString *error, bool &removeNewEntries) {
    auto &experiment = prepared.experiment;
    experiment.updatedAt = QDateTime::currentDateTimeUtc();
    manifest["updatedAt"] = experiment.updatedAt.toString(Qt::ISODateWithMs);
    const auto bytes = QJsonDocument(manifest).toJson();
    if (bytes.size() > manifestLimit) {
        if (error)
            *error = QStringLiteral("Манифест решения превышает допустимый размер.");
        return false;
    }
    const auto path = QDir(experiment.directory).filePath("experiment.json");
    if (!writeFile(path, bytes, error))
        return false;
    if (repository.upsert(experiment, error, prepared.sourceHashes)) {
        removeNewEntries = false;
        return true;
    }
    if (!writeFile(path, prepared.manifestBytes, nullptr)) {
        removeNewEntries = false;
        if (error)
            *error += QStringLiteral("\nНе удалось восстановить манифест. Откройте решение заново.");
    }
    return false;
}

QStringList projectTemplate(Technology technology) {
    switch (technology) {
    case Technology::Sequential:
        return {QStringLiteral("sequential.cpp")};
    case Technology::OpenMP:
        return {QStringLiteral("openmp.cpp"), QStringLiteral("parallel_matrix.h")};
    case Technology::MPI:
        return {QStringLiteral("mpi.cpp"), QStringLiteral("parallel_matrix.h")};
    case Technology::CudaTranslator:
        return {QStringLiteral("cuda_cpu.cu"), QStringLiteral("parallel_matrix.h")};
    case Technology::CudaNative:
        return {QStringLiteral("cuda_native.cu")};
    }
    return {};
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
                               const QString &parentDirectory, QString *error, bool includeCudaNative) {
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
    e.formatVersion = includeCudaNative ? 2 : 1;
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
    if (includeCudaNative) {
        QFile cudaExample(":/examples/matrix_multiplication/cuda_native.cu");
        const QDir root(e.directory);
        if (!root.mkpath("src/cuda-native") || !cudaExample.open(QIODevice::ReadOnly)) {
            fail(QStringLiteral("Не удалось подготовить пример CUDA Native."));
            return rollback();
        }
        const QString cudaPath = QStringLiteral("src/cuda-native/main.cu");
        if (!writeFile(root.filePath(cudaPath), cudaExample.readAll(), error))
            return rollback();
        e.implementations.append({newId(), Technology::CudaNative, {cudaPath}});
    }
    QJsonArray implementations;
    for (const auto &implementation : e.implementations)
        implementations.append(QJsonObject{{"id", implementation.id},
                                           {"technology", static_cast<int>(implementation.technology)},
                                           {"sourceFiles", QJsonArray::fromStringList(implementation.sourceFiles)}});
    const QJsonObject json{
        {"formatVersion", e.formatVersion},
        {"id", e.id},
        {"name", e.name},
        {"description", e.description},
        {"task", e.task},
        {"createdAt", e.createdAt.toString(Qt::ISODateWithMs)},
        {"updatedAt", e.updatedAt.toString(Qt::ISODateWithMs)},
        {"implementations", implementations}};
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
QString ExperimentService::addProject(const QString &name, Technology technology, QString *error) {
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return QString{};
    };
    if (error)
        error->clear();
    if (!current_)
        return fail(QStringLiteral("Откройте решение перед созданием проекта."));
    const auto title = name.trimmed();
    if (!validProjectName(title))
        return fail(QStringLiteral("Введите имя проекта от 1 до 100 символов."));
    const auto templates = projectTemplate(technology);
    if (templates.isEmpty())
        return fail(QStringLiteral("Выберите тип проекта."));
    auto prepared = prepareStructureEdit(*current_, error);
    if (!prepared)
        return {};
    auto &updated = prepared->experiment;
    if (updated.implementations.size() >= projectLimit)
        return fail(QStringLiteral("В одном решении может быть до %1 проектов.").arg(projectLimit));
    for (const auto &project : updated.implementations) {
        if (project.displayName().compare(title, Qt::CaseInsensitive) == 0)
            return fail(QStringLiteral("В решении уже есть проект «%1».").arg(title));
    }

    Implementation project{newId(), technology, {}, {}, title};
    const QDir root(updated.directory);
    const auto relativeDirectory = QStringLiteral("project-%1").arg(project.id);
    if (!root.mkdir(relativeDirectory))
        return fail(QStringLiteral("Не удалось создать каталог проекта."));
    bool removeNewEntries = true;
    const auto cleanup = qScopeGuard([&] {
        if (!removeNewEntries)
            return;
        for (const auto &file : project.sourceFiles)
            QFile::remove(root.filePath(file));
        if (!root.rmdir(relativeDirectory) && error)
            *error += QStringLiteral("\nНе удалось удалить каталог нового проекта.");
    });

    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto &templateName : templates) {
        QFile source(QStringLiteral(":/examples/matrix_multiplication/") + templateName);
        if (!source.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("Исходник шаблона «%1» недоступен.").arg(templateName));
        const auto bytes = source.readAll();
        const auto fileName = project.sourceFiles.isEmpty()
                              ? QStringLiteral("main.") + QFileInfo(templateName).suffix()
                              : templateName;
        const auto relative = relativeDirectory + '/' + fileName;
        if (!writeFile(root.filePath(relative), bytes, error))
            return {};
        project.sourceFiles.append(relative);
        hash.addData(bytes);
    }
    prepared->sourceHashes.insert(project.id, hash.result().toHex());
    updated.implementations.append(project);
    updated.formatVersion = 2;
    auto manifest = QJsonDocument::fromJson(prepared->manifestBytes).object();
    auto projects = manifest.value("implementations").toArray();
    projects.append(QJsonObject{{"id", project.id}, {"name", project.name},
                                {"technology", static_cast<int>(technology)},
                                {"sourceFiles", QJsonArray::fromStringList(project.sourceFiles)}});
    manifest["implementations"] = projects;
    manifest["formatVersion"] = updated.formatVersion;
    if (!commitStructureEdit(repository_, *prepared, manifest, error, removeNewEntries))
        return {};
    current_ = std::move(updated);
    emit structureChanged();
    return project.id;
}

QString ExperimentService::createEntry(const QString &implementationId, const QString &parent, const QString &name,
                                       EntryKind kind, QString *error) {
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return QString{};
    };
    if (error)
        error->clear();
    if (!current_)
        return fail(QStringLiteral("Проект не открыт."));
    if (!validEntryName(name))
        return fail(QStringLiteral("Введите допустимое имя файла или папки без пути."));

    const QDir root(current_->directory);
    auto prepared = prepareStructureEdit(*current_, error);
    if (!prepared)
        return {};
    auto &updated = prepared->experiment;
    const auto implementation = std::find_if(updated.implementations.begin(), updated.implementations.end(),
                                             [&](const Implementation &entry) { return entry.id == implementationId; });
    if (implementation == updated.implementations.end())
        return fail(QStringLiteral("Выберите существующую реализацию проекта."));
    const bool folder = kind == EntryKind::Directory;
    auto &entries = folder ? implementation->sourceDirectories : implementation->sourceFiles;
    if (entries.size() >= implementationEntryLimit)
        return fail(QStringLiteral("Достигнут предел записей в реализации."));

    const auto directory = checkedDirectoryPath(updated, parent);
    if (directory.isEmpty())
        return fail(QStringLiteral("Папка отсутствует или находится вне проекта."));
    const QDir targetDirectory(directory);
    const QString path = targetDirectory.filePath(name);
    const auto relative = root.relativeFilePath(path);
    const QFileInfo target(path);
    if (target.exists() || target.isSymLink())
        return fail(QStringLiteral("Имя «%1» уже занято.").arg(name));

    if (folder) {
        if (!targetDirectory.mkdir(name))
            return fail(QStringLiteral("Не удалось создать папку «%1».").arg(name));
    } else {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return fail(QStringLiteral("Не удалось создать файл «%1»: %2").arg(name, file.errorString()));
    }

    entries.append(relative);
    auto manifest = QJsonDocument::fromJson(prepared->manifestBytes).object();
    auto implementations = manifest.value("implementations").toArray();
    const auto index = std::distance(updated.implementations.begin(), implementation);
    auto metadata = implementations.at(index).toObject();
    metadata[folder ? "sourceDirectories" : "sourceFiles"] = QJsonArray::fromStringList(entries);
    implementations[index] = metadata;
    manifest["implementations"] = implementations;
    bool removeNewEntries = true;
    const auto cleanup = qScopeGuard([&] {
        if (removeNewEntries && !(folder ? targetDirectory.rmdir(name) : QFile::remove(path)) && error)
            *error += QStringLiteral("\nНе удалось удалить созданную запись «%1».").arg(relative);
    });
    if (!commitStructureEdit(repository_, *prepared, manifest, error, removeNewEntries))
        return {};
    current_ = std::move(updated);
    emit structureChanged();
    return relative;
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

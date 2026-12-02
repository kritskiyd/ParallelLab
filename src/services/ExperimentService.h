#pragma once
#include "domain/Models.h"
#include "storage/ExperimentRepository.h"
#include <QObject>
#include <functional>
#include <optional>
namespace pl {
class ExperimentService : public QObject {
    Q_OBJECT
  public:
    explicit ExperimentService(ExperimentRepository &repository, QObject *parent = nullptr);
    const std::optional<Experiment> &current() const { return current_; }
    QVector<Experiment> list(QString *error = nullptr) const { return repository_.list(error); }
    bool create(const QString &name, const QString &description, const QString &parentDirectory,
                QString *error, bool includeCudaNative = false);
    bool open(const QString &metadataPath, QString *error, const std::function<bool()> &confirmSwitch = {});
    void closeCurrent();
    enum class EntryKind { File, Directory };
    QString addProject(const QString &name, Technology technology, QString *error);
    QString createEntry(const QString &implementationId, const QString &parent, const QString &name,
                        EntryKind kind, QString *error);
    bool saveSource(const QString &relativePath, const QString &text, QString *error,
                    bool *sourceWritten = nullptr);
    QString readSource(const QString &relativePath, QString *error) const;
    static QString checkedSourcePath(const Experiment &experiment, const QString &relativePath);
  signals:
    void structureChanged();
    void changed(const QString &firstSourceText);

  private:
    ExperimentRepository &repository_;
    std::optional<Experiment> current_;
};
} // namespace pl

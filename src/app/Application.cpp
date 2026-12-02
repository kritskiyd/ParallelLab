#include "Application.h"
#include "execution/backends/CudaCpuBackend.h"
#include "execution/backends/CudaNativeBackend.h"
#include "execution/backends/MpiBackend.h"
#include "execution/backends/OpenMpBackend.h"
#include "execution/backends/SequentialBackend.h"
#include "services/EnvironmentService.h"
#include "services/ExecutionService.h"
#include "services/ExperimentService.h"
#include "services/RunHistoryService.h"
#include "storage/DatabaseManager.h"
#include "storage/ExperimentRepository.h"
#include "storage/RunRepository.h"
#include "ui/MainWindow.h"
#include "ui/theme/ThemeManager.h"
#include <QApplication>
#include <QDir>
#include <QLoggingCategory>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
Q_LOGGING_CATEGORY(applicationLog, "parallellab.application")
namespace pl {
Application::Application() = default;
Application::~Application() = default;
bool Application::initialize(const QString &dataDirectory, const QString &compilerPath, QString *error) {
    const QString root = dataDirectory.isEmpty()
                             ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                             : QDir(dataDirectory).absolutePath();
    if (!QDir().mkpath(root)) {
        if (error)
            *error = QStringLiteral("Не удалось создать каталог данных приложения.");
        return false;
    }
    settings_ = std::make_unique<QSettings>(QDir(root).filePath("settings.ini"), QSettings::IniFormat);
    if (!compilerPath.isEmpty())
        settings_->setValue("compilerPath", compilerPath);
    database_ = std::make_unique<DatabaseManager>();
    if (!database_->open(QDir(root).filePath("parallellab.sqlite"), error))
        return false;
    experimentRepository_ = std::make_unique<ExperimentRepository>(database_->database());
    runRepository_ = std::make_unique<RunRepository>(database_->database());
    experiments_ = std::make_unique<ExperimentService>(*experimentRepository_);
    environment_ = std::make_unique<EnvironmentService>();
    execution_ = std::make_unique<ExecutionService>(*runRepository_, QDir(root).filePath("runs"),
                                                    std::make_unique<SequentialBackend>());
    execution_->addBackend(std::make_unique<OpenMpBackend>());
    execution_->addBackend(std::make_unique<MpiBackend>());
    execution_->addBackend(std::make_unique<CudaCpuBackend>());
    execution_->addBackend(std::make_unique<CudaNativeBackend>());
    history_ = std::make_unique<RunHistoryService>(*runRepository_);
    system_ = std::make_unique<SystemInfoService>();
    const ThemeMode themeMode =
        ThemeManager::modeFromKey(settings_->value("appearance/theme", "dark").toString());
    ThemeManager::apply(themeMode);
    window_ = std::make_unique<MainWindow>(*experiments_, *environment_, *execution_, *history_, *system_,
                                           *settings_);
    if (settings_->contains("geometry"))
        window_->restoreGeometry(settings_->value("geometry").toByteArray());
    QTimer::singleShot(0, environment_.get(), [this] {
        environment_->check(settings_->value("compilerPath").toString(),
                            settings_->value("nvccPath").toString(),
                            cudaCppStandardFromValue(settings_->value("cudaCppStandard").toInt()),
                            gccCppStandardFromValue(settings_->value("gccCppStandard").toInt()));
    });
    qCInfo(applicationLog) << "Application initialized";
    return true;
}
} // namespace pl

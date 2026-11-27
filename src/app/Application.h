#pragma once
#include <QString>
#include <memory>
class QSettings;
namespace pl {
class DatabaseManager;
class ExperimentRepository;
class RunRepository;
class ExperimentService;
class EnvironmentService;
class ExecutionService;
class RunHistoryService;
class SystemInfoService;
class MainWindow;
class Application {
  public:
    Application();
    ~Application();
    bool initialize(const QString &dataDirectory, const QString &compilerPath, QString *error);
    MainWindow *window() const { return window_.get(); }
    ExperimentService *experiments() const { return experiments_.get(); }

  private:
    std::unique_ptr<QSettings> settings_;
    std::unique_ptr<DatabaseManager> database_;
    std::unique_ptr<ExperimentRepository> experimentRepository_;
    std::unique_ptr<RunRepository> runRepository_;
    std::unique_ptr<ExperimentService> experiments_;
    std::unique_ptr<EnvironmentService> environment_;
    std::unique_ptr<ExecutionService> execution_;
    std::unique_ptr<RunHistoryService> history_;
    std::unique_ptr<SystemInfoService> system_;
    std::unique_ptr<MainWindow> window_;
};
} // namespace pl

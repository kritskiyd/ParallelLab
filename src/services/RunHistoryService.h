#pragma once
#include "platform/PlatformService.h"
#include "storage/RunRepository.h"
namespace pl {
class RunHistoryService {
  public:
    explicit RunHistoryService(RunRepository &repository) : repository_(repository) {}
    QVector<RunResult> list(const QString &experimentId = {}, QString *error = nullptr) const {
        return repository_.list(experimentId, error);
    }
    int count(const QString &experimentId = {}) const { return repository_.count(experimentId); }
    bool removeRun(const QString &runId, QString *error) { return repository_.removeRun(runId, error); }
    bool clearHistory(const QString &experimentId, QString *error) {
        return repository_.clearHistory(experimentId, error);
    }

  private:
    RunRepository &repository_;
};
class SystemInfoService {
  public:
    SystemSnapshot capture() const { return captureSystem(); }
};
} // namespace pl

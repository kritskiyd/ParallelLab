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
    int count() const { return repository_.count(); }

  private:
    RunRepository &repository_;
};
class SystemInfoService {
  public:
    SystemSnapshot capture() const { return captureSystem(); }
};
} // namespace pl

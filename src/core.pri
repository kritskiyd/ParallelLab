INCLUDEPATH += $$PWD
win32: LIBS += -ldxgi
HEADERS += $$PWD/domain/Models.h \
    $$PWD/storage/DatabaseManager.h $$PWD/storage/ExperimentRepository.h $$PWD/storage/RunRepository.h \
    $$PWD/services/ExperimentService.h $$PWD/services/ExecutionService.h $$PWD/services/EnvironmentService.h \
    $$PWD/services/RunSeriesService.h \
    $$PWD/services/RunComparison.h \
    $$PWD/execution/ProcessRunner.h $$PWD/execution/CompilerDetector.h \
    $$PWD/execution/IExecutionBackend.h $$PWD/execution/backends/SequentialBackend.h \
    $$PWD/execution/backends/OpenMpBackend.h $$PWD/execution/backends/MpiBackend.h \
    $$PWD/execution/backends/CudaCpuBackend.h \
    $$PWD/execution/backends/CudaNativeBackend.h $$PWD/execution/cuda/CudaNativeDetector.h \
    $$PWD/execution/cuda/CudaCpuTranslator.h \
    $$PWD/platform/PlatformService.h $$PWD/services/RunHistoryService.h
SOURCES += $$PWD/domain/Models.cpp \
    $$PWD/storage/DatabaseManager.cpp $$PWD/storage/ExperimentRepository.cpp $$PWD/storage/RunRepository.cpp \
    $$PWD/services/ExperimentService.cpp $$PWD/services/ExecutionService.cpp $$PWD/services/EnvironmentService.cpp \
    $$PWD/services/RunSeriesService.cpp \
    $$PWD/services/RunComparison.cpp \
    $$PWD/execution/ProcessRunner.cpp $$PWD/execution/CompilerDetector.cpp \
    $$PWD/execution/backends/SequentialBackend.cpp $$PWD/execution/backends/OpenMpBackend.cpp \
    $$PWD/execution/backends/MpiBackend.cpp $$PWD/execution/backends/CudaCpuBackend.cpp \
    $$PWD/execution/backends/CudaNativeBackend.cpp $$PWD/execution/cuda/CudaNativeDetector.cpp \
    $$PWD/execution/cuda/CudaCpuTranslator.cpp \
    $$PWD/platform/PlatformService.cpp

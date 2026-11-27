#include "PlatformService.h"
#include <QFile>
#include <QSettings>
#include <QSysInfo>
#include <QThread>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif
namespace pl {
SystemSnapshot captureSystem() {
    SystemSnapshot s;
    s.id = newId();
    s.logicalCores = QThread::idealThreadCount();
    s.osName = QSysInfo::prettyProductName();
    s.osVersion = QSysInfo::kernelVersion();
    s.architecture = QSysInfo::currentCpuArchitecture();
    s.capturedAt = QDateTime::currentDateTimeUtc();
#ifdef Q_OS_WIN
    QSettings cpu("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                  QSettings::NativeFormat);
    s.cpuModel = cpu.value("ProcessorNameString").toString().trimmed();
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory))
        s.ramBytes = static_cast<qint64>(memory.ullTotalPhys);
#else
    QFile cpu("/proc/cpuinfo");
    if (cpu.open(QIODevice::ReadOnly))
        for (const auto &line : cpu.readAll().split('\n'))
            if (line.startsWith("model name")) {
                s.cpuModel = QString::fromUtf8(line.mid(line.indexOf(':') + 1)).trimmed();
                break;
            }
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && size > 0)
        s.ramBytes = static_cast<qint64>(pages) * size;
#endif
    return s;
}
void configureChildProcess(QProcess &p) {
#ifdef Q_OS_UNIX
    p.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
#else
    Q_UNUSED(p)
#endif
}
ProcessTree::~ProcessTree() {
    release();
}
bool ProcessTree::attach(qint64 pid) {
    release();
#ifdef Q_OS_WIN
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
        return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    const bool ok = SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info)) &&
                    child && AssignProcessToJobObject(job, child);
    if (child)
        CloseHandle(child);
    if (!ok) {
        CloseHandle(job);
        return false;
    }
    job_ = job;
#else
    Q_UNUSED(pid)
#endif
    return true;
}
void ProcessTree::terminate(qint64 pid) {
#ifdef Q_OS_WIN
    Q_UNUSED(pid)
    if (job_)
        TerminateJobObject(static_cast<HANDLE>(job_), 1);
#else
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
}
void ProcessTree::release() {
#ifdef Q_OS_WIN
    if (job_)
        CloseHandle(static_cast<HANDLE>(job_));
#endif
    job_ = nullptr;
}
} // namespace pl

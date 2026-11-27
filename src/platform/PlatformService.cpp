#include "PlatformService.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <QSettings>
#include <QSysInfo>
#include <QThread>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dxgi.h>
#include <vector>
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif
namespace pl {
namespace {
#ifdef Q_OS_WIN
std::optional<int> physicalCores() {
    DWORD length = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &length);
    if (length == 0)
        return {};
    std::vector<BYTE> buffer(length);
    if (!GetLogicalProcessorInformationEx(
            RelationProcessorCore, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()),
            &length))
        return {};
    int count = 0;
    for (DWORD offset = 0; offset < length;) {
        const auto *entry =
            reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(buffer.data() + offset);
        if (entry->Size == 0 || entry->Size > length - offset)
            return {};
        if (entry->Relationship == RelationProcessorCore)
            ++count;
        offset += entry->Size;
    }
    return count > 0 ? std::optional<int>{count} : std::nullopt;
}
void readGpuInventory(SystemSnapshot &snapshot) {
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return;
    const auto releaseFactory = qScopeGuard([factory] { factory->Release(); });
    QStringList names;
    bool complete = true;
    bool nvidia = false;
    for (UINT index = 0;; ++index) {
        IDXGIAdapter1 *adapter = nullptr;
        const HRESULT result = factory->EnumAdapters1(index, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND)
            break;
        if (FAILED(result)) {
            complete = false;
            break;
        }
        const auto releaseAdapter = qScopeGuard([adapter] { adapter->Release(); });
        DXGI_ADAPTER_DESC1 description{};
        if (FAILED(adapter->GetDesc1(&description))) {
            complete = false;
            continue;
        }
        if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            continue;
        names.append(QString::fromWCharArray(description.Description).trimmed());
        nvidia |= description.VendorId == 0x10de;
    }
    names.removeAll(QString{});
    names.removeDuplicates();
    snapshot.gpuModel = names.join(QStringLiteral(", "));
    if (nvidia || complete)
        snapshot.nvidiaGpuDetected = nvidia;
}
#else
void readCpuInventory(SystemSnapshot &snapshot) {
    QFile cpu("/proc/cpuinfo");
    if (!cpu.open(QIODevice::ReadOnly))
        return;
    QSet<QPair<QString, QString>> physicalCores;
    bool complete = true;
    const auto records = QString::fromUtf8(cpu.readAll()).split("\n\n", Qt::SkipEmptyParts);
    for (const auto &record : records) {
        QString socket, core;
        bool processor = false;
        for (const auto &line : record.split('\n')) {
            const auto colon = line.indexOf(':');
            if (colon < 0)
                continue;
            const auto key = line.left(colon).trimmed();
            const auto value = line.mid(colon + 1).trimmed();
            if (key == "physical id")
                socket = value;
            else if (key == "core id")
                core = value;
            else if (key == "processor")
                processor = true;
            else if (key == "model name" && snapshot.cpuModel.isEmpty())
                snapshot.cpuModel = value;
        }
        if (!processor)
            continue;
        if (socket.isEmpty() || core.isEmpty())
            complete = false;
        else
            physicalCores.insert({socket, core});
    }
    if (complete && !physicalCores.isEmpty())
        snapshot.physicalCores = static_cast<int>(physicalCores.size());
}
QByteArray readPciProperty(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.read(64).trimmed();
}
void readGpuInventory(SystemSnapshot &snapshot) {
    const QDir pci(QStringLiteral("/sys/bus/pci/devices"));
    if (!pci.exists() || !QFileInfo(pci.path()).isReadable())
        return;
    bool complete = true;
    bool nvidia = false;
    QStringList devices;
    for (const auto &entry : pci.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QDir device(pci.filePath(entry));
        const auto deviceClass = readPciProperty(device.filePath("class"));
        if (deviceClass.isEmpty())
            complete = false;
        if (!deviceClass.startsWith("0x03"))
            continue;
        const auto vendor = readPciProperty(device.filePath("vendor"));
        const auto identifier = readPciProperty(device.filePath("device"));
        if (vendor.isEmpty())
            complete = false;
        nvidia |= vendor == "0x10de";
        if (!vendor.isEmpty() && !identifier.isEmpty())
            devices.append(
                QStringLiteral("PCI %1:%2")
                    .arg(QString::fromLatin1(vendor.mid(2)), QString::fromLatin1(identifier.mid(2))));
    }
    devices.removeDuplicates();
    snapshot.gpuModel = devices.join(QStringLiteral(", "));
    if (nvidia || complete)
        snapshot.nvidiaGpuDetected = nvidia;
}
#endif
} // namespace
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
    s.physicalCores = physicalCores();
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory))
        s.ramBytes = static_cast<qint64>(memory.ullTotalPhys);
#else
    readCpuInventory(s);
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && size > 0)
        s.ramBytes = static_cast<qint64>(pages) * size;
#endif
    readGpuInventory(s);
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

#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

void waitFor(const char *flag) {
    while (!std::ifstream(flag).good())
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

int child() {
    std::ofstream("child.ready") << "ready";
    waitFor("check-child.flag");
    std::ofstream("child.survived") << "alive";
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && std::string(argv[1]) == "child")
        return child();
    std::cout << "ready to spawn child" << std::endl;
    waitFor("spawn-child.flag");
#ifdef _WIN32
    wchar_t path[32768]{};
    if (!GetModuleFileNameW(nullptr, path, 32768))
        return 2;
    std::wstring command = std::wstring(L"\"") + path + L"\" child";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process))
        return 3;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
#else
    const auto pid = fork();
    if (pid < 0)
        return 3;
    if (!pid)
        return child();
#endif
    waitFor("parent-exit.flag");
    return 0;
}

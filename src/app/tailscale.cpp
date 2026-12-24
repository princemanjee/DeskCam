#include "app/tailscale.h"

#include <unknwn.h>
#include <winrt/base.h>

#include <shlobj.h>

#include <vector>

namespace deskcam {

namespace {
constexpr DWORD kAnswerMs = 5000;
constexpr size_t kMaxAnswer = 16 * 1024 * 1024;

// Starts the program with only `output` handed down: never a socket or a file of ours.
winrt::handle Start(const std::wstring& program, const std::wstring& arguments, HANDLE output)
{
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> memory(size);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return {};

    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdOutput = output;
    start.lpAttributeList = list;
    PROCESS_INFORMATION process{};
    std::wstring line = L"\"" + program + L"\" " + arguments;
    const BOOL started = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof(output), nullptr, nullptr)
        && CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &start.StartupInfo, &process);
    DeleteProcThreadAttributeList(list);
    if (!started) return {};
    CloseHandle(process.hThread);
    return winrt::handle{ process.hProcess };
}

std::optional<std::string> Run(const std::wstring& program, const std::wstring& arguments, HANDLE cancel)
{
    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    winrt::handle read, write;
    if (!CreatePipe(read.put(), write.put(), &inherit, 64 * 1024)) return std::nullopt;
    const winrt::handle process = Start(program, arguments, write.get());
    write.close(); // So that the pipe ends with the program.
    if (!process) return std::nullopt;

    std::string answer;
    const uint64_t end = GetTickCount64() + kAnswerMs;
    for (bool ended = false;;) {
        DWORD ready = 0;
        while (PeekNamedPipe(read.get(), nullptr, 0, nullptr, &ready, nullptr) && ready) {
            const size_t had = answer.size();
            answer.resize(had + ready);
            DWORD got = 0;
            if (!ReadFile(read.get(), answer.data() + had, ready, &got, nullptr)) got = 0;
            answer.resize(had + got);
            if (answer.size() > kMaxAnswer) break;
        }
        if (ended) break;
        const HANDLE either[] = { process.get(), cancel };
        const DWORD woke = WaitForMultipleObjects(2, either, FALSE, 10);
        ended = woke == WAIT_OBJECT_0; // Then look once more for its last words.
        if (woke == WAIT_OBJECT_0 + 1 || GetTickCount64() > end || answer.size() > kMaxAnswer) {
            TerminateProcess(process.get(), 1);
            return std::nullopt;
        }
    }
    DWORD code = 1;
    if (!GetExitCodeProcess(process.get(), &code) || code != 0) return std::nullopt;
    return answer;
}
}

Tailscale TailscaleCommand(std::wstring program)
{
    return [program = std::move(program)](const std::wstring& arguments, HANDLE cancel) { return Run(program, arguments, cancel); };
}

std::wstring TailscalePath()
{
    PWSTR folder = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder))) path = std::wstring(folder) + L"\\Tailscale\\tailscale.exe";
    CoTaskMemFree(folder);
    return path;
}

std::wstring ProgramFolder()
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
    return path.substr(0, path.rfind(L'\\') + 1);
}

}

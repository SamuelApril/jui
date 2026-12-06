#include <jui.h>
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "process line %d: %s\n", __LINE__, #test); return 1; } } while (0)

namespace {
int paths(const std::filesystem::path &system) {
    struct RestoreEnvironment {
        const wchar_t *name;
        std::optional<std::wstring> original;
        explicit RestoreEnvironment(const wchar_t *key) : name(key) {
            if (const auto *value = _wgetenv(key)) original = value;
        }
        ~RestoreEnvironment() { SetEnvironmentVariableW(name, original ? original->c_str() : nullptr); }
    } restorePath(L"PATH"), restoreExtensions(L"PATHEXT");
    const auto local = jui::filesystem::userFolder(jui::filesystem::UserFolder::localData);
    CHECK(!local.empty() && std::filesystem::path(local).is_absolute());
    const auto path = L";\"" + system.native() + L"\";;";
    CHECK(SetEnvironmentVariableW(L"PATH", path.c_str()));
    CHECK(SetEnvironmentVariableW(L"PATHEXT", L".cMd;.ExE"));
    const auto command = system / L"cmd.exe";
    const auto found = jui::filesystem::findExecutable(L"cmd");
    CHECK(!found.empty() && std::filesystem::equivalent(found, command));
    CHECK(std::filesystem::equivalent(jui::filesystem::findExecutable(L"CMD.ExE"), command));
    CHECK(std::filesystem::equivalent(jui::filesystem::findExecutable(command.native()), command));
    CHECK(jui::filesystem::findExecutable(system.native()).empty());
    CHECK(SetEnvironmentVariableW(L"PATHEXT", L".COM"));
    CHECK(std::filesystem::equivalent(jui::filesystem::findExecutable(L"cmd"), command));
    CHECK(SetEnvironmentVariableW(L"PATH", nullptr));
    CHECK(jui::filesystem::findExecutable(L"cmd").empty());
    CHECK(std::filesystem::equivalent(jui::filesystem::findExecutable(command.native()), command));
    return 0;
}

int child(int count, wchar_t **args) {
    const std::wstring_view mode = args[1];
    if (mode == L"--wait") {
        std::fputs("waiting", stderr);
        std::fflush(stderr);
        Sleep(15000);
        return 0;
    }
    CHECK(mode == L"--transfer" && count == 7);
    CHECK(std::wstring_view(args[2]).empty());
    CHECK(std::wstring_view(args[3]) == L"quote\" and \\");
    CHECK(std::wstring_view(args[4]) == L"Unicode \u03bb");
    CHECK(std::filesystem::equivalent(std::filesystem::current_path(), args[5]));
    const auto actual = _wgetenv(L"JUI_PROCESS_FIXTURE");
    CHECK(actual && std::wstring_view(actual) == args[6] && !_wgetenv(L"JUI_PROCESS_INHERITED"));
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::fputs("stderr marker", stderr);
    const std::string prefix(80000, 'p');
    CHECK(std::fwrite(prefix.data(), 1, prefix.size(), stdout) == prefix.size());
    std::array<char, 4096> buffer{};
    while (const auto size = std::fread(buffer.data(), 1, buffer.size(), stdin))
        CHECK(std::fwrite(buffer.data(), 1, size, stdout) == size);
    CHECK(std::feof(stdin));
    return 7;
}

template<class Ready>
bool pumpUntil(Ready ready, DWORD duration) {
    const auto deadline = GetTickCount64() + duration;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        if (ready()) return true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    } while (GetTickCount64() < deadline);
    return false;
}

struct Dispatch {
    JuiDispatch *value = nullptr;
    ~Dispatch() { jui_dispatch_close(value); jui_dispatch_release(value); }
};
}

int wmain(int count, wchar_t **args) {
    if (count > 1) return child(count, args);
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    CHECK(length && length < std::size(path));
    SetEnvironmentVariableW(L"JUI_PROCESS_INHERITED", L"old");
    const auto snapshot = jui::ProcessEnvironment::current();
    CHECK(snapshot.value(L"jui_process_inherited") == L"old");
    CHECK(snapshot.value(L"JUI_PROCESS_MISSING").empty());
    jui::ProcessOptions transfer;
    transfer.executable = path;
    transfer.directory = std::filesystem::temp_directory_path().native();
    transfer.arguments = {L"--transfer", L"", L"quote\" and \\", L"Unicode \u03bb", transfer.directory, L"test value"};
    transfer.environment = {{L"JUI_PROCESS_FIXTURE", L"test value"}, {L"jui_process_inherited", {}}};
    transfer.input = std::string(150000, '\0');
    for (size_t i = 0; i < transfer.input.size(); ++i) transfer.input[i] = char(i % 256);

    auto result = jui::Process::run(transfer);
    if (result.status != jui::ProcessStatus::exited || result.exit_code != 7)
        std::fprintf(stderr, "status %d, Windows error %u, exit %u: %s\n",
                     int(result.status), result.system_error, result.exit_code, result.error.c_str());
    CHECK(result.status == jui::ProcessStatus::exited && result.exit_code == 7);
    CHECK(result.output == std::string(80000, 'p') + transfer.input && result.error == "stderr marker");
    transfer.output_limit = 275;
    transfer.error_limit = 4;
    result = jui::Process::run(transfer);
    CHECK(result.status == jui::ProcessStatus::output_limit && result.output.size() == 275 && result.output_truncated);
    transfer.terminate_on_limit = false;
    result = jui::Process::run(transfer);
    CHECK(result.status == jui::ProcessStatus::exited && result.exit_code == 7 && result.output_truncated);
    CHECK(result.error == "stde" && result.error_truncated);
    transfer.capture_tail = true;
    result = jui::Process::run(transfer);
    CHECK(result.status == jui::ProcessStatus::exited && result.exit_code == 7 && result.output_truncated);
    CHECK(result.output == transfer.input.substr(transfer.input.size() - 275) && result.error == "rker");

    wchar_t system[32768];
    const auto systemLength = GetSystemDirectoryW(system, DWORD(std::size(system)));
    CHECK(systemLength && systemLength < std::size(system));
    CHECK(paths(std::wstring_view(system, systemLength)) == 0);
    jui::ProcessOptions command;
    command.executable = std::wstring(system) + L"/cmd.exe";
    command.native_arguments = L"/d /s /c \"set JUI_PROCESS_RAW=tail && set JUI_PROCESS_RAW\"";
    result = jui::Process::run(command);
    CHECK(result.ok() && result.output.find("JUI_PROCESS_RAW=tail") != result.output.npos);
    command.arguments = {L"mixed arguments"};
    CHECK(jui::Process::run(command).status == jui::ProcessStatus::invalid_argument);

    jui::ProcessOptions waiting;
    waiting.executable = path;
    waiting.arguments = {L"--wait"};
    waiting.timeout_ms = 100;
    CHECK(jui::Process::run(waiting).status == jui::ProcessStatus::timed_out);
    waiting.timeout_ms = 0;
    waiting.observe_error = true;
    Dispatch owner;
    CHECK(jui_win32_dispatch_create(&owner.value) == JGE_OK);
    std::optional<jui::ProcessResult> finished;
    DWORD callbackThread = 0;
    auto running = jui::Process::start(waiting, owner.value, [&](jui::ProcessResult value) {
        callbackThread = GetCurrentThreadId();
        finished = std::move(value);
    });
    CHECK(running && pumpUntil([&] { return running->errorOutput() == "waiting"; }, 5000));
    CHECK(!finished);
    running->cancel();
    CHECK(running->waitForExit(5000));
    CHECK(!finished); // Cleanup does not require the UI completion to run.
    CHECK(pumpUntil([&] { return finished.has_value(); }, 5000));
    CHECK(callbackThread == GetCurrentThreadId() && finished->status == jui::ProcessStatus::cancelled);
    std::puts("PASS: Windows arguments, environment, binary I/O, capture limits, timeout and async cancellation");
    return 0;
}

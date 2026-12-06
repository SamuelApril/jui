#include "ProcessLaunch.h"
#include <objbase.h>
#include <climits>
#include <filesystem>
#include <map>
#include <string_view>

namespace jui::process {
namespace {
bool containsNul(std::wstring_view text) { return text.find(L'\0') != std::wstring_view::npos; }

void appendArgument(std::wstring &line, std::wstring_view argument) {
    // The Microsoft argument parser doubles each run of slashes before a
    // quote and before the closing quote, preserving empty and literal args.
    line += L'"';
    size_t slashes = 0;
    for (auto character : argument) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        line.append(character == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        line += character;
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
}

struct EnvironmentOrder {
    bool operator()(const std::wstring &a, const std::wstring &b) const {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

template<class Sink>
DWORD visitEnvironment(Sink accept) {
    const auto original = GetEnvironmentStringsW();
    if (!original) return GetLastError();
    struct Release { wchar_t *data; ~Release() { FreeEnvironmentStringsW(data); } } release{original};
    for (auto entry = original; *entry;) {
        const std::wstring_view item(entry);
        // Windows also supplies drive-current-directory entries such as =C:.
        const auto split = item.find(L'=', 1);
        if (split != item.npos) accept(item.substr(0, split), item.substr(split + 1));
        entry += item.size() + 1;
    }
    return ERROR_SUCCESS;
}

DWORD environmentBlock(const std::vector<ProcessVariable> &changes, std::wstring &block) {
    if (changes.empty()) return ERROR_SUCCESS;
    std::map<std::wstring, std::wstring, EnvironmentOrder> entries;
    if (const auto error = visitEnvironment([&](auto name, auto value) { entries.emplace(name, value); }))
        return error;
    for (const auto &change : changes) {
        if (change.name.empty() || containsNul(change.name) || change.name.find(L'=') != change.name.npos ||
            (change.value && containsNul(*change.value))) return ERROR_INVALID_PARAMETER;
        if (change.value) entries.insert_or_assign(change.name, *change.value);
        else entries.erase(change.name);
    }
    for (const auto &entry : entries) {
        block += entry.first;
        block += L'=';
        block += entry.second;
        block += L'\0';
    }
    // std::wstring provides the final terminator in addition to this one.
    block += L'\0';
    return ERROR_SUCCESS;
}

struct Attributes {
    std::vector<unsigned char> storage;
    PPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    ~Attributes() { if (list) DeleteProcThreadAttributeList(list); }
    DWORD prepare(HANDLE (&standard)[3], HANDLE &job) {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
        if (!bytes) return GetLastError();
        storage.resize(bytes);
        const auto candidate = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(candidate, 2, 0, &bytes)) return GetLastError();
        list = candidate;
        if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       standard, sizeof(standard), nullptr, nullptr) ||
            !UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                       &job, sizeof(job), nullptr, nullptr)) return GetLastError();
        return ERROR_SUCCESS;
    }
};
}

DWORD launch(const ProcessOptions &options, HANDLE input, HANDLE output, HANDLE error,
             Handle &job, Handle &process) {
    auto executable = std::filesystem::path(options.executable);
    if (containsNul(options.executable) || !executable.is_absolute() ||
        containsNul(options.directory) || containsNul(options.native_arguments) ||
        (!options.native_arguments.empty() && !options.arguments.empty())) return ERROR_INVALID_PARAMETER;

    // cmd.exe reads its own command line and treats forward slashes in
    // the executable token as switches, even when CreateProcess accepts it.
    executable.make_preferred();
    std::wstring line;
    appendArgument(line, executable.native());
    if (!options.native_arguments.empty()) {
        if (options.native_arguments.size() >= 32767) return ERROR_INVALID_PARAMETER;
        line += L' ';
        line += options.native_arguments;
    }
    for (const auto &argument : options.arguments) {
        if (containsNul(argument) || argument.size() >= 32767) return ERROR_INVALID_PARAMETER;
        line += L' ';
        appendArgument(line, argument);
        if (line.size() >= 32767) return ERROR_FILENAME_EXCED_RANGE;
    }
    if (line.size() >= 32767) return ERROR_FILENAME_EXCED_RANGE;
    std::wstring environment;
    if (const auto status = environmentBlock(options.environment, environment)) return status;

    job.reset(CreateJobObjectW(nullptr, nullptr));
    if (!job) return GetLastError();
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (options.process_memory_limit) {
        limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limits.ProcessMemoryLimit = options.process_memory_limit;
    }
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return GetLastError();
    HANDLE standard[]{input, output, error};
    HANDLE jobHandle = job.get();
    Attributes attributes;
    if (const auto status = attributes.prepare(standard, jobHandle)) return status;
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = input;
    start.StartupInfo.hStdOutput = output;
    start.StartupInfo.hStdError = error;
    start.lpAttributeList = attributes.list;
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(executable.c_str(), line.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW,
            environment.empty() ? nullptr : environment.data(),
            options.directory.empty() ? nullptr : options.directory.c_str(), &start.StartupInfo, &child))
        return GetLastError();
    ::CloseHandle(child.hThread);
    process.reset(child.hProcess);
    return ERROR_SUCCESS;
}

Pipe::~Pipe() {
    if (!pending) return;
    CancelIoEx(parent.get(), &operation);
    DWORD transferred = 0;
    GetOverlappedResult(parent.get(), &operation, &transferred, TRUE);
}

DWORD Pipe::open(bool read) {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) return ERROR_GEN_FAILURE;
    wchar_t guid[39];
    if (!StringFromGUID2(id, guid, 39)) return ERROR_GEN_FAILURE;
    const std::wstring name = std::wstring(L"\\\\.\\pipe\\Jui.Process.") + guid;
    const auto pipe = CreateNamedPipeW(name.c_str(),
        (read ? PIPE_ACCESS_INBOUND : PIPE_ACCESS_OUTBOUND) |
        FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 8192, 8192, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return GetLastError();
    parent.reset(pipe);
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    const auto endpoint = CreateFileW(name.c_str(), read ? GENERIC_WRITE : GENERIC_READ,
                                    0, &inheritable, OPEN_EXISTING, 0, nullptr);
    if (endpoint == INVALID_HANDLE_VALUE) return GetLastError();
    child.reset(endpoint);
    ready.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!ready) return GetLastError();
    operation.hEvent = ready.get();
    return ERROR_SUCCESS;
}

DWORD Pipe::begin(bool read, char *buffer, DWORD length) {
    ResetEvent(ready.get());
    const auto submitted = read ? ReadFile(parent.get(), buffer, length, nullptr, &operation) :
                                  WriteFile(parent.get(), buffer, length, nullptr, &operation);
    if (submitted) {
        SetEvent(ready.get());
    } else if (const auto failure = GetLastError(); failure != ERROR_IO_PENDING) {
        return failure;
    }
    pending = true;
    return ERROR_SUCCESS;
}

DWORD Pipe::take(DWORD &bytes) {
    pending = false;
    return GetOverlappedResult(parent.get(), &operation, &bytes, FALSE) ? ERROR_SUCCESS : GetLastError();
}
}

namespace jui {
ProcessEnvironment ProcessEnvironment::current() {
    ProcessEnvironment snapshot;
    process::visitEnvironment([&](auto name, auto value) { snapshot.entries.emplace_back(name, value); });
    return snapshot;
}

std::wstring_view ProcessEnvironment::value(std::wstring_view name) const {
    if (name.empty() || name.size() > INT_MAX) return {};
    for (const auto &entry : entries) {
        if (entry.first.size() == name.size() && CompareStringOrdinal(
                entry.first.data(), int(entry.first.size()), name.data(), int(name.size()), TRUE) == CSTR_EQUAL)
            return entry.second;
    }
    return {};
}
}

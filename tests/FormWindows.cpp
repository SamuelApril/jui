#include "host/Window.h"
#include "controls/Choice.h"
#include "controls/ListAccessibility.h"
#include "layout/core/Tabs.h"
#include "Capture.h"
#include "../platform/windows/services/DragData.h"
#include <oleacc.h>
#include <shlobj.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <thread>
#include <wrl/client.h>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "forms line %d: %s\n", __LINE__, #test); return 1; } } while (0)
namespace {
struct State {
    char draft[64] = "kept";
    uint32_t selected = 0;
    uintptr_t lastTag = 0;
    unsigned changes = 0, closed = 0, requests = 0;
    bool enabled = true, allowClose = false;
};
void changed() {
    auto &s = *static_cast<State *>(jui_state());
    s.lastTag = jui_event_tag(); ++s.changes;
}
void screen() {
    auto &s = *static_cast<State *>(jui_state());
    const char *options[]{"Blank", "C++", "Python", "Web"};
    jui_window_size(350, 240);
    jui_input("Draft", s.draft, sizeof(s.draft)); jui_enabled(s.enabled); jui_on_change(changed); jui_tag(11);
    jui_choice("Template", options, 4, &s.selected); jui_enabled(s.enabled); jui_on_change(changed); jui_tag(22);
    jui_button("Continue", changed); jui_tag(33);
}
int event(void *state, uint32_t kind) {
    auto &s = *static_cast<State *>(state);
    if (kind == JUI_WINDOW_CLOSE_REQUEST) { ++s.requests; return s.allowClose; }
    if (kind == JUI_WINDOW_CLOSED) ++s.closed;
    return 1;
}
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
}
struct Fixture { JuiWindow *window = nullptr; ~Fixture() { jui_win32_destroy(window); } };

int checkWorkQueue() {
    std::array<int, 3> results{};
    std::size_t count = 0;
    std::promise<void> entered, release;
    auto started = entered.get_future();
    auto resume = release.get_future();
    jui::WorkQueue queue(3);
    CHECK(queue.submit([&] {
        entered.set_value();
        resume.wait();
        results[count++] = 1;
    }));
    const auto began = started.wait_for(std::chrono::seconds(5));
    const bool ordinary = queue.submit([&] { results[count++] = 2; });
    const bool preferred = queue.submit([&] { results[count++] = 3; }, true);
    const bool overflow = queue.submit([] {});
    release.set_value();
    queue.wait();
    CHECK(began == std::future_status::ready && ordinary && preferred && !overflow);
    CHECK(count == 3 && results[0] == 1 && results[1] == 3 && results[2] == 2);

    const auto owner = jui::uiDispatch();
    CHECK(owner && owner == jui::uiDispatch());
    DWORD delivered = 0;
    std::atomic_bool cancelled{false};
    CHECK(queue.submit([&] {
        jui::deliver(owner.get(), cancelled, [&] { delivered = GetCurrentThreadId(); });
    }));
    queue.wait();
    CHECK(delivered == 0);
    pump();
    CHECK(delivered == GetCurrentThreadId());
    return 0;
}

// clear drops unstarted jobs, outstanding counts running plus queued jobs,
// and a background lane runs its job in Windows background mode.
int checkWorkQueueControl() {
    std::promise<void> entered, release;
    auto started = entered.get_future();
    auto resume = release.get_future();
    int ran = 0;
    jui::WorkQueue queue(4);
    CHECK(queue.outstanding() == 0);
    CHECK(queue.submit([&] { entered.set_value(); resume.wait(); ++ran; }));
    CHECK(started.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    CHECK(queue.submit([&] { ran += 10; }) && queue.submit([&] { ran += 100; }));
    CHECK(queue.outstanding() == 3);
    queue.clear();
    CHECK(queue.outstanding() == 1);
    release.set_value();
    queue.wait();
    CHECK(ran == 1 && queue.outstanding() == 0);
    // Dropped callbacks must not consume later work.
    CHECK(queue.submit([&] { ran += 1000; }));
    queue.wait();
    CHECK(ran == 1001);

    jui::WorkQueue background(1, jui::WorkPriority::background);
    int priority = THREAD_PRIORITY_ERROR_RETURN;
    CHECK(background.submit([&] { priority = GetThreadPriority(GetCurrentThread()); }));
    background.wait();
    CHECK(priority != THREAD_PRIORITY_ERROR_RETURN && priority < THREAD_PRIORITY_NORMAL);
    return 0;
}

// Wait for owner-thread callbacks without blocking their messages.
template <class Done> bool pumpUntil(Done done, DWORD limit = 2000) {
    const auto start = GetTickCount64();
    while (!done() && GetTickCount64() - start < limit) {
        pump();
        Sleep(1);
    }
    return done();
}

int checkTimers() {
    int single = 0;
    jui::Timer once([&] { ++single; });
    CHECK(!once.active() && once.start(15) && once.active());
    CHECK(pumpUntil([&] { return single == 1; }));
    pump();
    CHECK(single == 1 && !once.active());

    // A repeating timer keeps firing and its callback may stop it.
    int ticks = 0;
    jui::Timer repeat;
    repeat.setRepeating(true);
    repeat.setCallback([&] { if (++ticks == 3) repeat.stop(); });
    CHECK(repeat.start(10));
    CHECK(pumpUntil([&] { return ticks == 3; }));
    Sleep(40);
    pump();
    CHECK(ticks == 3 && !repeat.active());

    // Restarting replaces the deadline; stopping cancels it.
    int stopped = 0;
    jui::Timer cancelled([&] { ++stopped; }, 20);
    CHECK(cancelled.start() && cancelled.start());
    cancelled.stop();
    Sleep(50);
    pump();
    CHECK(stopped == 0);

    // A deferred task runs after pending messages unless its owner is gone.
    int deferred = 0;
    auto owner = std::make_unique<jui::Deferred>();
    CHECK(owner->post([&] { ++deferred; }));
    CHECK(owner->post([&] { deferred += 10; }));
    CHECK(deferred == 0);
    CHECK(pumpUntil([&] { return deferred == 11; }));
    CHECK(owner->post([&] { deferred += 100; }));
    owner.reset();
    Sleep(20);
    pump();
    CHECK(deferred == 11);
    return 0;
}

// VersionNumber parsing, ordering and prefixes; ElapsedTimer validity and
// ScopedValue restoration.
int checkValues() {
    size_t end = 0;
    auto version = jui::VersionNumber::parse("14.38.33130", &end);
    CHECK(version.segments() == std::vector<uint32_t>({14, 38, 33130}) && end == 11);
    version = jui::VersionNumber::parse("1.2.3-beta", &end);
    CHECK(version.text() == "1.2.3" && end == 5);
    version = jui::VersionNumber::parse("1.2.", &end);
    CHECK(version.text() == "1.2" && end == 3);
    CHECK(jui::VersionNumber::parse("v18", &end).isNull() && end == 0);
    CHECK(jui::VersionNumber::parse("99999999999.1").isNull());
    CHECK(jui::VersionNumber::parse("1.10") > jui::VersionNumber::parse("1.9"));
    CHECK(jui::VersionNumber::parse("1.0") > jui::VersionNumber::parse("1"));
    CHECK(jui::VersionNumber::parse("1.0").normalized() == jui::VersionNumber::parse("1"));
    CHECK(jui::VersionNumber({18, 2, 0}).startsWith(jui::VersionNumber::parse("18.2")));
    CHECK(!jui::VersionNumber({18}).startsWith(jui::VersionNumber::parse("18.2")));
    CHECK(jui::VersionNumber{} < jui::VersionNumber{0});

    jui::ElapsedTimer clock;
    CHECK(!clock.isValid() && clock.elapsed() == 0 && !clock.hasExpired(0));
    clock.start();
    Sleep(15);
    CHECK(clock.isValid() && clock.elapsed() >= 10 && clock.nsecsElapsed() >= 10000000);
    CHECK(clock.hasExpired(5) && clock.restart() >= 10 && clock.elapsed() < 1000);
    clock.invalidate();
    CHECK(!clock.isValid());

    bool busy = false;
    try {
        jui::ScopedValue guard(busy, true);
        CHECK(busy);
        throw 1;
    } catch (int) {}
    CHECK(!busy);
    return 0;
}

// Path text and file access, including no-overwrite rename and copy.
int checkFileDropPaths() {
    // Clipboard and drag use the same CF_HDROP parser. The fixture keeps the
    // Windows clipboard untouched while checking the spelling and order.
    constexpr wchar_t names[] = L"C:\\one.txt\0C:/one.txt\0C:\\two.txt\0";
    struct Block {
        DROPFILES header;
        wchar_t paths[sizeof names / sizeof(wchar_t)];
    } block{};
    block.header.pFiles = offsetof(Block, paths);
    block.header.fWide = TRUE;
    std::memcpy(block.paths, names, sizeof names);
    const auto paths = JuiOle::unpackFileDrop(&block, sizeof block, JUI_DRAG_MAX_BYTES);
    const std::vector<std::string> expected{"C:/one.txt", "C:/two.txt"};
    CHECK(paths == expected);
    return 0;
}

int checkPaths() {
    namespace jf = jui::filesystem;
    CHECK(jf::cleanPath("C:\\a\\.\\b\\..\\c\\") == "C:/a/c" && jf::cleanPath("C:/") == "C:/");
    CHECK(jf::cleanPath("a//b/../..") == "." && jf::cleanPath("../x/./y") == "../x/y");
    CHECK(jf::cleanPath("//server/share/a/../b") == "//server/share/b");
    CHECK(jf::joinPath("C:/root/", "src/x.cpp") == "C:/root/src/x.cpp");
    CHECK(jf::matchName("*.py", "Main.PY") && jf::matchName("requirements*.txt", "requirements-dev.txt"));
    CHECK(jf::fileUrl("C:\\a b\\x#1%.cpp") == "file:///C:/a b/x%231%25.cpp" && jf::fileUrl("//host/share/x") == "file://host/share/x");
    CHECK(jf::localFile("file:///C:/a%20b/x%231.cpp") == "C:/a b/x#1.cpp" && jf::localFile("FILE://host/share/x") == "//host/share/x");
    CHECK(jf::localFile("file://localhost/C:/x") == "C:/x" && jf::localFile("https://x/y").empty());
    CHECK(!jf::matchName("*.py", "src/main.py") && jf::matchName("src/*", "src/main.py") && !jf::matchName("src/*", "src/a/b"));
    CHECK(jf::matchName("file?.[ch]", "file1.h") && !jf::matchName("file?.[!ch]", "file1.c") && jf::matchName("[a-c]x", "Bx"));
    CHECK(jf::matchName("*", "") && !jf::matchName("?", "") && jf::matchName("a*b*c", "aXbYbZc") && !jf::matchName("a*b", "a/b"));
    {
        std::string kept;
        {
            jf::TemporaryDirectory scratch;
            CHECK(scratch.valid() && jf::isDirectory(scratch.path()));
            CHECK(!jf::createDirectory(scratch.filePath("nested")));
            kept = scratch.path();
        }
        CHECK(!kept.empty() && !jf::exists(kept));
    }
    CHECK(jf::joinPath("C:/root", "D:/other") == "D:/other" && jf::joinPath("", "rel") == "rel");
    CHECK(jf::isAbsolutePath("C:/x") && jf::isAbsolutePath("//server/share") && !jf::isAbsolutePath("C:x"));
    CHECK(jf::relativePath("C:/Root/Src", "c:/root/include/a.h") == "../include/a.h");
    CHECK(jf::relativePath("C:/root", "D:/x") == "D:/x" && jf::relativePath("C:/r", "C:/r") == ".");
    CHECK(jf::fileName("C:/d/archive.tar.gz") == "archive.tar.gz" && jf::suffix("a/archive.tar.gz") == "gz");
    CHECK(jf::completeSuffix("archive.tar.gz") == "tar.gz" && jf::baseName("archive.tar.gz") == "archive");
    CHECK(jf::completeBaseName("archive.tar.gz") == "archive.tar" && jf::suffix("README") == "");
    CHECK(jf::nativePath("C:/a/b") == "C:\\a\\b" && jf::utf8Path(L"C:\\\x00e9") == "C:/\xc3\xa9");

    wchar_t temp[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH, temp));
    const auto root = jf::joinPath(jf::utf8Path(temp), "jui-paths-" + std::to_string(GetCurrentProcessId()));
    jf::removeTree(root);
    CHECK(!jf::createDirectories(jf::joinPath(root, "a/b")) && jf::isDirectory(jf::joinPath(root, "a/b")));
    CHECK(!jf::createDirectories(jf::joinPath(root, "a/b")) && jf::createDirectory(jf::joinPath(root, "a")));
    const auto file = jf::joinPath(root, "a/note.txt");
    CHECK(!jui::filesystem::writeFileAtomic(jf::widePath(file), "hello"));
    const auto info = jf::status(file);
    CHECK(info.exists && info.file && !info.directory && info.bytes == 5 && info.modified > 1700000000000LL);
    CHECK(info.created > 1700000000000LL && jf::status(root).created > 1700000000000LL);
    CHECK(jf::readFile(file, 64) == std::optional<std::string>("hello") && !jf::readFile(file, 4));
    CHECK(!jf::copyFile(file, jf::joinPath(root, "copy.txt")) && jf::copyFile(file, jf::joinPath(root, "copy.txt")));
    CHECK(jf::renamePath(jf::joinPath(root, "copy.txt"), file) && !jf::renamePath(jf::joinPath(root, "copy.txt"), jf::joinPath(root, "moved.txt")));
    CHECK(jf::samePath(jf::canonicalPath(file), file) && jf::canonicalPath(jf::joinPath(root, "missing")).empty());
    CHECK(!jf::removeFile(jf::joinPath(root, "moved.txt")) && !jf::exists(jf::joinPath(root, "moved.txt")));
    // Windows metadata calls must work even when a path crosses MAX_PATH.
    const auto parent = jf::joinPath(root, std::string(190, 'x'));
    const auto longFile = jf::joinPath(parent, std::string(90, 'y'));
    CHECK(CreateDirectoryW(jf::systemPath(parent).c_str(), nullptr));
    CHECK(!jf::writeFileAtomic(jf::systemPath(longFile), "long"));
    CHECK(jf::status(longFile).bytes == 4 && jf::samePath(jf::canonicalPath(longFile), longFile));
    CHECK(DeleteFileW(jf::systemPath(longFile).c_str()));
    CHECK(RemoveDirectoryW(jf::systemPath(parent).c_str()));
    CHECK(!jf::removeTree(root) && !jf::exists(root));
    return 0;
}

int checkBase64() {
    CHECK(jui::base64Encode("") == "" && jui::base64Encode("f") == "Zg==");
    CHECK(jui::base64Encode("fo") == "Zm8=" && jui::base64Encode("foobar") == "Zm9vYmFy");
    CHECK(jui::base64Decode("Zm9vYmFy") == "foobar" && jui::base64Decode("Zm8=") == "fo");
    CHECK(jui::base64Decode("Zg\r\n==") == "f");
    std::string bytes;
    for (int i = 0; i < 256; ++i) bytes += char(i);
    CHECK(jui::base64Decode(jui::base64Encode(bytes)) == bytes);
    return 0;
}

std::string fromHex(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += char(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
    return out;
}

// SVG class rules from a <style> sheet (as design tools export them) apply:
// an outlined square stays hollow instead of rendering as a solid fill.
int checkSvgStyles() {
    constexpr uint32_t size = 24;
    std::vector<uint8_t> pixels(size * size * 4);
    const auto alpha = [&](uint32_t x, uint32_t y) { return pixels[(y * size + x) * 4 + 3]; };
    const std::string outlined =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><defs><style>\n"
        "/* exporter comment */ .st0 { fill: none; stroke: #A5B4B9; stroke-width: 2px; }\n"
        "</style></defs><rect class=\"st0\" x=\"3\" y=\"3\" width=\"18\" height=\"18\" fill=\"#000\"/></svg>";
    CHECK(jui_svg_rasterize(outlined.data(), outlined.size(), size, size, 0xffffffff, pixels.data(), pixels.size()) == JGE_OK);
    CHECK(alpha(12, 12) == 0 && alpha(3, 12) > 128);
    // A type.class rule outranks a bare type rule regardless of order.
    const std::string filled =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><style>rect.solid{fill:#fff} rect{fill:none}</style>"
        "<rect class=\"other solid\" x=\"0\" y=\"0\" width=\"24\" height=\"24\"/></svg>";
    CHECK(jui_svg_rasterize(filled.data(), filled.size(), size, size, 0xffffffff, pixels.data(), pixels.size()) == JGE_OK);
    CHECK(alpha(12, 12) == 255);
    // A fixed-size icon (width/height 24, with and without a viewBox) scales
    // into a smaller bitmap instead of being clipped to its top-left part:
    // its bottom-right mark must land in the bottom-right of a 12 px raster.
    constexpr uint32_t iconSide = 12;
    std::vector<uint8_t> icon(iconSide * iconSide * 4);
    for (const char *box : {" viewBox=\"0 0 24 24\"", ""}) {
        const std::string fixed = std::string("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"24\" height=\"24\"") + box +
            "><rect x=\"16\" y=\"16\" width=\"8\" height=\"8\" fill=\"#fff\"/></svg>";
        CHECK(jui_svg_rasterize(fixed.data(), fixed.size(), iconSide, iconSide, 0, icon.data(), icon.size()) == JGE_OK);
        CHECK(icon[(10 * iconSide + 10) * 4 + 3] == 255 && icon[(2 * iconSide + 2) * 4 + 3] == 0);
    }
    return 0;
}

// zlib interoperability: streams written by zlib decode, and every level
// round-trips text, binary, empty and long repetitive input.
int checkZlib() {
    CHECK(jui::zlibDecompress(fromHex("789ccb48cdc9c90700062c0215"), 64) == std::string("hello"));
    std::string lines;
    for (int i = 0; i < 60; ++i) lines += "line " + std::to_string(i % 37) + ": aaaaabbbbcccdde\n";
    // Python zlib.compress(lines, 6): one dynamic Huffman block.
    const auto dynamic = fromHex(
        "789cedd3bb0dc2401045d19c2a5c02f3867f37aced00c9a2ff10b98013907bc39b1dcdbeedf35da7f36b7aef6f8c31e6795e96f5b4edbdd0"
        "83dee817f42bfa0dfd8efe407fca45b0c42572c95c4297d42576c95d8297e4913cbcb5e4913c9247f2481ec92379246fc95bf2e63797bc25"
        "6fc95bf26392c724eb8f49fe009830f010");
    CHECK(jui::zlibDecompress(dynamic, 4096) == lines);
    CHECK(!jui::zlibDecompress(dynamic, 100));                       // Output limit.
    auto corrupt = dynamic;
    corrupt.back() ^= 1;
    CHECK(!jui::zlibDecompress(corrupt, 4096));                      // Adler-32.
    std::string binary;
    uint32_t state = 7;
    for (int i = 0; i < 200000; ++i) {
        state = state * 1103515245u + 12345u;
        binary += char(i % 5000 < 2500 ? state >> 24 : i & 0x3f);
    }
    for (const auto *input : {&lines, &binary}) {
        for (int level = 0; level <= 9; ++level) {
            const auto packed = jui::zlibCompress(*input, level);
            CHECK(jui::zlibDecompress(packed, input->size()) == *input);
        }
    }
    CHECK(jui::zlibCompress(lines, 6).size() < lines.size() / 4);
    CHECK(jui::zlibDecompress(jui::zlibCompress("", 3), 0) == std::string());
    return 0;
}

// QString-equivalent text operations and the other Qt Core replacements.
int checkText() {
    namespace jt = jui::text;
    namespace jf = jui::filesystem;
    CHECK(jt::startsWith("abc", "ab") && !jt::startsWith("a", "ab") && jt::endsWith("abc", "bc") && jt::endsWith("x", ""));
    CHECK(jt::trimmed(" \t a b \r\n") == "a b" && jt::trimmed("   ").empty());
    CHECK(jt::simplified("  a \t\n b  c ") == "a b c");
    const auto parts = jt::split("a,,b", ',');
    CHECK(parts.size() == 3 && parts[1].empty() && jt::split("a,,b", ',', true).size() == 2);
    CHECK(jt::replaced("a-b-c", "-", "::") == "a::b::c" && jt::replaced("abc", "", "x") == "abc");
    CHECK(jt::fold("MiXeD") == "mixed" && jt::fold("\xC3\x84PFEL") == "\xC3\xA4pfel");
    CHECK(jt::containsFolded("Hello World", "WORLD") && !jt::containsFolded("Hello", "x"));
    CHECK(jt::clipped("abcdef", 3) == "abc\xE2\x80\xA6" && jt::clipped("a\xC3\xA4", 2, "") == "a" && jt::clipped("ab", 3) == "ab");
    // Locale-formatted numbers keep every digit whatever the separators are.
    const auto digitsOf = [](const std::string &text) {
        std::string digits;
        for (const auto c : text) if (c >= '0' && c <= '9') digits += c;
        return digits;
    };
    CHECK(digitsOf(jt::localInteger(4294967313LL)) == "4294967313");
    CHECK(digitsOf(jt::localInteger(-12)) == "12" && jt::localInteger(-12).find('-') != std::string::npos);
    CHECK(jt::dataSize(1) == "1 byte" && jt::dataSize(1023) == jt::localInteger(1023) + " bytes");
    CHECK(digitsOf(jt::dataSize(1536)) == "150" && jt::endsWith(jt::dataSize(1536), " KiB"));
    CHECK(digitsOf(jt::dataSize(3LL << 30)) == "300" && jt::endsWith(jt::dataSize(3LL << 30), " GiB"));
    SetEnvironmentVariableW(L"JUI_TEXT_FIXTURE", L"\x00e4x");
    CHECK(jui::environmentVariable("JUI_TEXT_FIXTURE") == std::optional<std::string>("\xC3\xA4x"));
    SetEnvironmentVariableW(L"JUI_TEXT_FIXTURE", nullptr);
    CHECK(!jui::environmentVariable("JUI_TEXT_FIXTURE"));
    CHECK(jf::isWithin("C:/Root", "c:/root/a/b") && jf::isWithin("C:/Root", "C:/root") && !jf::isWithin("C:/Root", "C:/Rooted"));
    CHECK(jf::systemPath("C:/a/b") == L"\\\\?\\C:\\a\\b" && jf::systemPath("//host/share/x") == L"\\\\?\\UNC\\host\\share\\x");
    const auto block = jui::packBlock("hello hello hello", 6);
    CHECK(block.size() > 4 && block[3] == 17 && jui::unpackBlock(block, 64) == std::optional<std::string>("hello hello hello"));
    CHECK(!jui::unpackBlock(block, 16) && jui::packBlock("") == std::string(4, '\0') && jui::unpackBlock(std::string(4, '\0'), 0) == std::optional<std::string>(""));
    jf::TemporaryDirectory scratch;
    const auto path = scratch.filePath("data.bin");
    {
        jf::File out(path, jf::File::Mode::create);
        CHECK(out.isOpen() && out.write("0123456789") && out.flush() && out.size() == 10);
        jf::File again(path, jf::File::Mode::create);
        CHECK(!again.isOpen() && again.error());
    }
    jf::File in(path, jf::File::Mode::read);
    char head[4]{};
    CHECK(in.isOpen() && in.readExact(head, 4) && std::string(head, 4) == "0123" && in.readAll(64) == std::optional<std::string>("456789"));
    CHECK(in.rewind() && !in.readAll(5) && in.rewind() && in.read(head, 4) == 4);
    return 0;
}

int checkPrompt(HWND owner) {
    struct Queue {
        JuiDispatch *handle = nullptr;
        ~Queue() { jui_dispatch_close(handle); jui_dispatch_release(handle); }
    } queue;
    CHECK(jui_win32_dispatch_create(&queue.handle) == JGE_OK);
    jui::PromptOptions options;
    options.title = "Owned prompt fixture";
    options.field = "Draft";
    options.input = "kept";
    options.buttons = {{"Apply"}};
    unsigned completed = 0;
    std::optional<jui::PromptResult> result;
    auto prompt = jui::Prompt::open(owner, options, [&](auto value) {
        ++completed;
        result = std::move(value);
    }, queue.handle);
    CHECK(prompt && prompt->isOpen() && !IsWindowEnabled(owner));
    auto hwnd = FindWindowW(L"Juicer.NativeUI", L"Owned prompt fixture");
    CHECK(hwnd && GetWindow(hwnd, GW_OWNER) == owner);
    SendMessageW(hwnd, WM_CHAR, '!', 0);
    SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(completed == 0);
    pump();
    CHECK(!prompt->isOpen() && IsWindowEnabled(owner));
    CHECK(completed == 1 && result && result->button == 0 && result->text == "kept!");
    prompt.reset();

    // The synchronous API uses the same modal controller and returns no value
    // when Windows closes the form without choosing an action.
    const auto timer = SetTimer(nullptr, 0, 20, [](HWND, UINT, UINT_PTR, DWORD) {
        if (auto form = FindWindowW(L"Juicer.NativeUI", L"Owned prompt fixture"))
            PostMessageW(form, WM_CLOSE, 0, 0);
    });
    CHECK(timer);
    const auto cancelled = jui::Prompt::run(owner, options);
    KillTimer(nullptr, timer);
    CHECK(!cancelled && IsWindowEnabled(owner));
    return 0;
}

int checkSearchableChoice(HWND owner) {
    struct SearchFixture {
        uint32_t selected = 0;
        std::vector<std::string> labels;
    } state;
    for (unsigned index = 0; index < 350; ++index) state.labels.push_back("File " + std::to_string(index));
    Fixture fixture;
    const JuiWin32Window desc{sizeof(desc), JUI_ABI_VERSION, owner, "Search picker fixture", [] {
        auto &state = *static_cast<SearchFixture *>(jui_state());
        const JuiListModel options{sizeof(options), JUI_ABI_VERSION, uint32_t(state.labels.size()), 0, 0, &state,
            [](void *context, uint32_t index, JuiListRow *out) -> int {
                const auto &label = static_cast<SearchFixture *>(context)->labels[index];
                *out = {label.c_str(), uint32_t(label.size()), 0};
                return 1;
            }};
        jui_choice_model("File", &options, &state.selected);
    }, &state, 300, 160};
    CHECK(jui_win32_open(&desc, &fixture.window) == JUI_OK);
    auto &window = *fixture.window;
    jui_win32_focus(&window, 0);
    SendMessageW(window.handle, WM_KEYDOWN, VK_F4, 0);
    const auto *popup = window.choicePopup.get();
    CHECK(popup && popup->window->handle && popup->matches.size() == 350);
    const auto hwnd = popup->window->handle;
    for (const char key : std::string("349")) SendMessageW(hwnd, WM_CHAR, key, 0);
    CHECK(popup->matches.size() == 1 && popup->matches[0] == 349 && state.selected == 0);
    SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(state.selected == 349 && !popup->window->handle);
    SendMessageW(window.handle, WM_KEYDOWN, VK_F4, 0);
    CHECK(window.choicePopup && window.choicePopup->window->handle);
    SendMessageW(window.choicePopup->window->handle, WM_KEYDOWN, VK_ESCAPE, 0);
    pump();
    CHECK(state.selected == 349 && !window.choicePopup->window->handle);
    return 0;
}

int checkWorkspaceDecision(HWND owner) {
    const auto queue = jui::uiDispatch();
    CHECK(queue);
    const auto options = jui::PromptOptions::workspaceConfirmation("Workspace decision fixture",
        "The project can run its build scripts.", "C:/Projects/" + std::string(1200, 'x'),
        "Approve only if you trust this project.", "Allow and run");
    unsigned completed = 0;
    std::optional<jui::PromptResult> result;
    const auto finish = [&](auto value) { ++completed; result = std::move(value); };
    const auto open = [&] { return jui::Prompt::open(owner, options, finish, queue.get()); };

    RECT original{};
    CHECK(GetWindowRect(owner, &original));
    // Use an ordinary work area before checking the deliberately short one.
    CHECK(SetWindowPos(owner, nullptr, original.left, original.top, 820, 560,
                       SWP_NOZORDER | SWP_NOACTIVATE));
    // Wrapping a normal path should grow the card before it needs a scrollbar.
    auto normalOptions = options;
    normalOptions.workspace->path = "C:/Projects/" + std::string(100, 'x');
    auto normal = jui::Prompt::open(owner, std::move(normalOptions), {}, nullptr);
    CHECK(normal && normal->isOpen());
    const auto normalHwnd = FindWindowW(L"Juicer.NativeUI", L"Workspace decision fixture");
    const auto *normalWindow = reinterpret_cast<JuiWindow *>(GetWindowLongPtrW(normalHwnd, GWLP_USERDATA));
    CHECK(normalWindow);
    for (const auto &node : normalWindow->view.nodes)
        if (node.kind == jui::Kind::scroll) CHECK(node.contentHeight <= node.box.height);
    SendMessageW(normalHwnd, WM_CLOSE, 0, 0);
    CHECK(!normal->isOpen());

    SetFocus(owner);
    auto prompt = open();
    CHECK(prompt && prompt->isOpen() && !IsWindowEnabled(owner));
    const auto hwnd = FindWindowW(L"Juicer.NativeUI", L"Workspace decision fixture");
    CHECK(hwnd && GetWindow(hwnd, GW_OWNER) == owner);
    CHECK((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) == 0);
    const auto *window = reinterpret_cast<JuiWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    CHECK(window && window->overlayScrim.has_value());
    const auto fitted = [&] {
        RECT client{}, overlay{};
        POINT origin{};
        return GetClientRect(owner, &client) && ClientToScreen(owner, &origin) &&
               OffsetRect(&client, origin.x, origin.y) && GetWindowRect(hwnd, &overlay) &&
               EqualRect(&client, &overlay);
    };
    CHECK(fitted() && GetFocus() == hwnd);
    const auto focusedText = [&] { return window->view.label(window->view.nodes[window->focused]); };
    CHECK(window->focused < window->view.nodes.size() && std::strcmp(focusedText(), "Cancel") == 0);
    SetWindowPos(owner, nullptr, original.left + 7, original.top + 9, 300, 210,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    pump();
    CHECK(fitted());
    bool bodyScrolls = false;
    unsigned visibleButtons = 0;
    for (const auto &node : window->view.nodes) {
        if (node.kind == jui::Kind::scroll) bodyScrolls = node.contentHeight > node.box.height;
        if (node.kind == jui::Kind::button && node.box.y >= 0 &&
            node.box.y + node.box.height <= float(window->height) / window->scale) ++visibleButtons;
    }
    CHECK(bodyScrolls && visibleButtons == 2);
    SendMessageW(hwnd, WM_KEYDOWN, VK_NEXT, 0);
    bool paged = false;
    for (const auto &node : window->view.nodes)
        if (node.kind == jui::Kind::scroll) paged = node.scroll > 0;
    CHECK(paged && std::strcmp(focusedText(), "Cancel") == 0);

    Microsoft::WRL::ComPtr<IAccessible> accessible;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(hwnd, OBJID_CLIENT, IID_PPV_ARGS(&accessible))));
    VARIANT self{}, role{};
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    CHECK(accessible->get_accRole(self, &role) == S_OK && role.lVal == ROLE_SYSTEM_DIALOG);

    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(pumpUntil([&] { return completed == 1; }));
    CHECK(!result && !prompt->isOpen() && IsWindowEnabled(owner) && GetFocus() == owner);
    prompt = open();
    CHECK(prompt && prompt->isOpen());
    const auto accept = FindWindowW(L"Juicer.NativeUI", L"Workspace decision fixture");
    CHECK(accept);
    SendMessageW(accept, WM_KEYDOWN, VK_TAB, 0);
    SendMessageW(accept, WM_KEYDOWN, VK_RETURN, 0);
    SendMessageW(accept, WM_KEYUP, VK_RETURN, 0);
    CHECK(pumpUntil([&] { return completed == 2; }));
    CHECK(result && result->button == 0 && IsWindowEnabled(owner));
    SetWindowPos(owner, nullptr, original.left, original.top, original.right - original.left,
                 original.bottom - original.top, SWP_NOZORDER | SWP_NOACTIVATE);
    return 0;
}

// A choice whose value matches no option (JUI_NO_SELECTION) mounts and
// shows its label; any other out-of-range index still rejects the view.
int checkChoiceWithoutSelection(HWND owner) {
    struct Pick { uint32_t selected; } pick{JUI_NO_SELECTION};
    const auto screen = [] {
        static const char *faces[]{"Regular", "Bold"};
        jui_choice("Face", faces, 2, &static_cast<Pick *>(jui_state())->selected);
    };
    {
        Fixture form;
        const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, screen, &pick};
        CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    }
    pick.selected = 2;
    Fixture invalid;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, screen, &pick};
    CHECK(jui_win32_mount(&view, &invalid.window) == JUI_INVALID_VIEW);
    return 0;
}

int checkDecoratedTabs(HWND owner) {
    struct TabState {
        uint32_t active = 0, closed = JUI_NO_SELECTION, from = JUI_NO_SELECTION, to = JUI_NO_SELECTION;
    } state;
    Fixture form;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, [] {
        static constexpr char svg[] = R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><circle cx="8" cy="8" r="6"/></svg>)svg";
        const JuiTabItem items[]{{"Fixture", JUI_TAB_CLOSABLE}, {"Python 3.12", JUI_TAB_CLOSABLE}};
        const JuiTabDecoration decorations[]{{svg, svg, nullptr, "Connected", sizeof(svg) - 1, sizeof(svg) - 1, 0, 0},
                                             {svg, nullptr, ".venv", nullptr, sizeof(svg) - 1, 0, 0, 0}};
        auto &tabs = *static_cast<TabState *>(jui_state());
        const JuiTabsOptions options{sizeof(options), JUI_ABI_VERSION, JUI_TABS_COMPACT,
            [](void *context, uint32_t tab) { static_cast<TabState *>(context)->closed = tab; },
            &tabs, decorations, [](void *context, uint32_t from, uint32_t to) {
                auto &state = *static_cast<TabState *>(context);
                state.from = from;
                state.to = to;
            }};
        jui_window_padding(0);
        jui_tabs("Sessions", items, 2, &tabs.active, &options);
        jui_fill();
    }, &state};
    CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    jui_win32_place_view(form.window, {0, 0, 340, 130}, true);
    const auto &window = *form.window;
    const auto &node = window.view.nodes[1];
    CHECK(node.intrinsic.height == 28);
    const auto layout = jui::tabLayout(window.view, node);
    const auto point = [&](uint32_t i) {
        const auto tab = jui::tabBounds(window.view, node, layout, i);
        return MAKELPARAM(int((tab.x + tab.width * .4f) * window.scale),
                          int((tab.y + tab.height * .5f) * window.scale));
    };
    const auto first = point(0), second = point(1);
    Microsoft::WRL::ComPtr<IAccessible> accessible;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(window.handle, OBJID_CLIENT, IID_PPV_ARGS(&accessible))));
    VARIANT id{}; id.vt = VT_I4; id.lVal = jui::listChildId(window, 1, 0);
    BSTR name = nullptr;
    CHECK(accessible->get_accName(id, &name) == S_OK && std::wcscmp(name, L"Fixture, Connected") == 0);
    SysFreeString(name);
    SendMessageW(window.handle, WM_MBUTTONUP, 0, second);
    CHECK(state.closed == 1);
    SendMessageW(window.handle, WM_LBUTTONDOWN, MK_LBUTTON, first);
    SendMessageW(window.handle, WM_MOUSEMOVE, MK_LBUTTON, second);
    SendMessageW(window.handle, WM_LBUTTONUP, 0, second);
    CHECK(state.from == 0 && state.to == 1 && state.active == 0);
    return 0;
}

int checkStyledTree(HWND owner) {
    struct TreeState {
        uint32_t selected = 0, action = 0;
        float scroll = 0;
        bool attached = false;
        std::string filter;
    } state;
    Fixture form;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, [] {
        auto &tree = *static_cast<TreeState *>(jui_state());
        const JuiTreeStyle style{0x25282dff, 0x30343aff, 0x8d94a1ff, 0xa5aab5ff, 16, 11, 11};
        const JuiTreeModel model{sizeof(model), JUI_ABI_VERSION, 2, 24, 1, &tree,
            [](void *, uint32_t row, JuiTreeRow *out) {
                static const char *names[]{"fixture key", "fixture server"};
                const std::string_view label = names[row];
                *out = {label.data(), uint32_t(label.size()), 0, JUI_NO_SELECTION, 0};
                out->description = "Fixture state";
                out->description_bytes = 13;
                out->tooltip = label.data();
                out->tooltip_bytes = uint32_t(label.size());
                out->middle_ellipsis = true;
                return 1;
            }, [](void *context, uint32_t, uint32_t action) { static_cast<TreeState *>(context)->action = action; },
            [](void *context, uint32_t from, uint32_t to, uint32_t slot, bool commit) {
                const bool accepted = from == 0 && to == 1 && slot == JUI_TREE_INSIDE;
                if (accepted && commit) static_cast<TreeState *>(context)->attached = true;
                return accepted;
            }, &style, [](void *context, const char *bytes, uint32_t size) {
                static_cast<TreeState *>(context)->filter.append(bytes, size);
            }};
        jui_window_padding(0);
        jui_tree("SSH", &model, &tree.selected, &tree.scroll);
        jui_fill();
    }, &state};
    CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    jui_win32_place_view(form.window, {0, 0, 270, 130}, true);
    auto &window = *form.window;
    jui_win32_focus(form.window, 0);
    SendMessageW(window.handle, WM_CHAR, 'f', 0);
    CHECK(state.filter == "f");
    const auto &tree = window.view.nodes[1];
    const auto at = [&](int row) {
        return MAKELPARAM(int((tree.box.x + 40) * window.scale), int((tree.paintY + 12 + row * 24) * window.scale));
    };
    Microsoft::WRL::ComPtr<IAccessible> accessible;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(window.handle, OBJID_CLIENT, IID_PPV_ARGS(&accessible))));
    VARIANT id{}; id.vt = VT_I4; id.lVal = jui::listChildId(window, 1, 1);
    BSTR name = nullptr;
    CHECK(accessible->get_accName(id, &name) == S_OK && std::wcscmp(name, L"fixture server, Fixture state") == 0);
    SysFreeString(name);
    SendMessageW(window.handle, WM_LBUTTONDOWN, MK_LBUTTON, at(0));
    SendMessageW(window.handle, WM_MOUSEMOVE, MK_LBUTTON, at(1));
    SendMessageW(window.handle, WM_LBUTTONUP, 0, at(1));
    CHECK(state.attached);
    return 0;
}

int checkSplitButton(HWND owner) {
    unsigned actions = 0;
    Fixture form;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, [] {
        jui_split_button("Apply", [] { ++*static_cast<unsigned *>(jui_state()); },
                         "Apply options", [] { *static_cast<unsigned *>(jui_state()) += 10; });
        jui_split_button("Unavailable", nullptr, "Unavailable options", nullptr);
    }, &actions};
    CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    const auto hwnd = static_cast<HWND>(jui_win32_hwnd(form.window));
    Microsoft::WRL::ComPtr<IAccessible> accessible;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(hwnd, OBJID_CLIENT, IID_PPV_ARGS(&accessible))));
    const auto find = [&](const wchar_t *label) {
        LONG count = 0;
        accessible->get_accChildCount(&count);
        VARIANT id{};
        id.vt = VT_I4;
        for (id.lVal = 1; id.lVal <= count; ++id.lVal) {
            BSTR name = nullptr;
            accessible->get_accName(id, &name);
            const bool matches = name && std::wcscmp(name, label) == 0;
            SysFreeString(name);
            if (matches) return id;
        }
        return VARIANT{};
    };
    const auto primary = find(L"Apply"), menu = find(L"Apply options"), disabled = find(L"Unavailable options");
    CHECK(primary.vt == VT_I4 && menu.vt == VT_I4 && disabled.vt == VT_I4);
    LONG x = 0, y = 0, width = 0, height = 0, arrowX = 0, arrowY = 0, arrowWidth = 0, arrowHeight = 0;
    CHECK(accessible->accLocation(&x, &y, &width, &height, primary) == S_OK);
    CHECK(accessible->accLocation(&arrowX, &arrowY, &arrowWidth, &arrowHeight, menu) == S_OK);
    CHECK(width > arrowWidth && arrowWidth > 0 && arrowX >= x + width - 1 && y == arrowY && height == arrowHeight);
    CHECK(accessible->accDoDefaultAction(primary) == S_OK && actions == 1);
    CHECK(accessible->accDoDefaultAction(menu) == S_OK && actions == 11);
    CHECK(accessible->accDoDefaultAction(disabled) != S_OK && actions == 11);
    return 0;
}

// jui_divider sizes its neighbor from the bound extent, drags and arrow keys
// write it, and jui_slot keeps a child window and a callback on the layout.
struct DividerState {
    float extent = 120, slotExtent = 30;
    HWND child = nullptr;
    unsigned changes = 0, resets = 0, placed = 0;
    JgeRect area{};
    bool visible = false, slotDeclared = true;
};
int checkDividerSlots(HWND owner) {
    DividerState s;
    Fixture form;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, [] {
        auto &s = *static_cast<DividerState *>(jui_state());
        jui_window_padding(0);
        jui_row([] {
            auto &s = *static_cast<DividerState *>(jui_state());
            jui_column([] { jui_text("Pane"); });
            const JuiDivider divider{sizeof(divider), JUI_ABI_VERSION, &s.extent, 40, 300, 50, 0};
            jui_divider("Resize pane", &divider, [] { static_cast<DividerState *>(jui_state())->extent = 120; ++static_cast<DividerState *>(jui_state())->resets; });
            jui_on_change([] { ++static_cast<DividerState *>(jui_state())->changes; });
            jui_slot(s.child, nullptr);
            jui_fill();
            if (s.slotDeclared) {
                jui_slot(nullptr, [](void *state, uintptr_t tag, JgeRect area, bool visible) {
                    auto &s = *static_cast<DividerState *>(state);
                    if (tag == 7) { s.area = area; s.visible = visible; ++s.placed; }
                });
                jui_slot_extent(s.slotExtent, 20, 0);
                jui_tag(7);
            }
        });
        jui_fill();
        (void)s;
    }, &s};
    CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    const auto hwnd = static_cast<HWND>(jui_win32_hwnd(form.window));
    s.child = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
    CHECK(s.child && jui_win32_refresh(form.window) == JUI_OK);
    pump();
    const float scale = float(GetDpiForWindow(hwnd)) / 96.f;
    const auto childLeft = [&] {
        RECT r{};
        GetWindowRect(s.child, &r);
        MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT *>(&r), 2);
        return r.left;
    };
    CHECK(IsWindowVisible(s.child) && s.placed == 1 && s.visible && s.area.width >= LONG(29 * scale));
    const auto start = childLeft();
    CHECK(start >= LONG(120 * scale));
    // The divider sits just before the child; press on it, drag 40 px right.
    const LONG grabX = start - LONG(8 * scale) - LONG(3 * scale), grabY = 20;
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(grabX, grabY));
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(grabX + LONG(40 * scale), grabY));
    CHECK(std::abs(s.extent - 160) < 1.5f && s.changes == 0);
    CHECK(std::abs(childLeft() - start - LONG(40 * scale)) <= 2);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(grabX + LONG(40 * scale), grabY));
    CHECK(s.changes == 1);
    // A drag past the maximum stops at it; the focused divider then takes keys.
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(grabX + LONG(40 * scale), grabY));
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(grabX + LONG(400 * scale), grabY));
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(grabX + LONG(400 * scale), grabY));
    CHECK(s.extent == 300 && s.changes == 2);
    SendMessageW(hwnd, WM_KEYDOWN, VK_LEFT, 0);
    // Keys step from the displayed size; this window is too narrow to show 300.
    CHECK(s.extent <= 292 && s.extent >= 40 && s.changes == 3);
    SendMessageW(hwnd, WM_KEYDOWN, VK_HOME, 0);
    CHECK(s.extent == 40);
    // Escape during a drag restores the extent at the press.
    const LONG at = childLeft() - LONG(11 * scale);
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(at, grabY));
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(at + LONG(60 * scale), grabY));
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(std::abs(s.extent - 40) < 1.5f);
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(at + LONG(60 * scale), grabY));
    // Double click resets through the divider's activation.
    SendMessageW(hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(at, grabY));
    SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(at, grabY));
    CHECK(s.resets == 1 && s.extent == 120 && childLeft() == start);
    const auto fixedWidth = s.area.width;
    s.slotExtent = 42;
    CHECK(jui_win32_refresh(form.window) == JUI_OK && s.area.width > fixedWidth);
    // Dropping the callback slot reports it hidden.
    s.slotDeclared = false;
    CHECK(jui_win32_refresh(form.window) == JUI_OK && !s.visible);
    DestroyWindow(s.child);
    return 0;
}

int checkFixedContainer(HWND owner) {
    struct State { float height = 29; JgeRect footer{}, editor{}; } state;
    Fixture form;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, [] {
        auto &s = *static_cast<State *>(jui_state());
        auto place = [](void *context, uintptr_t tag, JgeRect area, bool) {
            auto &state = *static_cast<State *>(context);
            (tag == 1 ? state.footer : state.editor) = area;
        };
        jui_window_padding(0);
        jui_container(nullptr);
        jui_slot(nullptr, place);
        jui_fill();
        jui_container(nullptr);
        jui_slot(nullptr, place);
        jui_tag(1);
        jui_fill();
        jui_end();
        jui_container_extent(s.height, s.height, 0);
        jui_end();
        jui_gap(0);
        jui_fill();
    }, &state};
    CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    CHECK(state.footer.height > 0 && state.editor.height > state.footer.height);
    const auto bottom = state.footer.y + state.footer.height;
    const auto previous = state.footer.height;
    state.height = 47;
    CHECK(jui_win32_refresh(form.window) == JUI_OK);
    CHECK(state.footer.height > previous && state.footer.y + state.footer.height == bottom);

    auto &window = *form.window;
    // Both retained buffers should reuse their allocations once warmed.
    window.placeSlots();
    const auto *firstSlots = window.placedSlots.data();
    window.placeSlots();
    const auto *secondSlots = window.placedSlots.data();
    CHECK(firstSlots && secondSlots && firstSlots != secondSlots);
    for (int i = 0; i < 4; ++i) {
        window.placeSlots();
        CHECK(window.placedSlots.data() == (i % 2 ? secondSlots : firstSlots));
    }

    // Native client geometry and slots update synchronously, while the GPU
    // target stays at its old size until the next paint. Do not pump messages
    // between the two resizes.
    const auto w = window.width, h = window.height;
    const auto targetW = window.targetWidth, targetH = window.targetHeight;
    CHECK(w && h && targetW == w && targetH == h);
    constexpr UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW;
    CHECK(SetWindowPos(window.handle, nullptr, 0, 0, int(w + 12), int(h + 8), flags));
    CHECK(window.status == JUI_OK && window.width == w + 12 && window.height == h + 8);
    CHECK(window.targetWidth == targetW && window.targetHeight == targetH);
    CHECK(SetWindowPos(window.handle, nullptr, 0, 0, int(w + 24), int(h + 16), flags));
    CHECK(window.status == JUI_OK && window.width == w + 24 && window.height == h + 16);
    CHECK(window.targetWidth == targetW && window.targetHeight == targetH);
    CHECK(state.footer.y + state.footer.height == bottom + 16);
    CHECK(!window.prepared && window.dirty);
    window.paint();
    CHECK(window.status == JUI_OK);
    CHECK(window.targetWidth == window.width && window.targetHeight == window.height);

    // Empty targets are suspended immediately, and restoration allocates
    // synchronously so the first scheduled frame has a valid target.
    CHECK(SetWindowPos(window.handle, nullptr, 0, 0, 0, 0, flags));
    CHECK(window.status == JUI_OK && !window.width && !window.height);
    CHECK(!window.targetWidth && !window.targetHeight);
    CHECK(SetWindowPos(window.handle, nullptr, 0, 0, int(w), int(h), flags));
    CHECK(window.status == JUI_OK && window.width == w && window.height == h);
    CHECK(window.targetWidth == w && window.targetHeight == h);
    return 0;
}

int checkWeightedSplit(HWND owner) {
    struct State {
        JuiSplitItem panes[3]{{2}, {3}, {5}};
        JuiSplitItem stack[2]{{1}, {1}};
        JgeRect slots[4]{};
        unsigned changes = 0;
    } state;
    Fixture form;
    const JuiWin32View view{sizeof(view), JUI_ABI_VERSION, owner, [] {
        auto &s = *static_cast<State *>(jui_state());
        const auto slot = [](uintptr_t tag) {
            jui_slot(nullptr, [](void *data, uintptr_t index, JgeRect area, bool) {
                static_cast<State *>(data)->slots[index] = area;
            });
            jui_tag(tag);
        };
        jui_window_padding(0);
        jui_split_container(nullptr, true, s.panes, 3, 6);
        slot(0);
        jui_split_divider("Resize first two panes");
        jui_on_change([] { ++static_cast<State *>(jui_state())->changes; });
        slot(1);
        jui_split_divider("Resize final two panes");
        jui_split_container(nullptr, false, s.stack, 2, 6);
        slot(2);
        jui_split_divider("Resize stacked panes");
        slot(3);
        jui_end();
        jui_end();
        jui_fill();
    }, &state};
    CHECK(jui_win32_mount(&view, &form.window) == JUI_OK);
    const auto hwnd = static_cast<HWND>(jui_win32_hwnd(form.window));
    const float scale = float(GetDpiForWindow(hwnd)) / 96.f;
    const auto dividerX = [&] { return LONG(std::lround((state.panes[0].extent + 3) * scale)); };
    const LONG at = dividerX(), delta = LONG(std::lround(20 * scale));
    CHECK(state.panes[0].extent < state.panes[1].extent && state.panes[1].extent < state.panes[2].extent);
    CHECK(state.slots[2].x == state.slots[3].x && state.slots[2].y < state.slots[3].y);
    const int third = state.panes[2].extent;
    const int first = state.panes[0].extent;
    SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(at, 20));
    SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(at + delta, 20));
    CHECK(state.panes[0].extent > first && state.panes[2].extent == third);
    SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(state.panes[0].extent == first && state.panes[0].preferred == 2 && !state.changes);
    SendMessageW(hwnd, WM_KEYDOWN, VK_RIGHT, 0);
    CHECK(state.panes[0].extent == first + 8 && state.panes[2].extent == third && state.changes == 1);
    return 0;
}

int checkCommandMenu(HWND owner) {
    using Menu = jui::CommandMenu;
    unsigned selected = 0, closed = 0;
    Menu::Action pending;
    constexpr wchar_t name[] = L"Command menu contract fixture";
    const auto open = [&] {
        return Menu::open(owner, {20, 20}, "Command menu contract fixture",
            {{"More", {}, {{"Apply", [&] { ++selected; }, {}}}},
             {"Disabled", [&] { selected += 100; }, {}, false},
             {"Follow", [&] { selected += 10; }, {}, true, Menu::Check::checked},
             {"Live", [&] { selected += 20; }, {}, true, Menu::Check::unchecked}},
            [&](Menu::Action completion) { pending = std::move(completion); },
            [&] { ++closed; });
    };
    auto menu = open();
    CHECK(menu);
    const auto popup = FindWindowW(L"Juicer.NativeUI", name);
    CHECK(popup && GetWindow(popup, GW_OWNER) == owner);
    Microsoft::WRL::ComPtr<IAccessible> accessible;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(popup, OBJID_CLIENT, IID_PPV_ARGS(&accessible))));
    const auto find = [&](const wchar_t *label) {
        LONG count = 0;
        accessible->get_accChildCount(&count);
        VARIANT child{};
        child.vt = VT_I4;
        for (child.lVal = 1; child.lVal <= count; ++child.lVal) {
            BSTR value = nullptr;
            accessible->get_accName(child, &value);
            const bool matches = value && std::wcscmp(value, label) == 0;
            SysFreeString(value);
            if (matches) return child;
        }
        return VARIANT{};
    };
    const auto disabled = find(L"Disabled");
    VARIANT state{};
    CHECK(disabled.vt == VT_I4 && accessible->get_accState(disabled, &state) == S_OK &&
          state.vt == VT_I4 && (state.lVal & STATE_SYSTEM_UNAVAILABLE));
    CHECK(accessible->accDoDefaultAction(disabled) != S_OK);
    const auto followed = find(L"Follow"), live = find(L"Live");
    VARIANT role{};
    CHECK(followed.vt == VT_I4 && accessible->get_accRole(followed, &role) == S_OK &&
          role.vt == VT_I4 && role.lVal == ROLE_SYSTEM_CHECKBUTTON);
    CHECK(accessible->get_accState(followed, &state) == S_OK && (state.lVal & STATE_SYSTEM_CHECKED));
    CHECK(live.vt == VT_I4 && accessible->get_accState(live, &state) == S_OK && !(state.lVal & STATE_SYSTEM_CHECKED));

    // Navigate both directions without creating another popup or running a command.
    SendMessageW(popup, WM_KEYDOWN, VK_RIGHT, 0);
    CHECK(pumpUntil([&] { return find(L"Apply").vt == VT_I4; }));
    SendMessageW(popup, WM_KEYDOWN, VK_LEFT, 0);
    CHECK(find(L"Disabled").vt == VT_I4 && find(L"Apply").vt != VT_I4);
    SendMessageW(popup, WM_KEYDOWN, VK_RIGHT, 0);
    CHECK(pumpUntil([&] { return find(L"Apply").vt == VT_I4; }));
    const auto apply = find(L"Apply");
    CHECK(apply.vt == VT_I4 && accessible->accDoDefaultAction(apply) == S_OK);
    pump();
    CHECK(!IsWindow(popup) && pending && selected == 0 && closed == 0);
    std::exchange(pending, {})();
    menu->dismiss();
    CHECK(!pending && selected == 1 && closed == 1);
    menu.reset();

    menu = open();
    CHECK(menu);
    const auto cancelled = FindWindowW(L"Juicer.NativeUI", name);
    CHECK(cancelled);
    SendMessageW(cancelled, WM_KEYDOWN, VK_ESCAPE, 0);
    pump();
    CHECK(!IsWindow(cancelled) && pending);
    std::exchange(pending, {})();
    CHECK(selected == 1 && closed == 2);

    menu = open();
    CHECK(menu);
    const auto toggled = FindWindowW(L"Juicer.NativeUI", name);
    CHECK(toggled && SUCCEEDED(AccessibleObjectFromWindow(toggled, OBJID_CLIENT, IID_PPV_ARGS(accessible.ReleaseAndGetAddressOf()))));
    const auto toggle = find(L"Follow");
    CHECK(toggle.vt == VT_I4 && accessible->accDoDefaultAction(toggle) == S_OK);
    pump();
    CHECK(!IsWindow(toggled) && pending && selected == 1);
    std::exchange(pending, {})();
    CHECK(selected == 11 && closed == 3);
    return 0;
}

struct SecretState {
    char value[64] = "a\xc3\xa9z";
};
void secretScreen() {
    auto &state = *static_cast<SecretState *>(jui_state());
    jui_input_secret("Password", state.value, sizeof(state.value));
}
int checkSecretField(HWND owner) {
    SecretState state;
    Fixture fixture;
    const JuiWin32Window desc{sizeof(desc), JUI_ABI_VERSION, owner, "Protected input fixture",
        secretScreen, &state, 280, 160};
    CHECK(jui_win32_open(&desc, &fixture.window) == JUI_OK);
    auto &window = *fixture.window;
    CHECK(window.view.inputText(window.view.nodes[1]) == "***");
    CHECK(window.view.text.find(state.value) == std::string::npos);
    Microsoft::WRL::ComPtr<IAccessible> accessible;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(window.handle, OBJID_CLIENT, IID_PPV_ARGS(&accessible))));
    VARIANT id{}, flags{};
    id.vt = VT_I4; id.lVal = 1;
    BSTR result = nullptr;
    CHECK(accessible->get_accState(id, &flags) == S_OK && (flags.lVal & STATE_SYSTEM_PROTECTED));
    CHECK(accessible->get_accValue(id, &result) == E_ACCESSDENIED && !result);

    jui_win32_focus(&window, 0);
    SendMessageW(window.handle, WM_KEYDOWN, VK_END, 0);
    SendMessageW(window.handle, WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(window.handle, WM_KEYDOWN, VK_BACK, 0);
    CHECK(std::strcmp(state.value, "az") == 0 && !state.value[3] && !state.value[4]);
    CHECK(window.view.inputText(window.view.nodes[1]) == "**");
    CHECK(jui_win32_select_all(&window));
    JuiInputEvent cut{};
    cut.kind = JUI_INPUT_KEY_DOWN;
    cut.modifiers = JUI_MOD_CONTROL;
    cut.data.key.key = 'X';
    CHECK(window.editInput(cut) && std::strcmp(state.value, "az") == 0);
    return 0;
}
bool acceptFolder = false;
unsigned dialogTicks = 0;
BOOL CALLBACK dialog(HWND hwnd, LPARAM) {
    wchar_t kind[32]{};
    GetClassNameW(hwnd, kind, 32);
    if (IsWindowVisible(hwnd) && std::wcscmp(kind, L"#32770") == 0) {
        PostMessageW(hwnd, acceptFolder ? WM_COMMAND : WM_CLOSE, acceptFolder ? IDOK : 0, 0);
    }
    return TRUE;
}
void CALLBACK dismiss(HWND, UINT, UINT_PTR, DWORD) {
    if (++dialogTicks > 100) acceptFolder = false;
    EnumThreadWindows(GetCurrentThreadId(), dialog, 0);
}

int checkFilePickers(HWND owner) {
    struct TemporaryFile {
        wchar_t name[MAX_PATH]{};
        ~TemporaryFile() { if (name[0]) DeleteFileW(name); }
    } file;
    wchar_t folder[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH, folder) && GetTempFileNameW(folder, L"jui", 0, file.name));
    char initial[4 * MAX_PATH]{}, result[4 * MAX_PATH]{};
    CHECK(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, file.name, -1,
        initial, sizeof(initial), nullptr, nullptr));
    const JuiFileFilter filter{"Temporary files", "*.tmp"};
    JuiFileDialogDesc desc{sizeof(desc), JUI_ABI_VERSION, JUI_FILE_OPEN, owner,
        "Native file fixture", initial, &filter, 1, nullptr};
    const auto accept = [&] {
        acceptFolder = true;
        dialogTicks = 0;
        const auto timer = SetTimer(nullptr, 0, 30, dismiss);
        if (!timer) return int(JUI_PLATFORM_ERROR);
        const auto status = jui_file_dialog(&desc, result, sizeof(result));
        KillTimer(nullptr, timer);
        return status;
    };
    CHECK(accept() == JUI_OK && std::strcmp(initial, result) == 0);
    // Windows should append the selected extension to a new suggested name.
    std::string suggested(initial);
    suggested.resize(suggested.size() - 4);
    suggested += "-saved";
    desc.mode = JUI_FILE_SAVE;
    desc.title = "Native save fixture";
    desc.initial = suggested.c_str();
    desc.filters = nullptr;
    desc.filter_count = 0;
    desc.default_extension = "txt";
    CHECK(accept() == JUI_OK && result == suggested + ".txt");
    return 0;
}

int checkSettingsWrites() {
    struct TemporaryFile {
        wchar_t name[MAX_PATH]{};
        ~TemporaryFile() { if (name[0]) DeleteFileW(name); }
    } file;
    wchar_t directory[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH, directory) && GetTempFileNameW(directory, L"jset", 0, file.name));
    char path[4 * MAX_PATH]{};
    CHECK(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, file.name, -1,
        path, sizeof(path), nullptr, nullptr));
    jui::Settings settings(path);
    CHECK(bool(settings));
    const std::string payload(512 * 1024, 'x');
    for (int revision = 0; revision < 16; ++revision) {
        // Give a background write a larger snapshot than the final flush.
        // Both flushes and any older worker must preserve the final record.
        settings.setBytes("draft", payload.data(), payload.size());
        settings.setNumber("revision", 2 * revision);
        bool other = false;
        std::thread writer([&] { other = settings.flush(); });
        settings.remove("draft");
        settings.setNumber("revision", 2 * revision + 1);
        const bool flushed = settings.flush();
        writer.join();
        CHECK(flushed && other);
        const jui::Settings saved(path);
        CHECK(saved.number("revision", -1) == 2 * revision + 1 && !saved.contains("draft"));
    }
    return 0;
}
}

int checkNativeDataServices() {
    using jui::Time;
    using jui::Url;
    namespace fs = jui::filesystem;

    CHECK(jui::text::isIdentifier("_field9") && jui::text::isIdentifier("File"));
    CHECK(!jui::text::isIdentifier("") && !jui::text::isIdentifier("1field"));
    CHECK(!jui::text::isIdentifier("schema.table") && !jui::text::isIdentifier("\xC3\xA9"));
    CHECK(jui::text::isUtf8("") && jui::text::isUtf8("file-\xE6\x96\x87"));
    CHECK(!jui::text::isUtf8("\xED\xA0\x80") && !jui::text::isUtf8("\xC0\xAF"));
    CHECK(!jui::text::isUtf8("\xE6\x96"));
    CHECK(jui::text::fromWide(L"caf\u00e9\\config") == "caf\xC3\xA9\\config");
    CHECK(jui::text::fromLocalBytes("keep\\separator") == "keep\\separator");
    CHECK(jui::text::joined({"a", "", "b"}, " / ") == "a /  / b");
    CHECK(jui::text::joined({}, ",").empty());
    CHECK(jui::filesystem::isDirectory(jui::filesystem::applicationDirectory()));

    const auto beforeEpoch = Time::parseIso8601("1970-01-01T05:29:59.9995+05:30");
    CHECK(beforeEpoch && beforeEpoch->milliseconds() == -1);
    CHECK(beforeEpoch->iso8601(Time::Zone::utc, true) == "1969-12-31T23:59:59.999Z");
    CHECK(!Time::parseIso8601("2023-02-29T00:00:00Z"));
    CHECK(!Time::parseIso8601("2024-02-29T24:00:00Z"));
    CHECK(!Time::parseIso8601("2024-02-29T20:00:00+24:00"));
    const auto leap = Time::parseIso8601("2024-02-29T23:17:00.1-01:00");
    CHECK(leap && leap->iso8601(Time::Zone::utc, true) == "2024-03-01T00:17:00.100Z");
    const auto local = leap->calendar(Time::Zone::local);
    CHECK(local);
    const auto wall = Time::fromCalendar(*local);
    CHECK(wall && wall->milliseconds() == leap->milliseconds() + int64_t(local->offsetMinutes) * 60000);
    const auto isoLocal = Time::parseIso8601(leap->iso8601(Time::Zone::local, true));
    CHECK(isoLocal && isoLocal->milliseconds() == leap->milliseconds());
    CHECK(!leap->localDate(L"yyyy").empty() && !leap->localClock(L"HH:mm").empty());
    CHECK(!leap->localText().empty() && Time::now().milliseconds() > 0);

    const auto address = Url::parse("HTTPS://Example.TEST:8080/a/b%2f?q=a+b#part");
    CHECK(address && address->scheme() == "https" && address->host() == "example.test");
    CHECK(address->hasAuthority() && address->port() == 8080 && address->path() == "/a/b%2F");
    CHECK(address->query() == "q=a+b" && address->fragment() == "part");
    const auto stylesheet = address->resolved("../styles/button state.css");
    CHECK(stylesheet && stylesheet->encoded() == "https://example.test:8080/styles/button%20state.css");
    const auto fragment = address->resolved("#");
    CHECK(fragment && fragment->encoded() == "https://example.test:8080/a/b%2F?q=a+b#");
    const auto network = address->resolved("//other.test/x/./y/../");
    CHECK(network && network->encoded() == "https://other.test/x/");
    const auto built = Url::build("http", "::1", 5173, "My file/100%.html");
    CHECK(built && built->encoded() == "http://[::1]:5173/My%20file/100%25.html");
    const auto roundTrip = Url::parse(built->encoded());
    CHECK(roundTrip && roundTrip->host() == "::1");
    CHECK(!Url::parse("http://[:::1]") && !Url::parse("http://localhost:65536"));
    CHECK(!Url::parse("https://host/path%XZ") && !Url::parse("https://a@b.example/path"));
    CHECK(Url::percentEncode("a/b + \xC3\xA9") == "a%2Fb%20%2B%20%C3%A9");
    CHECK(Url::percentDecode("x+y%2F%20") == "x+y/ " && !Url::percentDecode("%7"));

    wchar_t directory[MAX_PATH]{};
    const auto size = GetSystemDirectoryW(directory, MAX_PATH);
    CHECK(size && size < MAX_PATH);
    jui::Library library;
    const auto kernel = fs::joinPath(fs::utf8Path(directory), "kernel32.dll");
    CHECK(library.open(kernel) && library.isOpen());
    CHECK(library.symbol("GetCurrentProcessId") != nullptr);
    CHECK(!library.symbol("Juicer_Test_Missing_Symbol") && library.error());
    CHECK(!jui::systemMessage(library.error()).empty());
    library.close();
    CHECK(!library.isOpen());

    fs::TemporaryDirectory temporary;
    CHECK(temporary.valid());
    const auto lockPath = temporary.filePath("batch.lock");
    fs::FileLock contender(lockPath);
    {
        fs::FileLock owner(lockPath);
        CHECK(owner.tryLock() && owner.isLocked() && !owner.error());
        CHECK(!contender.tryLock() && !contender.isLocked() && contender.error().value() == ERROR_LOCK_VIOLATION);
        CHECK(!contender.tryLock(20) && contender.error().value() == ERROR_LOCK_VIOLATION);
    }
    CHECK(contender.tryLock(50) && !contender.error());
    contender.unlock();
    CHECK(!contender.isLocked() && fs::isFile(lockPath));

    wchar_t contentType[256]{};
    DWORD contentBytes = sizeof(contentType);
    const auto registered = RegGetValueW(HKEY_CLASSES_ROOT, L".txt", L"Content Type", RRF_RT_REG_SZ,
                                         nullptr, contentType, &contentBytes);
    const auto expectedMime = registered == ERROR_SUCCESS && contentType[0]
        ? fs::utf8Path(contentType) : std::string("application/octet-stream");
    CHECK(fs::mimeType("README.TxT") == expectedMime);
    CHECK(fs::mimeType("extensionless") == "application/octet-stream");
    return 0;
}

int checkNativeForms(HWND owner) {
    State state;
    Fixture fixture;
    const JuiWin32Window desc{sizeof(desc), JUI_ABI_VERSION, owner, "Native forms fixture", screen, &state, 280, 180};
    CHECK(jui_win32_open(&desc, &fixture.window) == JUI_OK);
    auto &window = *fixture.window;
    CHECK(jui_win32_window_events(&window, event, &state) == JUI_OK);
    auto hwnd = window.handle;
    jui_win32_focus(&window, 0);
    JgeRect activeField{};
    CHECK(jui_win32_focused_input_rect(&window, &activeField) && activeField.width && activeField.height);
    const auto region = CreateRectRgn(LONG(activeField.x), LONG(activeField.y),
        LONG(activeField.x + activeField.width), LONG(activeField.y + activeField.height));
    CHECK(region && SetWindowRgn(hwnd, region, TRUE) && GetFocus() == hwnd);
    SendMessageW(hwnd, WM_CHAR, '!', 0);
    CHECK(SetWindowRgn(hwnd, nullptr, TRUE) && GetFocus() == hwnd);
    CHECK(std::strcmp(state.draft, "kept!") == 0 && state.lastTag == 11 && state.changes == 1);
    CHECK(jui_event_tag() == 0);
    SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
    CHECK(window.focused == 2 && !jui_win32_focused_input_rect(&window, &activeField));
    SendMessageW(hwnd, WM_KEYDOWN, VK_DOWN, 0);
    CHECK(state.selected == 1 && state.lastTag == 22 && state.changes == 2);
    SendMessageW(hwnd, WM_CHAR, 'p', 0);
    CHECK(state.selected == 2 && state.changes == 3);
    SendMessageW(hwnd, WM_KEYDOWN, VK_UP, 0);
    CHECK(state.selected == 1 && state.changes == 4);
    IAccessible *accessible = nullptr;
    CHECK(SUCCEEDED(AccessibleObjectFromWindow(hwnd, OBJID_CLIENT, IID_IAccessible, reinterpret_cast<void **>(&accessible))));
    VARIANT id{}, value{}; id.vt = VT_I4; id.lVal = 2;
    CHECK(accessible->get_accRole(id, &value) == S_OK && value.lVal == ROLE_SYSTEM_COMBOBOX);
    BSTR label = nullptr;
    CHECK(accessible->get_accValue(id, &label) == S_OK && std::wcscmp(label, L"C++") == 0); SysFreeString(label);
    SendMessageW(hwnd, WM_KEYDOWN, VK_F4, 0);
    CHECK(window.choicePopup && window.choicePopup->window->handle);
    CHECK(accessible->get_accState(id, &value) == S_OK && (value.lVal & STATE_SYSTEM_EXPANDED));
    auto &choiceView = *window.choicePopup->window;
    const auto firstOption = jui::ChoicePopup::firstOption;
    CHECK(choiceView.focused == firstOption + 1 && choiceView.view.nodes[firstOption + 1].selected);
    auto popup = choiceView.handle;
    CHECK(!(GetWindowLongPtrW(popup, GWL_STYLE) & WS_BORDER));
    SendMessageW(popup, WM_CHAR, 'p', 0);
    CHECK(choiceView.focused == firstOption + 2 && choiceView.view.nodes[firstOption + 1].selected);
    SendMessageW(popup, WM_KEYDOWN, VK_END, 0);
    CHECK(state.selected == 1); // Navigation is a draft until activation.
    SendMessageW(popup, WM_KEYDOWN, VK_ESCAPE, 0); pump();
    CHECK(!window.choicePopup->window->handle && state.selected == 1);
    CHECK(accessible->get_accState(id, &value) == S_OK && (value.lVal & STATE_SYSTEM_COLLAPSED));
    SendMessageW(hwnd, WM_KEYDOWN, VK_F4, 0);
    popup = window.choicePopup->window->handle;
    SendMessageW(popup, WM_KEYDOWN, VK_END, 0);
    SendMessageW(popup, WM_KEYDOWN, VK_RETURN, 0); SendMessageW(popup, WM_KEYUP, VK_RETURN, 0);
    CHECK(state.selected == 3 && state.changes == 5 && !window.choicePopup->window->handle);
    SendMessageW(hwnd, WM_KEYDOWN, VK_F4, 0);
    popup = window.choicePopup->window->handle;
    SendMessageW(popup, WM_KEYDOWN, VK_TAB, 0);
    CHECK(window.focused == 3 && !window.choicePopup->window->handle);
    // Disabling a focused field removes its keyboard and accessibility actions.
    state.enabled = false;
    CHECK(jui_win32_refresh(&window) == JUI_OK);
    jui_win32_focus(&window, 0);
    CHECK(window.focused == 3);
    CHECK(accessible->get_accState(id, &value) == S_OK && (value.lVal & STATE_SYSTEM_UNAVAILABLE));
    CHECK(accessible->accDoDefaultAction(id) == E_INVALIDARG);
    id.lVal = 1; label = SysAllocString(L"overwrite");
    CHECK(accessible->put_accValue(id, label) == E_INVALIDARG); SysFreeString(label);
    SendMessageW(hwnd, WM_CHAR, 'x', 0);
    CHECK(std::strcmp(state.draft, "kept!") == 0);
    state.enabled = true;
    CHECK(jui_win32_refresh(&window) == JUI_OK);
    JuiStylesheet *sheet = nullptr; JuiStyleDiagnostic diagnostic{};
    constexpr auto source = "choice{background:#234567;}choice:disabled{background:#456789;}";
    CHECK(jui_stylesheet_parse(source, std::strlen(source), &sheet, &diagnostic) == JUI_OK);
    CHECK(jui_win32_set_stylesheet(&window, sheet) == JUI_OK); jui_stylesheet_release(sheet);
    CHECK(window.view.nodes[2].background == 0x234567ff);
    state.enabled = false; CHECK(jui_win32_refresh(&window) == JUI_OK);
    CHECK(window.view.nodes[2].background == 0x456789ff);

    // Exercise the actual Windows folder dialog, including cancellation and
    // its owned nested message loop. Timers only exist in this test fixture.
    char folder[4096] = "unchanged", initial[4096]{};
    CHECK(GetTempPathA(DWORD(sizeof(initial)), initial));
    const auto timer = SetTimer(nullptr, 0, 30, dismiss); CHECK(timer);
    const auto cancelled = jui_win32_pick_folder(&window, "Native folder fixture", initial, folder, sizeof(folder));
    KillTimer(nullptr, timer);
    CHECK(cancelled == JUI_CANCELLED && std::strcmp(folder, "unchanged") == 0);
    acceptFolder = true; dialogTicks = 0;
    const auto acceptTimer = SetTimer(nullptr, 0, 30, dismiss); CHECK(acceptTimer);
    const auto picked = jui_win32_pick_folder(&window, "Native folder fixture", initial, folder, sizeof(folder));
    KillTimer(nullptr, acceptTimer);
    CHECK(picked == JUI_OK && GetFileAttributesA(folder) != INVALID_FILE_ATTRIBUTES);
    CHECK(jui_win32_pick_folder(&window, "invalid", "\xff", folder, sizeof(folder)) == JUI_INVALID_VIEW);
    CHECK(checkFilePickers(hwnd) == 0);
    CHECK(checkSecretField(hwnd) == 0);
    CHECK(checkPrompt(hwnd) == 0);
    CHECK(checkWorkspaceDecision(hwnd) == 0);
    CHECK(checkSearchableChoice(hwnd) == 0);
    CHECK(checkWorkQueue() == 0);
    CHECK(checkWorkQueueControl() == 0);
    CHECK(checkTimers() == 0);
    CHECK(checkBase64() == 0);
    CHECK(checkZlib() == 0);
    CHECK(checkSvgStyles() == 0);
    CHECK(checkText() == 0);
    // The public parser shares the hex range and byte order of JSS colors.
    uint32_t color = 0;
    CHECK(jui_parse_color("#1a2", &color) && color == 0x11aa22ff);
    CHECK(jui_parse_color("#1a2F", &color) && color == 0x11aa22ff);
    CHECK(jui_parse_color("#142b39", &color) && color == 0x142b39ff);
    CHECK(jui_parse_color("#142B3920", &color) && color == 0x142b3920);
    CHECK(!jui_parse_color("#12345", &color) && !jui_parse_color("#abg", &color) && color == 0x142b3920);
    CHECK(!jui_parse_color(nullptr, &color) && !jui_parse_color("#369", nullptr));
    CHECK(checkValues() == 0);
    CHECK(checkPaths() == 0);
    CHECK(checkFileDropPaths() == 0);
    CHECK(checkSplitButton(hwnd) == 0);
    CHECK(checkDecoratedTabs(hwnd) == 0);
    CHECK(checkStyledTree(hwnd) == 0);
    CHECK(checkChoiceWithoutSelection(hwnd) == 0);
    CHECK(checkCommandMenu(hwnd) == 0);
    CHECK(checkDividerSlots(hwnd) == 0);
    CHECK(checkWeightedSplit(hwnd) == 0);
    CHECK(checkFixedContainer(hwnd) == 0);
    CHECK(checkSettingsWrites() == 0);

    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    CHECK(IsWindow(hwnd) && state.requests == 1 && state.closed == 0);
    state.allowClose = true; jui_win32_close(&window); pump();
    CHECK(!window.handle && !IsWindow(hwnd) && state.requests == 2 && state.closed == 1);
    accessible->Release();
    std::puts("PASS: native choices, disabled input, JSS states, MSAA, file/open/save/folder dialogs and close veto");
    return 0;
}

#include "style/Stylesheet.h"
#include "render/Motion.h"
#include <cmath>
#include <windows.h>
#include <psapi.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #test); return 1; } } while (0)
extern "C" void jui_test_style_view(void);
namespace {
using Sheet = std::unique_ptr<JuiStylesheet, decltype(&jui_stylesheet_release)>;
Sheet parse(const char *text) {
    JuiStylesheet *sheet = nullptr;
    JuiStyleDiagnostic diagnostic{};
    if (jui_stylesheet_parse(text, std::strlen(text), &sheet, &diagnostic) != JUI_OK)
        std::fprintf(stderr, "%u:%u %s\n", diagnostic.line, diagnostic.column, diagnostic.message);
    return Sheet(sheet, jui_stylesheet_release);
}
void clicked() {}
void many() {
    for (unsigned i = 0; i < 500; ++i) {
        jui_button("Button", clicked);
        jui_class(i < 3 ? "primary" : "ordinary");
    }
}
void badClasses() { jui_text("x"); jui_class("a b c d e f g h i"); }
void badPlacement() { jui_class("orphan"); }
}
int main() {
    auto sheet = parse(":root { --accent: var(--later); --later: #456; }\n"
        "button { background: #111; width: 80dp; } .primary { background: var(--accent); }"
        "button.primary.large { background: #abc; } #save { color: #f80; }"
        ".primary:hover { background: #f00; } .primary:disabled { background: #789; }");
    CHECK(sheet);
    jui::Tree tree;
    CHECK(jui::describe(tree, jui_test_style_view, nullptr));
    jui::styleCapture(tree);
    auto changes = jui::styleApply(tree, sheet.get(), nullptr, {}, true);
    CHECK(changes.restyled == 4 && changes.layout == 2);
    CHECK(tree.nodes[1].background == 0xaabbccff && tree.nodes[1].textColor == 0xff8800ff);
    CHECK(tree.nodes[2].background == 0x112233ff && tree.nodes[2].width == 77);
    CHECK(tree.nodes[3].background == 0x778899ff);
    // A stylesheet height sizes leaf controls only and counts as a layout change.
    auto compact = parse("button { height: 24dp; } #save { height: 26dp; }");
    CHECK(compact);
    changes = jui::styleApply(tree, compact.get(), sheet.get(), {}, false);
    CHECK(changes.layout >= 1);
    CHECK(tree.nodes[1].controlHeight == 26 && tree.nodes[2].controlHeight == 24);
    CHECK(tree.nodes[0].controlHeight == 0);
    changes = jui::styleApply(tree, sheet.get(), compact.get(), {}, false);
    CHECK(tree.nodes[1].controlHeight == 0);
    changes = jui::styleInteract(tree, sheet.get(), {}, {1, jui::none, jui::none});
    CHECK(changes.restyled == 1 && !changes.layout);
    CHECK(tree.nodes[1].background == 0xaabbccff); // More specific base selector still wins.
    auto hovered = parse(".primary:hover { background: #f00; color: #fff; }");
    CHECK(hovered);
    changes = jui::styleApply(tree, hovered.get(), sheet.get(), {1, jui::none, jui::none}, false);
    CHECK(tree.nodes[1].background == 0xff0000ff && tree.nodes[1].stateBackground);
    CHECK(!tree.nodes[3].hasBackground && tree.nodes[1].width == 0);
    changes = jui::styleInteract(tree, hovered.get(), {1, jui::none, jui::none}, {});
    CHECK(!tree.nodes[1].hasBackground && !tree.nodes[1].hasTextColor);
    CHECK(tree.nodes[2].background == 0x112233ff);
    auto visible = parse(".primary:focus { background: #123; } .primary:focus-visible { border: 2dp #456; }");
    CHECK(visible);
    const jui::StyleInteraction clickFocus{jui::none, jui::none, 1, false};
    const jui::StyleInteraction keyFocus{jui::none, jui::none, 1, true};
    jui::styleApply(tree, visible.get(), hovered.get(), clickFocus, false);
    CHECK(tree.nodes[1].background == 0x112233ff);
    const auto clickBorder = tree.nodes[1].borderWidth;
    changes = jui::styleInteract(tree, visible.get(), clickFocus, keyFocus);
    CHECK(changes.restyled == 1 && !changes.layout && tree.nodes[1].borderWidth == 2);
    changes = jui::styleInteract(tree, visible.get(), keyFocus, clickFocus);
    CHECK(changes.restyled == 1 && tree.nodes[1].borderWidth == clickBorder);
    jui::styleApply(tree, hovered.get(), visible.get(), {}, false);
    auto fallback = parse(".caption { color: var(--absent, #abcd); }");
    CHECK(fallback);
    jui::styleApply(tree, fallback.get(), hovered.get(), {}, false);
    CHECK(tree.nodes[4].textColor == 0xaabbccdd);
    auto empty = parse("");
    CHECK(empty);
    jui::styleApply(tree, empty.get(), fallback.get(), {}, false);
    CHECK(!tree.nodes[4].hasTextColor && tree.nodes[2].width == 77);
    CHECK(!jui::describe(tree, badClasses, nullptr) && !jui::describe(tree, badPlacement, nullptr));

    const char *invalid[] = {".x{background:#ggg;}", ".x{_unknown:1dp;}", ".x{width:1px;}",
        ".x{width:0;}", ".x{height:0;}", ".x{height:2px;}", ".x{gap:-1dp;}", ".x{gap:9000dp;}", ".x{width:nan;}",
        ".x{background:#fff}", ".x > button{background:#fff;}", "@media x{}", "button:has(x){}", "*button{}",
        ".x:hover{width:10dp;}", ":root{--x:var(--x);}", ":root{--x:var(--y);--y:var(--x);}",
        ".x{background:var(--missing);}", "/* unfinished", ".a.b.c.d.e{}", ".x{background:#fff;",
        ".x{radius:-1dp;}", ".x{border:1dp;}", ".x{shadow:0 1dp #000;}", ".x{opacity:2;}",
        ".x{backdrop:frost;}", ".x{font-size:3dp;}", ".x{font-weight:1000;}", ".x{font:serif;}",
        ".x{align-items:middle;}", ".x{background:linear-gradient(#000);}", ".x:hover{font-size:12dp;}",
        ".x{transition:150;}", ".x{transition:20s;}", ".x{transition:150ms bounce;}", ".x{transition:1ms ease ease;}",
        "window{color:#fff;}", "window{backdrop:glass;}", "window{backdrop:mica}"};
    for (const auto *source : invalid) {
        JuiStylesheet *bad = nullptr;
        JuiStyleDiagnostic diagnostic{};
        CHECK(jui_stylesheet_parse(source, std::strlen(source), &bad, &diagnostic) == JUI_INVALID_VIEW);
        CHECK(!bad && diagnostic.line && diagnostic.column && diagnostic.message[0]);
    }
    // Paint, typography and token composition (JSS v2).
    {
        auto rich = parse(":root{--edge:#ffffff22;--lift:0 8dp 24dp;}"
            ".card{radius:12dp;border:1dp var(--edge);shadow:var(--lift) #00000066;opacity:90%;"
            "backdrop:glass(20dp);background:linear-gradient(135deg,#112233,#445566);padding:4dp 8dp;"
            "font-size:13dp;font-weight:semibold;font:mono;align-items:center;}");
        CHECK(rich && rich->rules.size() == 1);
        if (rich) {
            const auto &v = rich->rules[0].values;
            CHECK(v.radius == 12 && v.borderWidth == 1 && v.border == 0xffffff22u);
            CHECK(v.shadowY == 8 && v.shadowBlur == 24 && v.shadow == 0x00000066u);
            CHECK(v.opacity > .89f && v.opacity < .91f && v.backdrop == jui::Backdrop::glass && v.backdropRadius == 20);
            CHECK(v.hasGradient && v.angle == 135 && v.background == 0x112233ffu && v.gradient == 0x445566ffu);
            CHECK(v.padY == 4 && v.padX == 8 && v.fontSize == 13 && v.fontWeight == 600);
            CHECK(v.fontFamily == jui::Family::mono && v.items == jui::Items::center);
        }
        // Palette roles and canvas tokens come from the same :root block.
        auto themed = parse(":root{--window:#000;--accent:#123456;--editor-paper:#0b0d0f;--rail:44dp;}");
        CHECK(themed && (themed->paletteMask & 1) && themed->palette.accent == 0x123456ffu);
        jui_theme_set(themed.get());
        uint32_t paper = 0;
        float rail = 0;
        CHECK(jui_theme_color("editor-paper", &paper) && paper == 0x0b0d0fffu);
        CHECK(jui_theme_length("rail", &rail) && rail == 44 && !jui_theme_color("missing", &paper));
        jui_theme_set(nullptr);
        CHECK(!jui_theme_token("editor-paper"));
    }
    // Transitions and the window rule.
    {
        auto moving = parse(".chip{transition:180ms spring;} .chip:hover{transition:all .2s ease-out;}"
            ".still{transition:none;} window{backdrop:mica;background:#10121480;}");
        CHECK(moving && moving->rules.size() == 3);
        if (moving) {
            CHECK(moving->rules[0].values.transition == 180 && moving->rules[0].values.easing == jui::Easing::spring);
            CHECK(moving->rules[1].values.transition == 200 && moving->rules[1].values.easing == jui::Easing::easeOut);
            CHECK(moving->rules[2].values.transition == 0 && (moving->rules[2].values.mask & jui::transitionProperty));
            CHECK(moving->windowBackdrop == jui::WindowBackdrop::mica);
            // The window surface is separate from the --window palette role.
            CHECK(moving->hasWindowBackground && moving->windowBackground == 0x10121480u && !(moving->paletteMask & 1));
        }
        auto opaque = parse(":root{--window:#10121480;}");
        jui::Palette solid{};
        jui::themePalette(opaque.get(), solid);
        CHECK(opaque && solid.window == 0x101214ffu);
        // Easing curves: fixed ends, monotonic cubic curves, a small spring overshoot.
        for (auto curve : {jui::Easing::ease, jui::Easing::linear, jui::Easing::easeIn, jui::Easing::easeOut,
                           jui::Easing::easeInOut, jui::Easing::spring}) {
            CHECK(jui::ease(curve, 0) == 0 && std::abs(jui::ease(curve, 1) - 1) < 1e-3f);
        }
        CHECK(std::abs(jui::ease(jui::Easing::easeInOut, .5f) - .5f) < 1e-3f);
        CHECK(std::abs(jui::ease(jui::Easing::ease, .25f) - .4094f) < 2e-3f); // cubic-bezier(.25,.1,.25,1)
        float peak = 0, previous = 0;
        bool monotonic = true;
        for (int i = 1; i <= 100; ++i) {
            peak = std::max(peak, jui::ease(jui::Easing::spring, i / 100.f));
            const float value = jui::ease(jui::Easing::easeOut, i / 100.f);
            monotonic = monotonic && value >= previous;
            previous = value;
        }
        CHECK(monotonic && peak > 1.02f && peak < 1.08f);
        // Colors blend premultiplied: fading in never darkens the color.
        CHECK(jui::mixColor(0xff000000u, 0xff0000ffu, .5f) == 0xff000080u);
        CHECK(jui::mixColor(0x000000ffu, 0xffffffffu, .5f) == 0x808080ffu);
        // A reversed transition takes only the time already spent (CSS reversing).
        jui::Motion motion;
        jui::Paint rest, hot;
        rest.fill = 0x000000ffu;
        hot.fill = 0xffffffffu;
        motion.from = motion.to = rest;
        motion.time = 200;
        motion.curve = jui::Easing::linear;
        motion.retarget(hot, 1000);
        CHECK(motion.running(1100) && motion.duration == 200);
        CHECK(motion.at(1100).fill == 0x808080ffu);
        motion.retarget(rest, 1050);
        CHECK(std::abs(motion.duration - 50) < .5f && motion.running(1090) && !motion.running(1101));
        CHECK(motion.at(2000).fill == rest.fill);
        motion.time = 0; // Animation effects off: a change jumps.
        motion.retarget(hot, 3000);
        CHECK(!motion.running(3000) && motion.at(3000).fill == hot.fill);
    }
    // Exercise bounded malformed input, NUL handling, and all truncation points.
    const std::string sample = ":root{--x:#123;} button.primary:hover{background:var(--x);}";
    for (size_t length = 0; length <= sample.size(); ++length) {
        JuiStylesheet *candidate = nullptr;
        jui_stylesheet_parse(sample.data(), length, &candidate, nullptr);
        jui_stylesheet_release(candidate);
    }
    uint32_t random = 0x12345678;
    for (unsigned iteration = 0; iteration < 2000; ++iteration) {
        auto mutation = sample;
        for (unsigned n = 0; n < 4; ++n) {
            random = random * 1664525u + 1013904223u;
            mutation[random % mutation.size()] = char(random >> 24);
        }
        JuiStylesheet *candidate = nullptr;
        jui_stylesheet_parse(mutation.data(), mutation.size(), &candidate, nullptr);
        jui_stylesheet_release(candidate);
    }
    std::string tooLarge(jui::maxStyleBytes + 1, ' ');
    JuiStylesheet *bad = nullptr;
    CHECK(jui_stylesheet_parse(tooLarge.data(), tooLarge.size(), &bad, nullptr) == JUI_INVALID_VIEW);
    std::string tooMany;
    for (size_t i = 0; i <= jui::maxStyleRules; ++i) tooMany += "button{}";
    CHECK(jui_stylesheet_parse(tooMany.data(), tooMany.size(), &bad, nullptr) == JUI_INVALID_VIEW);

    CHECK(jui::describe(tree, many, nullptr));
    jui::styleCapture(tree);
    auto a = parse(".primary{background:#123;}");
    auto b = parse(".primary{background:#456;}");
    auto same = parse("/* semantic no-op */ .primary { background: #445566ff; }");
    CHECK(a && b && same);
    jui::styleApply(tree, a.get(), nullptr, {}, true);
    changes = jui::styleApply(tree, b.get(), a.get(), {}, false);
    CHECK(changes.examined == 500 && changes.restyled == 3 && changes.paint == 3 && !changes.layout);
    changes = jui::styleApply(tree, same.get(), b.get(), {}, false);
    CHECK(!changes.examined && !changes.restyled && changes.nodes.empty());
    jui::Tree next;
    CHECK(jui::describe(next, many, nullptr));
    jui::styleRefresh(next, tree, b.get(), {}, {});
    CHECK(jui::difference(tree, next) == jui::Change::none);
    CHECK(next.nodes[1].background == 0x445566ff && !next.nodes[4].hasBackground);

    using Clock = std::chrono::steady_clock;
    double total = 0, maximum = 0, parseTotal = 0;
    for (unsigned i = 0; i < 200; ++i) {
        const auto start = Clock::now();
        auto parsed = parse(i % 2 ? ".primary{background:#456;}" : ".primary{background:#123;}");
        const auto compiled = Clock::now();
        changes = jui::styleApply(tree, parsed.get(), i % 2 ? a.get() : b.get(), {}, false);
        CHECK(changes.restyled == 3 && changes.paint == 3);
        const auto end = Clock::now();
        const auto ms = std::chrono::duration<double, std::milli>(end - compiled).count();
        total += ms;
        maximum = (std::max)(maximum, ms);
        parseTotal += std::chrono::duration<double, std::milli>(compiled - start).count();
    }
    PROCESS_MEMORY_COUNTERS_EX memory{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory));
    std::printf("500 buttons, 3 matching, 200 updates: parse mean %.6f ms; resolve mean %.6f max %.6f ms; "
        "base capacity %zu bytes; node %zu bytes; sheet estimate %llu bytes; resident %.2f MiB; private commit %.2f MiB\n",
        parseTotal / 200, total / 200, maximum, tree.styleBase.capacity() * sizeof(jui::StyleValues), sizeof(jui::Node),
        static_cast<unsigned long long>(jui::styleBytes(a.get())), memory.WorkingSetSize / 1048576.0, memory.PrivateUsage / 1048576.0);
    return 0;
}

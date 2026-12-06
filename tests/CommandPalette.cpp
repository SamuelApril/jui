// jui::CommandPalette matching: fuzzy, case-insensitive, word starts and
// consecutive letters rank higher, non-matches are negative.
#include <jui_command_palette.h>
#include <cstdio>
#include <cstdlib>

namespace {
void require(bool condition, const char *message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}
}

int main() {
    using P = jui::CommandPalette;
    require(P::score("", "Anything") == 0, "An empty query matches everything");
    require(P::score("zoom", "Zoom in") > 0, "Matching ignores case");
    require(P::score("zi", "Zoom in") > 0, "Letters may skip in order");
    require(P::score("iz", "Zoom in") < 0, "Letters must be in order");
    require(P::score("fit", "Fit everything") > P::score("fit", "Profile items"),
        "A word start outranks the same letters mid-word");
    require(P::score("align", "Align left") > P::score("align", "Add line ignore"),
        "Consecutive letters outrank scattered ones");
    require(P::score("show colour", "Show colour") > 0, "Spaces in the query are ignored");
    return 0;
}

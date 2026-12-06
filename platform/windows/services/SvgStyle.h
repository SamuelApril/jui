// Internal to JUI's SVG rasterizer: applies an SVG's <style> sheet as
// presentation attributes, because Direct2D's SVG parser ignores <style>.
#pragma once
#include <string>
#include <string_view>

namespace jui::detail {
// Returns the markup with every <style> block removed and its rules written
// onto the matching start tags as attributes. Returns an empty string when
// the markup has no <style> block, so callers keep the original bytes.
//
// Supported selectors are the ones icon exporters emit: `.class`, `type`,
// `type.class`, `*`, and comma-separated lists of them. Specificity and
// source order decide conflicts as in CSS. Unsupported selectors
// (descendant, attribute, pseudo-class) are skipped rather than misapplied.
std::string inlineSvgStyles(std::string_view svg);
}

// jui::drawing::Curve: a chain of cubic Bezier segments, flattened once into a
// polyline that measuring, sampling, hit testing and stroking share.
#include <jui.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace jui::drawing {
namespace {
// Flattening steps per cubic: enough that the chord stays within about a
// quarter unit of the curve for the control polygon's size, bounded so a
// very long rope cannot allocate without limit.
size_t steps(FloatPoint a, FloatPoint b, FloatPoint c, FloatPoint d) {
    const auto span = std::hypot(b.x() - a.x(), b.y() - a.y()) + std::hypot(c.x() - b.x(), c.y() - b.y()) +
                      std::hypot(d.x() - c.x(), d.y() - c.y());
    return size_t(std::clamp(std::ceil(std::sqrt(span) * 1.5), 2.0, 96.0));
}
FloatPoint cubic(FloatPoint a, FloatPoint b, FloatPoint c, FloatPoint d, double t) {
    const auto u = 1 - t;
    const auto w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
    return {w0 * a.x() + w1 * b.x() + w2 * c.x() + w3 * d.x(), w0 * a.y() + w1 * b.y() + w2 * c.y() + w3 * d.y()};
}
double distance(FloatPoint a, FloatPoint b) { return std::hypot(b.x() - a.x(), b.y() - a.y()); }
}

void Curve::moveTo(FloatPoint start) {
    start_ = start;
    segments_.clear();
    flat_.clear();
    lengths_.clear();
}

void Curve::cubicTo(FloatPoint first, FloatPoint second, FloatPoint end) {
    segments_.push_back({first, second, end});
    flat_.clear();
}

void Curve::lineTo(FloatPoint end) {
    const auto from = this->end();
    // A straight cubic: controls on the chord, at thirds.
    cubicTo({from.x() + (end.x() - from.x()) / 3, from.y() + (end.y() - from.y()) / 3},
            {from.x() + (end.x() - from.x()) * 2 / 3, from.y() + (end.y() - from.y()) * 2 / 3}, end);
}

FloatPoint Curve::end() const { return segments_.empty() ? start_ : segments_.back().end; }

const std::vector<FloatPoint> &Curve::polyline() const {
    if (!flat_.empty()) return flat_;
    flat_.push_back(start_);
    auto from = start_;
    for (const auto &segment : segments_) {
        const auto count = steps(from, segment.first, segment.second, segment.end);
        for (size_t i = 1; i <= count; ++i)
            flat_.push_back(cubic(from, segment.first, segment.second, segment.end, double(i) / double(count)));
        from = segment.end;
    }
    lengths_.assign(1, 0.0);
    for (size_t i = 1; i < flat_.size(); ++i) lengths_.push_back(lengths_.back() + drawing::distance(flat_[i - 1], flat_[i]));
    return flat_;
}

double Curve::length() const {
    polyline();
    return lengths_.empty() ? 0 : lengths_.back();
}

FloatPoint Curve::pointAtLength(double along) const {
    const auto &points = polyline();
    if (points.size() < 2) return start_;
    along = std::clamp(along, 0.0, lengths_.back());
    const auto next = std::upper_bound(lengths_.begin(), lengths_.end(), along);
    if (next == lengths_.end()) return points.back();
    const auto i = size_t(next - lengths_.begin());
    const auto span = lengths_[i] - lengths_[i - 1];
    const auto t = span > 0 ? (along - lengths_[i - 1]) / span : 0;
    return {points[i - 1].x() + (points[i].x() - points[i - 1].x()) * t,
            points[i - 1].y() + (points[i].y() - points[i - 1].y()) * t};
}

FloatPoint Curve::pointAt(double fraction) const { return pointAtLength(std::clamp(fraction, 0.0, 1.0) * length()); }

double Curve::distance(FloatPoint point) const {
    const auto &points = polyline();
    if (points.size() < 2) return drawing::distance(point, start_);
    auto best = std::numeric_limits<double>::max();
    for (size_t i = 1; i < points.size(); ++i) {
        const auto a = points[i - 1], b = points[i];
        const auto dx = b.x() - a.x(), dy = b.y() - a.y();
        const auto squared = dx * dx + dy * dy;
        const auto t = squared > 0 ? std::clamp(((point.x() - a.x()) * dx + (point.y() - a.y()) * dy) / squared, 0.0, 1.0) : 0;
        best = std::min(best, drawing::distance(point, {a.x() + dx * t, a.y() + dy * t}));
    }
    return best;
}

FloatBox Curve::bounds() const {
    const auto &points = polyline();
    auto left = points.front().x(), top = points.front().y(), right = left, bottom = top;
    for (const auto &point : points) {
        left = std::min(left, point.x()); right = std::max(right, point.x());
        top = std::min(top, point.y()); bottom = std::max(bottom, point.y());
    }
    return {left, top, right - left, bottom - top};
}
}

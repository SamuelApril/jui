#include <jui.h>
#include <windows.h>
#include <cstdio>
#include <limits>

namespace jui {
namespace {

constexpr int64_t epoch = 11644473600000LL;
constexpr int64_t ticksPerMillisecond = 10000;
constexpr auto maxMilliseconds = std::numeric_limits<int64_t>::max() / ticksPerMillisecond - epoch;

int64_t toMilliseconds(const FILETIME &time) noexcept {
    const auto ticks = (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    return int64_t(ticks / ticksPerMillisecond) - epoch;
}

bool utcFields(int64_t milliseconds, SYSTEMTIME &fields) noexcept {
    if (milliseconds < -epoch || milliseconds > maxMilliseconds) return false;
    const auto ticks = uint64_t(milliseconds + epoch) * ticksPerMillisecond;
    const FILETIME time{DWORD(ticks), DWORD(ticks >> 32)};
    return FileTimeToSystemTime(&time, &fields) != FALSE;
}

std::optional<int64_t> toMilliseconds(const SYSTEMTIME &fields) noexcept {
    FILETIME time{};
    if (!SystemTimeToFileTime(&fields, &time)) return {};
    return toMilliseconds(time);
}

bool localFields(int64_t milliseconds, SYSTEMTIME &fields) noexcept {
    SYSTEMTIME utc{};
    return utcFields(milliseconds, utc) && SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &fields);
}

bool sameTime(const SYSTEMTIME &left, const SYSTEMTIME &right) noexcept {
    return left.wYear == right.wYear && left.wMonth == right.wMonth && left.wDay == right.wDay &&
        left.wHour == right.wHour && left.wMinute == right.wMinute && left.wSecond == right.wSecond &&
        left.wMilliseconds == right.wMilliseconds;
}

unsigned decimal(std::string_view digits) noexcept {
    unsigned value = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') return 10000;
        value = value * 10 + unsigned(digit - '0');
    }
    return value;
}

std::string utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const auto length = int(text.size());
    const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string value(size_t(size), '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, text.data(), length, value.data(), size, nullptr, nullptr)) return {};
    return value;
}

std::string localFormat(int64_t milliseconds, std::wstring_view pattern, bool date) {
    SYSTEMTIME local{};
    if (!localFields(milliseconds, local)) return {};
    const std::wstring format(pattern);
    const auto *custom = format.empty() ? nullptr : format.c_str();
    const auto measure = [&](wchar_t *buffer, int size) {
        return date ? GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, custom ? 0 : DATE_SHORTDATE,
                                      &local, custom, buffer, size, nullptr)
                    : GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, custom ? 0 : TIME_NOSECONDS, &local, custom, buffer, size);
    };
    const int length = measure(nullptr, 0);
    if (length <= 1) return {};
    std::wstring value(size_t(length), L'\0');
    const auto written = measure(value.data(), length);
    return written > 1 ? utf8(std::wstring_view(value).substr(0, size_t(written - 1))) : std::string{};
}

} // namespace

Time Time::now() noexcept {
    FILETIME time{};
    GetSystemTimePreciseAsFileTime(&time);
    return Time(toMilliseconds(time));
}

std::optional<Time::Calendar> Time::calendar(Zone zone) const noexcept {
    SYSTEMTIME fields{};
    int offset = 0;
    if (zone == Zone::local) {
        if (!localFields(milliseconds_, fields)) return {};
        const auto wallClock = toMilliseconds(fields);
        if (!wallClock) return {};
        offset = int((*wallClock - milliseconds_) / 60000);
    } else if (!utcFields(milliseconds_, fields)) {
        return {};
    }
    return Calendar{fields.wYear, fields.wMonth, fields.wDay, fields.wHour, fields.wMinute,
        fields.wSecond, fields.wMilliseconds, fields.wDayOfWeek, offset};
}

std::optional<Time> Time::fromCalendar(const Calendar &date, Zone zone) noexcept {
    if (date.year < 1601 || date.year > 30827 || date.month < 1 || date.month > 12 ||
        date.day < 1 || date.day > 31 || date.hour > 23 || date.minute > 59 ||
        date.second > 59 || date.millisecond > 999) return {};
    const SYSTEMTIME fields{WORD(date.year), WORD(date.month), 0, WORD(date.day), WORD(date.hour),
        WORD(date.minute), WORD(date.second), WORD(date.millisecond)};
    auto value = toMilliseconds(fields);
    SYSTEMTIME checked{};
    if (!value || !utcFields(*value, checked) || !sameTime(checked, fields)) return {};
    if (zone == Zone::local) {
        SYSTEMTIME utc{};
        if (!TzSpecificLocalTimeToSystemTimeEx(nullptr, &fields, &utc)) return {};
        value = toMilliseconds(utc);
        if (!value || !localFields(*value, checked) || !sameTime(checked, fields)) return {};
    }
    return Time(*value);
}

std::optional<Time> Time::parseIso8601(std::string_view text) noexcept {
    if (text.size() < 20 || text[4] != '-' || text[7] != '-' || (text[10] != 'T' && text[10] != 't') ||
        text[13] != ':' || text[16] != ':') return {};
    Calendar fields{decimal(text.substr(0, 4)), decimal(text.substr(5, 2)), decimal(text.substr(8, 2)),
                    decimal(text.substr(11, 2)), decimal(text.substr(14, 2)), decimal(text.substr(17, 2))};
    text.remove_prefix(19);
    if (text.front() == '.') {
        text.remove_prefix(1);
        const auto end = text.find_first_not_of("0123456789");
        if (end == 0 || end == text.npos) return {};
        const auto digits = std::min<size_t>(end, 3);
        fields.millisecond = decimal(text.substr(0, digits));
        if (digits == 1) fields.millisecond *= 100;
        if (digits == 2) fields.millisecond *= 10;
        text.remove_prefix(end);
    }
    const auto time = fromCalendar(fields);
    if (!time) return {};
    if (text == "Z" || text == "z") return time;
    if (text.size() != 6 || (text.front() != '+' && text.front() != '-') || text[3] != ':') return {};
    const auto hours = decimal(text.substr(1, 2));
    const auto minutes = decimal(text.substr(4, 2));
    if (hours > 23 || minutes > 59) return {};
    const auto delta = int64_t(hours * 60 + minutes) * 60000;
    const auto value = time->milliseconds() + (text.front() == '-' ? delta : -delta);
    return value >= -epoch ? std::optional<Time>(Time(value)) : std::nullopt;
}

std::string Time::iso8601(Zone zone, bool milliseconds) const {
    const auto fields = calendar(zone);
    if (!fields || fields->year > 9999) return {};
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02u",
        fields->year, fields->month, fields->day, fields->hour, fields->minute, fields->second);
    std::string result(buffer);
    if (milliseconds) {
        std::snprintf(buffer, sizeof(buffer), ".%03u", fields->millisecond);
        result += buffer;
    }
    if (zone == Zone::utc) return result + 'Z';
    const int offset = fields->offsetMinutes;
    const int absolute = offset < 0 ? -offset : offset;
    std::snprintf(buffer, sizeof(buffer), "%c%02d:%02d", offset < 0 ? '-' : '+', absolute / 60, absolute % 60);
    return result + buffer;
}

std::string Time::localDate(std::wstring_view format) const { return localFormat(milliseconds_, format, true); }
std::string Time::localClock(std::wstring_view format) const { return localFormat(milliseconds_, format, false); }

std::string Time::localText() const {
    const auto date = localDate();
    const auto clock = localClock();
    if (date.empty() || clock.empty()) return {};
    return date + ' ' + clock;
}

} // namespace jui

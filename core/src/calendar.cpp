#include "gb/calendar.h"

#include <array>
#include <format>

namespace gb {
namespace {
constexpr std::array<int, 12> kMonthDays{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
constexpr std::array<const char*, 12> kMonths{ "Morning Star", "Sun's Dawn", "First Seed", "Rain's Hand", "Second Seed", "Midyear",
                                               "Sun's Height", "Last Seed", "Hearthfire", "Frostfall", "Sun's Dusk", "Evening Star" };
constexpr std::array<const char*, 7> kWeekdays{ "Sundas", "Morndas", "Tirdas", "Middas", "Turdas", "Fredas", "Loredas" };

// 17 Last Seed 4E 201 is a Morndas in Skyrim's opening (the cart ride).
constexpr int kSkyrimStartYear = 201, kSkyrimStartMonth = 7, kSkyrimStartDay = 17, kSkyrimStartHour = 8;
constexpr int kSkyrimStartWeekday = 1;

int dayOfYear(int month, int day) {
    int d = day - 1;
    for (int m = 0; m < month; ++m) d += kMonthDays[static_cast<std::size_t>(m)];
    return d;
}

std::int64_t skyrimStartDayIndex() { return std::int64_t{ kSkyrimStartYear } * kDaysPerYear + dayOfYear(kSkyrimStartMonth, kSkyrimStartDay); }
}  // namespace

std::int64_t hourOf(int year, int month, int day, int hour) {
    return (std::int64_t{ year } * kDaysPerYear + dayOfYear(month, day)) * kHoursPerDay + hour;
}

Date dateOf(std::int64_t absHour) {
    Date d{};
    std::int64_t days = absHour / kHoursPerDay;
    d.hour = static_cast<int>(absHour % kHoursPerDay);
    d.year = static_cast<int>(days / kDaysPerYear);
    int doy = static_cast<int>(days % kDaysPerYear);
    d.month = 0;
    while (doy >= kMonthDays[static_cast<std::size_t>(d.month)]) {
        doy -= kMonthDays[static_cast<std::size_t>(d.month)];
        ++d.month;
    }
    d.day = doy + 1;
    const std::int64_t offset = days - skyrimStartDayIndex();
    d.weekday = static_cast<int>(((offset % 7) + 7 + kSkyrimStartWeekday) % 7);
    return d;
}

const char* monthName(int month) { return kMonths[static_cast<std::size_t>(month % 12)]; }
const char* weekdayName(int weekday) { return kWeekdays[static_cast<std::size_t>(weekday % 7)]; }

std::string formatDay(std::int64_t absHour) {
    const Date d = dateOf(absHour);
    const char* suffix = (d.day % 10 == 1 && d.day != 11) ? "st" : (d.day % 10 == 2 && d.day != 12) ? "nd" : (d.day % 10 == 3 && d.day != 13) ? "rd" : "th";
    return std::format("{}{} of {}, 4E {}", d.day, suffix, monthName(d.month), d.year);
}

std::string formatDate(std::int64_t absHour) { return std::format("{}, {}", weekdayName(dateOf(absHour).weekday), formatDay(absHour)); }

std::string lifeDate(int year, std::int64_t hour) { return hour > 0 ? formatDay(hour) : std::format("4E {}", year); }

std::int64_t fromSkyrimHours(double hoursPassed) {
    return hourOf(kSkyrimStartYear, kSkyrimStartMonth, kSkyrimStartDay, kSkyrimStartHour) + static_cast<std::int64_t>(hoursPassed);
}

}  // namespace gb

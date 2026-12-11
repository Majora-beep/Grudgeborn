#pragma once
#include <cstdint>
#include <string>

namespace gb {

// Tamrielic calendar. The world clock is absolute game hours counted from
// 4E 0, 1 Morning Star, midnight. Skyrim's own clock (GetHoursPassed) starts at
// 4E 201, 17 Last Seed, 8 AM; the plugin converts with fromSkyrimHours().
struct Date {
    int year;    // 4E
    int month;   // 0 = Morning Star .. 11 = Evening Star
    int day;     // 1-based
    int hour;    // 0..23
    int weekday; // 0 = Sundas .. 6 = Loredas
};

constexpr int kHoursPerDay = 24;
constexpr int kDaysPerYear = 365;

std::int64_t hourOf(int year, int month, int day, int hour);
Date dateOf(std::int64_t absHour);
std::string formatDate(std::int64_t absHour);         // "Tirdas, 17th of Last Seed, 4E 201"
std::string formatDay(std::int64_t absHour);          // "17th of Last Seed, 4E 201"
std::string lifeDate(int year, std::int64_t hour);    // a life story's date: formatDay(hour), or "4E 201" when only the year is known
const char* monthName(int month);
const char* weekdayName(int weekday);

// Skyrim's GetHoursPassed() is fractional hours since the new-game start.
std::int64_t fromSkyrimHours(double hoursPassed);

}  // namespace gb

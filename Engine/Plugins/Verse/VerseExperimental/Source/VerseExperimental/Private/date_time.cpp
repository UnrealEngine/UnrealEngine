// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "date_time.h"

#include "Misc/DateTime.h"
#include "Misc/Timespan.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseTimeSpan.h"
#include "VerseExperimental.date_parts.gen.ipp"
#include "VerseExperimental.day_of_week.gen.h"
#include "VerseExperimental.day_of_week.gen.ipp"
#include "VerseExperimental.month_of_year.gen.h"
#include "VerseExperimental.month_of_year.gen.ipp"
#include "VerseExperimental.time_of_day_parts.gen.ipp"
#include "VerseExperimental.VerseExperimental.gen.h"
#include "VerseExperimental.date_time.gen.ipp"

namespace verse
{
namespace VerseExperimental
{

Eday_of_week ConvertDayOfWeek(EDayOfWeek DayOfWeek)
{
	Eday_of_week Result = Eday_of_week::Monday;
	switch(DayOfWeek)
	{
		case EDayOfWeek::Monday:
			Result = Eday_of_week::Monday;
			break;
		case EDayOfWeek::Tuesday:
			Result = Eday_of_week::Tuesday;
			break;
		case EDayOfWeek::Wednesday:
			Result = Eday_of_week::Wednesday;
			break;
		case EDayOfWeek::Thursday:
			Result = Eday_of_week::Thursday;
			break;
		case EDayOfWeek::Friday:
			Result = Eday_of_week::Friday;
			break;
		case EDayOfWeek::Saturday:
			Result = Eday_of_week::Saturday;
			break;
		case EDayOfWeek::Sunday:
			Result = Eday_of_week::Sunday;
			break;
		default:
			checkf(false, TEXT("Invalid DayOfWeek"));
			break;
	}
	return Result;
}

Emonth_of_year ConvertMonthOfYear(EMonthOfYear MonthOfYear)
{
	Emonth_of_year Result = Emonth_of_year::January;
	switch(MonthOfYear)
	{
		case EMonthOfYear::January:
			Result = Emonth_of_year::January;
			break;
		case EMonthOfYear::February:
			Result = Emonth_of_year::February;
			break;
		case EMonthOfYear::March:
			Result = Emonth_of_year::March;
			break;
		case EMonthOfYear::April:
			Result = Emonth_of_year::April;
			break;
		case EMonthOfYear::May:
			Result = Emonth_of_year::May;
			break;
		case EMonthOfYear::June:
			Result = Emonth_of_year::June;
			break;
		case EMonthOfYear::July:
			Result = Emonth_of_year::July;
			break;
		case EMonthOfYear::August:
			Result = Emonth_of_year::August;
			break;
		case EMonthOfYear::September:
			Result = Emonth_of_year::September;
			break;
		case EMonthOfYear::October:
			Result = Emonth_of_year::October;
			break;
		case EMonthOfYear::November:
			Result = Emonth_of_year::November;
			break;
		case EMonthOfYear::December:
			Result = Emonth_of_year::December;
			break;
		default:
			checkf(false, TEXT("Invalid MonthOfYear"));
			break;
	}
	return Result;
}

void CreateDateTime(int64 Year, int64 Month, int64 Day, int64 Hour, int64 Minute, int64 Second, int64 Millisecond, TOptional<date_time>& Output)
{
	if (FDateTime::Validate(Year, Month, Day, Hour, Minute, Second, Millisecond))
	{
		FDateTime DateTime(Year, Month, Day, Hour, Minute, Second, Millisecond);
		date_time ResultVal;
		ResultVal.Ticks = DateTime.GetTicks();
		Output = ResultVal;
	}
}

int64 DaysInMonth(int64 Year, int64 Month)
{
	return FDateTime::DaysInMonth(Year, Month);
}

int64 DaysInYear(int64 Year)
{
	return FDateTime::DaysInYear(Year);
}

bool ValidateDateTime(int64 Year, int64 Month, int64 Day, int64 Hour, int64 Minute, int64 Second, int64 Millisecond)
{
	return FDateTime::Validate(Year, Month, Day, Hour, Minute, Second, Millisecond);
}

verse::string ToString(const date_time& Val)
{
	return FStringToVerseString(FDateTime(Val.Ticks).ToString());
}

verse::string ToIso8601(date_time Val)
{
	return FStringToVerseString(FDateTime(Val.Ticks).ToIso8601());
}

verse::string ToHttpDate(date_time Val)
{
	return FStringToVerseString(FDateTime(Val.Ticks).ToHttpDate());
}

void UtcNow(date_time& Output)
{
	Output.Ticks = FDateTime::UtcNow().GetTicks();
}

void GetDate(const date_time& Val, date_parts& Output)
{
	FDateTime DateTime(Val.Ticks);
	int32 Year;
	int32 Month;
	int32 Day;
	DateTime.GetDate(Year, Month, Day);
	Output.Year = Year;
	Output.Month = Month;
	Output.Day = Day;
}

void GetTimeOfDay(const date_time& Val, time_of_day_parts& Output)
{
	FTimespan Timespan = FDateTime(Val.Ticks).GetTimeOfDay();
	Output.Hours = Timespan.GetHours();
	Output.Minutes = Timespan.GetMinutes();
	Output.Seconds = Timespan.GetSeconds();
	Output.Milliseconds = Timespan.GetFractionMilli();
	Output.Microseconds = Timespan.GetFractionMicro();
	Output.Nanoseconds = Timespan.GetFractionNano();
}

int64 GetYear(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetYear();
}

int64 GetMonth(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetMonth();
}

int64 GetDay(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetDay();
}

int64 GetHours(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetTimeOfDay().GetHours();
}

int64 GetMinutes(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetTimeOfDay().GetMinutes();
}

int64 GetSeconds(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetTimeOfDay().GetSeconds();
}

int64 GetMilliseconds(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetTimeOfDay().GetFractionMilli();
}

int64 GetMicroseconds(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetTimeOfDay().GetFractionMicro();
}

int64 GetNanoseconds(const date_time& Val)
{
	return FDateTime(Val.Ticks).GetTimeOfDay().GetFractionNano();
}

Eday_of_week GetDayOfWeek(const date_time& Val)
{
	return ConvertDayOfWeek(FDateTime(Val.Ticks).GetDayOfWeek());
}

Emonth_of_year GetMonthOfYear(const date_time& Val)
{
	return ConvertMonthOfYear(FDateTime(Val.Ticks).GetMonthOfYear());
}

void PerformNativeAdd(const date_time& Left, const time_span& Right, date_time& Output)
{
	const FDateTime NativeDateTime(Left.Ticks);
	const FTimespan NativeTimeSpan(Right.Ticks);

	const FDateTime ResultVal = NativeDateTime + NativeTimeSpan;

	Output = {0}; // Default to something as obviously wrong as possible
	if ((ResultVal <= FDateTime::MaxValue()) && (ResultVal >= FDateTime::MinValue()))
	{
		date_time ResultDateTime;
		ResultDateTime.Ticks = ResultVal.GetTicks();
		Output = ResultDateTime;
	}
	else
	{
		RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_Overflow, "Adding the provided time_span and date_time objects would produce an invalid date_time value. Returning a null date_time instead.");
	}
}

void PerformNativeSubtract(const date_time& Left, const time_span& Right, date_time& Output)
{
	const FDateTime NativeDateTime(Left.Ticks);
	const FTimespan NativeTimeSpan(Right.Ticks);

	const FDateTime ResultVal = NativeDateTime - NativeTimeSpan;

	Output = {0}; // Default to something as obviously wrong as possible
	if ((ResultVal <= FDateTime::MaxValue()) && (ResultVal >= FDateTime::MinValue()))
	{
		date_time ResultDateTime;
		ResultDateTime.Ticks = ResultVal.GetTicks();
		Output = ResultDateTime;
	}
	else
	{
		RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_Underflow, "Subtracting the provided time_span and date_time objects would produce an invalid date_time value. Returning a null date_time instead.");
	}
}
}
}

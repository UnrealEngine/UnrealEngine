// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTimeSpan.h"

#include "date_time.h"
#include "Misc/DateTime.h"
#include "Misc/Timespan.h"
#include "VerseExperimentalLogging.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseExperimental.VerseExperimental.gen.h"
#include "VerseExperimental.time_span.gen.ipp"

namespace verse
{
namespace VerseExperimental
{
void CreateTimeSpan(int64 Days, int64 Hours, int64 Minutes, int64 Seconds, int64 Milliseconds, time_span& Output)
{
	int64 NanosecondsPart = Milliseconds * 1000 * 1000;
	FTimespan ResultVal(Days, Hours, Minutes, Seconds, NanosecondsPart);
	Output.Ticks = ResultVal.GetTicks();
}

verse::string ToString(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);
	return FStringToVerseString(Timespan.ToString());
}

int64 GetDays(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetDays();
}

int64 GetHours(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetHours();
}

int64 GetMinutes(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetMinutes();
}

int64 GetSeconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetSeconds();
}

int64 GetMilliseconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetFractionMilli();
}

int64 GetMicroseconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetFractionMicro();
}

int64 GetNanoseconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetFractionNano();
}

int64 GetTotalDays(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetTotalDays();
}

int64 GetTotalHours(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetTotalHours();
}

int64 GetTotalMinutes(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetTotalMinutes();
}

int64 GetTotalSeconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetTotalSeconds();
}

int64 GetTotalMilliseconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetTotalMilliseconds();
}

int64 GetTotalMicroseconds(const time_span& Val)
{
	FTimespan Timespan(Val.Ticks);

	return Timespan.GetTotalMicroseconds();
}

void PerformNativeAdd(const time_span& Left, const time_span& Right, time_span& Output)
{
	Output.Ticks = Left.Ticks + Right.Ticks;
}

void PerformNativeSubtract(const time_span& Left, const time_span& Right, time_span& Output)
{
	Output.Ticks = Left.Ticks - Right.Ticks;
}

void PerformNativeNegate(const time_span& Right, time_span& Output)
{
	Output.Ticks = -Right.Ticks;
}

void PerformNativeMultiply(const time_span& Left, double Right, time_span& Output)
{
	// TODO: FROM: matt.breindel -- We should consider how we really want to handle calculations generally that go out of range
	// This might be the easiest way to go out of bounds on a time_span, but it's certainly possible to do so using most of the other
	// operations, too.
	double RoundedProduct = FMath::RoundHalfFromZero(Left.Ticks * Right);
	if ((RoundedProduct > (double)INT64_MAX) || (RoundedProduct < (double)INT64_MIN))
	{
		// Setting to zero because that's most likely to be immediately detected as a bug in a script (vs. a super long time span). 
		RoundedProduct = 0.; 
		RAISE_VERSE_RUNTIME_ERROR(::Verse::ERuntimeDiagnostic::ErrRuntime_FloatingPointOverflow, "Overflowed `time_span` during multiplication.");
	}
	Output.Ticks = (int64)RoundedProduct;
}

void PerformNativeDivide(const time_span& Left, double Right, time_span& Output)
{
	double DividedResultAsFloat = Left.Ticks / Right;

	if (Right != 0.)
	{
		Output.Ticks = (int64)FMath::RoundHalfFromZero(DividedResultAsFloat);
	}
	else
	{
		RAISE_VERSE_RUNTIME_ERROR_CODE(::Verse::ERuntimeDiagnostic::ErrRuntime_DivisionByZero);
		if (DividedResultAsFloat > 0.)
		{
			Output.Ticks = ETimespan::MaxTicks;
		}
		else
		{
			Output.Ticks = -ETimespan::MaxTicks;
		}
	}
}

void PerformNativeSubtract(const date_time& Left, const date_time& Right, time_span& Output)
{
	const int64_t Result = (int64_t)((uint64_t)Left.Ticks - (uint64_t)Right.Ticks);
	Output.Ticks = Result;
}
}
}

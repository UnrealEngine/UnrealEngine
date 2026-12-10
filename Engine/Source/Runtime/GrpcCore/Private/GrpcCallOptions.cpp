// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcCallOptions.h"

namespace UE::Grpc
{
FString FGrpcCallOptions::FormatGrpcTimeout(const FTimespan& Deadline)
{
	// gRPC timeout grammar (from the gRPC HTTP/2 spec):
	//   Timeout      -> TimeoutValue TimeoutUnit
	//   TimeoutValue -> {1..8 digits}
	//   TimeoutUnit  -> Hour / Minute / Second / Millisecond / Microsecond / Nanosecond
	//                   ("H" / "M" / "S" / "m" / "u" / "n")
	// We pick the COARSEST unit whose integer value represents the duration exactly and fits in 8
	// digits. A negative or zero duration clamps to "0n" (immediate deadline).
	const int64 Ticks = Deadline.GetTicks(); // 1 tick = 100 nanoseconds
	if (Ticks <= 0)
	{
		return TEXT("0n");
	}

	// Candidate units expressed in ticks, coarsest first.
	struct FUnit
	{
		int64 TicksPerUnit;
		TCHAR Suffix;
	};

	static const FUnit Units[] =
	{
		{ ETimespan::TicksPerHour,        TEXT('H') },
		{ ETimespan::TicksPerMinute,      TEXT('M') },
		{ ETimespan::TicksPerSecond,      TEXT('S') },
		{ ETimespan::TicksPerMillisecond, TEXT('m') },
		{ ETimespan::TicksPerMicrosecond, TEXT('u') },
	};

	constexpr int64 MaxValue = 99999999; // 8 digits

	// At or past the largest encodable timeout (~11400 years, up to FTimespan::MaxValue): clamp. This also keeps
	// the arithmetic below far from int64 overflow.
	if (Ticks >= MaxValue * ETimespan::TicksPerHour)
	{
		return FString::Printf(TEXT("%lldH"), MaxValue);
	}

	for (const FUnit& Unit : Units)
	{
		// Exact division only — otherwise we would lose sub-unit precision and should try a finer unit.
		if ((Ticks % Unit.TicksPerUnit) == 0)
		{
			const int64 Value = Ticks / Unit.TicksPerUnit;
			if (Value >= 1 && Value <= MaxValue)
			{
				return FString::Printf(TEXT("%lld%c"), Value, Unit.Suffix);
			}
		}
	}

	// Finest unit: nanoseconds. One tick is 100ns, so this is always an exact integer.
	if (Ticks <= MaxValue / 100)
	{
		return FString::Printf(TEXT("%lldn"), Ticks * 100);
	}

	// Not exact in any unit within 8 digits: fall back to the FINEST unit that fits (least rounding, e.g.
	// 1/3 s -> "333334u", not "1H"), rounding up so we never report a SHORTER deadline than requested.
	for (int32 Index = UE_ARRAY_COUNT(Units) - 1; Index >= 0; --Index)
	{
		const FUnit& Unit = Units[Index];
		const int64 Value = Ticks / Unit.TicksPerUnit + ((Ticks % Unit.TicksPerUnit) != 0 ? 1 : 0); // ceil, no overflow
		if (Value >= 1 && Value <= MaxValue)
		{
			return FString::Printf(TEXT("%lld%c"), Value, Unit.Suffix);
		}
	}

	// Pathologically large (> ~11400 years): clamp to the maximum hours value.
	return FString::Printf(TEXT("%lldH"), MaxValue);
}
}

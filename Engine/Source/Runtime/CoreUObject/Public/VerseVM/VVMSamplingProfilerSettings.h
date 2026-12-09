// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace Verse
{
// The sampling intervals the Verse sampling profiler supports, in microseconds. Defined without the Verse VM too, for the
// tools that set the sampling of a remote target.
inline constexpr uint32 SamplingProfilerMinIntervalMicroseconds = 100;
inline constexpr uint32 SamplingProfilerMaxIntervalMicroseconds = 2'000;
inline constexpr uint32 SamplingProfilerDefaultIntervalMicroseconds = 1000;
} // namespace Verse

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

namespace Verse
{
/** How often the Verse sampling profiler requests a sample. */
struct FSamplingProfilerSettings
{
	/** Mean time between sample requests, before jitter. */
	uint32 IntervalMicroseconds = SamplingProfilerDefaultIntervalMicroseconds;

	/** Spin the end of each wait so requests land on their deadline, at the cost of CPU. */
	bool bPreciseTiming = false;

	bool operator==(const FSamplingProfilerSettings& Other) const = default;
};

/** The limits the Verse sampling profiler applies requested settings under. */
struct FSamplingProfilerLimits
{
	/** Shortest interval it uses, from verse.SamplingProfiler.MinIntervalUs, clamped to the supported range. */
	uint32 MinIntervalMicroseconds = SamplingProfilerMinIntervalMicroseconds;

	/** Whether it spins when asked for precise timing, from verse.SamplingProfiler.AllowPreciseTiming. */
	bool bAllowPreciseTiming = false;
};

/**
 * Requests the sampling profiler's interval and wait mode by setting verse.SamplingProfiler.IntervalUs and
 * verse.SamplingProfiler.PreciseTiming by code, so ini, hotfix and command line values no longer override them; a value
 * set from the console still does. Game thread only.
 */
COREUOBJECT_API void SetSamplingProfilerSettings(const FSamplingProfilerSettings& Settings);

/**
 * The settings the sampler applies: the requested interval clamped to verse.SamplingProfiler.MinIntervalUs and to the
 * supported range, and precise timing only while verse.SamplingProfiler.AllowPreciseTiming is on. Any thread.
 */
COREUOBJECT_API FSamplingProfilerSettings GetEffectiveSamplingProfilerSettings();

/** The limits GetEffectiveSamplingProfilerSettings applies. Any thread. */
COREUOBJECT_API FSamplingProfilerLimits GetSamplingProfilerLimits();
} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

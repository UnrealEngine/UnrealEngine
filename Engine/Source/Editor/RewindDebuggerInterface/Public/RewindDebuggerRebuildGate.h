// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "HAL/PlatformTime.h"
#include "IRewindDebugger.h"
#include "Misc/Attribute.h"

#define UE_API REWINDDEBUGGERINTERFACE_API

namespace RewindDebugger
{

/**
 * Minimum time between two rebuilds that run on a time budget rather than on demand:
 * the Tick track list refresh,
 * and the paint driven timeline rebuilds while the view range or the recording moves every frame.
 */
constexpr double TracksRefreshIntervalSeconds = 0.25;

/** How much of the track rebuild gating is active, driven by the RewindDebugger.TrackRebuildGating console variable. */
enum class ETrackRebuildGating : uint8
{
	/** Every ShouldRebuild call answers yes and the track list refreshes every frame. */
	Off = 0,
	/** Rebuild when a selected input moved, with no minimum interval. */
	Versions = 1,
	/** Rebuild when a selected input moved, at most once per interval. */
	VersionsAndInterval = 2,
};

/** @return the gating mode selected by RewindDebugger.TrackRebuildGating, for users ruling the gating out when tracks look stale. */
UE_API ETrackRebuildGating GetTrackRebuildGating();

/** @return TracksRefreshIntervalSeconds, or zero when the gating mode disables intervals, for refreshes paced from a timer rather than a gate. */
UE_API double GetTracksRefreshIntervalSeconds();

/**
 * Decides when a track rebuilds data derived from the Rewind Debugger inputs it selects.
 * The first call rebuilds.
 * Later calls rebuild when a selected input's version moved or the extra key changed, once the minimum interval elapsed.
 * Tracks that rebuild from the paint path use the interval to bound the cost
 * while data streams in, since a pending change is picked up by a later call.
 * Replaces per-track copies of the last seen scrub time, view range, trace range or update counter.
 */
class FRewindDebuggerRebuildGate
{
public:
	FRewindDebuggerRebuildGate() = default;

	explicit FRewindDebuggerRebuildGate(const ERewindDebuggerInputs InInputs, const double InMinIntervalSeconds = 0.0)
		: Inputs(InInputs)
		, MinIntervalSeconds(InMinIntervalSeconds)
	{
	}

	/**
	 * Same as the overload taking the debugger, against IRewindDebugger::Instance().
	 * @return false while there is no debugger instance,
	 * so a true return also guarantees the instance can be used for the rebuild.
	 */
	bool ShouldRebuild(const uint64 ExtraKey = 0)
	{
		const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
		return RewindDebugger != nullptr && ShouldRebuild(*RewindDebugger, ExtraKey);
	}

	/**
	 * @param ExtraKey Optional version owned by the caller, such as a trace provider update counter, compared alongside the selected inputs.
	 * @return true when the caller must rebuild now, in which case the current versions are recorded as seen.
	 */
	bool ShouldRebuild(const IRewindDebugger& RewindDebugger, const uint64 ExtraKey = 0)
	{
		const ETrackRebuildGating Gating = GetTrackRebuildGating();
		if (Gating == ETrackRebuildGating::Off)
		{
			return true;
		}

		const FRewindDebuggerInputVersions Versions = RewindDebugger.GetInputVersions();

		const bool bChanged = !bHasRebuilt
			|| bRetryPending
			|| ExtraKey != LastExtraKey
			|| (EnumHasAnyFlags(Inputs, ERewindDebuggerInputs::ScrubTime) && InputMoved(Versions.ScrubTime, LastVersions.ScrubTime))
			|| (EnumHasAnyFlags(Inputs, ERewindDebuggerInputs::ViewRange) && InputMoved(Versions.ViewRange, LastVersions.ViewRange))
			|| (EnumHasAnyFlags(Inputs, ERewindDebuggerInputs::RecordingData) && InputMoved(Versions.RecordingData, LastVersions.RecordingData));
		if (!bChanged)
		{
			return false;
		}

		// A retry counts as an attempt, so a getter that keeps failing is paced like a moving input.
		// LastAttemptTime is only meaningful while an interval applies, since it holds zero otherwise.
		const double Interval = Gating == ETrackRebuildGating::VersionsAndInterval ? MinIntervalSeconds : 0.0;
		const double Now = Interval > 0.0 ? FPlatformTime::Seconds() : 0.0;
		if (bHasRebuilt && Interval > 0.0 && Now - LastAttemptTime < Interval)
		{
			return false;
		}

		LastVersions = Versions;
		LastExtraKey = ExtraKey;
		LastAttemptTime = Now;
		bHasRebuilt = true;
		bRetryPending = false;
		return true;
	}

	/** Makes ShouldRebuild return true again once the minimum interval elapsed, for a rebuild that could not complete. */
	void Invalidate()
	{
		bRetryPending = true;
	}

private:
	/** A zero version means the implementation does not track that input, so it counts as moved on every call. */
	static bool InputMoved(const uint32 Version, const uint32 LastVersion)
	{
		return Version == 0 || Version != LastVersion;
	}

	ERewindDebuggerInputs Inputs = ERewindDebuggerInputs::All;
	double MinIntervalSeconds = 0.0;
	FRewindDebuggerInputVersions LastVersions;
	uint64 LastExtraKey = 0;
	double LastAttemptTime = 0.0;
	bool bHasRebuilt = false;
	bool bRetryPending = false;
};

/**
 * Slate attribute read through a rebuild gate.
 * A timeline widget owns one per data attribute, so a track binds a plain getter
 * and selects the inputs to gate on when it constructs the widget.
 * With no inputs selected the read is a plain attribute read,
 * which keeps widgets built without the arguments unchanged.
 */
template<typename T>
class TGatedAttribute
{
public:
	void Bind(const TAttribute<T>& InAttribute, const ERewindDebuggerInputs InInputs, const double InMinIntervalSeconds)
	{
		Attribute = InAttribute;
		bGated = InInputs != ERewindDebuggerInputs::None && InAttribute.IsBound();
		Gate = FRewindDebuggerRebuildGate(InInputs, InMinIntervalSeconds);
	}

	/**
	 * Runs the getter only when the gate opens and returns the last value it produced otherwise.
	 * A null result means the getter had nothing readable, which includes a cleared recording,
	 * so the value is dropped and the gate retries once its interval elapsed.
	 */
	T Get() const
	{
		if (!bGated)
		{
			return Attribute.Get();
		}

		if (Gate.ShouldRebuild())
		{
			Cached = Attribute.Get();
			if (!Cached)
			{
				Gate.Invalidate();
			}
		}
		return Cached;
	}

private:
	TAttribute<T> Attribute;
	bool bGated = false;
	mutable FRewindDebuggerRebuildGate Gate;
	mutable T Cached{};
};

} // namespace RewindDebugger

#undef UE_API

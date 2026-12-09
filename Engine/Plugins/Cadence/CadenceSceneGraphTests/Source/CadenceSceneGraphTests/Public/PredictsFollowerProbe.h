// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"
#include "Containers/Array.h"
#include "Math/Vector.h"

#include "Tests.predicts_follower_probe.gen.h"

/** One run of the follower probe's handler that had an entity to follow: its Cadence frame, whether that frame was a resimulation, and where the run read the followed entity. */
struct FPredictsFollowerRun
{
	uint64 Frame = 0;
	bool bResimulating = false;
	double DeltaTime = 0.0;
	FVector Read = FVector::ZeroVector;
};

namespace verse
{

/** The probe of the follower specs: its Verse handler reads a followed entity every run and can place its own entity above it. */
class predicts_follower_probe : public component
{
	PREDICTS_FOLLOWER_PROBE_BODY();

public:
	/** How far above the followed entity a placing probe puts its own, PredictedFollowUp in the Verse source. */
	static constexpr double FollowUp = 185.0;

	/** Every run of this instance's handler that read a followed entity, in order. */
	TArray<FPredictsFollowerRun> Runs;

	/** The read of the last forward run at Frame; false when no forward run read at that frame. */
	bool FindForwardRead(uint64 Frame, FVector& OutRead) const;

	void RecordRead(double Forward, double Left, double Up, double DeltaTime);
};

} // namespace verse

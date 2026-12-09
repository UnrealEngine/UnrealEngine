// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PredictsFollowerProbe.h"

#include "Cadence/CadenceSubsystem.h"
#include "Engine/World.h"
#include "WorldTickDriver.h"

#include "Tests.predicts_follower_probe.gen.ipp"

namespace verse
{

bool predicts_follower_probe::FindForwardRead(uint64 Frame, FVector& OutRead) const
{
	for (int32 Index = Runs.Num() - 1; Index >= 0; --Index)
	{
		if (!Runs[Index].bResimulating && Runs[Index].Frame == Frame)
		{
			OutRead = Runs[Index].Read;
			return true;
		}
	}
	return false;
}

void predicts_follower_probe::RecordRead(double Forward, double Left, double Up, double DeltaTime)
{
	const UWorld* World = GetWorld();
	const UCadenceSubsystem* Cadence = UCadenceSubsystem::GetActiveFor(World);
	FPredictsFollowerRun& Run = Runs.AddDefaulted_GetRef();
	Run.Frame = Cadence ? Cadence->GetCadenceFrameNumber() : UE::WorldTickDriver::GetSimulationFrame(World);
	Run.bResimulating = UE::WorldTickDriver::IsResimulatingFrame(World);
	Run.DeltaTime = DeltaTime;
	/** Verse's Left is the engine's -Y. */
	Run.Read = FVector(Forward, -Left, Up);
}

} // namespace verse

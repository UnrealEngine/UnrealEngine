// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

class UPlayCheckCameraDirectorSubsystem;

// The single owner of GNearClippingPlane across every play world. The near plane is one engine-wide value every
// client in the process renders with, so the staged shots of several players cannot each keep a prior value of
// their own: the second shot would record the first one's number as its "baseline" and hand that back. Here the
// first shot to set a near clip records the baseline, a later shot asking the same value joins, a later shot
// asking a different value is refused naming the player and value holding it, and the last release restores the
// baseline -- only while the global still holds what PlayCheck applied, so a third-party writer that changed it is
// never stomped.
// Owned by FPlayCheckModule; game thread only.
class FPlayCheckNearClipArbiter
{
public:
	// Two requests closer than this are the same near clip.
	static constexpr float SameValueTolerance = 0.001f;

	// Take the near clip plane at NearClip for Owner's shot, filmed by player PlayerNumber. SameCall is every
	// director one call sets this near clip on: holders among them move to the new value together. False, with
	// an error naming the player and value holding it, when a shot outside SameCall holds a different value;
	// nothing changes then.
	bool Acquire(const UPlayCheckCameraDirectorSubsystem& Owner, int32 PlayerNumber, float NearClip,
		TConstArrayView<const UPlayCheckCameraDirectorSubsystem*> SameCall, FString& OutError);

	// Owner's shot no longer needs the near clip plane. The last release restores the baseline.
	void Release(const UPlayCheckCameraDirectorSubsystem& Owner);

	// For module shutdown, after every play world is gone: ensures no holder is left, and if one is, drops them all
	// and restores the baseline as the last release would.
	void ReleaseAll();

	bool IsHeldBy(const UPlayCheckCameraDirectorSubsystem& Owner) const;

	// The value the global held before the first holder set it; meaningful while anyone holds it.
	float GetBaseline() const { return Baseline; }

	// The value PlayCheck last applied to the global; meaningful while anyone holds it.
	float GetApplied() const { return Applied; }

private:
	struct FHolder
	{
		TWeakObjectPtr<const UPlayCheckCameraDirectorSubsystem> Owner;
		int32 PlayerNumber = INDEX_NONE;
	};

	// Hands the global back to the baseline, only while it still holds what PlayCheck applied.
	void RestoreBaseline(const TCHAR* Reason);

	TArray<FHolder> Holders;
	float Baseline = 0.0f;
	float Applied = 0.0f;
};

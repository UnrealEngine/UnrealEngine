// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/DelegateCombinations.h"

#include "FXCommon.generated.h"

/**
 * Engine-side delegates that FX implementations (Cascade, etc.) hook to receive engine events
 * without forcing the Engine module to depend on those plugins.
 */
struct FEngineFXDelegates
{
	/** Broadcast each tick (under STAT macro) so FX systems can refresh particle memory stats. */
	DECLARE_MULTICAST_DELEGATE(FOnUpdateParticleMemoryStats);
	static ENGINE_API FOnUpdateParticleMemoryStats OnUpdateParticleMemoryStats;
};

UENUM()
enum class EPSCPoolMethod : uint8
{
	/**
	* PSC is will be created fresh and not allocated from the pool.
	*/
	None,

	/**
	* PSC is allocated from the pool and will be automatically released back to it.
	* User need not handle this any more that other PSCs but interaction with the PSC after the tick it's spawned in are unsafe.
	* This method is useful for one-shot fx that you don't need to keep a reference to and can fire and forget.
	*/
	AutoRelease,

	/**
	* PSC is allocated from the pool but will NOT be automatically released back to it. User has ownership of the PSC and must call ReleaseToPool when finished with it otherwise the PSC will leak.
	* Interaction with the PSC after it has been released are unsafe.
	* This method is useful for persistent FX that you need to modify parameters upon etc over it's lifetime.
	*/
	ManualRelease,


	/**
	Special entry allowing manual release PSCs to be manually released but wait until completion to be returned to the pool.
	*/
	ManualRelease_OnComplete UMETA(Hidden),

	/**
	Special entry that marks a PSC as having been returned to the pool. All PSCs currently in the pool are marked this way.
	*/
	FreeInPool UMETA(Hidden),
};

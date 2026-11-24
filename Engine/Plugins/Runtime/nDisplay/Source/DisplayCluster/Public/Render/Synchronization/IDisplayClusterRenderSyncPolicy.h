// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIFwd.h"

#include "Misc/FrameRate.h"


/**
 * Public render synchronization policy interface
 */
class IDisplayClusterRenderSyncPolicy
{
public:
	virtual ~IDisplayClusterRenderSyncPolicy() = default;

public:
	/**
	* Perform any non-constructor initialization if needed
	*
	* @return - true if initialized successfully
	*/
	virtual bool Initialize()
	{
		return true;
	}

	/**
	 * Returns the name of the sync policy
	 */
	virtual FName GetName() const = 0;

	/**
	* Synchronizes rendering threads in a cluster (optionally presents a frame)
	*
	* @param InOutSyncInterval - Sync interval (VSync)
	*
	* @return - true if we a caller needs to present frame by its own
	*/
	virtual bool SynchronizeClusterRendering(FRHIViewport* ViewportRHI, int32& InOutSyncInterval) = 0;

	/**
	 * Returns true if policy instance support "WaitForVBlank" feature that is
	 * used on the higher levels
	 */
	virtual bool IsWaitForVBlankFeatureSupported()
	{
		return false;
	}

	/**
	 * Wait unless the next V-blank occurs. This function may be called after
	 * IsWaitForVBlankFeatureSupported returned true. Otherwise it will never be called.
	*
	* @return - true if v-blank awaiting was successfull
	 */
	virtual bool WaitForVBlank(FRHIViewport* Viewport)
	{
		return false;
	}

	/**
	 * Whether the sync policy implementation can provide the target frame rate
	 * 
	 * @return true if can detect and provide the synchronization frame rate; otherwise false
	 */
	virtual bool CanProvideSyncFrameRate() const
	{
		return false;
	}

	/**
	 * Retrieves the synchronization frame rate
	 *
	 * @return Current synchronization frame rate
	 */
	virtual TOptional<FFrameRate> GetSyncFrameRate() const
	{
		return { };
	}

	/**
	 * Retrieves the NVIDIA present barrier frame statistics (counters since the barrier was joined). Game thread. The
	 * statistics are read on the RHI thread at each present once they have been requested, so the first call usually
	 * returns false and later calls return the counters of the last frame presented.
	 *
	 * @return true if the policy uses a joined present barrier and statistics were read; otherwise false
	 */
	virtual bool GetPresentBarrierStats(int64& OutPresentCount, int64& OutPresentInSyncCount, int64& OutFlipInSyncCount, int64& OutRefreshCount) const
	{
		return false;
	}
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Render/Synchronization/IDisplayClusterRenderSyncPolicy.h"

namespace UE::nDisplay::TimeManagement
{
	struct FDCFrameRateDetectionInfo;
}


/**
 * Base synchronization policy
 */
class FDisplayClusterRenderSyncPolicyBase
	: public IDisplayClusterRenderSyncPolicy
{
public:
	FDisplayClusterRenderSyncPolicyBase(const TMap<FString, FString>& InParameters)
		: Parameters(InParameters)
	{ }

	virtual ~FDisplayClusterRenderSyncPolicyBase();

public:
	//~ Begin IDisplayClusterRenderSyncPolicy interface

	/** Non-constructor initialization */
	virtual bool Initialize() override;

	/** VBlank related functions */
	virtual bool IsWaitForVBlankFeatureSupported() override;
	virtual bool WaitForVBlank(FRHIViewport* ViewportRHI) override;

	//~ End IDisplayClusterRenderSyncPolicy interface

public:
	/** Performs Ethernet barrier synchronization with other nodes in the cluster */
	void SyncOnBarrier();

	/** Returns policy configuration parameters */
	const TMap<FString, FString>& GetParameters() const
	{
		return Parameters;
	}

protected:

	/** Initializes the frame rate detection pipeline */
	void InitializeFrameRateProvider();

	/** Releases the frame rate detection pipeline */
	void ReleaseFrameRateProvider();

protected:

	/** Wait for frame rendering completion using a GPU fence */
	virtual void WaitForFrameCompletion(FRHIViewport* ViewportRHI);

	/** Get maximum frame latency */
	bool GetMaximumFrameLatency(FRHIViewport* ViewportRHI, uint32& OutMaximumFrameLatency);

	/** Set maximum frame latency */
	bool SetMaximumFrameLatency(FRHIViewport* ViewportRHI, uint32 MaximumFrameLatency);

private:

	/** Handles requests to detect the synchronization frame rate */
	void OnFrameRateRequested(struct UE::nDisplay::TimeManagement::FDCFrameRateDetectionInfo& FrameRateInfo);

private:

	/** Sync policy configuration parameters */
	TMap<FString, FString> Parameters;

	/** Whether frame rate detection delegate is set */
	bool bProvidesSyncFrameRate = false;
};

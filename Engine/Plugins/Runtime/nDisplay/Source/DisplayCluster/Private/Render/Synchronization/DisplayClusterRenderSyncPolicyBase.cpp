// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/Synchronization/DisplayClusterRenderSyncPolicyBase.h"

#include "Cluster/IPDisplayClusterClusterManager.h"
#include "Cluster/Controller/IDisplayClusterClusterNodeController.h"
#include "Cluster/NetAPI/DisplayClusterNetApiFacade.h"
#include "Components/Viewport.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/DisplayClusterGlobals.h"
#include "Misc/DisplayClusterLog.h"
#include "Misc/FrameRate.h"
#include "Render/Synchronization/DisplayClusterRenderSyncHelper.h"
#include "TimeManagement/IDisplayClusterTimeManagementFacade.h"

#include "IDisplayClusterTimeManagementModule.h"
#include "RHI.h"
#include "RHIResources.h"


FDisplayClusterRenderSyncPolicyBase::~FDisplayClusterRenderSyncPolicyBase()
{
	ReleaseFrameRateProvider();
}

bool FDisplayClusterRenderSyncPolicyBase::Initialize()
{
	InitializeFrameRateProvider();

	return true;
}

void FDisplayClusterRenderSyncPolicyBase::SyncOnBarrier()
{
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(nDisplay SyncOnBarrier);
		GDisplayCluster->GetPrivateClusterMgr()->GetNetApi().GetRenderSyncAPI()->SynchronizeOnBarrier();
	}
}

void FDisplayClusterRenderSyncPolicyBase::InitializeFrameRateProvider()
{
	// Can this instance provide sync frame rate?
	const bool bCanProvideFrameRate = CanProvideSyncFrameRate();
	if (!bCanProvideFrameRate)
	{
		return;
	}

	// Configure frame rate reporting pipeline
	{
		using namespace UE::nDisplay::TimeManagement;

		// Make sure the time management module is up and running
		if (!IDisplayClusterTimeManagementModule::IsAvailable())
		{
			return;
		}

		// Set up frame rate detection delegate
		IDisplayClusterTimeManagementFacade& DTCMFacade = IDisplayClusterTimeManagementModule::Get().GetTimeManagementFacade();
		DTCMFacade.GetFrameRateDetectionDelegate(EFrameRateDetectorType::GPU).BindRaw(this, &FDisplayClusterRenderSyncPolicyBase::OnFrameRateRequested);
		bProvidesSyncFrameRate = true;
	}
}

void FDisplayClusterRenderSyncPolicyBase::ReleaseFrameRateProvider()
{
	// Reset the frame rate detection delegate if it was bound during initialization.
	if (bProvidesSyncFrameRate)
	{
		using namespace UE::nDisplay::TimeManagement;

		// Make sure the time management module is up and running
		if (!IDisplayClusterTimeManagementModule::IsAvailable())
		{
			return;
		}

		// Unbind the delegate, unless a newer policy instance has bound it since
		IDisplayClusterTimeManagementFacade& DTCMFacade = IDisplayClusterTimeManagementModule::Get().GetTimeManagementFacade();
		FFrameRateDetectionDelegate& Delegate = DTCMFacade.GetFrameRateDetectionDelegate(EFrameRateDetectorType::GPU);
		if (Delegate.IsBoundToObject(this))
		{
			Delegate.Unbind();
		}

		bProvidesSyncFrameRate = false;
	}
}

void FDisplayClusterRenderSyncPolicyBase::WaitForFrameCompletion(FRHIViewport* ViewportRHI)
{
	ViewportRHI->IssueFrameEvent();
	ViewportRHI->WaitForFrameEventCompletion();
}

bool FDisplayClusterRenderSyncPolicyBase::GetMaximumFrameLatency(FRHIViewport* ViewportRHI, uint32& OutMaximumFrameLatency)
{
	return FDisplayClusterRenderSyncHelper::Get().GetMaximumFrameLatency(ViewportRHI, OutMaximumFrameLatency);
}

bool FDisplayClusterRenderSyncPolicyBase::SetMaximumFrameLatency(FRHIViewport* ViewportRHI, uint32 MaximumFrameLatency)
{
	return FDisplayClusterRenderSyncHelper::Get().SetMaximumFrameLatency(ViewportRHI, MaximumFrameLatency);
}

bool FDisplayClusterRenderSyncPolicyBase::IsWaitForVBlankFeatureSupported()
{
	return FDisplayClusterRenderSyncHelper::Get().IsWaitForVBlankSupported();
}

bool FDisplayClusterRenderSyncPolicyBase::WaitForVBlank(FRHIViewport* ViewportRHI)
{
	return FDisplayClusterRenderSyncHelper::Get().WaitForVBlank(ViewportRHI);
}

void FDisplayClusterRenderSyncPolicyBase::OnFrameRateRequested(UE::nDisplay::TimeManagement::FDCFrameRateDetectionInfo& FrameRateInfo)
{
	// Make sure the data can be grabbed
	if (!CanProvideSyncFrameRate())
	{
		FrameRateInfo.FrameRate.Reset();
		return;
	}

	// Try to gather the frame rate
	FrameRateInfo.FrameRate = GetSyncFrameRate();
}

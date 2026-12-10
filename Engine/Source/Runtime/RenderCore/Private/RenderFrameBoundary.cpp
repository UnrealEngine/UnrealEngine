// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderFrameBoundary.h"

#include "CoreGlobals.h"
#include "CustomResourcePool.h"
#include "Math/Color.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "PresentViewport.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "RenderGraphBuilder.h"
#include "RenderTargetPool.h"
#include "RHIBreadcrumbs.h"
#include "RHICommandList.h"
#include "Stats/Stats.h"
#include "Stats/ThreadIdleStats.h"

namespace UE::RenderCore
{

#if WITH_RHI_BREADCRUMBS
static TOptional<FRHIBreadcrumbEventManual> GRHIFrameBreadcrumb;
#endif

void BeginFrameRenderThread(FRHICommandListImmediate& RHICmdList, uint64 CurrentFrameCounter)
{
	if ( !FApp::CanEverRender() )
	{
		GFrameNumberRenderThread++;
		return;
	}

	TRACE_BEGIN_FRAME(TraceFrameType_Rendering);
	GFrameNumberRenderThread++;

#if WITH_RHI_BREADCRUMBS
#if CSV_PROFILER
	if (FCsvProfiler::Get()->IsCapturing_Renderthread())
	{
		GRHIFrameBreadcrumb.Emplace(RHICmdList, RHI_BREADCRUMB_DESC_FORWARD_VALUES(TEXT("Frame"), TEXT("Frame %d (CsvFrame %d)"), RHI_GPU_STAT_ARGS_NONE)(
			  RHI_BREADCRUMB_FIELD("Frame Number", CurrentFrameCounter)
			, RHI_BREADCRUMB_FIELD("Csv Frame Number", FCsvProfiler::Get()->GetCaptureFrameNumberRT())
		));
	}
	else
#endif // CSV_PROFILER
	{
		GRHIFrameBreadcrumb.Emplace(RHICmdList, RHI_BREADCRUMB_DESC_FORWARD_VALUES(TEXT("Frame"), TEXT("Frame %d"), RHI_GPU_STAT_ARGS_NONE)(
			RHI_BREADCRUMB_FIELD("Frame Number", CurrentFrameCounter)
		));
	}
#endif // WITH_RHI_BREADCRUMBS

	{
		SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnBeginFrameRT", FColor::Cyan);
		FCoreDelegates::OnBeginFrameRT.Broadcast();
	}

	RHICmdList.EnqueueLambda([CurrentFrameCounter](FRHICommandListImmediate& InRHICmdList)
	{
		SetRenderSubmitLatencyMarkerStart(CurrentFrameCounter);
	});

#if CSV_PROFILER_STATS
	FCsvProfiler::BeginExclusiveStat("RenderThreadOther");
#endif

	// Waits after this point but before BeginRenderingViewFamilies are not on the RT critical path (since we're waiting for the GT)
	UE::Stats::FThreadIdleStats::EndCriticalPath();
}

void EndFrameRenderThread(FRHICommandListImmediate& RHICmdList, uint64 CurrentFrameCounter)
{
	TickResourcePools(RHICmdList);

	if ( !FApp::CanEverRender() )
	{
		RHICmdList.EndFrame();
		return;
	}

#if CSV_PROFILER_STATS
	FCsvProfiler::EndExclusiveStat("RenderThreadOther");
#endif

	RHICmdList.EnqueueLambda([CurrentFrameCounter](FRHICommandListImmediate& InRHICmdList)
	{
		SetRenderSubmitLatencyMarkerEnd(CurrentFrameCounter);
	});

	{
		SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnEndFrameRT", FColor::Cyan);
		FCoreDelegates::OnEndFrameRT.Broadcast();
	}

#if WITH_RHI_BREADCRUMBS
	GRHIFrameBreadcrumb->End(RHICmdList);
	GRHIFrameBreadcrumb.Reset();
#endif

	RHICmdList.EndFrame();

	TRACE_END_FRAME(TraceFrameType_Rendering);
}

void TickResourcePools(FRHICommandListImmediate& RHICmdList)
{
	GRenderTargetPool.TickPoolElements();
	FRDGBuilder::TickPoolElements();
	ICustomResourcePool::TickPoolElements(RHICmdList);
}

}

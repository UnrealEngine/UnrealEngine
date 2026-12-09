// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GridSampleGrassView.h"

#include "SceneView.h"

namespace
{
	// A closed viewport or a player who left frees its grass after this many frames without drawing.
	constexpr uint64 ViewEvictFrames = 300;
}

FGridSampleGrassView::~FGridSampleGrassView()
{
	for (FGridSampleGrassVertexFactory& VertexFactory : VertexFactories)
	{
		VertexFactory.ReleaseResource();
	}
	InstanceBufferWrapper.ReleaseResource();
}

FGridSampleGrassView& FGridSampleGrassViews::FindOrAdd(const FSceneView& View, uint64 FrameNumber)
{
	// Each viewport and split screen player keeps a view state. Views without one all get key 0.
	const uint32 Key = View.GetViewKey();
	for (auto It = Views.CreateIterator(); It; ++It)
	{
		const uint64 LastFrame = It->Value->LastUpdateFrame;
		if (It->Key != Key && LastFrame != MAX_uint64 && FrameNumber > LastFrame + ViewEvictFrames)
		{
			It.RemoveCurrent();
		}
	}

	TUniquePtr<FGridSampleGrassView>& GrassView = Views.FindOrAdd(Key);
	if (!GrassView.IsValid())
	{
		GrassView = MakeUnique<FGridSampleGrassView>();
	}
	if (FirstViewFrame != FrameNumber)
	{
		FirstViewFrame = FrameNumber;
		FirstView = GrassView.Get();
	}
	return *GrassView;
}

const FGridSampleGrassView* FGridSampleGrassViews::FindForDraw(const FSceneView& View) const
{
	const TUniquePtr<FGridSampleGrassView>* Own = Views.Find(View.GetViewKey());
	// Out of reach, draw nothing. Not stale instances, and not another view's grass.
	const FGridSampleGrassView* GrassView = (Own && ((*Own)->InstancePooled.IsValid() || (*Own)->bOutOfReach)) ? Own->Get() : FirstView;
	return (GrassView && !GrassView->bOutOfReach) ? GrassView : nullptr;
}

void FGridSampleGrassViews::Release()
{
	Views.Empty();
	FirstView = nullptr;
}

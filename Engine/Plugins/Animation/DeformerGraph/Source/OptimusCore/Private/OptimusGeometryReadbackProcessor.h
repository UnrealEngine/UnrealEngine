// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ComputeFramework/ComputeDataProvider.h"
#include "Engine/SkeletalMesh.h"
#include "Containers/MpscQueue.h"
#include "Animation/MeshDeformerGeometryReadback.h"

#if WITH_EDITORONLY_DATA
class FOptimusGeometryReadbackProcessor
{
public:

	struct FBufferReadback
	{
		bool bShouldReadback = false;
		TArray<uint8> ReadbackData;
		FComputeDataProviderRenderProxy::FReadbackCallback OnReadbackCompleted_RenderThread;
	};
	
	struct FGeometryReadback
	{
		uint64 FrameNumber = 0;
		TArray<TUniquePtr<FMeshDeformerGeometryReadbackRequest>> GeometryReadbackRequests;

		TWeakObjectPtr<USkeletalMesh> SkeletalMesh;
		int32 LodIndex = 0;
		
		FBufferReadback Position;
		FBufferReadback Tangent;
		FBufferReadback Color;
	};

	static FOptimusGeometryReadbackProcessor& Get();
	void Add(TSharedPtr<FGeometryReadback>);
	void ProcessCompletedGeometryReadback_RenderThread();

private:
	
	// All data provider shares the same processor singleton
	TMpscQueue<TSharedPtr<FGeometryReadback>> GeometryReadbacks;
	FGraphEventRef LastReadbackProcessingTask_RenderThread;	
};
#endif

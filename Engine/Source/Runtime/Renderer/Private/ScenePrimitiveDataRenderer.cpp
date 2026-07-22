// Copyright Epic Games, Inc. All Rights Reserved.

#include "ScenePrimitiveDataRenderer.h"
#include "InstanceDataSceneProxy.h"

FScenePrimitiveDataRenderer::FScenePrimitiveDataRenderer(SceneData::FDependencyManager& InDependencyManager)
	: FScenePrimitiveDataEngine(InDependencyManager)
	, GPUSceneDirty(*this)
	, PrimitiveBounds(*this)
	, PendingAddStaticMeshes(*this)
	, PendingAddToScene(*this)
	, InstanceData(*this)
{
}

const FInstanceSceneDataBuffers* FPrimitiveInstanceData::GetDataBuffers() const
{
	if (BuffersInternal == nullptr)
	{
		return nullptr;
	}

	if (UpdateTaskInfo)
	{
		UpdateTaskInfo->WaitForUpdateCompletion();
	}

	return BuffersInternal;

}

FInstanceDataBufferHeader FPrimitiveInstanceData::GetHeader() const
{
	if (BuffersInternal == nullptr)
	{
		return FInstanceDataBufferHeader::SinglePrimitiveHeader;
	}

	if (UpdateTaskInfo)
	{
		return UpdateTaskInfo->GetHeader();
	}

	return BuffersInternal->GetHeader();
}

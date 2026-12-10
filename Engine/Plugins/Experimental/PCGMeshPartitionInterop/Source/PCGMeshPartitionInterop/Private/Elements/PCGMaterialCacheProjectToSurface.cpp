// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheProjectToSurface.h"

#include "Elements/PCGMaterialCacheGPU.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheProjectToSurface)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheProjectToSurfaceElement"

UE::MeshPartition::UPCGMaterialCacheProjectToSurfaceSettings::UPCGMaterialCacheProjectToSurfaceSettings()
{
	bExecuteOnGPU = true;
}

#if WITH_EDITOR
FText UE::MeshPartition::UPCGMaterialCacheProjectToSurfaceSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Material Cache Project To Surface");
}

FText UE::MeshPartition::UPCGMaterialCacheProjectToSurfaceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Projects each point on the GPU onto the nearest cached surface through the section fields, writing the projected position, its cache UV and section index. Pages must be resident, pair with Material Cache Residency.");
}

void UE::MeshPartition::UPCGMaterialCacheProjectToSurfaceSettings::CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const
{
	CreatePCGMaterialCacheGPUKernel(InOutContext, InObjectOuter, this, InNode, OutKernels, OutEdges);
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheProjectToSurfaceSettings::InputPinProperties() const
{
	return GetPCGMaterialCacheGPUInputPinProperties();
}

FPCGElementPtr UE::MeshPartition::UPCGMaterialCacheProjectToSurfaceSettings::CreateElement() const
{
	return MakeShared<FPCGMaterialCacheGPUOnlyElement>();
}

#undef LOCTEXT_NAMESPACE

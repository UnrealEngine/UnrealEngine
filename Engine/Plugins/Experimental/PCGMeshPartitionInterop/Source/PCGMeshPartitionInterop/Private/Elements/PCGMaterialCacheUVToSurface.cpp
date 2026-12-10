// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheUVToSurface.h"

#include "Elements/PCGMaterialCacheCommon.h"
#include "Elements/PCGMaterialCacheGPU.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheUVToSurface)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheUVToSurfaceElement"

UE::MeshPartition::UPCGMaterialCacheUVToSurfaceSettings::UPCGMaterialCacheUVToSurfaceSettings()
{
	bExecuteOnGPU = true;

	UVAttribute.SetAttributeName(PCGMaterialCacheConstants::UVAttribute);
	SectionIndexAttribute.SetAttributeName(PCGMaterialCacheConstants::SectionIndexAttribute);
}

#if WITH_EDITOR
FText UE::MeshPartition::UPCGMaterialCacheUVToSurfaceSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Material Cache UV To Surface");
}

FText UE::MeshPartition::UPCGMaterialCacheUVToSurfaceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Places each point on the GPU where its section's field maps to its UV, solving from the Material Cache Footprint Seeds seeds or else from the point itself, and removes points that do not land. Pages must be resident, pair with Material Cache Residency.");
}

void UE::MeshPartition::UPCGMaterialCacheUVToSurfaceSettings::CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const
{
	CreatePCGMaterialCacheGPUKernel(InOutContext, InObjectOuter, this, InNode, OutKernels, OutEdges);
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheUVToSurfaceSettings::InputPinProperties() const
{
	return GetPCGMaterialCacheGPUInputPinProperties();
}

FPCGElementPtr UE::MeshPartition::UPCGMaterialCacheUVToSurfaceSettings::CreateElement() const
{
	return MakeShared<FPCGMaterialCacheGPUOnlyElement>();
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheSampler.h"

#include "Elements/PCGMaterialCacheCommon.h"
#include "Elements/PCGMaterialCacheGPU.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheSampler)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheSamplerElement"

UE::MeshPartition::UPCGMaterialCacheSamplerSettings::UPCGMaterialCacheSamplerSettings()
{
	bExecuteOnGPU = true;

	UVAttribute.SetAttributeName(PCGMaterialCacheConstants::UVAttribute);
	SectionIndexAttribute.SetAttributeName(PCGMaterialCacheConstants::SectionIndexAttribute);
}

#if WITH_EDITOR
FText UE::MeshPartition::UPCGMaterialCacheSamplerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Material Cache Sampler");
}

FText UE::MeshPartition::UPCGMaterialCacheSamplerSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Samples the material cache on the GPU at each point's UV, in the section given by its section index, and writes the tag's attributes to the points. Pages must be resident, pair with Material Cache Residency.");
}

void UE::MeshPartition::UPCGMaterialCacheSamplerSettings::CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const
{
	CreatePCGMaterialCacheGPUKernel(InOutContext, InObjectOuter, this, InNode, OutKernels, OutEdges);
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheSamplerSettings::InputPinProperties() const
{
	return GetPCGMaterialCacheGPUInputPinProperties();
}

FPCGElementPtr UE::MeshPartition::UPCGMaterialCacheSamplerSettings::CreateElement() const
{
	return MakeShared<FPCGMaterialCacheGPUOnlyElement>();
}

#undef LOCTEXT_NAMESPACE

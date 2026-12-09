// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OptimusSkinnedMeshComponentSource.h"

#include "Components/ComponentInterfaces.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OptimusSkinnedMeshComponentSource)


#define LOCTEXT_NAMESPACE "OptimusSkinnedMeshComponentSource"


FName UOptimusSkinnedMeshComponentSource::Domains::Vertex("Vertex");
FName UOptimusSkinnedMeshComponentSource::Domains::Triangle("Triangle");
FName UOptimusSkinnedMeshComponentSource::Domains::DuplicateVertex("DuplicateVertex");


FText UOptimusSkinnedMeshComponentSource::GetDisplayName() const
{
	return LOCTEXT("SkinnedMeshComponent", "Skinned Mesh Component");
}

TSubclassOf<UActorComponent> UOptimusSkinnedMeshComponentSource::GetComponentClass() const
{
	return USkinnedMeshComponent::StaticClass();
}


TArray<FName> UOptimusSkinnedMeshComponentSource::GetExecutionDomains() const
{
	return {Domains::Vertex, Domains::Triangle};
}

int32 UOptimusSkinnedMeshComponentSource::GetLodIndex(const UActorComponent* InComponent) const
{
	return GetLodIndexForObject(InComponent);
}

uint32 UOptimusSkinnedMeshComponentSource::GetDefaultNumInvocations(const UActorComponent* InComponent,
                                                                    int32 InLod) const
{
	return GetDefaultNumInvocationsForObject(InComponent, InLod);
}

bool UOptimusSkinnedMeshComponentSource::GetComponentElementCountsForExecutionDomain(
	FName InDomainName,
	const UActorComponent* InComponent,
	int32 InLodIndex,
	TArray<int32>& OutInvocationElementCounts
	) const
{
	return GetElementCountsForExecutionDomainForObject(InDomainName, InComponent, InLodIndex, OutInvocationElementCounts);
}

namespace UE::OptimusCore::Private
{
	// Actor skinned mesh components and any other registered host (for example a Scene Graph mesh) resolve this way.
	static const ISkinnedMeshComponent* FindSkinnedMeshInterface(const UObject* InObject)
	{
		return InObject ? TComponentInterfaceProvider<ISkinnedMeshComponent>::Provides(const_cast<UObject*>(InObject)) : nullptr;
	}
}

bool UOptimusSkinnedMeshComponentSource::IsCompatibleBindingObject(const UObject* InObject) const
{
	// Actor components keep the class rule, so a component of another class fails exactly as before even if it
	// resolves the interface. The interface rule is only for hosts that are not actor components.
	if (!InObject || InObject->IsA(UActorComponent::StaticClass()))
	{
		return Super::IsCompatibleBindingObject(InObject);
	}
	return UE::OptimusCore::Private::FindSkinnedMeshInterface(InObject) != nullptr;
}

int32 UOptimusSkinnedMeshComponentSource::GetLodIndexForObject(const UObject* InObject) const
{
	const ISkinnedMeshComponent* SkinnedMesh = UE::OptimusCore::Private::FindSkinnedMeshInterface(InObject);
	if (!SkinnedMesh)
	{
		return 0;
	}

	const int32 RenderLODIndex = SkinnedMesh->GetRenderLODIndex();
	return RenderLODIndex != INDEX_NONE ? RenderLODIndex : SkinnedMesh->GetPredictedLODLevel();
}

uint32 UOptimusSkinnedMeshComponentSource::GetDefaultNumInvocationsForObject(const UObject* InObject, int32 InLod) const
{
	const ISkinnedMeshComponent* SkinnedMesh = UE::OptimusCore::Private::FindSkinnedMeshInterface(InObject);
	const FSkeletalMeshObject* SkeletalMeshObject = SkinnedMesh ? SkinnedMesh->GetMeshObject() : nullptr;
	if (!SkeletalMeshObject)
	{
		return 0;
	}

	// The predicted LOD of a host that does not report its render LOD is not clamped to the LODs its mesh object holds.
	FSkeletalMeshRenderData const& SkeletalMeshRenderData = SkeletalMeshObject->GetSkeletalMeshRenderData();
	if (!SkeletalMeshRenderData.LODRenderData.IsValidIndex(InLod))
	{
		return 0;
	}

	return SkeletalMeshRenderData.LODRenderData[InLod].RenderSections.Num();
}

bool UOptimusSkinnedMeshComponentSource::GetElementCountsForExecutionDomainForObject(
	FName InDomainName,
	const UObject* InObject,
	int32 InLodIndex,
	TArray<int32>& OutInvocationElementCounts
	) const
{
	const ISkinnedMeshComponent* SkinnedMesh = UE::OptimusCore::Private::FindSkinnedMeshInterface(InObject);
	const FSkeletalMeshObject* SkeletalMeshObject = SkinnedMesh ? SkinnedMesh->GetMeshObject() : nullptr;
	if (!SkeletalMeshObject)
	{
		return false;
	}

	FSkeletalMeshRenderData const& SkeletalMeshRenderData = SkeletalMeshObject->GetSkeletalMeshRenderData();
	if (!SkeletalMeshRenderData.LODRenderData.IsValidIndex(InLodIndex))
	{
		return false;
	}
	FSkeletalMeshLODRenderData const* LodRenderData = &SkeletalMeshRenderData.LODRenderData[InLodIndex];

	OutInvocationElementCounts.Reset();
#if 0
	// FIXME: Commenting out for now. An execution domains for bones is currently ill-defined.
	// -- Should they be per-section?
	// -- If just a single invocation, what happens when they get intermingled in expressions with vertex/triangle? 
	if (InDomainName == UOptimusSkinnedMeshComponentSource::Domains::Bone)
	{
		// TODO: We need better way to iterate over all active bones. 
		OutInvocationElementCounts.Add(static_cast<int32>(LodRenderData->GetSkinWeightVertexBuffer()->GetMaxBoneInfluences()));
		return true;
	}
#endif
	
	if (InDomainName == Domains::Triangle || InDomainName == Domains::Vertex)
	{
		const int32 NumInvocations = LodRenderData->RenderSections.Num();

		OutInvocationElementCounts.Reset();
		OutInvocationElementCounts.Reserve(NumInvocations);
		for (int32 InvocationIndex = 0; InvocationIndex < NumInvocations; ++InvocationIndex)
		{
			FSkelMeshRenderSection const& RenderSection = LodRenderData->RenderSections[InvocationIndex];
			const int32 NumThreads = InDomainName == Domains::Vertex ? RenderSection.NumVertices : RenderSection.NumTriangles;
			OutInvocationElementCounts.Add(NumThreads);
		}
	
		return true;
	}

	// Unknown execution domain.
	return false;
}

#undef LOCTEXT_NAMESPACE

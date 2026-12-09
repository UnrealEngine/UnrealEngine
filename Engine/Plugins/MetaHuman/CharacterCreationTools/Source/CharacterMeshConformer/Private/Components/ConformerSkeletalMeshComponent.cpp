// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ConformerSkeletalMeshComponent.h"

// Engine
#include "Engine/SkeletalMesh.h"

// CharacterMeshConformer
#include "Conformers/MeshConformer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConformerSkeletalMeshComponent)

UConformerSkeletalMeshComponent::UConformerSkeletalMeshComponent() = default;

void UConformerSkeletalMeshComponent::SetSkeletalMesh(USkeletalMesh* NewMesh, bool bReinitPose)
{
	Super::SetSkeletalMesh(NewMesh, bReinitPose);

	InitConformer();
}

void UConformerSkeletalMeshComponent::InitConformer()
{
	// Drop any stale binding so an early return below can't leave a Conformer bound to the old mesh.
	Conformer = nullptr;

	if (!ConformerClass || !ReferenceMesh || !GetSkeletalMeshAsset())
	{
		return;
	}

	Conformer = NewObject<UMeshConformer>(this, ConformerClass);
	Conformer->Bind(GetSkeletalMeshAsset(), ReferenceMesh);

	if (Conformer->IsBound())
	{
		if (USkeletalMeshComponent* ParentSkelMesh = Cast<USkeletalMeshComponent>(GetAttachParent()))
		{
			if (USkeletalMesh* ParentMesh = ParentSkelMesh->GetSkeletalMeshAsset())
			{
				const bool bRebuildRenderData = true;
				Conformer->Update(ParentMesh, bRebuildRenderData);
			}
		}
	}
}

void UConformerSkeletalMeshComponent::UpdateConformer(bool bInRebuildRenderData)
{
	if (!IsConformerBound())
	{
		return;
	}

	USkeletalMeshComponent* ParentSkelMesh = Cast<USkeletalMeshComponent>(GetAttachParent());
	if (!ParentSkelMesh)
	{
		return;
	}

	USkeletalMesh* ParentMesh = ParentSkelMesh->GetSkeletalMeshAsset();
	if (!ParentMesh)
	{
		return;
	}

	Conformer->Update(ParentMesh, bInRebuildRenderData);

	MarkRenderStateDirty();
	UpdateBounds();
}

bool UConformerSkeletalMeshComponent::IsConformerBound() const
{
	return IsValid(Conformer) && Conformer->IsBound();
}

void UConformerSkeletalMeshComponent::DrawConformerDebug(FPrimitiveDrawInterface* PDI) const
{
	if (PDI && IsValid(Conformer))
	{
		Conformer->DrawDebug(PDI, GetComponentTransform());
	}
}

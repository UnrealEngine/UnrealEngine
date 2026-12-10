// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassSkinnedMeshRepresentationTypes.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "MassRepresentationTypes.h"

//-----------------------------------------------------------------------------
// FMassSkinnedMeshInstanceVisualizationMeshDesc
//-----------------------------------------------------------------------------
FMassSkinnedMeshInstanceVisualizationMeshDesc::FMassSkinnedMeshInstanceVisualizationMeshDesc()
{
	InstancedSkinnedMeshComponentClass = UInstancedSkinnedMeshComponent::StaticClass();
}

bool FMassSkinnedMeshInstanceVisualizationMeshDesc::operator==(const FMassSkinnedMeshInstanceVisualizationMeshDesc& Other) const
{
	return Asset == Other.Asset &&
		TransformProvider == Other.TransformProvider &&
		InstancedSkinnedMeshComponentClass == Other.InstancedSkinnedMeshComponentClass &&
		MaterialOverrides == Other.MaterialOverrides &&
		FMath::IsNearlyEqual(MinLODSignificance, Other.MinLODSignificance, KINDA_SMALL_NUMBER) &&
		FMath::IsNearlyEqual(MaxLODSignificance, Other.MaxLODSignificance, KINDA_SMALL_NUMBER) &&
		bCastShadows == Other.bCastShadows &&
		Mobility == Other.Mobility &&
		LocalTransform.Equals(Other.LocalTransform) &&
		AnimationMinScreenSize == Other.AnimationMinScreenSize &&
		GetAppliedMinimumAllowedLOD() == Other.GetAppliedMinimumAllowedLOD() &&
		AttachSocketName == Other.AttachSocketName &&
		AttachParentMeshIndex == Other.AttachParentMeshIndex &&
		AttachChildBoneName == Other.AttachChildBoneName;
}

bool ValidateSkinnedMeshAttachmentConfig(
	TConstArrayView<FMassSkinnedMeshInstanceVisualizationMeshDesc> Meshes,
	const TCHAR* ContextName)
{
	bool bIssuesFound = false;

	for (int32 MeshIdx = 0; MeshIdx < Meshes.Num(); ++MeshIdx)
	{
		const FMassSkinnedMeshInstanceVisualizationMeshDesc& MeshDesc = Meshes[MeshIdx];
		if (MeshDesc.AttachParentMeshIndex == INDEX_NONE)
		{
			continue;
		}

		if (MeshDesc.AttachParentMeshIndex == MeshIdx)
		{
			UE_LOGF(LogMassRepresentation, Error,
				"%ls: Meshes[%d] AttachParentMeshIndex references itself.",
				ContextName, MeshIdx);
			bIssuesFound = true;
			continue;
		}

		if (!Meshes.IsValidIndex(MeshDesc.AttachParentMeshIndex))
		{
			UE_LOGF(LogMassRepresentation, Error,
				"%ls: Meshes[%d] AttachParentMeshIndex %d is out of range (%d meshes).",
				ContextName, MeshIdx, MeshDesc.AttachParentMeshIndex, Meshes.Num());
			bIssuesFound = true;
			continue;
		}

		if (MeshDesc.AttachSocketName == NAME_None)
		{
			UE_LOGF(LogMassRepresentation, Error,
				"%ls: Meshes[%d] sets AttachParentMeshIndex %d but no AttachSocketName, so it never attaches.",
				ContextName, MeshIdx, MeshDesc.AttachParentMeshIndex);
			bIssuesFound = true;
		}

		// Walk the parent chain to detect cycles
		{
			int32 Current = MeshDesc.AttachParentMeshIndex;
			for (int32 Step = 0; Step < Meshes.Num(); ++Step)
			{
				const int32 Next = Meshes[Current].AttachParentMeshIndex;
				if (Next == INDEX_NONE)
				{
					break;
				}
				if (Next == MeshIdx)
				{
					UE_LOGF(LogMassRepresentation, Error,
						"%ls: Meshes[%d] is part of a circular attachment chain.",
						ContextName, MeshIdx);
					bIssuesFound = true;
					break;
				}
				if (!Meshes.IsValidIndex(Next))
				{
					break;
				}
				Current = Next;
			}
		}

		// LOD range containment
		const FMassSkinnedMeshInstanceVisualizationMeshDesc& ParentDesc = Meshes[MeshDesc.AttachParentMeshIndex];
		if (MeshDesc.MinLODSignificance < ParentDesc.MinLODSignificance ||
			MeshDesc.MaxLODSignificance > ParentDesc.MaxLODSignificance)
		{
			UE_LOGF(LogMassRepresentation, Error,
				"%ls: Meshes[%d] LOD range [%.1f, %.1f) is not contained by parent Meshes[%d] range [%.1f, %.1f). "
				"Child may be visible without parent, causing attachment failure.",
				ContextName, MeshIdx, MeshDesc.MinLODSignificance, MeshDesc.MaxLODSignificance,
				MeshDesc.AttachParentMeshIndex, ParentDesc.MinLODSignificance, ParentDesc.MaxLODSignificance);
			bIssuesFound = true;
		}
	}

	return bIssuesFound;
}

//-----------------------------------------------------------------------------
// FSkinnedMeshInstanceVisualizationDesc
//-----------------------------------------------------------------------------
bool FSkinnedMeshInstanceVisualizationDesc::IsValid() const
{
	for (const FMassSkinnedMeshInstanceVisualizationMeshDesc& MeshDesc : Meshes)
	{
		if (MeshDesc.Asset != nullptr && MeshDesc.InstancedSkinnedMeshComponentClass)
		{
			return true;
		}
	}
	return false;
}

//-----------------------------------------------------------------------------
// FMassInstancedSkinnedMeshComponentSharedDataMap
//-----------------------------------------------------------------------------
FMassInstancedSkinnedMeshComponentSharedData* FMassInstancedSkinnedMeshComponentSharedDataMap::GetAndMarkDirty(const FInstancedSkinnedMeshComponentSharedDataKey OwnerKey)
{
	const int32* DataIndex = Map.Find(OwnerKey);
	if (ensureMsgf(DataIndex, TEXT("%hs Failed to find OwnerKey %s"), __FUNCTION__, *GetNameSafe(OwnerKey.ResolveObjectPtrEvenIfGarbage())))
	{
		DirtyData[*DataIndex] = true;
		return &Data[*DataIndex];
	}
	return nullptr;
}

//-----------------------------------------------------------------------------
// FMassInstancedSkinnedMeshInfo
//-----------------------------------------------------------------------------
void FMassInstancedSkinnedMeshInfo::Reset()
{
	Desc.Reset();
	InstancedSkinnedMeshComponents.Reset();
	LODSignificanceRanges.Reset();
	PinCount = 0;
	bRemovalPending = false;
}

void FMassInstancedSkinnedMeshInfo::AddInstancedSkinnedMeshComponent(FMassInstancedSkinnedMeshComponentSharedData& SharedData)
{
	if (ensure(SharedData.GetInstancedSkinnedMeshComponent()))
	{
		InstancedSkinnedMeshComponents.Add(SharedData.GetMutableInstancedSkinnedMeshComponent());
		SharedData.OnInstancedSkinnedMeshComponentReferenceStored();
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionToolTargetUtils.h"

#include "Async/ParallelFor.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h" // FAutoConsoleVariableRef
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModelingSettings.h"
#include "MeshPartitionModelingToolsetModule.h" // LogMegaMeshModelingToolset
#include "MeshPartitionPreviewSection.h"
#include "MeshSculptLayersManagerAPI.h" // IMeshSculptLayersManager
#include "Modifiers/MeshPartitionEditableModifierBase.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Operations/MeshResolveTJunctions.h"

namespace UE::MeshPartition
{

namespace MeshPartitionToolTargetUtilsLocals
{
	bool bAllowForSingleObject = false;
	static FAutoConsoleVariableRef CVarAllowForSingleObject(
		TEXT("MeshPartition.MultiSectionToolTarget.AllowSingleObject"),
		bAllowForSingleObject,
		TEXT("Determines whether the multi-object tool targets can be used for a single section / modifier (if not, the single-object tool targets will be preferred)."));

	// How far apart two points coincident by construction may drift in the builder's output, as a multiple of
	//  single-precision epsilon relative to the mesh's largest coordinate.
	constexpr double WeldToleranceFloatEpsilonScale = 4.0;

	// A caller that refuses to build a target must not report its objects as usable, or the tool framework thinks
	//  they were consumed.
	void DeclineAllObjects(TArray<bool>& OutWouldBeUsed)
	{
		for (bool& bWouldBeUsed : OutWouldBeUsed)
		{
			bWouldBeUsed = false;
		}
	}
} // namespace MeshPartitionToolTargetUtilsLocals

UMeshProviderModifier* AsUsableBase(UObject* InObject)
{
	UMeshProviderModifier* Section = Cast<UMeshProviderModifier>(InObject);

	return (::IsValid(Section) && Section->GetMesh()) ? Section : nullptr;
}

UEditableModifierBase* AsUsableEditableModifier(UObject* InObject)
{
	UEditableModifierBase* EditableModifier = Cast<UEditableModifierBase>(InObject);

	if (!::IsValid(EditableModifier) || !EditableModifier->SupportsToolEditing())
	{
		return nullptr;
	}

	if (!EditableModifier->PreservesBaseLayerForEdit())
	{
		return nullptr;
	}

	// SupportsToolEditing() isn't enough: this path can only compose modifiers whose PrepareForEdit hands back
	//  a sculpt-layer stack.
	const IMeshSculptLayersManager* SculptLayersManager = Cast<IMeshSculptLayersManager>(EditableModifier);

	return (SculptLayersManager && SculptLayersManager->HasSculptLayers()) ? EditableModifier : nullptr;
}

bool AllowMultiTargetForSingleObject()
{
	return MeshPartitionToolTargetUtilsLocals::bAllowForSingleObject;
}

int32 CanBuildMultiTargetForSelection(const TArray<UObject*>& InObjects, EMultiTargetSelectionKind InKind, TArray<bool>& OutWouldBeUsed)
{
	using namespace MeshPartitionToolTargetUtilsLocals;

	int32 NumBases = 0;
	int32 NumEditableModifiers = 0;

	const UMeshPartitionEditorComponent* SharedEditorComponent = nullptr;
	bool bHasSharedEditorComponent = false;
	bool bSpansMultipleEditorComponents = false;

	OutWouldBeUsed.Init(false, InObjects.Num());

	for (int32 ObjectIndex = 0; ObjectIndex < InObjects.Num(); ++ObjectIndex)
	{
		UMeshProviderModifier* Base = AsUsableBase(InObjects[ObjectIndex]);
		UEditableModifierBase* EditableModifier = AsUsableEditableModifier(InObjects[ObjectIndex]);

		NumBases += (Base != nullptr);
		NumEditableModifiers += (EditableModifier != nullptr);

		// Only the caller's own kind is claimed; the other kind is still counted, to detect the mixed case below.
		OutWouldBeUsed[ObjectIndex] = (InKind == EMultiTargetSelectionKind::BaseSections) ? (Base != nullptr) : (EditableModifier != nullptr);

		const UModifierComponent* UsableModifier = EditableModifier
												   ? static_cast<const UModifierComponent*>(EditableModifier)
												   : static_cast<const UModifierComponent*>(Base);

		if (UsableModifier)
		{
			const UMeshPartitionEditorComponent* EditorComponent = UsableModifier->GetMeshPartitionEditorComponent();

			if (!bHasSharedEditorComponent)
			{
				SharedEditorComponent = EditorComponent;
				bHasSharedEditorComponent = true;
			}
			else
			{
				bSpansMultipleEditorComponents |= (EditorComponent != SharedEditorComponent);
			}
		}
	}

	// The two kinds are served by two different tool targets, each of which branches on the whole selection being of
	//  its own kind. Refuse a mixed selection from BOTH rather than have each silently claim its half, which would
	//  leave the artist editing part of what they selected.
	if ((NumBases > 0) && (NumEditableModifiers > 0))
	{
		DeclineAllObjects(OutWouldBeUsed);

		UE_LOGF(LogMegaMeshModelingToolset, Verbose,
				"Mixed selection of %d base section(s) and %d editable modifier(s); the multi-object tool targets handle one kind at a time.",
				NumBases, NumEditableModifiers);

		return 0;
	}

	if (bSpansMultipleEditorComponents)
	{
		DeclineAllObjects(OutWouldBeUsed);

		UE_LOGF(LogMegaMeshModelingToolset, Verbose,
				"Selection of %d base section(s) / %d editable modifier(s) spans more than one mesh partition; the multi-object tool targets edit one partition at a time.",
				NumBases, NumEditableModifiers);

		return 0;
	}

	// We build a single combined target from all the selected objects.
	const int32 NumUsableObjects = (InKind == EMultiTargetSelectionKind::BaseSections) ? NumBases : NumEditableModifiers;

	return NumUsableObjects <= 0 ? 0
		   : NumUsableObjects == 1 ? bAllowForSingleObject
			 : 1; // when NumUsableObjects > 1
}

TArray<int32> AssignMeshTrisToClosestBounds(
	const UE::Geometry::FDynamicMesh3& Mesh,
	const TArray<UE::Geometry::FAxisAlignedBox3d>& Bounds,
	int32 DefaultAssignment)
{
	using namespace UE::Geometry;

	TArray<int32> SectionIDs;
	SectionIDs.SetNumUninitialized(Mesh.MaxTriangleID());

	ParallelFor(Mesh.MaxTriangleID(), [&](int32 TID)
	{
		if (!Mesh.IsTriangle(TID))
		{
			SectionIDs[TID] = INDEX_NONE;
			return;
		}
		const FVector3d Centroid = Mesh.GetTriCentroid(TID);

		int32 BestSection = DefaultAssignment;
		double BestDistSq = TNumericLimits<double>::Max();
		for (int32 SectionIndex = 0; SectionIndex < Bounds.Num(); ++SectionIndex)
		{
			if (!Bounds[SectionIndex].IsEmpty())
			{
				const double DistSq = Bounds[SectionIndex].DistanceSquared(Centroid);
				if (DistSq < BestDistSq)
				{
					BestDistSq = DistSq;
					BestSection = SectionIndex;
				}
			}
		}
		SectionIDs[TID] = BestSection;
	});

	return SectionIDs;
}

void WeldBuiltMeshSeams(UE::Geometry::FDynamicMesh3& InOutMesh)
{
	using namespace UE::Geometry;
	using namespace MeshPartitionToolTargetUtilsLocals;

	if (InOutMesh.TriangleCount() == 0)
	{
		return;
	}

	// The default tolerances are absolute and far below single precision, which a T-junction vertex (computed by a
	//  different tessellation than the edge it sits on) is only accurate to. That error grows with distance from origin.
	const FAxisAlignedBox3d Bounds = InOutMesh.GetBounds();
	const double MaxCoordinate = FMath::Max(Bounds.Min.GetAbsMax(), Bounds.Max.GetAbsMax());
	const double WeldTolerance = FMath::Max((double)FMathf::ZeroTolerance, MaxCoordinate * (double)FMathf::Epsilon * WeldToleranceFloatEpsilonScale);

	auto MergeCoincidentEdges = [&InOutMesh, WeldTolerance]()
	{
		FMergeCoincidentMeshEdges Merger(&InOutMesh);

		Merger.MergeVertexTolerance = WeldTolerance;
		Merger.bWeldAttrsOnMergedEdges = false;
		ensure(Merger.Apply());
	};

	MergeCoincidentEdges();

	// Run after the first merge, so only the leftover boundary is searched (the resolver is O(boundary edges x vertices)).
	FMeshResolveTJunctions TJunctionResolver(&InOutMesh);

	TJunctionResolver.DistanceTolerance = WeldTolerance;

	if (ensure(TJunctionResolver.Apply()) && (TJunctionResolver.NumSplitEdges > 0))
	{
		UE_LOGF(LogMegaMeshModelingToolset, Verbose, "Split %d edges to close T-junctions in the edit mesh.", TJunctionResolver.NumSplitEdges);

		// The resolver only splits; weld the new vertices onto the ones they were split to meet.
		MergeCoincidentEdges();
	}

	// Compute per-vertex normals, matching the build
	if (InOutMesh.HasAttributes() && InOutMesh.Attributes()->PrimaryNormals())
	{
		FMeshNormals::InitializeOverlayToPerVertexNormals(InOutMesh.Attributes()->PrimaryNormals(), /*bUseMeshVertexNormalsIfAvailable*/ false);
	}
}

void DestroyPreviewActors(FPreviewCutoutActorMap& InOutPreviewActors)
{
	for (const TPair<TWeakObjectPtr<APreviewSection>, TWeakObjectPtr<AActor>>& PreviewPair : InOutPreviewActors)
	{
		if (AActor* const PreviewActor = PreviewPair.Value.Get())
		{
			if (UWorld* const World = PreviewActor->GetWorld())
			{
				World->DestroyActor(PreviewActor, false);
			}
		}
	}
	InOutPreviewActors.Empty();
}

void RestoreHiddenBaseSections(TArray<TWeakObjectPtr<UMeshProviderModifier>>& InOutHiddenBaseSections, const UObject& InListener)
{
	for (const TWeakObjectPtr<UMeshProviderModifier>& HiddenBaseWeak : InOutHiddenBaseSections)
	{
		UMeshProviderModifier* const Base = HiddenBaseWeak.Get();

		if (!Base)
		{
			continue;
		}

		if (APreviewSection* const PreviewSection = Base->GetPreviewSection())
		{
			if (USceneComponent* const PreviewRoot = PreviewSection->GetRootComponent())
			{
				constexpr bool bVisible = true;
				PreviewRoot->SetVisibility(bVisible, /*bPropagateToChildren*/ true);
			}
		}

		Base->OnPreviewSectionReassignment().RemoveAll(&InListener);
	}
	InOutHiddenBaseSections.Reset();
}

void UnbindShowEditingRegionOnlyChanged(FDelegateHandle& InOutHandle)
{
	if (!InOutHandle.IsValid())
	{
		return;
	}

	if (UObjectInitialized())
	{
		UMeshPartitionModelingSettings::Get()->OnShowEditingRegionOnlyChanged().Remove(InOutHandle);
	}
	InOutHandle.Reset();
}

Geometry::FDynamicMeshWeightAttribute* FindWeightLayerByName(Geometry::FDynamicMeshAttributeSet& InAttributes, FName InChannelName)
{
	for (int32 WeightIndex = 0; WeightIndex < InAttributes.NumWeightLayers(); ++WeightIndex)
	{
		if (InAttributes.GetWeightLayer(WeightIndex)->GetName() == InChannelName)
		{
			return InAttributes.GetWeightLayer(WeightIndex);
		}
	}

	return nullptr;
}

const Geometry::FDynamicMeshWeightAttribute* FindWeightLayerByName(const Geometry::FDynamicMeshAttributeSet& InAttributes, FName InChannelName)
{
	for (int32 WeightIndex = 0; WeightIndex < InAttributes.NumWeightLayers(); ++WeightIndex)
	{
		if (InAttributes.GetWeightLayer(WeightIndex)->GetName() == InChannelName)
		{
			return InAttributes.GetWeightLayer(WeightIndex);
		}
	}

	return nullptr;
}

bool IsChannelComposable(const FEditWeightChannelInfo& InChannelInfo)
{
	return !InChannelInfo.bInternalChannel
		&& (InChannelInfo.Method != EEditWeightChannelMethod::Disabled)
		&& (FMath::Abs(InChannelInfo.BlendWeight) > KINDA_SMALL_NUMBER);
}

float ComposeChannelValue(const FEditWeightChannelInfo& InChannelInfo, float InPreviousValue, float InStoredValue, float InProjectionScale)
{
	const float BlendWeight = InProjectionScale * InChannelInfo.BlendWeight;

	// Matches the builder: scaling a Set channel down lerps towards what is already there.
	return (InChannelInfo.Method == EEditWeightChannelMethod::Add)
		   ? InPreviousValue + InStoredValue * BlendWeight
		   : FMath::Lerp(InPreviousValue, InStoredValue, BlendWeight);
}

} // namespace UE::MeshPartition

// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionMultiModifierToolTarget.h"

#include "Algo/Transform.h"
#include "Async/ParallelFor.h"
#include "CollisionQueryParams.h" // SCENE_QUERY_STAT
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h" // FMeshNormals::QuickRecomputeOverlayNormals
#include "DynamicMesh/MeshTransforms.h"
#include "Engine/World.h" // UWorld::DestroyActor
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshPartitionChannel.h" // FChannelMap
#include "MeshPartitionChannelCollection.h" // FChannelCollectionUVLayoutOptions
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionMeshBuilder.h" // Build::LaunchBuilds, FilterHelpers
#include "MeshPartitionMeshData.h" // FMeshData::ConvertToDynamicMesh
#include "MeshPartitionModelingSettings.h"
#include "MeshPartitionModelingToolsetModule.h" // LogMegaMeshModelingToolset
#include "MeshPartitionModifierDescriptors.h" // FModifierGroup::ShouldApplyModifierBefore
#include "MeshPartitionToolPreviewActor.h" // AToolPreviewMesh
#include "MeshPartitionToolTargetUtils.h"
#include "MeshPartitionPreviewSection.h"
#include "Modifiers/MeshPartitionEditableModifierBase.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "ScopedTransaction.h"

namespace UE::MeshPartition
{
namespace MeshPartitionMultiModifierToolTargetLocals
{
	// Selected editable modifiers in stack order (ascending = applied earlier), with their world-space edit bounds.
	struct FOrderedEditableModifiers
	{
		TArray<MeshPartition::UEditableModifierBase*> Modifiers;
		TArray<TArray<Geometry::FOrientedBox3d>> WorldBounds;     // 1:1 with Modifiers

		MeshPartition::UEditableModifierBase* GetLastModifier() const
		{
			return Modifiers.IsEmpty() ? nullptr : Modifiers.Last();
		}

		// Every modifier's boxes in one array, for the APIs that take the selection's bounds as a whole. Stack order
		//  also keys the build cache, so the same modifiers hit the same entry whatever order they were selected in.
		TArray<Geometry::FOrientedBox3d> FlattenWorldBounds() const
		{
			TArray<Geometry::FOrientedBox3d> Flattened;

			for (const TArray<Geometry::FOrientedBox3d>& ModifierBounds : WorldBounds)
			{
				Flattened.Append(ModifierBounds);
			}

			return Flattened;
		}

		// One entry per oriented box, NOT one per modifier: a union over a modifier's boxes is looser, and would pull
		//  in modifiers that affect none of them.
		TArray<FBox> FlattenAxisAlignedBounds() const
		{
			TArray<FBox> Flattened;

			for (const TArray<Geometry::FOrientedBox3d>& ModifierBounds : WorldBounds)
			{
				Algo::Transform(ModifierBounds, Flattened, [](const Geometry::FOrientedBox3d& OrientedBox)
				{
					return FBox(OrientedBox);
				});
			}

			return Flattened;
		}
	};

	FOrderedEditableModifiers GatherOrderedEditableModifiers(TConstArrayView<TWeakObjectPtr<MeshPartition::UEditableModifierBase>> 	InEditableModifiers,
															 TConstArrayView<FName> 												InTypePriorities)
	{
		FOrderedEditableModifiers Ordered;

		for (const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& EditableModifierWeak : InEditableModifiers)
		{
			if (MeshPartition::UEditableModifierBase* EditableModifier = EditableModifierWeak.Get())
			{
				Ordered.Modifiers.Add(EditableModifier);
			}
		}

		// The comparator sorts on the descriptor's cluster-resolved Type / Priority, so build one descriptor per
		//  modifier up front rather than two per comparison (each one recomputes the modifier's combined bounds).
		TMap<const MeshPartition::UEditableModifierBase*, MeshPartition::FModifierDesc> DescriptorByModifier;
		DescriptorByModifier.Reserve(Ordered.Modifiers.Num());

		for (const MeshPartition::UEditableModifierBase* EditableModifier : Ordered.Modifiers)
		{
			DescriptorByModifier.Add(EditableModifier, MeshPartition::FModifierDesc(*EditableModifier));
		}

		// Earlier-applied modifiers first. (TArray::Sort dereferences pointer elements, hence the by-ref predicate.)
		Ordered.Modifiers.Sort([InTypePriorities, &DescriptorByModifier](const MeshPartition::UEditableModifierBase& InModifier,
																		const MeshPartition::UEditableModifierBase& InOtherModifier)
		{
			return MeshPartition::FModifierGroup::ShouldApplyModifierBefore(InTypePriorities, DescriptorByModifier[&InModifier], DescriptorByModifier[&InOtherModifier]);
		});

		Ordered.WorldBounds.Reserve(Ordered.Modifiers.Num());

		for (MeshPartition::UEditableModifierBase* EditableModifier : Ordered.Modifiers)
		{
			Ordered.WorldBounds.Add(EditableModifier->GetBoundsForEdit());
		}

		return Ordered;
	}

	// Base-build filter: keep everything sorting up to the last selected modifier, but exclude EVERY selected
	//  modifier (not just the last). Each one is re-injected as its own sculpt-layer block in
	//  BuildEditableMeshForEdit, so leaving the non-last ones in the base double-applies their displacement.
	MeshPartition::FModifierFilterFunc MakeBaseFilterExcludingSelected(const FOrderedEditableModifiers& InOrdered)
	{
		TSet<FSoftObjectPath> SelectedModifierPaths;
		SelectedModifierPaths.Reserve(InOrdered.Modifiers.Num());

		for (MeshPartition::UEditableModifierBase* Modifier : InOrdered.Modifiers)
		{
			SelectedModifierPaths.Add(MeshPartition::FModifierDesc(*Modifier).ModifierPath);
		}

		constexpr bool bInclusive = false;
		MeshPartition::FModifierFilterFunc LastModifierFilter = UE::MeshPartition::FilterHelpers::FilterModifiersByLastModifierToBuild(MeshPartition::FModifierDesc(*InOrdered.GetLastModifier()), bInclusive);

		return [LastModifierFilter = MoveTemp(LastModifierFilter), SelectedModifierPaths = MoveTemp(SelectedModifierPaths)]
			(const MeshPartition::FBuilderSettings& InSettings, const MeshPartition::FModifierDesc& InDescriptor) -> bool
		{
			if (SelectedModifierPaths.Contains(InDescriptor.ModifierPath))
			{
				return false;
			}

			return LastModifierFilter(InSettings, InDescriptor);
		};
	}

	FVector3d GetBaseLayerPosition(const Geometry::FDynamicMeshSculptLayers& InLayers, int32 InVertexID)
	{
		FVector3d BaseOffset;

		InLayers.GetLayer(0)->GetValue(InVertexID, BaseOffset);

		return BaseOffset;
	}

	// Adjacent modifiers' edit bounds often share a face, and a vertex exactly on it must not fall in neither box through
	//  the target transform's double-precision round-off: owned by its rim only, its delta would miss the other side.
	constexpr double BoundsContainmentTolerance = UE_KINDA_SMALL_NUMBER;

	bool IsPointInsideWorldBounds(const FVector3d& InWorldPoint, TConstArrayView<Geometry::FOrientedBox3d> InWorldBounds)
	{
		for (const Geometry::FOrientedBox3d& Box : InWorldBounds)
		{
			const FVector3d InFramePoint = Box.Frame.ToFramePoint(InWorldPoint);

			if ((FMath::Abs(InFramePoint.X) <= Box.Extents.X + BoundsContainmentTolerance)
				&& (FMath::Abs(InFramePoint.Y) <= Box.Extents.Y + BoundsContainmentTolerance)
				&& (FMath::Abs(InFramePoint.Z) <= Box.Extents.Z + BoundsContainmentTolerance))
			{
				return true;
			}
		}

		return false;
	}

	// Where one modifier's commit reaches on a mesh. The build's channel compose, the commit's edit attribution and its trim
	//  all read this one answer, tested on BASE positions (sculpt layer 0) so the composed and committed meshes agree on it,
	//  and a vertex the stroke pushes past its bounds is not claimed by a neighbour.
	struct FModifierFootprint
	{
		// Base position inside the modifier's bounds.
		TArray<bool> bContainsVertex;

		// Kept by the commit's trim: a contained vertex, or else the centroid, for bounds smaller than the triangle.
		TArray<bool> bKeepsTriangle;

		// On a kept triangle, i.e. in the patch the modifier commits and projects from on the next build. A contained
		//  vertex is always kept, with its whole one-ring.
		TArray<bool> bKeepsVertex;
	};

	FModifierFootprint ComputeModifierFootprint(const Geometry::FDynamicMesh3&				InMesh,
												TConstArrayView<Geometry::FOrientedBox3d>	InWorldBounds,
												const Geometry::FTransformSRT3d&			InTargetTransform)
	{
		using namespace Geometry;

		const FDynamicMeshSculptLayers* Layers = InMesh.HasAttributes() ? InMesh.Attributes()->GetSculptLayers() : nullptr;
		const bool bHasBaseLayer = (Layers != nullptr) && (Layers->NumLayers() > 0);

		auto GetBasePosition = [&InMesh, Layers, bHasBaseLayer](int32 InVertexID) -> FVector3d
		{
			return bHasBaseLayer ? GetBaseLayerPosition(*Layers, InVertexID) : InMesh.GetVertex(InVertexID);
		};

		auto IsInsideBounds = [&InWorldBounds, &InTargetTransform](const FVector3d& InPosition) -> bool
		{
			return IsPointInsideWorldBounds(InTargetTransform.TransformPosition(InPosition), InWorldBounds);
		};

		FModifierFootprint Footprint;

		Footprint.bContainsVertex.Init(false, InMesh.MaxVertexID());
		Footprint.bKeepsTriangle.Init(false, InMesh.MaxTriangleID());
		Footprint.bKeepsVertex.Init(false, InMesh.MaxVertexID());

		ParallelFor(InMesh.MaxVertexID(), [&InMesh, &Footprint, &GetBasePosition, &IsInsideBounds](int32 VertexID)
		{
			if (InMesh.IsVertex(VertexID))
			{
				Footprint.bContainsVertex[VertexID] = IsInsideBounds(GetBasePosition(VertexID));
			}
		});

		ParallelFor(InMesh.MaxTriangleID(), [&InMesh, &Footprint, &GetBasePosition, &IsInsideBounds](int32 TriangleID)
		{
			if (!InMesh.IsTriangle(TriangleID))
			{
				return;
			}

			const FIndex3i Triangle = InMesh.GetTriangle(TriangleID);

			if (Footprint.bContainsVertex[Triangle.A] || Footprint.bContainsVertex[Triangle.B] || Footprint.bContainsVertex[Triangle.C])
			{
				Footprint.bKeepsTriangle[TriangleID] = true;
				return;
			}

			const FVector3d Centroid = (GetBasePosition(Triangle.A) + GetBasePosition(Triangle.B) + GetBasePosition(Triangle.C)) / 3.0;
			Footprint.bKeepsTriangle[TriangleID] = IsInsideBounds(Centroid);
		});

		// Gathers over each vertex's one-ring rather than scattering from triangles, so every iteration writes only its own slot.
		ParallelFor(InMesh.MaxVertexID(), [&InMesh, &Footprint](int32 VertexID)
		{
			if (!InMesh.IsVertex(VertexID))
			{
				return;
			}

			bool bKeepsVertex = false;

			InMesh.EnumerateVertexTriangles(VertexID, [&Footprint, &bKeepsVertex](int32 TriangleID)
			{
				bKeepsVertex |= Footprint.bKeepsTriangle[TriangleID];
			});

			Footprint.bKeepsVertex[VertexID] = bKeepsVertex;
		});

		return Footprint;
	}

	// Which modifier an edit at one vertex is attributed to, shared by the sculpt and the channel paths: among those keeping
	//  the vertex, the highest-ranked, ties going to the later (higher-priority) one. Containment outranks the rim: owned
	//  from a patch's rim, the edit is missing from the triangles just inside the containing patch, which any rebuild
	//  tessellated differently samples -- a crack along the seam.
	int32 GetSpatialOwnershipRank(const bool bInContainsVertex)
	{
		return bInContainsVertex ? 1 : 0;
	}

	// Candidates are offered in ascending stack order, so taking over on a tie is what gives it to the later one.
	bool TakesOverEditOwnership(const int32 InCandidateRank, const int32 InOwnerRank)
	{
		return InCandidateRank >= InOwnerRank;
	}

	// The spatial owner of each vertex's edit, by commit-time modifier index; INDEX_NONE where no modifier keeps the vertex.
	void ResolveVertexOwners(const Geometry::FDynamicMesh3&			InMesh,
							 TConstArrayView<FModifierFootprint>	InFootprints,
							 TArray<int32>&							OutOwners)
	{
		OutOwners.Init(INDEX_NONE, InMesh.MaxVertexID());

		ParallelFor(InMesh.MaxVertexID(), [&InMesh, InFootprints, &OutOwners](int32 VertexID)
		{
			if (!InMesh.IsVertex(VertexID))
			{
				return;
			}

			int32 OwnerRank = INDEX_NONE;

			for (int32 ModifierIndex = 0; ModifierIndex < InFootprints.Num(); ++ModifierIndex)
			{
				const FModifierFootprint& Footprint = InFootprints[ModifierIndex];

				if (!Footprint.bKeepsVertex[VertexID])
				{
					continue;
				}

				const int32 CandidateRank = GetSpatialOwnershipRank(Footprint.bContainsVertex[VertexID]);

				if (TakesOverEditOwnership(CandidateRank, OwnerRank))
				{
					OutOwners[VertexID] = ModifierIndex;
					OwnerRank = CandidateRank;
				}
			}
		});
	}

	// Per-vertex result of the commit's edit-delta pass: the new brush displacement and its owning modifier. Both
	//  arrays are indexed by vertex ID; Owner is INDEX_NONE for non-vertices and for vertices no modifier's commit keeps.
	struct FVertexEditDeltas
	{
		TArray<FVector3d> Delta;
		TArray<int32>     Owner;

		bool IsOwnedBy(int32 InVertexID, int32 InModifierIndex) const
		{
			return Owner.IsValidIndex(InVertexID) && (Owner[InVertexID] == InModifierIndex);
		}

		bool OwnsAnyDisplacement(int32 InModifierIndex) const
		{
			for (int32 VertexID = 0; VertexID < Owner.Num(); ++VertexID)
			{
				if ((Owner[VertexID] == InModifierIndex) && Delta.IsValidIndex(VertexID) && !Delta[VertexID].IsZero())
				{
					return true;
				}
			}

			return false;
		}
	};

	// Commit stage 1: for every vertex recover the NEW brush displacement (committed position minus the existing-data
	//  surface = base + all block layers below the edit layer) and resolve the single modifier that owns it.
	//  Returns how many displaced vertices no modifier owns, i.e. how many are in no committed mesh at all.
	int32 ComputeVertexEditDeltas(const Geometry::FDynamicMesh3&		InMesh,
								  int32									InExistingLayerEnd,
								  TConstArrayView<FModifierFootprint>	InFootprints,
								  FVertexEditDeltas&					OutDeltas)
	{
		using namespace Geometry;

		OutDeltas.Delta.SetNumZeroed(InMesh.MaxVertexID());

		const FDynamicMeshSculptLayers* InLayers = InMesh.Attributes()->GetSculptLayers();
		const TConstArrayView<double> InLayerWeights = InLayers->GetLayerWeights();

		ParallelFor(InMesh.MaxVertexID(), [&InMesh, InLayers, &InLayerWeights, InExistingLayerEnd, &OutDeltas](int32 VertexID)
		{
			if (!InMesh.IsVertex(VertexID))
			{
				return;
			}

			FVector3d ExistingSurface(0, 0, 0);

			for (int32 LayerIndex = 0; LayerIndex < InExistingLayerEnd; ++LayerIndex)
			{
				FVector3d Offset;
				InLayers->GetLayer(LayerIndex)->GetValue(VertexID, Offset);
				ExistingSurface += Offset * (InLayerWeights.IsValidIndex(LayerIndex) ? InLayerWeights[LayerIndex] : 1.0);
			}

			OutDeltas.Delta[VertexID] = InMesh.GetVertex(VertexID) - ExistingSurface;
		});

		ResolveVertexOwners(InMesh, InFootprints, OutDeltas.Owner);

		int32 UnownedVertexCount = 0;

		for (int32 VertexID = 0; VertexID < OutDeltas.Owner.Num(); ++VertexID)
		{
			if ((OutDeltas.Owner[VertexID] == INDEX_NONE) && !OutDeltas.Delta[VertexID].IsZero() && InMesh.IsVertex(VertexID))
			{
				++UnownedVertexCount;
			}
		}

		return UnownedVertexCount;
	}

	// Commit stage 2: rebuild InOutModifierMesh's sculpt stack as { base (layer 0) + this modifier's captured block },
	//  reading offsets/weights/names from the committed mesh's source layers, and fold this modifier's owned share of
	//  the new edit displacement (InDeltas) into its fold layer.
	//  Returns false when the block has no layer able to carry that delta, i.e. it had to be dropped -- existing data
	//  is still committed either way.
	bool RebuildModifierSculptStack(Geometry::FDynamicMesh3&					InOutModifierMesh,
									const Geometry::FDynamicMeshSculptLayers&	InSourceLayers,
									TConstArrayView<int32>						InBlockLayers,
									int32										InModifierIndex,
									const FVertexEditDeltas&					InDeltas)
	{
		using namespace Geometry;

		const TConstArrayView<double> SourceWeights = InSourceLayers.GetLayerWeights();
		const int32 MaxVertexID = InOutModifierMesh.MaxVertexID();

		// Fold target = topmost block layer with a NON-ZERO weight.
		int32 FoldLayer = INDEX_NONE;
		double FoldWeight = 1.0;

		for (int32 BlockIndex = InBlockLayers.Num() - 1; BlockIndex >= 0; --BlockIndex)
		{
			const int32 CandidateLayer = InBlockLayers[BlockIndex];
			const double CandidateWeight = SourceWeights.IsValidIndex(CandidateLayer) ? SourceWeights[CandidateLayer] : 1.0;

			if (CandidateWeight != 0.0)
			{
				FoldLayer = CandidateLayer;
				FoldWeight = CandidateWeight;
				break;
			}
		}

		// Kept layer 0 = base; subsequent entries = this modifier's block (in stack order). The source layers live on
		//  the committed mesh and the template copy has no sculpt stack yet, so copy straight source -> dest.
		TArray<int32> KeptSourceLayers;
		
		KeptSourceLayers.Reserve(InBlockLayers.Num() + 1);
		KeptSourceLayers.Add(0); // base
		KeptSourceLayers.Append(InBlockLayers.GetData(), InBlockLayers.Num());

		InOutModifierMesh.Attributes()->EnableSculptLayers(KeptSourceLayers.Num());
		FDynamicMeshSculptLayers* ModifierLayers = InOutModifierMesh.Attributes()->GetSculptLayers();

		TArray<double> KeptWeights;
		KeptWeights.Reserve(KeptSourceLayers.Num());

		for (int32 KeptIndex = 0; KeptIndex < KeptSourceLayers.Num(); ++KeptIndex)
		{
			const int32 SourceLayerIndex = KeptSourceLayers[KeptIndex];
			const FDynamicMeshSculptLayerAttribute* SourceLayer = InSourceLayers.GetLayer(SourceLayerIndex);
			FDynamicMeshSculptLayerAttribute* DestLayer = ModifierLayers->GetLayer(KeptIndex);
			const bool bFoldEditDelta = (SourceLayerIndex == FoldLayer);

			ParallelFor(MaxVertexID, [&InOutModifierMesh, SourceLayer, DestLayer, bFoldEditDelta, &InDeltas, InModifierIndex, FoldWeight](int32 VertexID)
			{
				if (!InOutModifierMesh.IsVertex(VertexID))
				{
					return;
				}

				FVector3d Offset;
				SourceLayer->GetValue(VertexID, Offset);

				// Scaled by 1/FoldWeight so the layer's WEIGHTED contribution equals the raw delta.
				if (bFoldEditDelta && InDeltas.IsOwnedBy(VertexID, InModifierIndex))
				{
					Offset += InDeltas.Delta[VertexID] / FoldWeight;
				}

				DestLayer->SetValue(VertexID, Offset);
			});

			DestLayer->SetName(SourceLayer->GetName());
			KeptWeights.Add(SourceWeights.IsValidIndex(SourceLayerIndex) ? SourceWeights[SourceLayerIndex] : 1.0);
		}

		// Newly enabled layers default to weight 1: rebuild first (mesh == unweighted sum), then apply the weights.
		ModifierLayers->RebuildMesh();
		ModifierLayers->UpdateLayerWeights(KeptWeights);
		ModifierLayers->SetActiveLayer(KeptSourceLayers.Num() - 1);

		return FoldLayer != INDEX_NONE;
	}

	// Commit stage 3: remove the triangles InFootprint does not keep (overlaps are intentionally kept on both modifiers).
	//  InOutMesh must share the topology the footprint was computed on. Returns the triangles kept; does NOT compact.
	int32 TrimMeshToFootprint(Geometry::FDynamicMesh3& InOutMesh, const FModifierFootprint& InFootprint)
	{
		int32 KeptTriangleCount = 0;

		for (int32 TriangleID = 0; TriangleID < InOutMesh.MaxTriangleID(); ++TriangleID)
		{
			if (!InOutMesh.IsTriangle(TriangleID))
			{
				continue;
			}

			if (InFootprint.bKeepsTriangle[TriangleID])
			{
				++KeptTriangleCount;
			}
			else
			{
				InOutMesh.RemoveTriangle(TriangleID);
			}
		}

		return KeptTriangleCount;
	}

	// All selected modifiers share one editor component, so take the first that still resolves -- one stale weak
	//  pointer shouldn't abort an operation the survivors can complete. Null only when none of them resolve.
	UMeshPartitionEditorComponent* ResolveEditorComponent(TConstArrayView<TWeakObjectPtr<MeshPartition::UEditableModifierBase>> InEditableModifiers)
	{
		for (const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& EditableModifierWeak : InEditableModifiers)
		{
			const MeshPartition::UEditableModifierBase* EditableModifier = EditableModifierWeak.Get();

			if (UMeshPartitionEditorComponent* EditorComponent = EditableModifier ? EditableModifier->GetMeshPartitionEditorComponent() : nullptr)
			{
				return EditorComponent;
			}
		}

		return nullptr;
	}

	// The definition driving a selection's layer priorities, falling back to the default when the component has none.
	const UMeshPartitionDefinition& ResolveDefinition(const UMeshPartitionEditorComponent& InEditorComponent)
	{
		const UMeshPartitionDefinition* Definition = InEditorComponent.GetMegaMeshDefinition()
													 ? InEditorComponent.GetMegaMeshDefinition()
													 : UMeshPartitionDefinition::GetDefaultMegaMeshDefinition();

		return *Definition;
	}

	// Everything the edit, commit and visibility paths resolve off the selection. Resolved once per operation: the
	//  selected modifiers all share one editor component, so its definition drives the whole selection's stack order.
	struct FEditContext
	{
		UMeshPartitionEditorComponent* EditorComponent = nullptr;
		const UMeshPartitionDefinition* Definition = nullptr;
		FOrderedEditableModifiers Ordered;
	};

	// False when no selected modifier still resolves to an editor component.
	bool TryResolveEditContext(TConstArrayView<TWeakObjectPtr<MeshPartition::UEditableModifierBase>> InEditableModifiers, FEditContext& OutContext)
	{
		OutContext.EditorComponent = ResolveEditorComponent(InEditableModifiers);

		if (!OutContext.EditorComponent)
		{
			return false;
		}

		OutContext.Definition = &ResolveDefinition(*OutContext.EditorComponent);
		OutContext.Ordered = GatherOrderedEditableModifiers(InEditableModifiers, OutContext.Definition->GetModifierTypePriorities());

		return !OutContext.Ordered.Modifiers.IsEmpty();
	}

	// Collapses the modifier stack up to the last selected editable modifier into a single mesh, restricted to the
	//  selected modifiers' bounds and expressed in InTargetTransform's space.
	//  Mirrors UModifierToolTarget::BuildModifiedMeshUpToTarget.
	Geometry::FDynamicMesh3 BuildModifiedMeshUpToTarget(const FEditContext& InContext, const FTransform& InTargetTransform)
	{
		using namespace UE::Geometry;

		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UMultiModifierToolTarget::BuildModifiedMeshUpToTarget);

		FDynamicMesh3 Result;

		TArray<MeshPartition::UModifierComponent*> ModifiersToProcess;
		InContext.EditorComponent->GetModifiersAffectingBounds(ModifiersToProcess, InContext.Ordered.FlattenAxisAlignedBounds());

		MeshPartition::FBuilderSettings BuilderSettings;
		BuilderSettings.bCacheResult = true;
		BuilderSettings.ModifiersToProcess = MoveTemp(ModifiersToProcess);
		BuilderSettings.Transform = InContext.EditorComponent->GetOwner()->GetTransform();
		BuilderSettings.ModifierFilter = MakeBaseFilterExcludingSelected(InContext.Ordered);
		// Restrict the output triangles to the selected modifiers' bounds.
		BuilderSettings.FilterBounds = InContext.Ordered.FlattenWorldBounds();
		BuilderSettings.FilterBoundsMode = MeshPartition::EFilterBoundsMode::Inclusive;
		BuilderSettings.MaxSectionComplexity = FMathd::MaxReal;
		BuilderSettings.TypePriorities = InContext.Definition->GetModifierTypePriorities();
		BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(InContext.Definition);

		TArray<MeshPartition::FBuildTaskHandle> BuildTaskHandles = UE::MeshPartition::Build::LaunchBuilds(BuilderSettings);

		if (!ensure(BuildTaskHandles.Num() == 1))
		{
			return Result;
		}

		MeshPartition::FBuildTaskHandle& TaskHandle = BuildTaskHandles[0];
		TSharedPtr<const FMeshData> BuiltMesh = TaskHandle.GetTask()->GetMesh();

		if (!ensure(BuiltMesh))
		{
			return Result;
		}

		BuiltMesh->ConvertToDynamicMesh(Result);
		WeldBuiltMeshSeams(Result);

		// The build output is in the editor component owner's space; bring it into the target transform space.
		const FTransformSRT3d EditorMeshTransform(InContext.EditorComponent->GetOwner()->GetTransform());
		const FTransformSRT3d TargetSpaceTransform(InTargetTransform);

		MeshTransforms::ApplyTransform(Result,
		[&EditorMeshTransform, &TargetSpaceTransform](const FVector3d& Pos) -> FVector3d
		{
			return TargetSpaceTransform.InverseTransformPosition(EditorMeshTransform.TransformPosition(Pos));
		},
		[&EditorMeshTransform, &TargetSpaceTransform](const FVector3f Normal) -> FVector3f
		{
			return (FVector3f)TargetSpaceTransform.InverseTransformNormal(EditorMeshTransform.TransformNormal((FVector3d)Normal));
		});

		return Result;
	}

	// Prepare one modifier on its OWN copy of the base so projections never overwrite each other. PrepareForEdit
	//  projects in the modifier's component space, so the copy is moved there and back (ApplyTransformInverse rather
	//  than Inverse(), which can't represent non-uniform scales).
	//  Returns false when the modifier produced no offset layers or diverged in topology.
	bool PrepareModifierRegionMesh(const Geometry::FDynamicMesh3&			InBaseMesh,
								   MeshPartition::UEditableModifierBase&	InModifier,
								   const Geometry::FTransformSRT3d&			InTargetTransform,
								   const Geometry::FDynamicMesh3&			InComposedMesh,
								   Geometry::FDynamicMesh3&					OutRegionMesh,
								   TArray<float>&							OutVertexProjectionScales)
	{
		using namespace Geometry;

		OutRegionMesh = InBaseMesh;
		const FTransformSRT3d ComponentToWorld((FTransform)InModifier.GetComponentToWorld());

		MeshTransforms::ApplyTransform(OutRegionMesh, InTargetTransform, true);
		MeshTransforms::ApplyTransformInverse(OutRegionMesh, ComponentToWorld, true);

		InModifier.PrepareForEdit(OutRegionMesh, OutVertexProjectionScales);

		MeshTransforms::ApplyTransform(OutRegionMesh, ComponentToWorld, true);
		MeshTransforms::ApplyTransformInverse(OutRegionMesh, InTargetTransform, true);

		if (!OutRegionMesh.HasAttributes() || (OutRegionMesh.Attributes()->NumSculptLayers() < 2)
			|| (OutRegionMesh.MaxVertexID() != InComposedMesh.MaxVertexID()))
		{
			ensureMsgf(OutRegionMesh.MaxVertexID() == InComposedMesh.MaxVertexID(),
				TEXT("PrepareForEdit changed mesh topology; cannot compose modifier '%s' sculpt layers."), *InModifier.GetName());

			UE_LOGF(LogMegaMeshModelingToolset, Warning,
					"Editable modifier '%ls' could not be prepared for editing; it takes no part in this edit and anything sculpted over it will be dropped on commit.",
					*InModifier.GetName());

			return false;
		}

		return true;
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

	// Never returns null: appends a new layer when InChannelName isn't found.
	Geometry::FDynamicMeshWeightAttribute* FindOrAddWeightLayerByName(Geometry::FDynamicMeshAttributeSet& InOutAttributes, FName InChannelName)
	{
		using namespace Geometry;

		if (FDynamicMeshWeightAttribute* ExistingWeight = FindWeightLayerByName(InOutAttributes, InChannelName))
		{
			return ExistingWeight;
		}

		const int32 NewWeightIndex = InOutAttributes.NumWeightLayers();

		InOutAttributes.SetNumWeightLayers(NewWeightIndex + 1);
		FDynamicMeshWeightAttribute* NewWeight = InOutAttributes.GetWeightLayer(NewWeightIndex);
		NewWeight->SetName(InChannelName);

		return NewWeight;
	}

	// Blend strength a modifier needs before it may outrank a weaker writer of the same channel.
	constexpr float MinChannelWriterAuthority = 0.05f;

	// A writer below MinChannelWriterAuthority amplifies the edit it carries, so it is only picked where nothing stronger
	//  composed. Only modifiers containing the vertex compete: the build may skip a rim, so a rim never writes.
	int32 GetChannelWriterRank(const bool bInStrongWriter)
	{
		return bInStrongWriter ? 1 : 0;
	}

	bool IsChannelComposable(const MeshPartition::FEditWeightChannelInfo& InChannelInfo)
	{
		return !InChannelInfo.bInternalChannel
			&& (InChannelInfo.Method != MeshPartition::EEditWeightChannelMethod::Disabled)
			&& (FMath::Abs(InChannelInfo.BlendWeight) > KINDA_SMALL_NUMBER);
	}

	void RecordChannelValues(const Geometry::FDynamicMesh3& InMesh, const Geometry::FDynamicMeshWeightAttribute& InWeight, TArray<float>& OutValues)
	{
		OutValues.SetNumZeroed(InMesh.MaxVertexID());

		ParallelFor(InMesh.MaxVertexID(), [&InMesh, &InWeight, &OutValues](int32 VertexID)
		{
			if (InMesh.IsVertex(VertexID))
			{
				InWeight.GetValue(VertexID, &OutValues[VertexID]);
			}
		});
	}

	void SnapshotComposedChannels(const Geometry::FDynamicMesh3& InComposedMesh, TMap<FName, TArray<float>>& OutComposedValues)
	{
		using namespace Geometry;

		OutComposedValues.Empty();

		if (!InComposedMesh.HasAttributes())
		{
			return;
		}

		const FDynamicMeshAttributeSet* ComposedAttributes = InComposedMesh.Attributes();

		for (int32 WeightIndex = 0; WeightIndex < ComposedAttributes->NumWeightLayers(); ++WeightIndex)
		{
			const FDynamicMeshWeightAttribute* ComposedWeight = ComposedAttributes->GetWeightLayer(WeightIndex);
			RecordChannelValues(InComposedMesh, *ComposedWeight, OutComposedValues.Add(ComposedWeight->GetName()));
		}
	}
}

void UMultiModifierToolTarget::Initialize(const TArray<TObjectPtr<MeshPartition::UEditableModifierBase>>& InEditableModifiers)
{
	using namespace UE::Geometry;

	EditableModifiers.Reset(InEditableModifiers.Num());

	for (const TObjectPtr<MeshPartition::UEditableModifierBase>& EditableModifier : InEditableModifiers)
	{
		if (!::IsValid(EditableModifier))
		{
			continue;
		}

		// Use the transform of the first valid modifier.
		if (EditableModifiers.IsEmpty())
		{
			TargetTransform = EditableModifier->GetComponentToWorld();
		}

		EditableModifiers.Add(EditableModifier);
	}
}

Geometry::FDynamicMesh3 UMultiModifierToolTarget::BuildEditableMeshForEdit()
{
	using namespace UE::Geometry;
	using namespace MeshPartitionMultiModifierToolTargetLocals;

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UMultiModifierToolTarget::BuildEditableMeshForEdit);

	FEditContext Context;

	if (!TryResolveEditContext(EditableModifiers, Context))
	{
		return FDynamicMesh3();
	}

	const FOrderedEditableModifiers& Ordered = Context.Ordered;
	FDynamicMesh3 BaseMesh = BuildModifiedMeshUpToTarget(Context, TargetTransform);

	if (BaseMesh.TriangleCount() == 0)
	{
		return BaseMesh;
	}

	BaseMesh.CompactInPlace(); // stable vertex IDs for cross-copy layer transfer (all copies share this topology)

	FDynamicMesh3 ComposedMesh(BaseMesh);

	if (!ComposedMesh.HasAttributes())
	{
		ComposedMesh.EnableAttributes();
	}

	ComposedMesh.Attributes()->EnableSculptLayers(1); // layer 0 = base (initialized from the current positions)

	// Weights for the composed stack, accumulated alongside the layers (base = 1).
	TArray<double> ComposedWeights;
	ComposedWeights.Add(1.0);

	// Record each layout slot's owning modifier so commit can map blocks back by identity even if a modifier is
	//  invalidated in the meantime.
	//  The channel provenance is indexed by the same slots, so the two are reset together.
	EditableLayout.Reset(Ordered.Modifiers.Num());
	ChannelProvenance.Reset(Ordered.Modifiers.Num());

	for (MeshPartition::UEditableModifierBase* OrderedModifier : Ordered.Modifiers)
	{
		EditableLayout.Keys.Add(OrderedModifier);
	}

	SnapshotComposedChannels(ComposedMesh, ChannelProvenance.ComposedBeforeModifiers);

	int32 NumComposedBlocks = 0;

	for (int32 ModifierIndex = 0; ModifierIndex < Ordered.Modifiers.Num(); ++ModifierIndex)
	{
		MeshPartition::UEditableModifierBase* EditableModifier = Ordered.Modifiers[ModifierIndex];

		if (EditableModifier == nullptr)
		{
			continue;
		}

		FDynamicMesh3 RegionMesh;
		TArray<float> VertexProjectionScales;

		if (!PrepareModifierRegionMesh(BaseMesh, *EditableModifier, (FTransformSRT3d)TargetTransform, ComposedMesh, RegionMesh, VertexProjectionScales))
		{
			continue;
		}

		AppendModifierSculptBlock(ModifierIndex, RegionMesh, ComposedMesh, ComposedWeights);
		++NumComposedBlocks;

		ComposeModifierChannels(ModifierIndex, *EditableModifier, RegionMesh, Ordered.WorldBounds[ModifierIndex],
								VertexProjectionScales, ComposedMesh);
	}

	// After every modifier composed: the baseline the commit-time difference isolates the tool's edit against.
	SnapshotComposedChannels(ComposedMesh, ChannelProvenance.ComposedAtBuild);

	if (NumComposedBlocks > 0)
	{
		FinalizeComposedEditStack(ComposedMesh, ComposedWeights);
	}
	else
	{
		// Refuse the edit rather than compose [ base | empty edit layer ]: with no block to fold a stroke into, commit
		//  would drop every vertex the artist moved while the layout still looked valid to split by.
		UE_LOGF(LogMegaMeshModelingToolset, Error,
				"None of the %d selected editable modifiers could be prepared for editing; no edit stack was composed and this edit cannot be committed.",
				Ordered.Modifiers.Num());

		EditableLayout.MarkEditRefused();
	}

	// Rasterize the channel texture + (re)create the MID so the edit preview renders the MeshPartition material.
	ChannelPreview.InvalidateCachedTopology();
	ChannelPreview.UpdateRenderTexture(ComposedMesh, Context.EditorComponent, TargetTransform, this);

	return ComposedMesh;
}

void UMultiModifierToolTarget::AppendModifierSculptBlock(int32 							InModifierIndex,
														 const Geometry::FDynamicMesh3& InRegionMesh,
														 Geometry::FDynamicMesh3& 		InOutComposedMesh,
														 TArray<double>& 				InOutComposedWeights)
{
	using namespace UE::Geometry;

	const FDynamicMeshSculptLayers* RegionLayers = InRegionMesh.Attributes()->GetSculptLayers();
	const TConstArrayView<double> RegionWeights = RegionLayers->GetLayerWeights();
	const int32 RegionNumLayers = RegionLayers->NumLayers();

	// Append this modifier's offset layers (1..N) as a contiguous block; record its position.
	const int32 DestBlockStart = InOutComposedMesh.Attributes()->NumSculptLayers();
	InOutComposedMesh.Attributes()->EnableSculptLayers(DestBlockStart + (RegionNumLayers - 1));
	FDynamicMeshSculptLayers* ComposedLayers = InOutComposedMesh.Attributes()->GetSculptLayers();

	EditableLayout.BlockStart[InModifierIndex] = DestBlockStart;
	EditableLayout.BlockCount[InModifierIndex] = RegionNumLayers - 1;

	for (int32 SourceLayer = 1; SourceLayer < RegionNumLayers; ++SourceLayer)
	{
		const int32 DestLayer = DestBlockStart + (SourceLayer - 1);
		const FDynamicMeshSculptLayerAttribute* SourceAttribute = RegionLayers->GetLayer(SourceLayer);
		FDynamicMeshSculptLayerAttribute* DestAttribute = ComposedLayers->GetLayer(DestLayer);

		// Region and composed share topology, so every vertex writes its own slot in the already-sized dest layer.
		ParallelFor(InOutComposedMesh.MaxVertexID(), [&InOutComposedMesh, SourceAttribute, DestAttribute](int32 VertexID)
		{
			if (!InOutComposedMesh.IsVertex(VertexID))
			{
				return;
			}

			FVector3d Offset;
			SourceAttribute->GetValue(VertexID, Offset);
			DestAttribute->SetValue(VertexID, Offset);
		});

		DestAttribute->SetName(SourceAttribute->GetName());
		InOutComposedWeights.Add(RegionWeights.IsValidIndex(SourceLayer) ? RegionWeights[SourceLayer] : 1.0);
	}
}

void UMultiModifierToolTarget::ComposeModifierChannels(int32										InLayoutIndex,
													   const MeshPartition::UEditableModifierBase&	InModifier,
													   const Geometry::FDynamicMesh3&				InRegionMesh,
													   TConstArrayView<Geometry::FOrientedBox3d>	InModifierWorldBounds,
													   TConstArrayView<float>						InVertexProjectionScales,
													   Geometry::FDynamicMesh3&						InOutComposedMesh)
{
	using namespace UE::Geometry;
	using namespace MeshPartitionMultiModifierToolTargetLocals;

	if (!InRegionMesh.HasAttributes() || !InOutComposedMesh.HasAttributes() || !ChannelProvenance.PerModifierValues.IsValidIndex(InLayoutIndex))
	{
		return;
	}

	TArray<MeshPartition::FEditWeightChannelInfo> Channels;

	InModifier.GetEditWeightChannels(Channels);

	TMap<FName, TArray<float>>& ModifierValues = ChannelProvenance.PerModifierValues[InLayoutIndex];
	const FDynamicMeshAttributeSet* RegionAttributes = InRegionMesh.Attributes();
	bool bAnyComposable = false;

	// Recorded even for channels that must not be composed: commit replaces the modifier's whole stored mesh, so
	//  anything not recorded here is lost.
	for (const MeshPartition::FEditWeightChannelInfo& ChannelInfo : Channels)
	{
		const FDynamicMeshWeightAttribute* RegionWeight = FindWeightLayerByName(*RegionAttributes, ChannelInfo.ChannelName);

		if (RegionWeight == nullptr)
		{
			continue;
		}

		RecordChannelValues(InRegionMesh, *RegionWeight, ModifierValues.Add(ChannelInfo.ChannelName));
		bAnyComposable |= IsChannelComposable(ChannelInfo);
	}

	if (!bAnyComposable)
	{
		return;
	}

	// The builder projects the modifier's whole committed patch, rim included, so that is where it composes.
	const FModifierFootprint Footprint = ComputeModifierFootprint(InOutComposedMesh, InModifierWorldBounds, (FTransformSRT3d)TargetTransform);

	for (const MeshPartition::FEditWeightChannelInfo& ChannelInfo : Channels)
	{
		const TArray<float>* RegionValues = IsChannelComposable(ChannelInfo) ? ModifierValues.Find(ChannelInfo.ChannelName) : nullptr;

		if (RegionValues == nullptr)
		{
			continue;
		}

		const TArray<float>* BaseValues = ChannelProvenance.ComposedBeforeModifiers.Find(ChannelInfo.ChannelName);
		FDynamicMeshWeightAttribute* ComposedWeight = FindOrAddWeightLayerByName(*InOutComposedMesh.Attributes(), ChannelInfo.ChannelName);
		TArray<FComposedChannelProvenance::FChannelWriter>& ChannelWriters = ChannelProvenance.ChannelWriters.FindOrAdd(ChannelInfo.ChannelName);

		ChannelWriters.SetNum(InOutComposedMesh.MaxVertexID());

		const bool bAddMethod = (ChannelInfo.Method == MeshPartition::EEditWeightChannelMethod::Add);
		const bool bHasProjectionScales = !InVertexProjectionScales.IsEmpty();
		TArray<bool>* bSetComposition = nullptr;

		if (!bAddMethod)
		{
			bSetComposition = &ChannelProvenance.PerModifierSetComposition[InLayoutIndex].Add(ChannelInfo.ChannelName);
			bSetComposition->Init(false, InOutComposedMesh.MaxVertexID());
		}

		ParallelFor(InOutComposedMesh.MaxVertexID(), [&Footprint, RegionValues, BaseValues, ComposedWeight, &ChannelWriters, bSetComposition, &ChannelInfo, &InVertexProjectionScales, InLayoutIndex, bAddMethod, bHasProjectionScales](int32 VertexID)
		{
			if (!Footprint.bKeepsVertex[VertexID] || !RegionValues->IsValidIndex(VertexID))
			{
				return;
			}

			const float ProjectionScale = InVertexProjectionScales.IsValidIndex(VertexID) ? InVertexProjectionScales[VertexID] : 1.f;

			if (ProjectionScale <= 0.f)
			{
				return;
			}

			const float RegionValue = (*RegionValues)[VertexID] / ProjectionScale;
			const float BlendWeight = ProjectionScale * ChannelInfo.BlendWeight;
			float ComposedValue = 0.f;

			ComposedWeight->GetValue(VertexID, &ComposedValue);

			if (bAddMethod)
			{
				// Without projection scales, a zero is the only trace of a miss. With them, a hit adding zero still
				//  makes this modifier able to carry an edit here.
				if (!bHasProjectionScales && (RegionValue == 0.f))
				{
					return;
				}

				ComposedValue += RegionValue * BlendWeight;
			}
			else
			{
				const float BaseValue = (BaseValues && BaseValues->IsValidIndex(VertexID)) ? (*BaseValues)[VertexID] : 0.f;

				if (!bHasProjectionScales && (RegionValue == BaseValue))
				{
					return;
				}

				// Matches the builder: scaling a Set channel down lerps towards what is already there.
				ComposedValue = FMath::Lerp(ComposedValue, RegionValue, BlendWeight);
				(*bSetComposition)[VertexID] = true;
			}

			ComposedWeight->SetScalarValue(VertexID, ChannelInfo.bClampRange ? FMath::Clamp(ComposedValue, 0.f, 1.f) : ComposedValue);

			const float WriterAuthority = FMath::Abs(BlendWeight);
			const int32 WriterRank = GetChannelWriterRank(WriterAuthority >= MinChannelWriterAuthority);

			if (Footprint.bContainsVertex[VertexID] && TakesOverEditOwnership(WriterRank, ChannelWriters[VertexID].Rank))
			{
				const float ClampedBlendWeight = FMath::Max(WriterAuthority, MinChannelWriterAuthority) * ((BlendWeight < 0.f) ? -1.f : 1.f);

				ChannelWriters[VertexID] = FComposedChannelProvenance::FChannelWriter{ InLayoutIndex, 1.f / ClampedBlendWeight, WriterRank };
			}
		});
	}
}

void UMultiModifierToolTarget::RestoreModifierChannelValues(Geometry::FDynamicMesh3&	InOutModifierMesh,
															int32						InLayoutIndex,
															int32						InModifierIndex,
															TConstArrayView<int32>		InVertexOwners,
															TConstArrayView<bool>		InContainedVertices)
{
	using namespace UE::Geometry;
	using namespace MeshPartitionMultiModifierToolTargetLocals;

	if (!InOutModifierMesh.HasAttributes())
	{
		return;
	}

	const TMap<FName, TArray<float>>* ModifierChannelValues = ChannelProvenance.FindModifierChannels(InLayoutIndex);
	FDynamicMeshAttributeSet* ModifierAttributes = InOutModifierMesh.Attributes();

	for (int32 WeightIndex = 0; WeightIndex < ModifierAttributes->NumWeightLayers(); ++WeightIndex)
	{
		FDynamicMeshWeightAttribute* ModifierWeight = ModifierAttributes->GetWeightLayer(WeightIndex);
		const FName ChannelName = ModifierWeight->GetName();
		const TArray<float>* OwnValues = ModifierChannelValues ? ModifierChannelValues->Find(ChannelName) : nullptr;

		const TArray<float>* BuiltValues = ChannelProvenance.ComposedAtBuild.Find(ChannelName);
		const TArray<FComposedChannelProvenance::FChannelWriter>* VertexWriters = ChannelProvenance.FindChannelWriters(ChannelName);
		const TArray<bool>* bSetComposition = ChannelProvenance.FindModifierSetComposition(InLayoutIndex, ChannelName);

		if (!OwnValues && !BuiltValues && !VertexWriters)
		{
			continue;
		}

		TArray<bool> TaskKeptChannel;

		ParallelForWithTaskContext(TaskKeptChannel, InOutModifierMesh.MaxVertexID(),
			[&InOutModifierMesh, ModifierWeight, VertexWriters, bSetComposition, BuiltValues, OwnValues, &InVertexOwners, &InContainedVertices, InLayoutIndex, InModifierIndex](bool& bTaskKeptChannel, int32 VertexID)
		{
			if (!InOutModifierMesh.IsVertex(VertexID))
			{
				return;
			}

			const FComposedChannelProvenance::FChannelWriter* Writer = FComposedChannelProvenance::FindVertexWriter(VertexWriters, VertexID);
			const bool bSetsAfterWriter = (Writer != nullptr) && (bSetComposition != nullptr) && (InLayoutIndex > Writer->LayoutIndex);
			// The build may skip a rim (round-off, or an earlier modifier's sideways offset), so a rim never takes the edit.
			const bool bOnRim = InContainedVertices.IsValidIndex(VertexID) && !InContainedVertices[VertexID];
			float EditScale = 0.f;

			if (Writer == nullptr)
			{
				EditScale = (!bOnRim && InVertexOwners.IsValidIndex(VertexID) && (InVertexOwners[VertexID] == InModifierIndex)) ? 1.f : 0.f;
			}
			else if (Writer->LayoutIndex == InLayoutIndex)
			{
				EditScale = Writer->EditScale;
			}
			else if (!bOnRim && bSetsAfterWriter && bSetComposition->IsValidIndex(VertexID) && (*bSetComposition)[VertexID])
			{
				// Lerp(Prev + Edit, Stored + Edit, W) == Lerp(Prev, Stored, W) + Edit, whatever W (bClampRange aside).
				EditScale = 1.f;
			}

			float CommittedValue = 0.f;

			ModifierWeight->GetValue(VertexID, &CommittedValue);

			const float BuiltValue = (BuiltValues && BuiltValues->IsValidIndex(VertexID)) ? (*BuiltValues)[VertexID] : 0.f;
			const float EditDelta = (CommittedValue - BuiltValue) * EditScale;
			const float OwnValue = (OwnValues && OwnValues->IsValidIndex(VertexID)) ? (*OwnValues)[VertexID] : 0.f;
			// A Set rim after the writer stores what the writer gives, so it changes nothing wherever the build applies it.
			const float StoredValue = (bOnRim && bSetsAfterWriter) ? CommittedValue : (OwnValue + EditDelta);

			ModifierWeight->SetScalarValue(VertexID, StoredValue);

			// Written only where an edit landed, so the tasks' shared flag bytes stay cold in the common case.
			if (EditDelta != 0.f)
			{
				bTaskKeptChannel = true;
			}
		});

		bool bKeepChannel = (OwnValues != nullptr);

		for (const bool bTaskKeptOne : TaskKeptChannel)
		{
			bKeepChannel |= bTaskKeptOne;
		}

		if (!bKeepChannel)
		{
			ModifierAttributes->RemoveWeightLayer(WeightIndex);
			--WeightIndex;
		}
	}

	if (!ModifierChannelValues)
	{
		return;
	}

	for (const TPair<FName, TArray<float>>& RecordedChannel : *ModifierChannelValues)
	{
		if (FindWeightLayerByName(*ModifierAttributes, RecordedChannel.Key))
		{
			continue;
		}

		FDynamicMeshWeightAttribute* RestoredWeight = FindOrAddWeightLayerByName(*ModifierAttributes, RecordedChannel.Key);

		ParallelFor(InOutModifierMesh.MaxVertexID(), [&InOutModifierMesh, RestoredWeight, &RecordedChannel](int32 VertexID)
		{
			if (InOutModifierMesh.IsVertex(VertexID))
			{
				RestoredWeight->SetScalarValue(VertexID, RecordedChannel.Value.IsValidIndex(VertexID) ? RecordedChannel.Value[VertexID] : 0.f);
			}
		});
	}
}

void UMultiModifierToolTarget::FinalizeComposedEditStack(Geometry::FDynamicMesh3& 	InOutComposedMesh,
														 TArray<double>& 			InOutComposedWeights)
{
	using namespace UE::Geometry;

	// Add the empty top layer the brush will sculpt into; everything at/after this index is new edit data.
	const int32 EditLayerIndex = InOutComposedMesh.Attributes()->NumSculptLayers();
	EditableLayout.FirstEditLayer = EditLayerIndex;
	InOutComposedMesh.Attributes()->EnableSculptLayers(EditLayerIndex + 1);
	FDynamicMeshSculptLayers* ComposedLayers = InOutComposedMesh.Attributes()->GetSculptLayers();
	ComposedLayers->GetLayer(EditLayerIndex)->SetName(FName(TEXT("MultiModifierEdit")));
	InOutComposedWeights.Add(1.0);

	// Newly added layers default to weight 1: rebuild first (mesh == unweighted sum), then apply the captured
	//  weights, then make the empty edit layer active so the tool sculpts into it.
	ComposedLayers->RebuildMesh();
	ComposedLayers->UpdateLayerWeights(InOutComposedWeights);
	ComposedLayers->SetActiveLayer(EditLayerIndex);

	// Vertices moved with the layers; refresh overlay normals so the preview/tool start lit correctly.
	FMeshNormals::QuickRecomputeOverlayNormals(InOutComposedMesh);
}

void UMultiModifierToolTarget::SplitMeshesToModifiers(const Geometry::FDynamicMesh3& InMesh)
{
	using namespace UE::Geometry;
	using namespace MeshPartitionMultiModifierToolTargetLocals;

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UMultiModifierToolTarget::SplitMeshesToModifiers);

	FEditContext Context;

	if (!TryResolveEditContext(EditableModifiers, Context))
	{
		return;
	}

	const FOrderedEditableModifiers& Ordered = Context.Ordered;

	if (!InMesh.HasAttributes() || InMesh.Attributes()->NumSculptLayers() < 1)
	{
		ensureMsgf(false, TEXT("Committed editable mesh has no sculpt layers; cannot split back to modifiers."));
		return;
	}

	if (EditableLayout.bRefusedEdit)
	{
		// No block to fold the stroke into; report the loss instead of tripping the ensure below.
		UE_LOGF(LogMegaMeshModelingToolset, Warning,
				"This edit was never composed onto any modifier's sculpt layers, so there is nothing to commit it into; the edit was discarded.");

		return;
	}

	if (!EditableLayout.IsRecorded())
	{
		// GetDynamicMesh / BuildEditableMeshForEdit wasn't run; no layout to split by.
		ensureMsgf(false, TEXT("Editable layer layout missing; commit cannot map sculpt layers back to modifiers."));
		return;
	}

	// A modifier can be invalidated between build and commit (GC, undo, external edit). Blocks are matched by
	//  identity below, so the survivors still commit -- warn about the lost ones rather than dropping the stroke.
	if (Ordered.Modifiers.Num() != EditableLayout.Keys.Num())
	{
		UE_LOGF(LogMegaMeshModelingToolset, Warning,
				"%d of %d editable modifiers were invalidated between build and commit; committing the surviving modifiers only.",
				EditableLayout.Keys.Num() - Ordered.Modifiers.Num(), EditableLayout.Keys.Num());
	}

	const int32 NumLayers = InMesh.Attributes()->GetSculptLayers()->NumLayers();

	// A missing edit layer is fine (the tool sculpted positions only), but a stack shorter than that has lost blocks we
	//  composed, and the delta below would fold their displacement into whichever modifier survived over those vertices.
	if (NumLayers < EditableLayout.FirstEditLayer)
	{
		ensureMsgf(false, TEXT("Committed mesh has %d sculpt layers, fewer than the %d composed below the edit layer; commit cannot map them back to modifiers."),
				   NumLayers, EditableLayout.FirstEditLayer);

		return;
	}

	// Everything before the edit layer is existing data. Measuring the delta against it recovers the stroke whether
	//  the tool baked it into the edit layer or (as the mesh sculpt tool does) only moved the vertex positions.
	const int32 ExistingLayerEnd = EditableLayout.FirstEditLayer;

	// Every per-modifier mesh below is a copy of InMesh, so one footprint each serves both the attribution and the trim.
	TArray<FModifierFootprint> Footprints;

	Footprints.Reserve(Ordered.Modifiers.Num());

	for (const TArray<FOrientedBox3d>& ModifierWorldBounds : Ordered.WorldBounds)
	{
		Footprints.Add(ComputeModifierFootprint(InMesh, ModifierWorldBounds, (FTransformSRT3d)TargetTransform));
	}

	FVertexEditDeltas VertexDeltas;
	const int32 UnownedVertexCount = ComputeVertexEditDeltas(InMesh, ExistingLayerEnd, Footprints, VertexDeltas);

	if (UnownedVertexCount > 0)
	{
		UE_LOGF(LogMegaMeshModelingToolset, Verbose,
				"%d displaced vertices lie in no modifier's committed region; their displacement was dropped (not committed by any modifier).",
				UnownedVertexCount);
	}

	FDynamicMesh3 StackStrippedTemplate(InMesh);
	StackStrippedTemplate.Attributes()->DiscardSculptLayers();

	// Read straight from InMesh; the stripped template no longer has a sculpt stack.
	const FDynamicMeshSculptLayers* SourceLayers = InMesh.Attributes()->GetSculptLayers();
	// One transaction for the whole commit; each modifier's ApplyEditWithMesh nests into it.
	FScopedTransaction Transaction(NSLOCTEXT("MeshPartition", "MultiModifierToolTarget_CommitEditableModifiers", "Edit Mesh Partition Modifiers"));

	for (int32 ModifierIndex = 0; ModifierIndex < Ordered.Modifiers.Num(); ++ModifierIndex)
	{
		MeshPartition::UEditableModifierBase* EditableModifier = Ordered.Modifiers[ModifierIndex];

		if (EditableModifier == nullptr)
		{
			continue;
		}

		const int32 LayoutIndex = EditableLayout.IndexOfModifier(EditableModifier);

		if (LayoutIndex == INDEX_NONE)
		{
			UE_LOGF(LogMegaMeshModelingToolset, Warning, "Editable modifier has no recorded layer block at commit; skipping it.");
			continue;
		}

		// This modifier's block layers as source-stack indices, skipping the base (0) and the edit layer onward.
		const int32 BlockStart = EditableLayout.BlockStart[LayoutIndex];
		const int32 BlockCount = EditableLayout.BlockCount[LayoutIndex];

		TArray<int32> BlockLayers;

		for (int32 BlockOffset = 0; BlockOffset < BlockCount; ++BlockOffset)
		{
			const int32 LayerIndex = BlockStart + BlockOffset;

			if ((LayerIndex >= 1) && (LayerIndex < EditableLayout.FirstEditLayer))
			{
				BlockLayers.Add(LayerIndex);
			}
		}

		if (BlockLayers.IsEmpty())
		{
			if (VertexDeltas.OwnsAnyDisplacement(ModifierIndex))
			{
				UE_LOGF(LogMegaMeshModelingToolset, Warning,
						"Editable modifier '%ls' contributed no sculpt-layer block to this edit; its share of the new displacement was dropped.",
						*EditableModifier->GetName());
			}
			else
			{
				UE_LOGF(LogMegaMeshModelingToolset, Verbose,
						"Editable modifier '%ls' contributed no sculpt-layer block; leaving it untouched on commit.",
						*EditableModifier->GetName());
			}

			continue;
		}

		// Rebuild { base + block } on a fresh copy of the stripped template, folding this modifier's owned edit delta.
		FDynamicMesh3 ModifierMesh(StackStrippedTemplate);
		const bool bFoldedEditDelta = RebuildModifierSculptStack(ModifierMesh, *SourceLayers, BlockLayers, ModifierIndex, VertexDeltas);

		// Every block layer is muted (weight 0), so new displacement cannot survive the weighted sum. Existing data
		//  still commits; only this modifier's share of the stroke is lost.
		if (!bFoldedEditDelta && VertexDeltas.OwnsAnyDisplacement(ModifierIndex))
		{
			UE_LOGF(LogMegaMeshModelingToolset, Warning,
					"Editable modifier '%ls' has no sculpt layer with a non-zero weight; its share of the new displacement was dropped (existing data still committed).",
					*EditableModifier->GetName());
		}

		// Trim to this modifier's own footprint; drop the modifier if nothing survives.
		const int32 KeptTriangleCount = TrimMeshToFootprint(ModifierMesh, Footprints[ModifierIndex]);

		if (KeptTriangleCount == 0)
		{
			UE_LOGF(LogMegaMeshModelingToolset, Warning,
					"Editable modifier '%ls' had no triangles within its bounds after trimming; skipping its commit (edit dropped).",
					*EditableModifier->GetName());
			continue;
		}

		RestoreModifierChannelValues(ModifierMesh, LayoutIndex, ModifierIndex, VertexDeltas.Owner, Footprints[ModifierIndex].bContainsVertex);

		ModifierMesh.CompactInPlace();

		// Bring the mesh into the modifier's component space (carries the sculpt layers). Separate inverse
		//  transform since FTransform::Inverse() can't handle non-uniform scales.
		const FTransformSRT3d ComponentToWorld((FTransform)EditableModifier->GetComponentToWorld());

		MeshTransforms::ApplyTransform(ModifierMesh, (FTransformSRT3d)TargetTransform, true);
		MeshTransforms::ApplyTransformInverse(ModifierMesh, ComponentToWorld, true);

		EditableModifier->RegisterChannelsPresentInMesh(ModifierMesh);
		EditableModifier->ApplyEditWithMesh(ModifierMesh);
	}
}

void UMultiModifierToolTarget::BeginDestroy()
{
	// In case the tool never ended the edit session: undo the gray-out here rather than from the destructor during the
	// purge, since it touches other objects.
	EditRegionHighlight.End();

	Super::BeginDestroy();
}

bool UMultiModifierToolTarget::IsValid() const
{
	for (const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& EditableModifierWeak : EditableModifiers)
	{
		if (EditableModifierWeak.IsValid())
		{
			return true;
		}
	}

	return false;
}

UPrimitiveComponent* UMultiModifierToolTarget::GetOwnerComponent() const
{
	// Use the first valid modifier component we find.
	for (const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& EditableModifierWeak : EditableModifiers)
	{
		if (EditableModifierWeak.IsValid())
		{
			return EditableModifierWeak.Get();
		}
	}

	return nullptr;
}

USceneComponent* UMultiModifierToolTarget::GetOwnerSceneComponent() const
{
	return GetOwnerComponent();
}

AActor* UMultiModifierToolTarget::GetOwnerActor() const
{
	if (UPrimitiveComponent* OwnerComponent = GetOwnerComponent())
	{
		return OwnerComponent->GetOwner();
	}
	return nullptr;
}

void UMultiModifierToolTarget::SetOwnerVisibility(bool bVisible) const
{
	using namespace UE::Geometry;

	if (bVisible)
	{
		RestoreHiddenPreviewSections();
		return;
	}

	MeshPartitionMultiModifierToolTargetLocals::FEditContext Context;

	if (!MeshPartitionMultiModifierToolTargetLocals::TryResolveEditContext(EditableModifiers, Context))
	{
		return;
	}

	// Session context for HandlePreviewSectionReassigned
	ActiveEditLastModifierDesc = MeshPartition::FModifierDesc(*Context.Ordered.GetLastModifier());
	ActiveEditFilterBounds = Context.Ordered.FlattenWorldBounds();
	ActiveEditEditorComponent = Context.EditorComponent;

	// Find the preview sections covering the edit region and hide the base sections entangled with them,
	//  robustly to preview-section reassignment (mirrors UModifierToolTarget::SetOwnerVisibility).
	TArray<MeshPartition::UModifierComponent*> ModifiersToProcess;
	TSet<MeshPartition::APreviewSection*> PreviewSectionsToHide;

	Context.EditorComponent->GetModifiersAffectingBounds(ModifiersToProcess, Context.Ordered.FlattenAxisAlignedBounds());

	for (MeshPartition::UModifierComponent* const Modifier : ModifiersToProcess)
	{
		if (Modifier && Modifier->IsBase())
		{
			if (MeshPartition::APreviewSection* PreviewSection = Modifier->GetPreviewSection())
			{
				PreviewSectionsToHide.Add(PreviewSection);
			}
		}
	}

	for (MeshPartition::APreviewSection* const PreviewSection : PreviewSectionsToHide)
	{
		for (const TWeakObjectPtr<MeshPartition::UModifierComponent>& UncastBase : PreviewSection->GetBaseModifiers())
		{
			if (MeshPartition::UMeshProviderModifier* const Base = Cast<MeshPartition::UMeshProviderModifier>(UncastBase.Get()))
			{
				HiddenBases.Add(Base);
				HandlePreviewSectionReassigned(Base, Base->GetPreviewSection());
				Base->OnPreviewSectionReassignment().AddUObject(this, &UMultiModifierToolTarget::HandlePreviewSectionReassigned);
			}
		}
	}

	UMeshPartitionModelingSettings* const Settings = UMeshPartitionModelingSettings::Get();

	// When showing only the editing region, no surrounding-context previews are spawned and all of the
	// partition's preview sections are hidden for the duration of the edit session.
	if (Settings->GetShowEditingRegionOnly())
	{
		SavedPreviewSectionsVisibility.SaveAndHide(*Context.EditorComponent);
	}

	if (!SettingsChangedHandle.IsValid())
	{
		SettingsChangedHandle = Settings->OnShowEditingRegionOnlyChanged().AddUObject(this, &UMultiModifierToolTarget::HandleShowEditingRegionOnlyChanged);
	}

	EditRegionHighlight.Begin(*this);
}

// Hide a preview section and spawn (or respawn, on reassignment) a cut-out preview of the surrounding region with
//  the edit area excluded, so the tool's live preview is the only thing in the hole. Hide-only; the restore path
//  is RestoreHiddenPreviewSections.
void UMultiModifierToolTarget::HandlePreviewSectionReassigned(MeshPartition::UMeshProviderModifier* InModifier, MeshPartition::APreviewSection* InPreviewSection) const
{
	using namespace UE::Geometry;

	// A reassignment means a prior preview section was destroyed; drop any cut-out preview whose section died.
	for (TWeakObjectPtrKeyMap<TWeakObjectPtr<MeshPartition::APreviewSection>, TWeakObjectPtr<AActor>>::TIterator It(PreviewActors); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			if (AActor* DeadPreviewActor = It.Value().Get())
			{
				if (UWorld* World = DeadPreviewActor->GetWorld())
				{
					World->DestroyActor(DeadPreviewActor, false);
				}
			}
			It.RemoveCurrent();
		}
	}

	if (!InPreviewSection || !InPreviewSection->GetRootComponent())
	{
		return;
	}

	constexpr bool bHidden = false;
	InPreviewSection->GetRootComponent()->SetVisibility(bHidden, /*bPropagateToChildren*/ true);

	if (UMeshPartitionModelingSettings::Get()->GetShowEditingRegionOnly())
	{
		return;
	}

	if (!ActiveEditLastModifierDesc.IsSet())
	{
		return;
	}

	// One cut-out per preview section.
	if (PreviewActors.Contains(InPreviewSection))
	{
		return;
	}

	MeshPartition::UMeshPartitionEditorComponent* PreviewEditorComponent = InPreviewSection->GetMegaMeshEditorComponent();

	if (!PreviewEditorComponent)
	{
		return;
	}

	const MeshPartition::FModifierGroup* Group = PreviewEditorComponent->FindGroupInRegistry(InPreviewSection->GetGroupRegistryKey());

	if (!Group)
	{
		return;
	}

	TArray<MeshPartition::UModifierComponent*> Modifiers;
	Algo::Transform(Group->AllResolvedModifierPtrs(), Modifiers, [](const TWeakObjectPtr<MeshPartition::UModifierComponent>& Modifier) { return Modifier.Get(); });

	const UMeshPartitionDefinition* PreviewDefinition = PreviewEditorComponent->GetMegaMeshDefinition()
														? PreviewEditorComponent->GetMegaMeshDefinition()
														: UMeshPartitionDefinition::GetDefaultMegaMeshDefinition();

	MeshPartition::FBuilderSettings BuilderSettings;
	BuilderSettings.bCacheResult = true;
	BuilderSettings.ModifiersToProcess = MoveTemp(Modifiers);
	BuilderSettings.Transform = PreviewEditorComponent->GetOwner()->GetTransform();
	BuilderSettings.ModifierFilter = UE::MeshPartition::FilterHelpers::FilterModifiersByLastModifierToBuild(ActiveEditLastModifierDesc.GetValue(), /*bInclusive*/ true);
	// Exclude the edit region so the cut-out leaves a hole for the tool's live preview (no Z-fighting).
	BuilderSettings.FilterBounds = ActiveEditFilterBounds;
	BuilderSettings.FilterBoundsMode = MeshPartition::EFilterBoundsMode::Exclusive;
	BuilderSettings.MaxSectionComplexity = FMathd::MaxReal;
	BuilderSettings.TypePriorities = PreviewDefinition->GetModifierTypePriorities();
	BuilderSettings.TexcoordGenerationOptions = FChannelCollectionUVLayoutOptions::GetFromDefinition(PreviewDefinition);
	BuilderSettings.bRecomputeNormals = true;

	MeshPartition::FBuilderSettings::FChannelRenderSettings ChannelRenderSettings;
	ChannelRenderSettings.ChannelMap = PreviewDefinition->GetChannelMap();
	ChannelRenderSettings.TexelSize = PreviewDefinition->GetChannelTexelSize();
	BuilderSettings.ChannelRenderSettings = ChannelRenderSettings;

	TArray<MeshPartition::FBuildTaskHandle> BuildTaskHandles = UE::MeshPartition::Build::LaunchBuilds(BuilderSettings);

	if (!ensure(BuildTaskHandles.Num() == 1))
	{
		return;
	}

	MeshPartition::FBuildTaskHandle& TaskHandle = BuildTaskHandles[0];
	TSharedPtr<const FMeshData> BuiltMesh = TaskHandle.GetTask()->GetMesh();

	if (!BuiltMesh)
	{
		return;
	}

	MeshPartition::AToolPreviewMesh* PreviewMesh = PreviewEditorComponent->SpawnTransientActor<MeshPartition::AToolPreviewMesh>(PreviewEditorComponent->GetOwner()->GetTransform());
	PreviewMesh->SetMesh(BuiltMesh.ToSharedRef());
	PreviewMesh->SetMaterial(PreviewDefinition->GetMaterial());

	TSharedPtr<const MeshPartition::FSectionChannels> SectionChannels = TaskHandle.GetTask()->GetSectionChannels();

	if (ensure(SectionChannels.IsValid()))
	{
		PreviewMesh->SetChannelData(*SectionChannels);
	}

	PreviewActors.Add(InPreviewSection, PreviewMesh);
}

void UMultiModifierToolTarget::HandleShowEditingRegionOnlyChanged(const bool bInShowEditingRegionOnly) const
{
	if (bInShowEditingRegionOnly)
	{
		// No surrounding-context previews while showing only the editing region.
		DestroyPreviewActors(PreviewActors);

		if (MeshPartition::UMeshPartitionEditorComponent* const EditorComponent = ActiveEditEditorComponent.Get())
		{
			SavedPreviewSectionsVisibility.SaveAndHide(*EditorComponent);
		}
	}
	else
	{
		SavedPreviewSectionsVisibility.Restore();

		// Spawn the surrounding-context previews that were skipped while the setting was on.
		for (const TWeakObjectPtr<MeshPartition::UMeshProviderModifier>& HiddenBaseWeak : HiddenBases)
		{
			if (MeshPartition::UMeshProviderModifier* Base = HiddenBaseWeak.Get())
			{
				HandlePreviewSectionReassigned(Base, Base->GetPreviewSection());
			}
		}
	}
}

void UMultiModifierToolTarget::RestoreHiddenPreviewSections() const
{
	UnbindShowEditingRegionOnlyChanged(SettingsChangedHandle);
	EditRegionHighlight.End();

	ActiveEditLastModifierDesc.Reset();
	ActiveEditFilterBounds.Reset();
	ActiveEditEditorComponent.Reset();

	// Deliberately reads only our own bookkeeping: the selection may already be gone by the time an edit ends, and
	//  every hidden section / transient cut-out still has to be undone.
	RestoreHiddenBaseSections(HiddenBases, *this);
	DestroyPreviewActors(PreviewActors);
	SavedPreviewSectionsVisibility.Restore();
}

FTransform UMultiModifierToolTarget::GetWorldTransform() const
{
	return TargetTransform;
}

void UMultiModifierToolTarget::ConfigurePreviewForRendering(UPrimitiveComponent* InPrimitiveComponent) const
{
	ChannelPreview.ConfigurePreviewForRendering(InPrimitiveComponent);
	EditRegionHighlight.SetPreviewComponent(InPrimitiveComponent);
}

void UMultiModifierToolTarget::UpdateChannelPreviewTexture(const Geometry::FDynamicMesh3& InPreviewMesh)
{
	UMeshPartitionEditorComponent* EditorComponent = MeshPartitionMultiModifierToolTargetLocals::ResolveEditorComponent(EditableModifiers);

	if (EditorComponent)
	{
		ChannelPreview.UpdateRenderTexture(InPreviewMesh, EditorComponent, TargetTransform, this);
	}
}

bool UMultiModifierToolTarget::HitTestComponent(const FRay& WorldRay, FHitResult& OutHit) const
{
	// Line trace all the candidate components and keep the closest hit.
	FVector End = WorldRay.PointAt(HALF_WORLD_MAX);
	bool bHit = false;

	for (const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& EditableModifierWeak : EditableModifiers)
	{
		UPrimitiveComponent* Component = EditableModifierWeak.Get();

		if (!Component)
		{
			continue;
		}

		FHitResult HitResult;

		if (Component->LineTraceComponent(HitResult, WorldRay.Origin, End, FCollisionQueryParams(SCENE_QUERY_STAT(HitTest), true)))
		{
			bHit = true;
			End = HitResult.Location;
			OutHit = HitResult;
		}
	}

	return bHit;
}

Geometry::FDynamicMesh3 UMultiModifierToolTarget::GetDynamicMesh()
{
	return BuildEditableMeshForEdit();
}

void UMultiModifierToolTarget::CommitDynamicMesh(const Geometry::FDynamicMesh3& InMesh, const FDynamicMeshCommitInfo& InCommitInfo)
{
	SplitMeshesToModifiers(InMesh);
}

// These expose the channel-texture MID so the edit preview renders the MeshPartition material.
int32 UMultiModifierToolTarget::GetNumMaterials() const
{
	return ChannelPreview.GetMaterialInstance() ? 1 : 0;
}
UMaterialInterface* UMultiModifierToolTarget::GetMaterial(int32 InMaterialIndex) const
{
	return ChannelPreview.GetMaterialInstance();
}
void UMultiModifierToolTarget::GetMaterialSet(FComponentMaterialSet& OutMaterialSet, bool bInPreferAssetMaterials) const
{
	if (UMaterialInstanceDynamic* MID = ChannelPreview.GetMaterialInstance())
	{
		OutMaterialSet.Materials.Add(MID);
	}
}
bool UMultiModifierToolTarget::CommitMaterialSetUpdate(const FComponentMaterialSet& InMaterialSet, bool bInApplyToAsset)
{
	return false;
}

bool UMultiModifierToolTargetFactory::CanBuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& TargetTypeInfo) const
{
	return (AsUsableEditableModifier(SourceObject) != nullptr) && AllowMultiTargetForSingleObject();
}

UToolTarget* UMultiModifierToolTargetFactory::BuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& TargetTypeInfo)
{
	TArray<bool> WasUsed;
	return BuildFirstTarget({ SourceObject }, TargetTypeInfo, WasUsed);
}

int32 UMultiModifierToolTargetFactory::CanBuildTargets(const TArray<UObject*>& InputObjects, const FToolTargetTypeRequirements& TargetTypeInfo, TArray<bool>& WouldBeUsedOut)
{
	if (!TargetTypeInfo.AreSatisfiedBy(UMultiModifierToolTarget::StaticClass()))
	{
		return 0;
	}

	return CanBuildMultiTargetForSelection(InputObjects, EMultiTargetSelectionKind::EditableModifiers, WouldBeUsedOut);
}

TArray<UToolTarget*> UMultiModifierToolTargetFactory::BuildTargets(const TArray<UObject*>& InputObjects, const FToolTargetTypeRequirements& TargetTypeInfo, TArray<bool>& WasUsedOut)
{
	UToolTarget* Target = BuildFirstTarget(InputObjects, TargetTypeInfo, WasUsedOut);
	if (Target)
	{
		return { Target };
	}
	return {};
}

UToolTarget* UMultiModifierToolTargetFactory::BuildFirstTarget(const TArray<UObject*>& InputObjects, const FToolTargetTypeRequirements& TargetTypeInfo, TArray<bool>& WasUsedOut)
{
	int32 Count = CanBuildTargets(InputObjects, TargetTypeInfo, WasUsedOut);
	if (Count == 0)
	{
		return nullptr;
	}
	ensure(Count == 1);

	TArray<TObjectPtr<MeshPartition::UEditableModifierBase>> EditableModifiers;

	UMultiModifierToolTarget* Target = NewObject<UMultiModifierToolTarget>();

	for (int32 ObjectIndex = 0; ObjectIndex < InputObjects.Num(); ++ObjectIndex)
	{
		// The predicate is shared with CanBuildTargets, so the ensure below cannot fire on an object it declined.
		if (MeshPartition::UEditableModifierBase* EditableModifier = AsUsableEditableModifier(InputObjects[ObjectIndex]))
		{
			ensure(WasUsedOut[ObjectIndex]);
			EditableModifiers.Add(EditableModifier);
		}
	}

	Target->Initialize(EditableModifiers);

	return Target;
}
} // UE::MeshPartition

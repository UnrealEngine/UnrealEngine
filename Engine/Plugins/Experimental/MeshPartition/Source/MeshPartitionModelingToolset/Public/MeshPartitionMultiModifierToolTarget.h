// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ToolTargets/ToolTarget.h"
#include "TargetInterfaces/DynamicMeshProvider.h"
#include "TargetInterfaces/DynamicMeshCommitter.h"
#include "TargetInterfaces/MaterialProvider.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "MeshPartitionChannelPreview.h"
#include "MeshPartitionEditRegionHighlight.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartitionSavedPreviewSectionsVisibility.h"
#include "OrientedBoxTypes.h"

#include "MeshPartitionMultiModifierToolTarget.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

namespace UE::MeshPartition
{
class APreviewSection;
class UEditableModifierBase;
class UMeshPartitionEditorComponent;
class UMeshProviderModifier;

/**
* Tool target that combines several editable modifiers so they can be sculpted together, by composing them into one
*  sculpt-layer stack, and splits them back out per modifier on commit. Also supports a single editable modifier.
*/
UCLASS(Transient, MinimalAPI)
class UMultiModifierToolTarget : public UToolTarget
	, public IDynamicMeshProvider
	, public IDynamicMeshCommitter

	//~ This target isn't backed by a single primitive component, but numerous tools that we want runnable on it have
	//~  IPrimitiveComponentBackedTarget as a requirement, so we implement it over the selected modifiers.
	, public IPrimitiveComponentBackedTarget
	, public IMaterialProvider

	//~ Renders the MeshPartition material (channel textures) on the edit preview.
	, public IMeshPartitionChannelPreviewProvider
{
	GENERATED_BODY()

public:
	void Initialize(const TArray<TObjectPtr<MeshPartition::UEditableModifierBase>>& InEditableModifiers);

	// UObject
	UE_API virtual void BeginDestroy() override;

	// UToolTarget
	UE_API virtual bool IsValid() const override;

	// IDynamicMeshProvider implementation
	UE_API virtual Geometry::FDynamicMesh3 GetDynamicMesh() override;

	// IDynamicMeshCommitter implementation
	UE_API virtual void CommitDynamicMesh(const Geometry::FDynamicMesh3& InMesh, const FDynamicMeshCommitInfo& InCommitInfo) override;
	using IDynamicMeshCommitter::CommitDynamicMesh; // unhide the other overload

	//// IMaterialProvider implementation
	UE_API virtual int32 GetNumMaterials() const override;
	UE_API virtual UMaterialInterface* GetMaterial(int32 InMaterialIndex) const override;
	UE_API virtual void GetMaterialSet(FComponentMaterialSet& OutMaterialSet, bool bInPreferAssetMaterials) const override;
	UE_API virtual bool CommitMaterialSetUpdate(const FComponentMaterialSet& InMaterialSet, bool bInApplyToAsset) override;

	// IPrimitiveComponentBackedTarget implementation
	UE_API virtual UPrimitiveComponent* GetOwnerComponent() const override;
	UE_API virtual USceneComponent* GetOwnerSceneComponent() const override;
	UE_API virtual AActor* GetOwnerActor() const override;
	UE_API virtual void SetOwnerVisibility(bool bVisible) const override;
	UE_API virtual FTransform GetWorldTransform() const override;
	UE_API virtual bool HitTestComponent(const FRay& WorldRay, FHitResult& OutHit) const override;

	// IMeshPartitionChannelPreviewProvider implementation
	UE_API virtual void ConfigurePreviewForRendering(UPrimitiveComponent* InPrimitiveComponent) const override;
	UE_API virtual void UpdateChannelPreviewTexture(const Geometry::FDynamicMesh3& InPreviewMesh) override;

	// The editable modifiers this target edits.
	const TArray<TWeakObjectPtr<MeshPartition::UEditableModifierBase>>& GetEditableModifiers() const { return EditableModifiers; }

private:
	struct FEditableLayerLayout
	{
		// Owning modifier of each layout slot (identity key; survivors still map even if some entries are invalidated).
		TArray<TWeakObjectPtr<MeshPartition::UEditableModifierBase>> Keys;
		// First composed-stack layer index of each modifier's block, and how many layers the block spans.
		TArray<int32> BlockStart;
		TArray<int32> BlockCount;
		// Index of the empty top layer the brush sculpts into; everything before it is existing data (base + blocks).
		int32 FirstEditLayer = INDEX_NONE;
		// The build ran but could not prepare a single modifier, so it deliberately composed no edit stack.
		bool bRefusedEdit = false;

		// True once BuildEditableMeshForEdit composed an edit stack AND appended at least one modifier block to it.
		bool IsRecorded() const
		{
			return (FirstEditLayer != INDEX_NONE) && BlockStart.ContainsByPredicate([](int32 InBlockStart)
			{
				return InBlockStart != INDEX_NONE;
			});
		}

		// Blocks stay unassigned until AppendModifierSculptBlock runs.
		void Reset(int32 InNumModifiers)
		{
			Keys.Reset(InNumModifiers);
			BlockStart.Init(INDEX_NONE, InNumModifiers);
			BlockCount.Init(0, InNumModifiers);
			FirstEditLayer = INDEX_NONE;
			bRefusedEdit = false;
		}

		// The build ran but composed no block, so there is no edit stack for commit to split by.
		void MarkEditRefused()
		{
			Reset(0);
			bRefusedEdit = true;
		}

		// Layout slot recording InModifier, or INDEX_NONE if it has none (invalidated / never recorded).
		int32 IndexOfModifier(const MeshPartition::UEditableModifierBase* InModifier) const
		{
			return Keys.IndexOfByPredicate([InModifier](const TWeakObjectPtr<MeshPartition::UEditableModifierBase>& InKey)
			{
				return InKey.Get() == InModifier;
			});
		}
	};

	// Where the composed mesh's weight channel values came from.
	struct FComposedChannelProvenance
	{
		// The modifier a channel edit at one vertex is attributed to, picked among those that composed the channel there by
		//  the same ownership rank the sculpt edit uses, below the writer's authority.
		struct FChannelWriter
		{
			// Layout slot (build order), matching PerModifierValues. INDEX_NONE where no modifier wrote the channel.
			int32 LayoutIndex = INDEX_NONE;

			// Reciprocal of the writer's BlendWeight times its projection scale here: how far its stored value must
			//  move to move the built value by one.
			float EditScale = 1.f;

			// What a later composer must reach to take the vertex over. Build-time only.
			int32 Rank = INDEX_NONE;
		};

		// What each modifier's own PrepareForEdit produced, per channel, indexed by composed vertex ID.
		//  Parallel to FEditableLayerLayout::Keys.
		TArray<TMap<FName, TArray<float>>> PerModifierValues;

		// Per layout slot and Set channel, the composed vertices that modifier Set a value at. A Set after the writer lerps
		//  its input away, so each of these takes the edit too, unscaled, or it would dilute it on the next build.
		TArray<TMap<FName, TArray<bool>>> PerModifierSetComposition;

		// The base's channel values before any selected modifier composed onto them. PrepareForEdit writes a Set channel
		//  only where the projection hit, so a value still equal to this one marks a vertex the modifier never touched.
		TMap<FName, TArray<float>> ComposedBeforeModifiers;

		// The composed values as the build left them; the commit-time difference against these is the tool's edit.
		TMap<FName, TArray<float>> ComposedAtBuild;

		// Per channel, indexed by composed vertex ID: who composed that value. A channel no modifier composed has no
		//  writer and falls back to spatial ownership.
		TMap<FName, TArray<FChannelWriter>> ChannelWriters;

		void Reset(int32 InNumModifiers)
		{
			PerModifierValues.Empty(InNumModifiers);
			PerModifierValues.SetNum(InNumModifiers);
			PerModifierSetComposition.Empty(InNumModifiers);
			PerModifierSetComposition.SetNum(InNumModifiers);
			ComposedBeforeModifiers.Empty();
			ComposedAtBuild.Empty();
			ChannelWriters.Empty();
		}

		// The channels recorded for one layout slot, or null if that slot recorded none.
		const TMap<FName, TArray<float>>* FindModifierChannels(int32 InLayoutIndex) const
		{
			return PerModifierValues.IsValidIndex(InLayoutIndex) ? &PerModifierValues[InLayoutIndex] : nullptr;
		}

		// The vertices one layout slot Set InChannelName at, or null if it never Set that channel.
		const TArray<bool>* FindModifierSetComposition(int32 InLayoutIndex, FName InChannelName) const
		{
			return PerModifierSetComposition.IsValidIndex(InLayoutIndex) ? PerModifierSetComposition[InLayoutIndex].Find(InChannelName) : nullptr;
		}

		// The per-vertex writers of InChannelName, or null if no modifier composed it. Split from the lookup below so a
		//  loop over vertices resolves the channel name once.
		const TArray<FChannelWriter>* FindChannelWriters(FName InChannelName) const
		{
			return ChannelWriters.Find(InChannelName);
		}

		// Who drives the channel InWriters came from at InVertexID, or null if no modifier composed a value there.
		static const FChannelWriter* FindVertexWriter(const TArray<FChannelWriter>* InWriters, int32 InVertexID)
		{
			if (!InWriters || !InWriters->IsValidIndex(InVertexID) || ((*InWriters)[InVertexID].LayoutIndex == INDEX_NONE))
			{
				return nullptr;
			}

			return &(*InWriters)[InVertexID];
		}
	};

private:
	// GetDynamicMesh path: build the collapsed base (excluding the selected modifiers), then compose ONE mesh whose
	//  sculpt-layer stack is [ base | each modifier's layer block | one empty edit layer ].
	Geometry::FDynamicMesh3 BuildEditableMeshForEdit();

	// BuildEditableMeshForEdit helpers, both recording into EditableLayout. AppendModifierSculptBlock copies a
	//  prepared modifier's offset layers (1..N) into the composed stack as a contiguous block.
	void AppendModifierSculptBlock(int32 InModifierIndex, const Geometry::FDynamicMesh3& InRegionMesh,
								   Geometry::FDynamicMesh3& InOutComposedMesh, TArray<double>& InOutComposedWeights);

	void FinalizeComposedEditStack(Geometry::FDynamicMesh3& InOutComposedMesh, TArray<double>& InOutComposedWeights);

	// Composes one prepared modifier's weight channels onto the shared edit mesh the way the builder applies them, over
	//  the patch that modifier's commit keeps, and records who each channel edit will be attributed to.
	void ComposeModifierChannels(int32 InLayoutIndex, const MeshPartition::UEditableModifierBase& InModifier,
								 const Geometry::FDynamicMesh3& InRegionMesh,
								 TConstArrayView<Geometry::FOrientedBox3d> InModifierWorldBounds,
								 TConstArrayView<float> InVertexProjectionScales,
								 Geometry::FDynamicMesh3& InOutComposedMesh);

	// Commit counterpart of ComposeModifierChannels: replaces one modifier's copy of the composed union with its own
	//  values, plus its share of the edit: all of it where it is the writer, or the spatial owner of an unwritten vertex,
	//  and the unscaled edit where it Sets the channel after the writer. Its rim, outside InContainedVertices, never
	//  takes the edit.
	void RestoreModifierChannelValues(Geometry::FDynamicMesh3&	InOutModifierMesh,
									  int32						InLayoutIndex,
									  int32						InModifierIndex,
									  TConstArrayView<int32>	InVertexOwners,
									  TConstArrayView<bool>		InContainedVertices);

	// CommitDynamicMesh path: give each modifier back { base + its tagged layer block }, and fold the new (untagged)
	//  edit layer's displacement into the spatially-owning modifier's top layer, trimmed to that modifier's footprint.
	void SplitMeshesToModifiers(const Geometry::FDynamicMesh3& InMesh);

	// Undoes SetOwnerVisibility(false) purely from HiddenBases/PreviewActors, so the level is cleaned up even when the
	//  selected modifiers no longer resolve.
	void RestoreHiddenPreviewSections() const;

	// Hides a base section's current preview section and, unless showing only the editing region, spawns its
	//  surrounding-context cut-out preview. Bound to OnPreviewSectionReassignment while an edit session is
	//  active, and also invoked directly.
	void HandlePreviewSectionReassigned(MeshPartition::UMeshProviderModifier* InModifier, MeshPartition::APreviewSection* InPreviewSection) const;

	// Reacts to the per-user Show Editing Region Only setting changing while an edit session is active.
	void HandleShowEditingRegionOnlyChanged(const bool bInShowEditingRegionOnly) const;

private:
	FTransform TargetTransform = FTransform::Identity;

	UPROPERTY()
	TArray<TWeakObjectPtr<MeshPartition::UEditableModifierBase>> EditableModifiers;

	FEditableLayerLayout EditableLayout;

	// Recorded alongside EditableLayout and indexed by the same layout slots; the two are reset together.
	FComposedChannelProvenance ChannelProvenance;

	// Populated by BuildEditableMeshForEdit.
	UPROPERTY()
	FMeshPartitionChannelPreview ChannelPreview;

	// Base sections hidden for the duration of an edit, tracked so they can be unhidden.
	mutable TArray<TWeakObjectPtr<MeshPartition::UMeshProviderModifier>> HiddenBases;

	template <typename KeyType, typename ValueType>
	using TWeakObjectPtrKeyMap = TMap<KeyType, ValueType, FDefaultSetAllocator, TWeakObjectPtrMapKeyFuncs<KeyType, ValueType>>;

	// Context cut-out preview meshes spawned per hidden preview section, destroyed when visibility is restored.
	mutable TWeakObjectPtrKeyMap<TWeakObjectPtr<MeshPartition::APreviewSection>, TWeakObjectPtr<AActor>> PreviewActors;

	// Set while this target has hidden all preview sections for a show-editing-region-only edit session.
	mutable FSavedPreviewSectionsVisibility SavedPreviewSectionsVisibility;

	// Session context for HandlePreviewSectionReassigned, valid while an edit session is active
	//  (set in SetOwnerVisibility(false), cleared in RestoreHiddenPreviewSections).
	mutable TOptional<MeshPartition::FModifierDesc> ActiveEditLastModifierDesc;
	mutable TArray<Geometry::FOrientedBox3d> ActiveEditFilterBounds;
	mutable TWeakObjectPtr<MeshPartition::UMeshPartitionEditorComponent> ActiveEditEditorComponent;

	// Bound to the settings change delegate while an edit session is active.
	mutable FDelegateHandle SettingsChangedHandle;

	// Grays out everything but the tool's preview while an edit session is active and the setting is on.
	mutable FEditRegionHighlight EditRegionHighlight;
};

UCLASS(Transient, MinimalAPI)
class UMultiModifierToolTargetFactory : public UToolTargetFactory
{
	GENERATED_BODY()
public:
	virtual bool CanBuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& TargetTypeInfo) const override;
	virtual UToolTarget* BuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& TargetTypeInfo) override;

	virtual int32 CanBuildTargets(const TArray<UObject*>& InputObjects, const FToolTargetTypeRequirements& TargetTypeInfo, TArray<bool>& WouldBeUsedOut) override;
	virtual TArray<UToolTarget*> BuildTargets(const TArray<UObject*>& InputObjects, const FToolTargetTypeRequirements& TargetTypeInfo, TArray<bool>& WasUsedOut) override;
	virtual UToolTarget* BuildFirstTarget(const TArray<UObject*>& InputObjects, const FToolTargetTypeRequirements& TargetTypeInfo, TArray<bool>& WasUsedOut) override;
};
} // UE::MeshPartition

#undef UE_API

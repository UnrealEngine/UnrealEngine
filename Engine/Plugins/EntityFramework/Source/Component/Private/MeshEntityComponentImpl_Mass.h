// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshEntityComponentBaseImpl.h"
#include "SceneTypes.h"
#include "UpdateConnector.h"

class UBodySetup;
class UMaterialInterface;
struct FMassOverrideMaterialsFragment;
struct FMassVisualizationMeshFragment;
struct FMassEditorVisualizationFragment;

// Mass implementation for a mesh_component
struct FMeshEntityComponentImpl_Mass : public FMeshEntityComponentBaseImpl
{
	using FMeshEntityComponentBaseImpl::FMeshEntityComponentBaseImpl;

	virtual void AddToWorld() override;
	virtual void RemoveFromWorld() override;
	virtual void BeginSimulation() override;
	virtual void EndSimulation() override;
	virtual UBodySetup* GetBodySetup() const override;
	virtual void SetParameterFromProperty(const FProperty* InProperty) override;
	virtual void OnVisualPropertyChanged() override;
	virtual bool IsAddedToWorld() const override;
	virtual const FBoxSphereBounds& GetBounds() const override;
	virtual FBoxSphereBounds GetLocalBounds() const override;
	virtual void PrecachePSOs() override;
	virtual int32 GetNumMaterials() const override;
	virtual int32 GetMaterialSlotIndex(FName InMaterialSlotName) const override;
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	virtual void FlushCustomPrimitiveDataToScene() override;
	virtual void OnRenderTransformOverrideChanged() override;
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
#if MESH_DRAW_COMMAND_STATS
	/** Republishes the visualization fragment with the category, which rebuilds the proxy with it. */
	virtual void SetMeshDrawCommandStatsCategory(FName InCategory) override;
#endif // MESH_DRAW_COMMAND_STATS

	/**
	 * Nulls every entry of a slot-aligned material snapshot that still holds the default surface material, so the
	 * slot falls through to the mesh asset's material in the render-state helpers instead of becoming an override.
	 * Verse mesh reflection defaults unauthored slot fields to UMaterial::GetDefaultMaterial(MD_Surface), so an
	 * entry equal to it was never explicitly assigned. The legacy impl never promotes untouched fields to
	 * overrides, and the Mass snapshot must match. An explicit assignment of the default surface material itself
	 * is indistinguishable from an untouched field and also falls through.
	 * Returns true when any explicitly assigned entry remains.
	 */
	static bool NullOutUnassignedDefaultMaterials(TArray<TObjectPtr<UMaterialInterface>>& InOutOverrideMaterials);

	/** Fills the visualization fragment from the component's authored mesh flags. */
	static void BuildVisualizationMeshFragment(TNotNull<const verse::mesh_component*> Component, FMassVisualizationMeshFragment& OutFragment);

	/**
	 * Replaces the override materials fragment's slots with the component's slot-aligned materials, with unassigned defaults nulled out
	 * (see NullOutUnassignedDefaultMaterials). Returns true when any slot is an explicit override, i.e. the fragment is worth staging.
	 */
	static bool BuildOverrideMaterialsFragment(TNotNull<const verse::mesh_component*> Component, FMassOverrideMaterialsFragment& OutFragment);

#if WITH_EDITOR
	virtual  void SetRenderAsSelected(bool bSelected) override;
	virtual  void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	virtual  void SetHiddenInEditor(bool bHidden) override;
	virtual  bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR

private:
	/** Returns whether the visualization or override-materials fragment differed from the live value; true while the entity is not live. */
	bool SetupVisualizationMeshFragment(TNotNull<verse::entity*> Entity, TNotNull<verse::mesh_component*> Component);

	/** Whether a MeshDrawCommandStats category is set, which an ISM group cannot report per entity. */
	bool HasMeshDrawCommandStatsCategory() const;

	/**
	 * Publishes where the mesh is drawn as the whole FMassRenderTransformOverrideFragment, and takes it back once the mesh is drawn where it is simulated.
	 * The component's render override comes first.
	 * Without one, the offset is how far from where it is simulated the world's movement handler draws the entity.
	 * See IReplicatedMovementHandler::GetRenderTransform.
	 */
	void PublishRenderPose();

	/** Graphics bounds of the static mesh asset transformed into the given space; a zero bound at the transform location when the asset is not a static mesh. */
	FBoxSphereBounds ComputeBounds(const FTransform& LocalToWorld) const;

	/**
	 * Backing storage for the GetBounds const-ref contract.
	 * Refreshed on every GetBounds call: transforms flow through Mass, and RenderPoseUpdate, the one transform hook here, serves the drawn pose only.
	 */
	mutable FBoxSphereBounds CachedWorldBounds;

	/**
	 * Runs PublishRenderPose at the end of a frame in which the transform changed connector was signaled, while the mesh is in the world.
	 * A move signals it, and so does a change of where the entity or what it follows is drawn.
	 * See transform_component::SignalRenderTransformChanged.
	 */
	FUpdateConnector RenderPoseUpdate;

	/**
	 * The override materials last staged in FMassOverrideMaterialsFragment, which references them weakly. Held here like
	 * FMeshEntityComponentImpl::OverrideMaterials, so a material stays alive while the entity renders with it even after its
	 * verse::material resolves to something else. Deliberately kept when the fragment is removed (mesh hidden, RemoveFromWorld):
	 * the render state that used the materials is torn down later, through Mass. Replaced on the next change, released with the impl.
	 */
	TArray<TObjectPtr<UMaterialInterface>> OverrideMaterials;

	/**
	 * The generation OverrideMaterials replaced on the last change. The render state built from it is rebuilt later, through Mass,
	 * so its materials must outlive the swap; released on the following change.
	 */
	TArray<TObjectPtr<UMaterialInterface>> PreviousOverrideMaterials;

	// One warning per component for custom primitive data written to an ISM-batched entity (see FlushCustomPrimitiveDataToScene).
	bool bWarnedCustomPrimitiveDataOnISM = false;

	// A disabled mesh stays in the scene but leaves the world, so scene membership cannot stand in for this flag.
	bool bAddedToWorld = false;

	// The fragment holds a pose this mesh published: the signal that ends an offset cannot be told from a move, so only a published pose is taken back.
	bool bRenderPosePublished = false;

#if MESH_DRAW_COMMAND_STATS
	/** The category set through SetMeshDrawCommandStatsCategory, staged in every visualization fragment this impl publishes. */
	FName MeshDrawCommandStatsCategory;
#endif // MESH_DRAW_COMMAND_STATS

#if WITH_EDITOR
	bool bRenderAsSelected = false;
	bool bHiddenInEditor = false;
	bool bLevelInstanceEditingState = false;

	/** The editor visualization state as the three flags above describe it, ready to publish. */
	FMassEditorVisualizationFragment BuildEditorVisualizationFragment() const;
	void SetupEditorVisualizationMeshFragment(TNotNull<verse::entity*> Entity) const;
	void UpdateEditorVisualizationMeshFragment(FName SignalName) const;
#endif// WITH_EDITOR
};


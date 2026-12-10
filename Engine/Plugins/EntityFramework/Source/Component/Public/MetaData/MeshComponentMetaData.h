// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Engine/EngineTypes.h"
#include "Math/Color.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"

#include "MeshComponentMetaData.generated.h"

#if WITH_EDITORONLY_DATA

class UClass;
class UMaterialInterface;
class UObject;
struct FEntityMetaDataComposedRecord;
struct FEntityMetaDataComposedComponent;
namespace verse { class mesh_component; }

/**
 * The values of a mesh component's recorded visualization properties, read from its entity's metadata (BuildMeshComponentValues,
 * UE::EntityMetaData::Read::ReadComponentValues) or from a live component (ReadLiveMeshComponentValues).
 *
 * When: a consumer drawing the mesh, as the live component does:
 *   - first asks whether it is added to the world at all (UE::SceneGraph::MeshVisualization::ShouldAddToWorld: Enabled and DetailMode);
 *   - the live Mass path then publishes a visualization fragment only for a UStaticMesh asset and when
 *     UE::SceneGraph::MeshVisualization::ShouldPublishMassVisualization is true, filled with BuildMassVisualization.
 *
 * Why mesh_component's names and types: the payload mapping fills each field from the component property of its name, and the getters below
 * are mesh_component's, so a consumer converts either source with the same code.
 *
 * Example: a prefab P_Truck with a mesh component Body, and Truck_1, an instance of P_Truck in a map M that turns Body's CastShadow off:
 *   - Truck_1's Body reads CastShadow false (the instance's override);
 *   - every other field reads P_Truck's Body value (inherited from the prefab).
 */
USTRUCT()
struct FEntityMetaDataMeshComponentValues
{
	GENERATED_BODY()

	// mesh_component's recorded visualization properties, by mesh_component name and type, in declaration order; the payload mapping copies
	// each from the property of the same name. Readers seed every field from the component class's default object: these initializers only
	// matter for a default struct.

	/** Whether the mesh may be added to the world (mesh_component's Enabled): a disabled mesh draws nothing (ShouldAddToWorld). */
	UPROPERTY()
	bool Enabled = true;

	UPROPERTY()
	int64 TranslucencySortPriority = 0;

	UPROPERTY()
	bool HiddenInGame = false;

	UPROPERTY()
	bool CastShadow = true;

	UPROPERTY()
	bool CastShadowAsTwoSided = false;

	UPROPERTY()
	bool CastHiddenShadow = false;

	UPROPERTY()
	bool CastFarShadow = false;

	UPROPERTY()
	bool CastInsetShadow = false;

	UPROPERTY()
	bool CastContactShadow = true;

	UPROPERTY()
	bool AffectDynamicIndirectLighting = true;

	UPROPERTY()
	bool AffectIndirectLightingWhileHidden = false;

	UPROPERTY()
	bool ReceivesDecals = true;

	UPROPERTY()
	bool NeverDistanceCull = false;

	UPROPERTY()
	double MaxDrawDistance = 0.0;

	UPROPERTY()
	bool RenderCustomDepth = false;

	UPROPERTY()
	int64 CustomDepthStencilValue = 0;

	UPROPERTY()
	bool AffectedByLightingChannel0 = true;

	UPROPERTY()
	bool AffectedByLightingChannel1 = false;

	UPROPERTY()
	bool AffectedByLightingChannel2 = false;

	UPROPERTY()
	bool VisibleInReflections = true;

	UPROPERTY()
	bool VisibleInRayTracing = true;

	UPROPERTY()
	bool EvaluateWorldPositionOffset = true;

	/** Backing storage for mesh_component::WorldPositionOffsetDisableDistance (clamped via GetWorldPositionOffsetDisableDistance). */
	UPROPERTY()
	int64 WorldPositionOffsetDisableDistanceInternal = 0;

	/**
	 * The lowest world detail mode (r.DetailMode) the mesh is added to the world at (mesh_component's DetailMode, ShouldAddToWorld): DM_Low,
	 * DM_Medium, DM_High or DM_Epic, as a scene component's.
	 *
	 * Why EDetailMode: a struct field cannot have the Verse enum detail_mode's type, which is not a reflected C++ enum. The payload mapping
	 * copies detail_mode by value (Low 0, Medium 1, High 2, Epic 3, equal to EDetailMode's: pinned in MeshMassVisualization.h).
	 *
	 * Edge cases:
	 *   - a value EDetailMode does not have is not copied, and the field is stale.
	 */
	UPROPERTY()
	TEnumAsByte<enum EDetailMode> DetailMode = DM_Low;

	/** Whether the component is visible at all: mesh_component's VisibleInternal, which IsVisible reads. */
	UPROPERTY()
	bool VisibleInternal = true;

	/**
	 * The mesh asset the component draws: its class's mesh (UE::EntityMetaData::Read::GetMeshAssetPathFromRecord).
	 *
	 * Why here: a consumer drawing the component needs it next to the visualization.
	 *
	 * Edge cases:
	 *   - not a mesh_component property, so the payload mapping leaves it out.
	 */
	UPROPERTY()
	FSoftObjectPath MeshAsset;

	// mesh_component's getters for the same properties, same names and types, so one template reads either source
	// (UE::SceneGraph::MeshVisualization::BuildMassVisualization). Each returns its field; mesh_component's return the property's value.
	bool GetEnabled() const { return Enabled; }
	EDetailMode GetDetailMode() const { return DetailMode; }
	int64 GetTranslucencySortPriority() const { return TranslucencySortPriority; }
	bool GetHiddenInGame() const { return HiddenInGame; }
	bool GetCastShadow() const { return CastShadow; }
	bool GetCastShadowAsTwoSided() const { return CastShadowAsTwoSided; }
	bool GetCastHiddenShadow() const { return CastHiddenShadow; }
	bool GetCastFarShadow() const { return CastFarShadow; }
	bool GetCastInsetShadow() const { return CastInsetShadow; }
	bool GetCastContactShadow() const { return CastContactShadow; }
	bool GetAffectDynamicIndirectLighting() const { return AffectDynamicIndirectLighting; }
	bool GetAffectIndirectLightingWhileHidden() const { return AffectIndirectLightingWhileHidden; }
	bool GetReceivesDecals() const { return ReceivesDecals; }
	bool GetNeverDistanceCull() const { return NeverDistanceCull; }
	[[nodiscard]] COMPONENT_API float GetMaxDrawDistance() const;
	bool GetRenderCustomDepth() const { return RenderCustomDepth; }
	int64 GetCustomDepthStencilValue() const { return CustomDepthStencilValue; }
	bool GetAffectedByLightingChannel0() const { return AffectedByLightingChannel0; }
	bool GetAffectedByLightingChannel1() const { return AffectedByLightingChannel1; }
	bool GetAffectedByLightingChannel2() const { return AffectedByLightingChannel2; }
	COMPONENT_API FLightingChannels GetLightingChannels() const;
	bool GetVisibleInReflections() const { return VisibleInReflections; }
	bool GetVisibleInRayTracing() const { return VisibleInRayTracing; }
	bool GetEvaluateWorldPositionOffset() const { return EvaluateWorldPositionOffset; }
	[[nodiscard]] COMPONENT_API int32 GetWorldPositionOffsetDisableDistance() const;
	bool IsVisible() const { return VisibleInternal; }
};

/**
 * The values of a mesh component's recorded collision properties, read from its entity's metadata (BuildMeshComponentCollision,
 * UE::EntityMetaData::Read::ReadComponentValues) or from a live component (ReadLiveMeshComponentCollision).
 *
 * When: a consumer colliding the mesh as the live component does (verse::FVerseRigidBody): the collision mode of its body
 * (verse::MakeCollisionEnabled of Collidable and Queryable), and whether it is relevant to navigation.
 *
 * Why mesh_component's names: the payload mapping fills each field from the component property of its name.
 */
USTRUCT()
struct FEntityMetaDataMeshComponentCollision
{
	GENERATED_BODY()

	UPROPERTY()
	bool CollidableInternal = true;

	UPROPERTY()
	bool QueryableInternal = true;

	UPROPERTY()
	bool CanAffectNavigationInternal = true;

	// mesh_component's getters for the same properties
	bool IsCollidable() const { return CollidableInternal; }
	bool IsQueryable() const { return QueryableInternal; }
	bool CanAffectNavigation() const { return CanAffectNavigationInternal; }
};

/**
 * What one material slot of a mesh component draws with, as values with no UObject (BuildMeshComponentMaterials); BuildMaterialInstances
 * turns them into the slots' materials.
 *
 * Example: an entity Truck_1 with a mesh component Body, whose material slot Tan holds a wrapper of a material with a scalar parameter
 * MyScalarParam, which Truck_1 sets to 2:
 *   - SlotName Tan;
 *   - Material: the wrapper's material;
 *   - ScalarParameters { MyScalarParam: 2 };
 *   - the color and texture parameters at the wrapper's values (every parameter is listed, not only overridden ones).
 */
USTRUCT()
struct FEntityMetaDataMeshMaterialSlot
{
	GENERATED_BODY()

	/** The slot field's Verse name. BuildMaterialInstances maps it to a slot index of the mesh asset (UE::SceneGraph::MeshMaterialSlots). */
	UPROPERTY()
	FName SlotName;

	/**
	 * The wrapper's material.
	 *
	 * Edge cases, empty when it has none; the slot then draws (BuildMaterialInstances):
	 *   - the mesh asset's own material when the runtime gives the wrapper no material instance;
	 *   - the default surface material otherwise.
	 */
	UPROPERTY()
	FSoftObjectPath Material;

	/**
	 * The slot's material wrapper class (its Verse material class), as compose decided it.
	 *
	 * Why a path only: BuildMaterialInstances asks the class's parameter properties whether a color keeps the material's alpha (the
	 * runtime's rule), and loads nothing for it.
	 */
	UPROPERTY()
	FSoftClassPath MaterialClass;

	/**
	 * Every parameter of the slot's material wrapper at its final value (every inheritance level applied), one map per kind.
	 *
	 * Results, keyed by the name the runtime sets it with:
	 *   - its Verse name;
	 *   - or, for a parameter stored behind accessors, its public var's name (without an interface parameter's qualifier).
	 *
	 * Why all, not only the overridden ones: a wrapper's default can differ from the material asset's, and the live path sets every
	 * parameter field of the wrapper on the material instance, so a parameter left out would read the asset's value.
	 *
	 * Edge cases:
	 *   - colors as the record holds them: a color without alpha holds alpha 1 (BuildMaterialInstances applies the runtime's alpha rule).
	 *   - two fields of the wrapper with one parameter name: the later field's value, as the runtime sets them in field order.
	 */
	UPROPERTY()
	TMap<FName, double> ScalarParameters;

	UPROPERTY()
	TMap<FName, FLinearColor> ColorParameters;

	UPROPERTY()
	TMap<FName, FSoftObjectPath> TextureParameters;

	/**
	 * Whether the wrapper has any parameter; its class then declares a property, so the runtime gives the wrapper a material instance over
	 * the material (BuildMaterialInstances).
	 */
	bool HasParameters() const
	{
		return !ScalarParameters.IsEmpty() || !ColorParameters.IsEmpty() || !TextureParameters.IsEmpty();
	}
};

/** What the material slots of a mesh component draw with, as values: one entry per slot that holds a material wrapper. */
USTRUCT()
struct FEntityMetaDataMeshComponentMaterials
{
	GENERATED_BODY()

	/** The slots; a tool that lists their fields labels each entry by its slot name (TitleProperty), so entries line up by slot across lists. */
	UPROPERTY(meta = (TitleProperty = "SlotName"))
	TArray<FEntityMetaDataMeshMaterialSlot> Slots;
};

namespace UE::EntityMetaData::Read
{

/**
 * Whether a recorded field of a mesh component is one BuildMeshComponentValues reads: a source of the visualization mapping.
 *
 * InField: a payload field, by the name of the property it comes from (the first segment of a stale field path,
 * FEntityMetaDataComposedComponent::StaleFields).
 */
COMPONENT_API bool IsMeshVisualizationField(FName InField);

/** Whether a recorded field of a mesh component is one BuildMeshComponentCollision reads: a source of the collision mapping. */
COMPONENT_API bool IsMeshCollisionField(FName InField);

} // namespace UE::EntityMetaData::Read

namespace UE::EntityMetaData::Rules
{

/**
 * Whether the "MeshComponentVisualization" payload mapping still fits FEntityMetaDataMeshComponentValues and mesh_component for the readers:
 * every field has a source on the class that can be recorded and copied (IsPayloadMappingUsable: decided once, an Error once when false).
 *
 * Results:
 *   - when false, no values are built from metadata.
 *
 * Why: a field the mapping does not fill would keep its seed.
 */
COMPONENT_API bool IsMeshVisualizationMappingUsable();

/** The same for the "MeshComponentCollision" payload mapping and FEntityMetaDataMeshComponentCollision. */
COMPONENT_API bool IsMeshCollisionMappingUsable();

} // namespace UE::EntityMetaData::Rules

#endif // WITH_EDITORONLY_DATA

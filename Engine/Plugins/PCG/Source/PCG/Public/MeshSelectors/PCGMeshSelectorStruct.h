// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include "Containers/ArrayView.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StructOpsTypeTraits.h"

#include "PCGMeshSelectorStruct.generated.h"

class UMaterialInterface;
class UPCGBasePointData;
class UPCGMeshSpawnerSettingsBase;
class UScriptStruct;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;
struct FPCGPinProperties;

/** Abstract base for mesh selectors. */
USTRUCT(BlueprintType, meta = (Hidden))
struct FPCGMeshSelectorStructBase
{
	GENERATED_BODY()

	virtual ~FPCGMeshSelectorStructBase() = default;

	/**
	 * Select mesh instances from the input point data and populate the output instance lists.
	 * Returns true when complete, false if time-sliced and should be called again.
	 */
	virtual bool SelectMeshInstances(
		FPCGMeshSpawnerContextBase& Context,
		const UPCGMeshSpawnerSettingsBase* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData) const PURE_VIRTUAL(FPCGMeshSelectorStructBase::SelectMeshInstances, return true;);

	/** Call after loading to fix up descriptors. */
	virtual void PostLoadFixup(UObject* Owner) {}

	/** Sets the type of all the template descriptors for this mesh selector. */
	virtual void SetDescriptorTypes(const UScriptStruct* InWrapperStruct) {}

	/** Appends the input pins this selector reads from, if it needs any. */
	virtual void AddInputPins(TArray<FPCGPinProperties>& InOutPinProperties) const {}

#if WITH_EDITOR
	/** Refresh any editor-only display labels derived from descriptor contents. */
	virtual void RefreshDisplayNames() {}
#endif // WITH_EDITOR

protected:
	/** Per-instance values that split one template descriptor into separate instance lists. */
	struct FMeshInstanceVariation
	{
		/** Index of the descriptor the instance was built from. Stands in for the descriptor properties the other fields do not capture, so instances from different copies never share a list. */
		int32 DescriptorIndex = INDEX_NONE;

		TConstArrayView<TSoftObjectPtr<UMaterialInterface>> MaterialOverrides;

		TConstArrayView<float> CustomPrimitiveData;

		bool bReverseCulling = false;
	};

	/** Finds or creates the instance list in InOutInstanceLists matching InTemplateDescriptor and InVariation. */
	static PCG_API FPCGMeshInstanceList& GetOrCreateInstanceList(
		TArray<FPCGMeshInstanceList>& InOutInstanceLists,
		const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& InTemplateDescriptor,
		const FMeshInstanceVariation& InVariation,
		const UPCGBasePointData* InPointData);

	/** Assigns points to the picks held in Context.WeightedMeshInstances, drawing against Context.CumulativeWeights, and collapses them into OutMeshInstances once every point has been placed. */
	static PCG_API bool AssignPointsToWeightedPicks(
		FPCGMeshSpawnerContextBase& Context,
		const UPCGMeshSpawnerSettingsBase* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData,
		bool bUseAttributeMaterialOverrides);
};

template<>
struct TStructOpsTypeTraits<FPCGMeshSelectorStructBase> : public TStructOpsTypeTraitsBase2<FPCGMeshSelectorStructBase>
{
	enum
	{
		WithPureVirtual = true,
	};
};

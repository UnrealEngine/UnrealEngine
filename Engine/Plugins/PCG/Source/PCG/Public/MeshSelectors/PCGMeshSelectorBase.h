// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGPoint.h"
#include "Data/PCGPointData.h"
#include "MeshSelectors/PCGISMDescriptor.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"
#include "Metadata/PCGMetadata.h"
#include "StructUtils/InstancedStruct.h"

#include "Engine/CollisionProfile.h"

#include "PCGMeshSelectorBase.generated.h"

class UPCGPointData;
class UPCGSpatialData;
class UStaticMesh;
struct FPCGContext;
struct FPCGMeshSpawnerContextBase;
class UPCGStaticMeshSpawnerSettings;

using FPCGStaticMeshSpawnerContext = FPCGMeshSpawnerContextBase;

USTRUCT(BlueprintType)
struct FPCGMeshInstanceList
{
	GENERATED_BODY()

	// Note: We need to explicitly disable warnings on these constructors/operators for clang to be happy with deprecated variables
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	PCG_API explicit FPCGMeshInstanceList(const FPCGSoftISMComponentDescriptor& InDescriptor);
	PCG_API explicit FPCGMeshInstanceList(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor);
	PCG_API explicit FPCGMeshInstanceList(const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& InDescriptorWrapper);

	FPCGMeshInstanceList() = default;
	~FPCGMeshInstanceList() = default;
	FPCGMeshInstanceList(const FPCGMeshInstanceList&) = default;
	FPCGMeshInstanceList(FPCGMeshInstanceList&&) = default;
	FPCGMeshInstanceList& operator=(const FPCGMeshInstanceList&) = default;
	FPCGMeshInstanceList& operator=(FPCGMeshInstanceList&&) = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/** Asserts if the wrapper holds another descriptor type. */
	template <typename TWrapper>
	const auto& GetDescriptor() const
	{
		const TWrapper* Wrapper = DescriptorWrapper.GetPtr<TWrapper>();
		check(Wrapper);
		return Wrapper->Descriptor;
	}

	/** Initializes the wrapper as TWrapper if it holds no descriptor yet, and asserts if it holds another descriptor type. */
	template <typename TWrapper>
	auto& GetMutableDescriptor()
	{
		if (!DescriptorWrapper.IsValid())
		{
			DescriptorWrapper.InitializeAs<TWrapper>();
		}

		return DescriptorWrapper.GetMutable<TWrapper>().Descriptor;
	}

	UPROPERTY(EditAnywhere, Category = Settings, meta = (ExcludeBaseStruct))
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> DescriptorWrapper;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<FTransform> Instances;

	/** Tracks which partition the instance list belongs to. */
	int64 AttributePartitionIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TWeakObjectPtr<const UPCGBasePointData> PointData;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<int32> InstancesIndices;

	UPROPERTY()
	TArray<float> CustomPrimitiveData;

	/** Per-instance sequence index into the descriptor's transform provider, kept in lockstep with Instances. INDEX_NONE means no explicit selection. */
	UPROPERTY()
	TArray<int32> AnimationIndices;

	// Deprecated section
	UE_DEPRECATED(6.0, "Use DescriptorWrapper instead.")
	FPCGSoftISMComponentDescriptor Descriptor;
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS

UCLASS(MinimalAPI, Abstract, BlueprintType, ClassGroup = (Procedural))
class UE_DEPRECATED(6.0, "Use the FPCGMeshSelectorStructBase selectors instead.") UPCGMeshSelectorBase : public UObject
{
	GENERATED_BODY()

public:
	UE_DEPRECATED(5.6, "Call / Override SelectMeshInstances with UPCGBasePointData parameter")
	virtual bool SelectInstances(
		FPCGStaticMeshSpawnerContext& Context,
		const UPCGStaticMeshSpawnerSettings* Settings,
		const UPCGPointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGPointData* OutPointData) const { return true; }

	PCG_API virtual bool SelectMeshInstances(
		FPCGStaticMeshSpawnerContext& Context,
		const UPCGStaticMeshSpawnerSettings* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData) const;

	/** Populates OutSelector with the mesh selector struct equivalent of this selector, and returns whether one exists. */
	virtual bool MigrateToMeshSelectorStruct(TInstancedStruct<FPCGMeshSelectorStructBase>& OutSelector) const { return false; }
};

/** Drives a legacy mesh selector object that has no mesh selector struct equivalent, so that data authored against a custom selector keeps spawning until it is rebuilt. */
USTRUCT(BlueprintType, DisplayName = "Legacy Selector (Deprecated)", meta = (Hidden))
struct FPCGMeshSelectorLegacyObjectStruct final : public FPCGMeshSelectorStructBase
{
	GENERATED_BODY()

	// ~Begin FPCGMeshSelectorStructBase interface
	PCG_API virtual bool SelectMeshInstances(
		FPCGMeshSpawnerContextBase& Context,
		const UPCGMeshSpawnerSettingsBase* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData) const override;
	// ~End FPCGMeshSelectorStructBase interface
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS

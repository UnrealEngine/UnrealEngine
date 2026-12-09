// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "InstanceDataTypes.h"
#include "MassSkinnedMeshRepresentationTypes.h"

#include "MassCharacterTypes.generated.h"

class UMaterialInterface;
class UTransformProviderData;
class USkinnedAsset;

#define UE_API MASSCHARACTERSRUNTIME_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassCharacters, Log, All);

namespace UE::Mass::ProcessorGroupNames
{
	inline const FName CharacterInterpolation = FName(TEXT("CharacterInterpolation"));

	/** Client side stage that turns the frame's transforms and animation inputs into instance and track data. PrePhysics. */
	inline const FName CharacterVisualization = FName(TEXT("CharacterVisualization"));

	/** Server side processors that read actor state after physics into the fragments client animation is built from. PostPhysics. */
	inline const FName CharacterAnimationExtraction = FName(TEXT("CharacterAnimationExtraction"));

	/**
	 * Everything that offers a pose for the full body slot. Drivers order against this group and the sink
	 * that follows it, so a game can add one without naming an engine processor.
	 */
	inline const FName CharacterFullBodyDrivers = FName(TEXT("CharacterFullBodyDrivers"));
}

/** Status of resolving the visualization of a character in Mass. */
UENUM()
enum class EMassCharacterVisualizationStatus
{
	/** The visualization was resolved successfully. */
	Resolved,

	/** The visualization is being prepared asynchronously. */
	Pending,

	/** The visualization failed to resolve properly. */
	Failed
};

USTRUCT(BlueprintType)
struct FMassCharacterVisualizationKey
{
	GENERATED_BODY()

	FMassCharacterVisualizationKey() = default;

	FMassCharacterVisualizationKey(const UObject* InKeyData)
		: KeyData(InKeyData)
	{
	}

	bool IsValid() const { return KeyData != nullptr; }

	const UObject* GetKeyData() const { return KeyData;	}

	bool operator==(const FMassCharacterVisualizationKey& Other) const
	{
		return KeyData == Other.KeyData;
	}

	bool operator!=(const FMassCharacterVisualizationKey& Other) const
	{
		return !(*this == Other);
	}

	friend uint32 GetTypeHash(const FMassCharacterVisualizationKey& In)
	{
		return GetTypeHash(In.KeyData);
	}

private:
	UPROPERTY(Transient)
	TObjectPtr<const UObject> KeyData;
};

// @todo Embed FMassSkinnedMeshInstanceVisualizationMeshDesc directly to eliminate hand-copied fields
// in MakeSkinnedMeshVisualizationDescFromDataAsset and prevent drift.
/** Single mesh entry within a MassCharacter ISKM data asset. */
USTRUCT(BlueprintType)
struct FMassCharacterISKMMeshEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Visualization)
	TObjectPtr<USkinnedAsset> SkinnedAsset;

	UPROPERTY(EditAnywhere, Category = Visualization)
	TObjectPtr<UTransformProviderData> TransformProvider;

	// Defaults true here (characters should cast shadows). Note that
	// FMassSkinnedMeshInstanceVisualizationMeshDesc::bCastShadows defaults false.
	UPROPERTY(EditAnywhere, Category = Visualization)
	bool bCastShadows = true;

	UPROPERTY(EditAnywhere, Category = Visualization)
	TArray<TObjectPtr<UMaterialInterface>> MaterialOverrides;

	/** Per-mesh local transform offset applied to each instance. */
	UPROPERTY(EditAnywhere, Category = Visualization)
	FTransform LocalTransform = FTransform::Identity;

	/**
	 * Minimum LOD index this mesh may render at. Raises the floor only. 0, and any negative value,
	 * leaves the component class default in place, which normally means the asset's own MinLOD.
	 * No effect on Nanite-skinned assets, which select LOD per cluster. Entries differing only here
	 * get separate instanced skinned mesh components and stop instancing together.
	 */
	UPROPERTY(EditAnywhere, Category = Visualization, meta = (ClampMin = "0", UIMin = "0"))
	int32 MinimumAllowedLOD = 0;

	/** Socket or bone name on the parent mesh to attach this mesh to. Leave None for no attachment. */
	UPROPERTY(EditAnywhere, Category = Visualization)
	FName AttachSocketName;

	/** Index into this data asset's Meshes array identifying the parent mesh. Must be a different entry. */
	UPROPERTY(EditAnywhere, Category = Visualization)
	int32 AttachParentMeshIndex = INDEX_NONE;

	/** Bone on this (child) mesh to align with the parent socket. Leave None to attach at the mesh root. */
	UPROPERTY(EditAnywhere, Category = Visualization)
	FName AttachChildBoneName;
};

UCLASS()
class UMassCharacterISKMDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:

	const TArray<FMassCharacterISKMMeshEntry>& GetMeshEntries() const
	{
		return Meshes;
	}

	const FTransform& GetLocalVisualizationTransform() const
	{
		return LocalVisualizationTransform;
	}

#if WITH_DEV_AUTOMATION_TESTS
	void SetMeshEntriesForTest(TArray<FMassCharacterISKMMeshEntry> InMeshes)
	{
		Meshes = MoveTemp(InMeshes);
	}
#endif

	UE_DEPRECATED(5.9, "Use GetMeshEntries() instead.")
	USkinnedAsset* GetSkinnedAsset() const
	{
		return Meshes.Num() > 0 ? Meshes[0].SkinnedAsset.Get() : nullptr;
	}

	UE_DEPRECATED(5.9, "Use GetMeshEntries() instead.")
	UTransformProviderData* GetTransformProvider() const
	{
		return Meshes.Num() > 0 ? Meshes[0].TransformProvider.Get() : nullptr;
	}

	UE_API virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
	UE_API virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

private:

	UPROPERTY(EditAnywhere, Category = Visualization, meta = (TitleProperty = "{SkinnedAsset}"))
	TArray<FMassCharacterISKMMeshEntry> Meshes;

	UPROPERTY(EditAnywhere, Category = Visualization)
	FTransform LocalVisualizationTransform = FTransform(FRotator(0, -90, 0));

	// Deprecated single-mesh properties, migrated to Meshes[0] in PostLoad/Serialize.
	UPROPERTY()
	TObjectPtr<UTransformProviderData> TransformProvider_DEPRECATED;

	UPROPERTY()
	TObjectPtr<USkinnedAsset> SkinnedAsset_DEPRECATED;
};

#undef UE_API

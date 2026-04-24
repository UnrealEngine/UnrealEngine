// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanCrowdTypes.h"

#include "Item/MetaHumanCrowdCharacterPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"

#include "MetaHumanCrowdPipeline.generated.h"

#define UE_API METAHUMANCROWD_API

class UAnimSequenceTransformProviderData;

USTRUCT()
struct FMetaHumanCrowdCollectionHeadBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<USkeletalMesh> ActorFaceMesh;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> InstancedFaceMesh;

	UPROPERTY()
	TObjectPtr<UAnimSequenceTransformProviderData> BakedAnimRootProvider;
};

/** Build output for the collection pipeline itself (not per-item). */
USTRUCT()
struct FMetaHumanCrowdCollectionBuildOutput
{
	GENERATED_BODY()

public:
	/** If true, body geometry has been merged onto clothing meshes during the collection build. */
	UPROPERTY()
	bool bBodyGeometryMergedOntoClothing = false;
};

/** Collection-level build output for a body item. */
USTRUCT()
struct FMetaHumanCrowdCollectionBodyBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<USkeletalMesh> ActorBodyMesh;

	/** nullptr when body geometry has been merged onto clothing meshes. */
	UPROPERTY()
	TObjectPtr<USkeletalMesh> InstancedBodyMesh;
};

/** Collection-level build output for an outfit item. */
USTRUCT()
struct FMetaHumanCrowdCollectionOutfitBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<USkeletalMesh>> BodyToActorOutfitMeshMap;

	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<USkeletalMesh>> BodyToInstancedOutfitMeshMap;
};

/** Collection-level build output for a groom item. */
USTRUCT()
struct FMetaHumanCrowdCollectionGroomBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<USkeletalMesh>> ItemToActorGroomMeshMap;

	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<USkeletalMesh>> ItemToInstancedGroomMeshMap;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdActorClothingAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class USkeletalMesh> OutfitMesh;

	/** MID overrides, keyed by material slot name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdInstancedClothingAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class USkeletalMesh> OutfitMesh;

	/** Per-slot ISKM material and custom data. Keyed by material slot name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, FMetaHumanCrowdInstancedMeshMaterialData> InstancedMaterialData;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdActorGroomAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<USkeletalMesh> CardsMesh;

	/** MID overrides, keyed by material slot name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdInstancedGroomAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<USkeletalMesh> CardsMesh;

	/** Per-slot ISKM material and custom data. Keyed by material slot name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, FMetaHumanCrowdInstancedMeshMaterialData> InstancedMaterialData;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdAssemblyOutput
{
	GENERATED_BODY()

public:
	// -- Actor --

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Actor")
	TObjectPtr<class USkeletalMesh> ActorFaceMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Actor")
	TObjectPtr<class USkeletalMesh> ActorBodyMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Actor")
	TArray<FMetaHumanCrowdActorClothingAssemblyOutput> ActorClothing;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Actor")
	TArray<FMetaHumanCrowdActorGroomAssemblyOutput> ActorGrooms;

	// -- Instanced --

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TObjectPtr<class USkeletalMesh> InstancedFaceMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TObjectPtr<class USkeletalMesh> InstancedBodyMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TArray<FMetaHumanCrowdInstancedClothingAssemblyOutput> InstancedClothing;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TArray<FMetaHumanCrowdInstancedGroomAssemblyOutput> InstancedGrooms;

	// -- Shared --

	/** True if the body mesh needs to be shown, false if the body geometry has been merged onto the clothing meshes */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	bool bIsBodyMeshVisible = true;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class UAnimSequenceTransformProviderData> BakedAnimRootProvider;
};

UCLASS(MinimalAPI, Abstract, Blueprintable, EditInlineNew)
class UMetaHumanCrowdPipeline : public UMetaHumanCollectionPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdPipeline();

#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;
	virtual const UMetaHumanCollectionEditorPipeline* GetEditorPipeline() const override;
	virtual UMetaHumanCollectionEditorPipeline* GetMutableEditorPipeline() override;
#endif

	virtual void AssembleCollection(const FAssembleCollectionParams& Params, const FOnAssemblyComplete& OnComplete) const override;

	virtual bool AreSlotSelectionsAllowed(
		TNotNull<const UMetaHumanCollection*> Collection,
		TArrayView<const FMetaHumanPipelineSlotSelection> SlotSelections,
		FText& OutDisallowedReason) const override;

	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override
	{
		return Specification;
	}

	virtual const UMetaHumanItemPipeline* GetFallbackItemPipelineForAssetType(const TSoftClassPtr<UObject>& InAssetClass) const override;

	virtual TSubclassOf<AActor> GetActorClass() const override;

	UE_API static const FName HeadSlotName;
	UE_API static const FName BodySlotName;
	UE_API static const FName OutfitsSlotName;
	UE_API static const FName TopGarmentSlotName;
	UE_API static const FName BottomGarmentSlotName;
	UE_API static const FName ShoesSlotName;

protected:
	virtual FInstancedStruct GetItemAssemblyOutputValue(
		TNotNull<const UMetaHumanCollection*> Collection,
		const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
		const FMetaHumanPaletteItemPath& TargetItemPath,
		const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
		const FInstancedStruct& InCollectionAssemblyOutput) const override;
	
	virtual void SetItemAssemblyOutputValue(
		TNotNull<const UMetaHumanCollection*> Collection,
		const FMetaHumanPostAssemblyParameterOutputCollectionView& AllPostAssemblyParameters,
		const FMetaHumanPaletteItemPath& TargetItemPath,
		const FInstancedPropertyBag& ModifiedPostAssemblyParameters,
		FInstancedStruct&& ItemAssemblyOutput,
		FInstancedStruct& InOutCollectionAssemblyOutput) const override;

private:
#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Character", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanCrowdEditor.MetaHumanCrowdEditorPipeline"))
	TObjectPtr<UMetaHumanCollectionEditorPipeline> EditorPipeline;
#endif

	/** The specification that this pipeline implements */
	UPROPERTY(Transient)
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;

	UPROPERTY(EditAnywhere, Category = "Character", meta = (MustImplement = "/Script/MetaHumanCharacterPalette.MetaHumanCharacterActorInterface"))
	TSubclassOf<AActor> ActorClass;
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanCrowdTypes.h"

#include "Item/MetaHumanCrowdCharacterPipeline.h"
#include "Item/MetaHumanCrowdGroomPipeline.h"

#include "MetaHumanCrowdPipeline.generated.h"

#define UE_API METAHUMANCROWD_API

class UAnimSequenceTransformProviderData;
class UAnimSequence;

USTRUCT()
struct FMetaHumanCrowdCollectionHeadBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<USkeletalMesh> ActorFaceMesh;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> InstancedFaceMesh;

	/** Pre-built ASTPD for the instanced face mesh (SkinnedAsset = InstancedFaceMesh, Sequences/Layers from BakedAnimRootProvider). */
	UPROPERTY()
	TObjectPtr<UAnimSequenceTransformProviderData> InstancedFaceMeshTransformProvider;

	UPROPERTY()
	TObjectPtr<UAnimSequenceTransformProviderData> BakedAnimRootProvider;

	UPROPERTY()
	FMetaHumanPaletteItemKey CompatibleBody;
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

	/**
	 * Merged animations (body bone tracks + face curves) shared across all characters.
	 * Keyed by FMetaHumanCrowdBakeAnimationData::Name from the animation config. Anim BPs
	 * read the equivalent map on FMetaHumanCrowdAssemblyOutput to drive character animation.
	 */
	UPROPERTY()
	TMap<FName, TObjectPtr<UAnimSequence>> SharedAnimBPAnimations;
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

	/** Pre-built ASTPD for the instanced body mesh. nullptr when InstancedBodyMesh is nullptr. */
	UPROPERTY()
	TObjectPtr<UAnimSequenceTransformProviderData> InstancedBodyMeshTransformProvider;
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

	/** Pre-built ASTPDs for the instanced outfit meshes, keyed by the same body item key as BodyToInstancedOutfitMeshMap. */
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<UAnimSequenceTransformProviderData>> BodyToInstancedOutfitTransformProviderMap;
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

	/** Pre-built ASTPDs for the instanced groom meshes, keyed by the same head item key as ItemToInstancedGroomMeshMap. */
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<UAnimSequenceTransformProviderData>> ItemToInstancedGroomTransformProviderMap;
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

	/** Pre-built ASTPD for this outfit mesh. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class UAnimSequenceTransformProviderData> TransformProvider;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> InstancedMaterialData;

	/**
	 * ISKM-wide per-instance custom data float buffer (single flat array shared across all
	 * material slots on this ISKM). See FMetaHumanCrowdOutfitAssemblyOutput::InstancedMeshCustomDataFloats
	 * for offset semantics.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<float> InstancedMeshCustomDataFloats;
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

	/** Pre-built ASTPD for this groom cards mesh. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class UAnimSequenceTransformProviderData> TransformProvider;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> InstancedMaterialData;

	/**
	 * ISKM-wide per-instance custom data float buffer (single flat array shared across all
	 * material slots on this ISKM). See FMetaHumanCrowdOutfitAssemblyOutput::InstancedMeshCustomDataFloats
	 * for offset semantics.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<float> InstancedMeshCustomDataFloats;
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

	/** Pre-built ASTPD for the instanced face mesh. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TObjectPtr<class UAnimSequenceTransformProviderData> InstancedFaceMeshTransformProvider;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TObjectPtr<class USkeletalMesh> InstancedBodyMesh;

	/** Pre-built ASTPD for the instanced body mesh. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Instanced")
	TObjectPtr<class UAnimSequenceTransformProviderData> InstancedBodyMeshTransformProvider;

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

	/**
	 * Merged animations (body bone tracks + face curves) keyed by animation name.
	 * Counterpart to BakedAnimRootProvider for non-ISKM playback: Anim BPs read this
	 * map to drive the character with a full animation graph rather than GPU ISKM sequences.
	 * Shared across every character in the collection. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UAnimSequence>> AnimBPAnimations;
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

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionPipeline.h"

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
	TObjectPtr<USkeletalMesh> FaceMesh;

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

USTRUCT(BlueprintType)
struct FMetaHumanCrowdClothingAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class USkeletalMesh> OutfitMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class USkeletalMesh> FaceMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<class USkeletalMesh> BodyMesh;

	/** If false, BodyMesh is a non-rendering stand-in (e.g. hidden body after body-merge-onto-clothing)
	 * and should not be added as a visible mesh component. It still exists for leader-pose purposes. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	bool bBodyMeshVisible = true;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<FMetaHumanCrowdClothingAssemblyOutput> Clothing;
		
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<FMetaHumanCrowdGroomAssemblyOutput> Grooms;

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

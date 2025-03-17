// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorPipeline.h"

#include "ChaosClothAsset/OutfitAsset.h"
#include "Misc/NotNull.h"
#include "Templates/SubclassOf.h"
#include "TextureGraph.h"
#include "UObject/ScriptInterface.h"
#include "UObject/WeakObjectPtrFwd.h"

#include "MetaHumanDefaultEditorPipelineBase.generated.h"

class AActor;
class ITargetPlatform;
class UMetaHumanCharacterInstance;
class UMetaHumanCharacterPalette;

USTRUCT()
struct FMetaHumanInputTextureProperties
{
	GENERATED_BODY()

public:
	/** The name of the material slot on the face mesh that this material is set on */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName SourceMaterialSlotName;

	/** The name of the material parameter that this texture is set on, on the source material */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName SourceMaterialParameterName;

	/** The name of the input parameter for this texture in the Texture Graph */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName InputParameterName;
};

USTRUCT()
struct FMetaHumanInputMaterialProperties
{
	GENERATED_BODY()

public:
	/** The name of the material slot on the face mesh that this material is set on */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName SourceMaterialSlotName;

	/** The name of the input parameter for this material in the Texture Graph */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName InputParameterName;
};

USTRUCT()
struct FMetaHumanOutputTextureProperties
{
	GENERATED_BODY()

public:
	/** The name of the texture that the Texture Graph Instance is set to output in the Export Settings */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputTextureNameInGraph;

	/** The relative path to the folder where the output texture should be written */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FString OutputTextureFolder;

	/** The name that the output texture should be given. Leave as None to use the texture name from the Texture Graph Instance. */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputTextureName;

	/** The name of the material slot that the output material will be set to on the mesh */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputMaterialSlotName;

	/** The name of the material parameter that this texture should be set on on the output material */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputMaterialParameterName;
};

USTRUCT()
struct FMetaHumanTextureGraphOutputProperties
{
	GENERATED_BODY()

public:
	/** The Texture Graph Instance to use as a template for this bake */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TObjectPtr<UTextureGraphInstance> TextureGraphInstance;
	
	UPROPERTY(EditAnywhere, Category = "Texture Baking", meta = (DisplayName = "Input Textures (Deprecated)"))
	TArray<FMetaHumanInputTextureProperties> InputTextures;
		
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FMetaHumanInputMaterialProperties> InputMaterials;
	
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FMetaHumanOutputTextureProperties> OutputTextures;
};

USTRUCT()
struct FMetaHumanBakedMaterialProperties
{
	GENERATED_BODY()

public:
	/** The name of the main material slot on the baked mesh that this material should be set on */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName PrimaryMaterialSlotName;

	/** The material to use as the parent for the generated material instance */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TObjectPtr<UMaterialInterface> Material;

	/** The name of any other material slots on the baked mesh that this material should be set on */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FName> AdditionalMaterialSlotNames;

	/** The relative path to the folder where the generated material instance should be written */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FString OutputMaterialFolder;

	/** The name that the generated material instance should be given */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputMaterialName;
};

USTRUCT()
struct FMetaHumanCostumeProperties
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Costume")
	TObjectPtr<UChaosOutfitAsset> TemplateOutfit;

	UPROPERTY(EditAnywhere, Category = "Costume")
	TArray<FName> OutfitClothParameterNames;

	UPROPERTY(EditAnywhere, Category = "Costume")
	bool bMergeClothingIntoOutfit = false;
};

USTRUCT()
struct FMetaHumanMaterialBakingProperties
{
	GENERATED_BODY()

public:
	/** The Texture Graphs to use for baking */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FMetaHumanTextureGraphOutputProperties> TextureGraphs;

	/** The output materials that the baked textures should be set on */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FMetaHumanBakedMaterialProperties> BakedMaterials;

	/**
	 * If this is enabled, the Texture Graph Instances and source textures for the bake will be 
	 * generated as assets so that the user can inspect them and re-run the bake if they wish.
	 */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	bool bGenerateTextureGraphInstanceAssets = false;
};

/**
 * Configures the MetaHuman LODs that the pipeline uses to build a character
 */
USTRUCT()
struct FMetaHumanLODProperties
{
	GENERATED_BODY()

	// Which LODs of the Face are going to be in the built MetaHuman. If empty all LODs are going to be exported
	UPROPERTY(EditAnywhere, Category = "Face")
	TArray<int32> FaceLODs;

	// Which LODs of the Body are going to be in the built MetaHuman. If empty all LODs are going to be exported
	UPROPERTY(EditAnywhere, Category = "Body")
	TArray<int32> BodyLODs;

	// Whether or not to override the Face Skeletal Mesh LOD Settings
	UPROPERTY(EditAnywhere, Category = "LOD Settings", meta = (InlineEditConditionToggle))
	bool bOverrideFaceLODSettings = false;

	// Whether or not to override the Body Skeletal Mesh LOD Settings
	UPROPERTY(EditAnywhere, Category = "LOD Settings", meta = (InlineEditConditionToggle))
	bool bOverrideBodyLODSettings = false;

	// LOD Settings asset to set to the exported Face Mesh
	UPROPERTY(EditAnywhere, Category = "LOD Settings", meta = (EditCondition = "bOverrideFaceLODSettings"))
	TSoftObjectPtr<class USkeletalMeshLODSettings> FaceLODSettings;

	// LOD Settings asset to set to the exported Body Mesh
	UPROPERTY(EditAnywhere, Category = "LOD Settings", meta = (EditCondition = "bOverrideBodyLODSettings"))
	TSoftObjectPtr<class USkeletalMeshLODSettings> BodyLODSettings;
};

UENUM()
enum class EMetaHumanBuildTextureResolution : int32
{
	Res256 = 256 UMETA(DisplayName = "256 x 256"),
	Res512 = 512 UMETA(DisplayName = "512 x 512"),
	Res1024 = 1024 UMETA(DisplayName = "1024 x 1024"),
	Res2048 = 2048 UMETA(DisplayName = "2048 x 2048"),
	Res4196 = 4096 UMETA(DisplayName = "4096 x 4096"),
	Res8192 = 8192 UMETA(DisplayName = "8192 x 8192"),
};

USTRUCT()
struct FMetaHumanBuildTextureProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Face")
	TMap<ESynthesisedTextureType, EMetaHumanBuildTextureResolution> Face;
};

/**
 * Common base class for editor pipelines of UMetaHumanDefaultPipelineBase
 */
UCLASS(Abstract)
class METAHUMANDEFAULTEDITORPIPELINE_API UMetaHumanDefaultEditorPipelineBase : public UMetaHumanCharacterEditorPipeline
{
	GENERATED_BODY()

public:
	virtual void BuildCharacterPaletteForPlatform(
		UMetaHumanCharacterPalette* CharacterPalette,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		const FOnBuildComplete& OnComplete) const override;

	virtual void UnpackCharacterPaletteAssets(
		UMetaHumanCharacterPalette* CharacterPalette,
		const FOnUnpackComplete& OnComplete) const override;

	virtual TSharedRef<FMetaHumanCharacterPaletteItem> MakePartFromAsset(FName SlotName, const FAssetData& Asset) const override;
	virtual TSubclassOf<AActor> GetEditorActorClass() const override;

	UPROPERTY(EditAnywhere, Category = "Pipeline", meta = (MustImplement = "/Script/MetaHumanCharacterPaletteEditor.MetaHumanCharacterEditorActorInterface"))
	TSubclassOf<AActor> EditorActorClass;

	/**
	 * If enabled, the materials used in editor will be baked down to textures, so that the built
	 * MetaHuman can use simplified materials that are faster to render.
	 */
	UPROPERTY(EditAnywhere, Category = "Materials")
	bool bBakeMaterials;

	UPROPERTY(EditAnywhere, Category = "Materials", meta = (EditCondition = "bBakeMaterials", EditConditionHides))
	FMetaHumanMaterialBakingProperties MaterialBakingProperties;

	// Configure the maximum resolution for each of the generated textures when building the character
	UPROPERTY(EditAnywhere, Category = "Textures")
	FMetaHumanBuildTextureProperties MaxTextureResolutions;

	// Configure the LODs of the character being built
	UPROPERTY(EditAnywhere, Category = "LODs")
	FMetaHumanLODProperties LODProperties;

	UPROPERTY(EditAnywhere, Category = "Costume")
	FMetaHumanCostumeProperties CostumeProperties;

private:
	void OnCharacterPaletteAssetsUnpacked(
		EMetaHumanBuildStatus Result,
		TWeakObjectPtr<class UMetaHumanCharacterPalette> Palette,
		FOnUnpackComplete OnComplete) const;

	bool TryUnpackObject(UObject* Object, UObject* UnpackingAsset, FString& OutAssetPath, TSet<FString>& OutUnpackedAssetPaths) const;
	bool TryMoveObjectToAssetPackage(UObject* Object, FStringView NewAssetPath) const;

	bool TryBakeFaceMaterials(
		TNotNull<USkeletalMesh*> FaceMesh,
		const FString& BaseOutputFolder,
		TNotNull<UObject*> GeneratedAssetOuter,
		TArray<FMetaHumanGeneratedAssetMetadata>& OutGeneratedAssetMetadata) const;

protected:
	/**
	 * Helper function for generating the blueprint actor asset. It will try to reuse the existing blueprint,
	 * but if it fails or there is no existing blueprint on the given path, it will generate a new one.
	 */
	UBlueprint* WriteActorBlueprintHelper(
		TSubclassOf<AActor> InBaseActorClass,
		const FString& InBlueprintPath,
		const TFunction<bool(UBlueprint*)> CanReuseBlueprintFunc,
		const TFunction<UBlueprint*(class UPackage*)> GenerateBlueprintFunc) const;
};

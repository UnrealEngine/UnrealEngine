// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRig.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCollectionEditorPipeline.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Misc/NotNull.h"
#include "Templates/SubclassOf.h"
#include "TextureGraph.h"
#include "UObject/ScriptInterface.h"
#include "UObject/WeakObjectPtrFwd.h"
#include "Engine/DataAsset.h"
#include "EditorUtilityObject.h"

#include "MetaHumanDefaultEditorPipelineBase.generated.h"

class AActor;
class ITargetPlatform;
class UMetaHumanCharacterEditorPipelineSpecification;
class UMetaHumanCharacterInstance;

namespace UE::MetaHuman
{
	struct FMetaHumanAssetVersion;
}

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

	/** The name of the output parameter in the Texture Graph Instance's Export Settings */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputTextureNameInGraph;

	/** The relative path to the folder where the output texture should be written */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FString OutputTextureFolder;

	/** The name that the output texture should be given. Leave as None to use the texture name from the Texture Graph Instance. */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	FName OutputTextureName;

	/** Names of the material slots where this texture will be set */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FName> OutputMaterialSlotNames;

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
};

USTRUCT()
struct FMetaHumanBodyRigLogicProperties
{
	GENERATED_BODY()
public:
	
	/**The Control Rig to use to unpack Swing/Twist and Half Rotation solvers to. If none is specified a new one will be created.*/
	UPROPERTY(EditAnywhere, Category = "Body")
	TObjectPtr<UControlRigBlueprint> ControlRig;

	/**Unpack the RBF Solvers to PoseAssets and AnimSequences. If PostProcessAnimBp is set, PoseDriver nodes will also be created inside it.*/
	UPROPERTY(EditAnywhere, Category = "Body RigLogic")
	bool bUnpackRbfToPoseAssets = false;

	/**Unpack the finger half rotation RBF solvers to Control Rig for improved performance.*/
	UPROPERTY(EditAnywhere, Category = "Body RigLogic", meta = (EditCondition = "bUnpackRbfToPoseAssets"))
	bool bUnpackFingerHalfRotationsToControlRig = false;

	/**Unpack the Swing/Twist setup to Control Rig.*/
	UPROPERTY(EditAnywhere, Category = "Body RigLogic")
	bool bUnpackSwingTwistToControlRig = false;
};

USTRUCT()
struct FMetaHumanBodyProperties
{
	GENERATED_BODY()

public:
	/**Override the PostProcess AnimBlueprint on the newly created body SkeletalMesh. If UnpackRigLogic is enabled, it will also be used to unpack the
	 *RBF Solvers and Control Rig to. If none is specified when unpacking is enabled only PoseAssets will be created.*/
	UPROPERTY(EditAnywhere, Category = "Body")
	class TSoftClassPtr<UAnimInstance> PostProcessAnimBp;

	UPROPERTY(EditAnywhere, Category = "Body")
	bool bUnpackRigLogic = false;

	UPROPERTY(EditAnywhere, Category = "Body", meta = (EditCondition = "bUnpackRigLogic", EditConditionHides))
	FMetaHumanBodyRigLogicProperties BodyRigLogicUnpackProperties;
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

/**
 * Base class for an Editor Utility Object that is capable of baking the Normals
 * of a skeletal mesh into a texture
 */
UCLASS(Abstract, Blueprintable)
class ULODBakingUtility : public UEditorUtilityObject
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintImplementableEvent)
	UPARAM(DisplayName = "Baked Texture")
	TArray<UTexture2D*> BakeTangentNormals(USkeletalMesh* InTarget, class UGeometryScriptDebug* InDebug);
};

UCLASS()
class UMetaHumanMaterialBakingSettings : public UDataAsset
{
	GENERATED_BODY()

public:

	/** The Texture Graphs to use for baking */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FMetaHumanTextureGraphOutputProperties> TextureGraphs;

	/** The output materials that the baked textures should be set on */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	TArray<FMetaHumanBakedMaterialProperties> BakedMaterials;

	/** The class responsible for baking the normals for use in higher LODs */
	UPROPERTY(EditAnywhere, Category = "LOD Baking")
	TSubclassOf<ULODBakingUtility> LODBakingUtilityClass;

	/**
	 * If this is enabled, the Texture Graph Instances and source textures for the bake will be
	 * generated as assets so that the user can inspect them and re-run the bake if they wish.
	 */
	UPROPERTY(EditAnywhere, Category = "Texture Baking")
	bool bGenerateTextureGraphInstanceAssets = false;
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

/**
 * Options to configure how the pipeline should bake textures
 */
USTRUCT()
struct FMetaHumanMaterialBakingOptions
{
	GENERATED_BODY()

	// A settings object containing the texture graphs to be executed and their outputs
	UPROPERTY(EditAnywhere, Category = "Baking")
	TSoftObjectPtr<UMetaHumanMaterialBakingSettings> BakingSettings;

	// Overrides for the output texture resolutions
	UPROPERTY(EditAnywhere, Category = "Baking")
	TMap<FName, EMetaHumanBuildTextureResolution> TextureResolutionsOverrides;
};

/**
 * Options to configure the resolutions of synthesized textures
 */
USTRUCT()
struct FMetaHumanBuildTextureProperties
{
	GENERATED_BODY()

	// Set the override resolutions of the synthesized face textures
	UPROPERTY(EditAnywhere, Category = "Face")
	TMap<EFaceTextureType, EMetaHumanBuildTextureResolution> Face;
};

/**
 * Common base class for editor pipelines of UMetaHumanDefaultPipelineBase
 */
UCLASS(Abstract)
class METAHUMANDEFAULTEDITORPIPELINE_API UMetaHumanDefaultEditorPipelineBase : public UMetaHumanCollectionEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanDefaultEditorPipelineBase();

	//~Begin UObject interface
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~End UObject interface

	virtual void BuildCollection(
		TNotNull<const UMetaHumanCollection*> Collection,
		TNotNull<UObject*> OuterForGeneratedAssets,
		const TArray<FMetaHumanPinnedSlotSelection>& SortedPinnedSlotSelections,
		const TArray<FMetaHumanPaletteItemPath>& SortedItemsToExclude,
		const FInstancedStruct& BuildInput,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		const FOnBuildComplete& OnComplete) const override;

	virtual bool CanBuild() const override;

	virtual void UnpackCollectionAssets(
		TNotNull<UMetaHumanCollection*> Collection,
		FMetaHumanCollectionBuiltData& CollectionBuiltData,
		const FOnUnpackComplete& OnComplete) const override;

	virtual bool TryUnpackInstanceAssets(
		TNotNull<UMetaHumanCharacterInstance*> Instance,
		FInstancedStruct& AssemblyOutput,
		TArray<FMetaHumanGeneratedAssetMetadata>& AssemblyAssetMetadata,
		const FString& TargetFolder) const override;

	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;
	virtual TSubclassOf<AActor> GetEditorActorClass() const override;

	UPROPERTY(EditAnywhere, Category = "Pipeline", meta = (MustImplement = "/Script/MetaHumanCharacterPaletteEditor.MetaHumanCharacterEditorActorInterface"))
	TSubclassOf<AActor> EditorActorClass;

	/** Whether or not to copy the common dependencies to CommonAssetsFolder */
	UPROPERTY(EditAnywhere, Category = "Dependencies", meta = (PipelineDisplay = "Advanced"))
	bool bCopyCommonAssets = true;

	/** Base folder for asset dependencies */
	UPROPERTY(EditAnywhere, Category = "Dependencies", meta = (ContentDir, PipelineDisplay = "Advanced", EditCondition = "(bCopyCommonAssets == true)"))
	FDirectoryPath CommonAssetsPath{ TEXT("/Game/MetaHumans/Common") };

	/** Which Face Skeleton to use. If this is the default Face Skeleton, place a copy on Common Assets Path */
	UPROPERTY(EditAnywhere, Category = "Dependencies|Skeletons", meta = (PipelineDisplay = "Advanced"))
	TSoftObjectPtr<class USkeleton> FaceSkeleton;

	/** Which Body Skeleton to use. If this is the default Body Skeleton, place a copy on Common Assets Path */
	UPROPERTY(EditAnywhere, Category = "Dependencies|Skeletons", meta = (PipelineDisplay = "Advanced"))
	TSoftObjectPtr<class USkeleton> BodySkeleton;

	/**
	 * If enabled, the materials used in editor will be baked down to textures, so that the built
	 * MetaHuman can use simplified materials that are faster to render.
	 */
	UPROPERTY(EditAnywhere, Category = "Materials")
	bool bBakeMaterials;

	// Configure the material face baking options for this pipeline
	UPROPERTY(EditAnywhere, Category = "Materials", meta = (EditCondition = "bBakeMaterials", EditConditionHides))
	FMetaHumanMaterialBakingOptions FaceMaterialBakingOptions;

	// Configure the material body baking options for this pipeline
	UPROPERTY(EditAnywhere, Category = "Materials", meta = (EditCondition = "bBakeMaterials", EditConditionHides))
	FMetaHumanMaterialBakingOptions BodyMaterialBakingOptions;

	// Overrides for the output texture resolutions defined in the face baking options
	UPROPERTY(EditAnywhere, Category = "Materials", meta = (EditCondition = "bBakeMaterials", EditConditionHides))
	TMap<FName, EMetaHumanBuildTextureResolution> FaceBakedTextureResolutions;

	// Overrides for the output texture resolutions defined in the body baking options
	UPROPERTY(EditAnywhere, Category = "Materials", meta = (EditCondition = "bBakeMaterials", EditConditionHides))
	TMap<FName, EMetaHumanBuildTextureResolution> BodyBakedTextureResolutions;

	// Configure the maximum resolution for each of the generated textures when building the character
	UPROPERTY(EditAnywhere, Category = "Textures")
	FMetaHumanBuildTextureProperties MaxTextureResolutions;

	// Configure the LODs of the character being built
	UPROPERTY(EditAnywhere, Category = "LODs")
	FMetaHumanLODProperties LODProperties;

	UPROPERTY(EditAnywhere, Category = "Costume")
	FMetaHumanCostumeProperties CostumeProperties;

	UPROPERTY(EditAnywhere, Category = "Body", meta=(PipelineDisplay = "Advanced"))
	FMetaHumanBodyProperties BodyProperties;

private:
	void OnCharacterPaletteAssetsUnpacked(
		EMetaHumanBuildStatus Result,
		TWeakObjectPtr<class UMetaHumanCollection> Palette,
		TNotNull<FMetaHumanCollectionBuiltData*> CollectionBuiltData,
		FOnUnpackComplete OnComplete) const;

	bool TryUnpackObject(UObject* Object, UObject* UnpackingAsset, FString& InOutAssetPath, TSet<FString>& OutUnpackedAssetPaths) const;
	bool TryMoveObjectToAssetPackage(UObject* Object, FStringView NewAssetPath) const;

	static void ReplaceReferencesInAssemblyOutput(FInstancedStruct& AssemblyOutput, TNotNull<const UObject*> OriginalObject, TNotNull<UObject*> ReplacementObject);

	bool TryBakeMaterials(
		const FString& BaseOutputFolder,
		const FMetaHumanMaterialBakingOptions& InMaterialBakingOptions,
		TArray<FSkeletalMaterial>& InOutSkelMeshMaterials,
		TNotNull<UObject*> GeneratedAssetOuter,
		FMetaHumanCharacterGeneratedAssets& InOutGeneratedAssets) const;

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

	/**
	 * Returns true if the object is an asset of this plugin by checking if the package name root
	 * matches the name of plugin this class is
	 */
	static bool IsPluginAsset(TNotNull<UObject*> InObject);

	/**
	 * Generates a skeleton for unpacking. If @p InBaseSkeleton is a plugin asset, unpack it to target common folder, otherwise use it as is
	 *
	 * @param InGeneratedAssets list of generated assets where this skeleton will be added
	 * @param InBaseSkeleton the base skeleton to use. This will be either the Face or Body skeletons selected when configuring the pipeline
	 * @param InTargetFolderName the folder name to place the skeleton on
	 * @param InOuterForGeneratedAssets the outer to use if the base skeleton needs to be duplicated
	 * @return the skeleton to be set in the target skeletal mesh, either the Face or Body
	 */
	virtual TNotNull<USkeleton*> GenerateSkeleton(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets,
												  TNotNull<USkeleton*> InBaseSkeleton,
												  const FString& InTargetFolderName,
												  TNotNull<UObject*> InOuterForGeneratedAssets) const;

	/**
	 * Returns true if the asset type is supported.
	 * If not supported references to the asset are going to be nulled in unpacked assets
	 */
	virtual bool IsAssetSupported(UObject* InObject) const;

	/**
	 * Called at the end of UnpackCommonDependencies to allow further processing on the duplicated dependencies
	 * InDuplicatedDependencies maps original to duplicated so pipelines have the option to further modify
	 * the duplicated assets. The key of this map should not be modified
	 */
	virtual void OnCommonDependenciesUnpacked(const TMap<const UObject*, UObject*>& InDuplicatedDependencies) const;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;

	UE::MetaHuman::FMetaHumanAssetVersion GetActorBlueprintVersion() const;

private:

	/**
	 * Gather dependencies of the generated assets so they can be unpacked in the target folder of the pipeline.
	 * Dependencies are added as metadata in InGeneratedAssets to be unpacked later
	 */
	void UnpackCommonDependencies(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets, TNotNull<const class UMetaHumanCollection*> InCollection) const;

	/**
	 * Remove LODs if specified by the pipeline
	 */
	void RemoveLODsIfNeeded(FMetaHumanCharacterGeneratedAssets& InGeneratedAssets) const;

	void ProcessGroomAndClothSlots(
		TNotNull<const UMetaHumanCollection*> CharacterCollection,
		TSharedRef<struct FMetaHumanCollectionBuiltData> BuiltData,
		const TArray<FMetaHumanPinnedSlotSelection>& SortedPinnedSlotSelections,
		const TArray<FMetaHumanPaletteItemPath>& SortedItemsToExclude,
		EMetaHumanCharacterPaletteBuildQuality Quality,
		ITargetPlatform* TargetPlatform,
		TNotNull<UObject*> OuterForGeneratedAssets) const;
	bool ProcessBakedMaterials(const FString& TextureOutputFolder, FMetaHumanCharacterGeneratedAssets& GeneratedAssets, TNotNull<UObject*> OuterForGeneratedAssets) const;
};
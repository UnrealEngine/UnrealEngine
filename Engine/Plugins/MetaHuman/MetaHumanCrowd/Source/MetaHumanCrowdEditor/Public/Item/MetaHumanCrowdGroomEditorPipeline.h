// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanCrowdGroomEditorPipeline.generated.h"

class UMetaHumanCharacter;
class USkeletalMesh;
class USkeleton;
class UMaterialInterface;

USTRUCT()
struct FMetaHumanCrowdGroomFitTarget
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftObjectPtr<UMetaHumanCharacter> OptionalCharacter;
	
	UPROPERTY()
	TObjectPtr<USkeletalMesh> TargetMesh;
};

USTRUCT()
struct FMetaHumanCrowdGroomBuildInput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdGroomFitTarget> FitTargets;

	UPROPERTY()
	TObjectPtr<USkeleton> TargetSkeleton;

	UPROPERTY()
	TArray<int32> GroomLODsToUse;

	UPROPERTY()
	bool bGenerateNaniteMeshes = false;
};

/**
 * Method for copying skin weights from source to target mesh.
 */
UENUM(BlueprintType)
enum class EMetaHumanCrowdGroomSkinWeightCopyMethod : uint8
{
	/** Do not copy any weights */
	None,

	/** Each vertex finds closest point on source surface, interpolates weights (smooth, independent per-vertex) */
	PerVertex,

	/**
	 * Identify strands via connected components, copy anchor weights to entire strand.
	 * When TargetBoneName is specified, only source triangles influenced by that bone
	 * or its descendants are considered for anchor matching (prevents long hair from
	 * picking up shoulder/spine weights). */
	StrandBased,

	/** All vertices assigned to a single target bone with weight 1.0 */
	SingleBone
};

/** Parameters for converting groom hair cards to skinned skeletal meshes. */
USTRUCT()
struct FGroomCardConversionParams
{
	GENERATED_BODY()

	/** Method used to copy skin weights from source mesh to converted cards. */
	UPROPERTY(EditAnywhere, Category = "Groom")
	EMetaHumanCrowdGroomSkinWeightCopyMethod SkinWeightMethod = EMetaHumanCrowdGroomSkinWeightCopyMethod::StrandBased;

	/** Minimum weight threshold for bone influences. Weights below this value are discarded. */
	UPROPERTY(EditAnywhere, Category = "Groom")
	float BlendWeightsThreshold = 0.002f;

	/**
	 * Material slot names to exclude from source mesh when finding closest triangles.
	 * Useful for excluding geometry like eyelashes that would cause incorrect weight transfer.
	 */
	UPROPERTY(EditAnywhere, Category = "Groom")
	TArray<FName> ExcludedMaterialSlotNames;

	/**
	 * Target bone used by multiple skin weight methods:
	 *  - SingleBone: All vertices are assigned to this bone with weight 1.0
	 *  - StrandBased: Only source triangles influenced by this bone or its descendants
	 *    are considered for anchor matching (prevents long hair from picking up body weights)
	 */
	UPROPERTY(EditAnywhere, Category = "Groom")
	FName TargetBoneName;
};

UCLASS(EditInlineNew)
class UMetaHumanCrowdGroomEditorPipeline : public UMetaHumanItemEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdGroomEditorPipeline();

	virtual UE::Tasks::TTask<FMetaHumanPaletteBuiltData> BuildItem(const FBuildItemParams& Params) const override;

	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;

	UPROPERTY(EditAnywhere, Category = "Groom")
	TArray<TSoftObjectPtr<UMetaHumanCharacter>> CompatibleHeads;

	/** Parent material used for hair cards. Card textures will be applied to this material's parameters. */
	UPROPERTY(EditAnywhere, Category = "Groom")
	TSoftObjectPtr<UMaterialInterface> CardsMaterial;

	/** Parameters controlling how groom hair cards are converted to skinned skeletal meshes. */
	UPROPERTY(EditAnywhere, Category = "Groom")
	FGroomCardConversionParams CardConversionParams;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};

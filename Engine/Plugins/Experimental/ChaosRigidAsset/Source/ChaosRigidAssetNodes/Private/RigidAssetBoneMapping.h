// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "RigidAssetBoneMapping.generated.h"

class UPhysicsAsset;
class USkeletalMesh;

/** Matching stage that paired a target bone with its source bone */
UENUM()
enum class ERigidAssetBoneMatchStage : uint8
{
	Override,
	ExactName,
	NormalizedName,
	Scored,
	Chain
};

/**
 * Settings used to match the bones of a source skeleton to the bones of a target skeleton
 * Each enabled stage only looks at the bones left unmatched by the previous ones,
 * in this order : overrides, exact name, normalized name, scored, then chains
 */
USTRUCT()
struct FRigidAssetBoneMatchSettings
{
	GENERATED_BODY()

	/** Target bone to source bone pairs that bypass the automatic matching */
	UPROPERTY(EditAnywhere, Category = "Matching")
	TMap<FName, FName> Overrides;

	/** Match bones with the same name (case insensitive) */
	UPROPERTY(EditAnywhere, Category = "Matching")
	bool bMatchExactName = true;

	/** Match bones with the same name once namespaces, ignored tokens and separators are removed and sides and synonyms are resolved */
	UPROPERTY(EditAnywhere, Category = "Matching")
	bool bMatchNormalizedName = true;

	/** Match the remaining bones using a weighted score of name similarity, ref pose position and hierarchy */
	UPROPERTY(EditAnywhere, Category = "Matching")
	bool bMatchScored = true;

	/** Resample source chains (spine, neck, tail...) onto target chains that have a different number of bones */
	UPROPERTY(EditAnywhere, Category = "Matching")
	bool bMatchChains = true;

	/** Only match source bones that have a body or a constraint, other bones have no effect on the transfer */
	UPROPERTY(EditAnywhere, Category = "Matching")
	bool bOnlyPhysicsBones = true;

	/** Name words dropped before comparing names, wherever they are in the name (case insensitive) */
	UPROPERTY(EditAnywhere, Category = "Normalization")
	TArray<FString> IgnoredTokens = { TEXT("bip01"), TEXT("bip001"), TEXT("def"), TEXT("jnt"), TEXT("joint"), TEXT("bind"), TEXT("bn") };

	/** Name words identifying a left side bone (case insensitive) */
	UPROPERTY(EditAnywhere, Category = "Normalization")
	TArray<FString> LeftTokens = { TEXT("l"), TEXT("left"), TEXT("lf"), TEXT("lft") };

	/** Name words identifying a right side bone (case insensitive) */
	UPROPERTY(EditAnywhere, Category = "Normalization")
	TArray<FString> RightTokens = { TEXT("r"), TEXT("right"), TEXT("rt"), TEXT("rgt") };

	/** Normalized names considered equal, applied once the side has been removed (for example "upleg" is matched as "thigh") */
	UPROPERTY(EditAnywhere, Category = "Normalization")
	TMap<FString, FString> Synonyms = {
		{ TEXT("hips"), TEXT("pelvis") },
		{ TEXT("upleg"), TEXT("thigh") },
		{ TEXT("leg"), TEXT("calf") },
		{ TEXT("shin"), TEXT("calf") },
		{ TEXT("arm"), TEXT("upperarm") },
		{ TEXT("forearm"), TEXT("lowerarm") },
		{ TEXT("shoulder"), TEXT("clavicle") },
		{ TEXT("toebase"), TEXT("ball") }
	};

	/** Weight of the name similarity in the scored stage */
	UPROPERTY(EditAnywhere, Category = "Scoring", meta = (ClampMin = 0))
	float NameWeight = 1.0f;

	/** Weight of the ref pose position similarity in the scored stage, positions are normalized by the skeleton size */
	UPROPERTY(EditAnywhere, Category = "Scoring", meta = (ClampMin = 0))
	float PositionWeight = 1.0f;

	/** Weight of the hierarchy consistency in the scored stage (the target bone is under the target of the closest matched source ancestor) */
	UPROPERTY(EditAnywhere, Category = "Scoring", meta = (ClampMin = 0))
	float HierarchyWeight = 0.5f;

	/** Ref pose distance, as a fraction of the skeleton size, at which the position similarity drops to zero */
	UPROPERTY(EditAnywhere, Category = "Scoring", meta = (ClampMin = 0.001, UIMax = 0.5))
	float PositionTolerance = 0.1f;

	/** Pairs scoring below this value are left unmatched */
	UPROPERTY(EditAnywhere, Category = "Scoring", meta = (ClampMin = 0, ClampMax = 1))
	float MinScore = 0.6f;
};

/** Source of a single target bone */
USTRUCT()
struct FRigidAssetBoneMatch
{
	GENERATED_BODY()

	UPROPERTY()
	FName Target = NAME_None;

	UPROPERTY()
	FName Source = NAME_None;

	/** Second source bone blended in by BlendAlpha when the target bone sits between two source bones of a resampled chain */
	UPROPERTY()
	FName BlendSource = NAME_None;

	UPROPERTY()
	float BlendAlpha = 0.0f;

	/** Number of source chain bones over the number of target chain bones (1 outside of resampled chains) */
	UPROPERTY()
	float ChainRatio = 1.0f;

	UPROPERTY()
	ERigidAssetBoneMatchStage Stage = ERigidAssetBoneMatchStage::Override;

	UPROPERTY()
	float Score = 1.0f;

	/** Source bone with the most influence on the target bone */
	FName GetDominantSource() const;
};

/**
 * Mapping from the bones of a target skeleton to the bones of a source physics asset skeleton
 * Several target bones can share the same source bone when a chain is resampled
 */
USTRUCT()
struct FRigidAssetBoneMapping
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UPhysicsAsset> SourcePhysicsAsset = nullptr;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> SourceMesh = nullptr;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> TargetMesh = nullptr;

	/** One entry per matched target bone */
	UPROPERTY()
	TArray<FRigidAssetBoneMatch> Matches;

	/** Source physics bones that no target bone has been matched to */
	UPROPERTY()
	TArray<FName> UnmatchedSourceBones;

	bool IsValid() const;

	/** Find the match for a target bone, nullptr if the bone is not matched */
	const FRigidAssetBoneMatch* FindByTarget(FName TargetBone) const;

	/** Whether a source bone is used by any match (either as main or blend source) */
	bool IsSourceMatched(FName SourceBone) const;

	/** Human readable table of the matches and unmatched source bones */
	FString GetReport() const;
};

namespace UE::Chaos::RigidAsset
{
	/** Match the bones of the target mesh to the bones of the source physics asset mesh */
	FRigidAssetBoneMapping BuildBoneMapping(const FRigidAssetBoneMatchSettings& Settings, UPhysicsAsset* SourcePhysicsAsset, USkeletalMesh* SourceMesh, USkeletalMesh* TargetMesh);
}

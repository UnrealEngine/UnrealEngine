// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimNode_InverseMuscleActivation.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "InverseMuscleActivationEditorLibrary.generated.h"

class UAnimSequence;
class UDeformableAsset;
class USkeletalMesh;

/** Settings of the offline inverse muscle activation evaluation; the first group mirrors FAnimNode_InverseMuscleActivation. */
USTRUCT(BlueprintType)
struct FInverseMuscleActivationEvaluationSettings
{
	GENERATED_BODY()

	/** Simulation model (piece) of the deformable asset to read. Must be a flesh model. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	int32 ModelIndex = 0;

	/** Collection LOD of the model to read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	int32 CollectionLODIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	bool bClampActivationToOne = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	bool bBakeIfMissing = true;

	/**
	 * Mesh whose reference pose and bones the animation is evaluated on, i.e. the mesh of the skeletal mesh component running the anim node.
	 * Defaults to the preview mesh of the animation's skeleton, else the skeleton itself.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	TObjectPtr<USkeletalMesh> SkeletalMesh;

	/** Gravity (cm/s^2). The offline component transform is the identity, so this is component-space gravity. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Forces)
	FVector Gravity = FVector(0., 0., -980.);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Forces)
	TArray<FInverseMuscleActivationExternalForce> ExternalForces;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Curves)
	FString CurveNamePrefix;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Curves)
	TMap<FName, FName> CurveNameOverrides;

	/** Start each frame from the previous frame's solver state, as the anim node does when frames are evaluated in order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Solver)
	bool bWarmStart = true;

	/** Joint bone -> distal bone (e.g. ulna_l -> hand_l): the joint only balances the torque about the normal of its parent-joint-distal plane. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Solver)
	TMap<FName, FName> HingeJoints;

	/** Scales the passive force-length tension of every fiber. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Experiment)
	float PassiveScale = 1.f;

	/** Scales the baked body (bone) masses, i.e. the gravity load; held masses are not scaled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Experiment)
	float BoneMassScale = 1.f;

	/** Scales the peak isometric tension of every fiber. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Experiment)
	float PeakTensionScale = 1.f;
};

/** Offline inverse muscle activation: the anim node's per-frame solve run over an animation sequence, for diagnostics or a curve bake. */
UCLASS()
class UInverseMuscleActivationEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Evaluates the activations and the torque balance at the given sampled frames (all frames when empty), in frame order, and writes them
	 * as JSON to JsonFilePath (skipped when empty). Returns false when nothing could be evaluated; OutSummary holds the result or the error.
	 */
	UFUNCTION(BlueprintCallable, Category = "Chaos Deformable|Inverse Muscle Activation")
	static bool EvaluateInverseMuscleActivation(
		UDeformableAsset* DeformableAsset,
		UAnimSequence* AnimSequence,
		const FInverseMuscleActivationEvaluationSettings& Settings,
		const TArray<int32>& Frames,
		const FString& JsonFilePath,
		FString& OutSummary);

	/**
	 * Duplicates AnimSequence to NewAssetPath (a long package name such as /Game/Folder/ANIM_Name_IMA, which must not exist) and writes the
	 * activations of every sampled frame into it as float curves named like the anim node's output curves. The new asset is left unsaved.
	 */
	UFUNCTION(BlueprintCallable, Category = "Chaos Deformable|Inverse Muscle Activation")
	static UAnimSequence* BakeInverseMuscleActivationCurves(
		UDeformableAsset* DeformableAsset,
		UAnimSequence* AnimSequence,
		const FInverseMuscleActivationEvaluationSettings& Settings,
		const FString& NewAssetPath,
		FString& OutSummary);
};

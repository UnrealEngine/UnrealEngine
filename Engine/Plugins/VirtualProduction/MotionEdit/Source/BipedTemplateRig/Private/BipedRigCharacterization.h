// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Factories/Factory.h"
#include "BipedRigCharacterization.generated.h"

class USkeleton;

USTRUCT(BlueprintType)
struct FBipedFKChain
{
	GENERATED_BODY()
	public:
	/**
	 * Struct for FK only chain - ie the spine or neck. 
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="FK Chain"))
	TArray<FName> BipedCharacterizationFKChain;
};

USTRUCT(BlueprintType)
struct FBipedIKChain
{
	GENERATED_BODY()
public:
	/**
	 * This is the first bone in an IK chain - typically the upper arm or upper leg
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Start Bone"))
	FName BipedCharacterizationIKChainStartBone;

	/**
	 * The mid-bone in the chain - typically the elbow or knee. Used to determine the IK chain's pole
	 * vector target
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Mid Bone"))
	FName BipedCharacterizationIKChainMidBone;

	/**
	 * The last bone in the IK chain - typically the wrist/hand or ankle
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="End Bone"))
	FName BipedCharacterizationIKChainEndBone;
};

USTRUCT(BlueprintType)
struct FBipedHand
{
	GENERATED_BODY()
public:
	
	FBipedHand();
	
	/**
	 * HandBase bone
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Hand"))
	FName HandBase;
	
	/**
	 * Thumb chain
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Thumb"))
	FBipedFKChain Thumb;
	
	/**
	 * An array of finger chains. Assume index[0] is the index finger, then we  up from index to pinky and beyond if required
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Fingers"))
	TArray<FBipedFKChain> Digits;
};

/**
 * Characterization struct v02
 */

USTRUCT(BlueprintType)
struct 	FBipedTemplate

{
	GENERATED_BODY()
	
	FBipedTemplate();
public:
	
	/**
	 * Root chain
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Root/Core"))
	FBipedFKChain Root;
	
	/**
	 * Spine chain
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Spine"))
	FBipedFKChain Spine;
		
	/**
	 * Neck and Head bones
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Neck"))
	FBipedFKChain Neck;
	
	/**
	 * Right Shoulder
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Right Shoulder"))
	FBipedFKChain RightShoulder;
	
	/**
	 * Left Shoulder
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Left Shoulder"))
	FBipedFKChain LeftShoulder;
				
	/**
	 * Right Arm
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Right Arm"))
	FBipedIKChain RightArm;
		
	/**
	 * Left Arm
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Left Arm"))
	FBipedIKChain LeftArm;
						
	/**
	 * Right Hand
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Right Hand"))
	FBipedHand RightHand;
	
	/**
	 * Left Hand
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Left Hand"))
	FBipedHand LeftHand;
	
	/**
	 * Right Leg
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Right Leg"))
	FBipedIKChain RightLeg;
	
	/**
	 * Left Leg
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Left Leg"))
	FBipedIKChain LeftLeg;
	
	/**
	 * Right Foot
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Right Foot"))
	FBipedFKChain RightFoot;
	
	/**
	 * Left Foot
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Left Foot"))
	FBipedFKChain LeftFoot;
	
	/**
	 * Right Toes. First entry should the big toes and then we count up from there.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Right Toes"))
	TArray<FBipedFKChain> RightFootToes;
	
	/**
	 * Left Toes. First entry should the big toes and then we count up from there. 
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Biped Characterization", meta=(DisplayName="Left Toes"))
	TArray<FBipedFKChain> LeftFootToes;
};

UCLASS(Blueprintable, BlueprintType)

class UBipedCharacterization : public UDataAsset

{
	GENERATED_BODY()

public:
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Biped Template", meta=(DisplayName="Characterization Template"))
	FBipedTemplate Characterization;
};

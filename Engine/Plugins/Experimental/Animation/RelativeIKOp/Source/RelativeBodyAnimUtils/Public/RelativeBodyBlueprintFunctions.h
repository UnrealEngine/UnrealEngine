// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RelativeBodyAnimModifier.h"
#include "RelativePropsAnimModifier.h"

#include "RelativeBodyBlueprintFunctions.generated.h"

USTRUCT(BlueprintType)
struct RELATIVEBODYANIMUTILS_API FRelativeBodyAnimModifierOptions
{
	GENERATED_BODY()

	/** Rate used to sample the animation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (Units = "Hz", UIMin = 1))
	int SampleRate = 30;

	/** Threshold for determining if a bone pair can be considered to be having contact */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	float ContactThreshold = 150.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "SkeletalMeshAsset"))
	TObjectPtr<USkeletalMesh> SkeletalMeshAsset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "PhysicsAssetOverride"))
	TObjectPtr<UPhysicsAsset> PhysicsAssetOverride;

	/** Bodies to be checked against contact bodies */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "DomainBodyNames"))
	TArray<FName> DomainBodyNames;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "ContactBodyNames"))
	TArray<FName> ContactBodyNames;

	// Relative Body Notify subclass to create
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "PhysicalIKRetargeterNotifyClass"))
	TSubclassOf<URelativeBodyAnimNotifyBase> NotifyClass = nullptr;
};

USTRUCT(BlueprintType)
struct FPropMeshSettings
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TObjectPtr<UStaticMesh> StaticMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	FName AttachBoneName;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	FTransform AttachTransform;
};

USTRUCT(BlueprintType)
struct RELATIVEBODYANIMUTILS_API FPropBodyAnimModifierOptions : public FRelativeBodyAnimModifierOptions
{
	GENERATED_BODY()

	// Settings for each prop static mesh attachment to bake
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FPropMeshSettings> PropMeshSettings;
	
	// Include floor constraint info in prop bake
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bPropsFloorInfoBaking = false;
	
	// Prop Notify subclass to create
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TSubclassOf<URelativePropsBakeAnimNotify> PropNotifyClass = nullptr;
};


/**
 * BPFL helper for setting up anim modifier 
 */
UCLASS(Transient, meta=(ScriptName="RelativeBodyAnimModifyHelper"))
class RELATIVEBODYANIMUTILS_API URelativeBodyAnimBlueprintFunctions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static void BulkUpdateRelativeBodyModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FRelativeBodyAnimModifierOptions& Options);
	
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static void BulkUpdatePropBodyModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FPropBodyAnimModifierOptions& Options);
};

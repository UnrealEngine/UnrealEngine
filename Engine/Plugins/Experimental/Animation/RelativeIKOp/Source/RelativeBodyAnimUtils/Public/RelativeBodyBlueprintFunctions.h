// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RelativeBodyAnimModifier.h"
#include "RelativeGraphAnimModifier.h"
#include "RelativePropsAnimModifier.h"

#include "RelativeBodyBlueprintFunctions.generated.h"

#define UE_API RELATIVEBODYANIMUTILS_API

struct FPropsInfo;
class UAnimMontage;

USTRUCT(MinimalAPI, BlueprintType)
struct FRelativeBodyAnimModifierOptions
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

USTRUCT(MinimalAPI, BlueprintType)
struct FPropBodyAnimModifierOptions : public FRelativeBodyAnimModifierOptions
{
	GENERATED_BODY()

	// Settings for each prop static mesh attachment to bake
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FPropsInfo> PropMeshSettings;
	
	// Include floor constraint info in prop bake
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bPropsFloorInfoBaking = false;
	
	// Prop Notify subclass to create
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TSubclassOf<URelativePropsBakeAnimNotify> PropNotifyClass = nullptr;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FRelativeGraphAnimModifierOptions
{
	GENERATED_BODY()

	/** Rate used to sample the animation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (Units = "Hz", UIMin = 1))
	int SampleRate = 30;

	/** Threshold for determining if a bone pair can be considered to be having contact */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	float DistanceThreshold = 150.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "SkeletalMeshAsset"))
	TObjectPtr<USkeletalMesh> SkeletalMeshAsset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "PhysicsAssetOverride"))
	TObjectPtr<UPhysicsAsset> PhysicsAssetOverride;

	/** "Static" FK tracking bodies to be checked against effector bodies */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "TrackingBodyNames"))
	TArray<FName> TrackingBodyNames;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty = "EffectorBodyNames"))
	TArray<FName> EffectorBodyNames;

	// Settings for each prop static mesh attachment to bake
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FPropsInfo> PropMeshSettings;

	// Include floor constraint info in bake
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bPropsFloorInfoBaking = false;
};


/**
 * BPFL helper for setting up anim modifiers
 */
UCLASS(MinimalAPI, Transient, meta=(ScriptName="RelativeBodyAnimModifyHelper"))
class URelativeBodyAnimBlueprintFunctions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:

	UFUNCTION(BlueprintCallable, Category = "Anim Modifier", meta=(DeprecatedFunction, DeprecationMessage="Set prop attach SocketName directly in Props Info"))
	static UE_API void SetPropAttachBone(UPARAM(ref) FPropsInfo& Info, FName AttachBoneName);

	
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier", meta=(DeprecatedFunction, DeprecationMessage="Get prop attach SocketName directly from Props Info"))
	static UE_API FName GetPropAttachBone(const FPropsInfo& Info);
	
	// Get start time for anim notify
	UFUNCTION(BlueprintCallable, Category = "Anim Notify")
	static UE_API float GetSegmentStartTime(const FAnimNotifyEvent& AnimNotifyEvent);
	
	// Get slot index for notify is linked to
	UFUNCTION(BlueprintCallable, Category = "Anim Notify")
	static UE_API int32 GetNotifySlotIndex(const FAnimNotifyEvent& AnimNotifyEvent);
	
	// Get all segments a notify spans
	UFUNCTION(BlueprintCallable, Category = "Anim Notify")
	static UE_API void GetNotifySpannedSegments(const UAnimMontage* Montage, const FAnimNotifyEvent& AnimNotifyEvent, int32 SlotIndex, UPARAM(ref) TArray<int32>& OutSpannedSegmentIndices);

	// Set relative prop/body modifiers on all animations in list using options struct
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static UE_API void SetRelativeAnimModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FPropBodyAnimModifierOptions& Options);

	// Set relative body modifiers on all animations in list using options struct and apply the modifier to all animations
	
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static UE_API void BulkUpdateRelativeBodyModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FRelativeBodyAnimModifierOptions& Options);
	
	// Set relative prop/body and modifiers on all animations in list using options struct and apply the modifier to all animations
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static UE_API void BulkUpdatePropBodyModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FPropBodyAnimModifierOptions& Options);

	// Set relative graph modifier on all animations in list using options struct
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static UE_API void SetRelativeGraphAnimModifier(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FRelativeGraphAnimModifierOptions& Options);

	// Set relative graph modifier on all animations in list using options struct and apply modifier to all animations
	UFUNCTION(BlueprintCallable, Category = "Anim Modifier")
	static UE_API void BulkUpdateRelativeGraphModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FRelativeGraphAnimModifierOptions& Options);
};

#undef UE_API

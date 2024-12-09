// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyPose.h"
#include "Logging/TokenizedMessage.h"
#include "Tracks/SampleTrackContainer.h"

#include "ControlRigReplay.generated.h"

class UControlRigReplay;
class UControlRig;

USTRUCT(BlueprintType)
struct CONTROLRIG_API FControlRigReplayVariable
{
	GENERATED_USTRUCT_BODY()

	FControlRigReplayVariable()
	{
		Name = NAME_None;
		CPPType = NAME_None;
		Value = FString();
	}

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplayVariable")
	FName Name;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplayVariable")
	FName CPPType;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplayVariable")
	FString Value;
};

UENUM()
enum class EControlRigReplayPlaybackMode : uint8
{
	Live,
	ReplayInputs,
	GroundTruth,
	Max UMETA(Hidden),
};

USTRUCT()
struct CONTROLRIG_API FControlRigReplayTracks : public FSampleTrackHost
{
	GENERATED_BODY()

	virtual bool Serialize(FArchive& InArchive) override;
};

template<>
struct TStructOpsTypeTraits<FControlRigReplayTracks> : public TStructOpsTypeTraitsBase2<FControlRigReplayTracks>
{
	enum 
	{
		WithSerializer = true, // struct has a Serialize function for serializing its state to an FArchive.
		WithCopy = true, // struct can be copied via its copy assignment operator.
		WithIdentical = true, // struct can be compared via an Identical(const T* Other, uint32 PortFlags) function.
	};
};

UCLASS(BlueprintType)
class CONTROLRIG_API UControlRigReplay : public UObject
{
	GENERATED_BODY()

public:

	UControlRigReplay()
		: Tolerance(0.001)
		, EnableTest(true)
	{}

	virtual void BeginDestroy() override;

	virtual void Serialize(FArchive& Ar) override;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	static UControlRigReplay* CreateNewAsset(FString InDesiredPackagePath, FString InBlueprintPathName, UClass* InAssetClass);

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual FVector2D GetTimeRange() const;

	UPROPERTY(AssetRegistrySearchable, VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	FSoftObjectPath ControlRigObjectPath;

	UPROPERTY(EditAnywhere, Category = "ControlRigReplay")
	FControlRigReplayTracks Tracks;
	
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	double Tolerance;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	TArray<int32> FramesToSkip;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	TArray<FName> EventQueue;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay", AssetRegistrySearchable)
	bool EnableTest;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StartRecording(UControlRig* InControlRig, double InRecordingDuration = 0.0);

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StopRecording();

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StartReplay(UControlRig* InControlRig);

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StopReplay();

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsReplaying() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsRecording() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	EControlRigReplayPlaybackMode GetPlaybackMode() const;

	bool IsTestEnabled() const
	{
		return EnableTest;
	}

	virtual bool IsValidForTesting() const;

	virtual bool PerformTest(UControlRig* InSubject, TFunction<void(EMessageSeverity::Type, const FString&)> InLogFunction) const;

protected:

	void ClearDelegates(UControlRig* InControlRig);

	TWeakObjectPtr<UControlRig> ReplayControlRig;
	TWeakObjectPtr<UControlRig> RecordControlRig;
	FDelegateHandle PreConstructionHandle;
	FDelegateHandle PreEventHandle;
	FDelegateHandle PostEventHandle;
};
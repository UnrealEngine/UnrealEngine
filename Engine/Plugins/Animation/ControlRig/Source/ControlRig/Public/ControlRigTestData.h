// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigReplay.h"

#include "ControlRigTestData.generated.h"

class UControlRigTestData;
class UControlRig;

USTRUCT(BlueprintType)
struct CONTROLRIG_API FControlRigTestDataFrame
{
	GENERATED_USTRUCT_BODY()

	FControlRigTestDataFrame()
	{
		AbsoluteTime = 0.0;
		DeltaTime = 0.0;
		Variables.Reset();
		Pose.Reset();
		bTestMetadata = true;
	}

	bool Store(UControlRig* InControlRig, bool bInitial = false);
	bool Restore(UControlRig* InControlRig, bool bInitial = false) const;
	bool RestoreVariables(UControlRig* InControlRig) const;
	bool RestoreMetadata(UControlRig* InControlRig) const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestDataFrame")
	double AbsoluteTime;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestDataFrame")
	double DeltaTime;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestDataFrame")
	TArray<FControlRigReplayVariable> Variables;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestDataFrame")
	FRigPose Pose;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestDataFrame")
	TArray<uint8> Metadata;

	FCustomVersionContainer ArchiveCustomVersions;
	mutable TMap<FRigElementKey, URigHierarchy::FMetadataStorage> MetadataMap;
	mutable bool bTestMetadata;
};

UCLASS(BlueprintType)
class CONTROLRIG_API UControlRigTestData : public UControlRigReplay
{
	GENERATED_BODY()

public:

	UControlRigTestData()
		: LastFrameIndex(INDEX_NONE)
		, bIsApplyingOutputs(false)
	{}

	virtual void BeginDestroy() override;

	virtual void Serialize(FArchive& Ar) override;

	virtual FVector2D GetTimeRange() const override;

	UFUNCTION(BlueprintPure, Category = "ControlRigTestData")
	int32 GetFrameIndexForTime(double InSeconds, bool bInput = false) const;

	virtual bool StartRecording(UControlRig* InControlRig) override;
	virtual bool StopRecording() override;
	virtual bool StartReplay(UControlRig* InControlRig, EControlRigReplayPlaybackMode InMode = EControlRigReplayPlaybackMode::ReplayInputs) override;
	virtual bool StopReplay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestData")
	FControlRigTestDataFrame Initial;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestData")
	TArray<FControlRigTestDataFrame> InputFrames;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigTestData")
	TArray<FControlRigTestDataFrame> OutputFrames;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigTestData")
	TArray<FName> EventQueue;

	virtual bool IsValidForTesting() const override;
	
	virtual bool PerformTest(UControlRig* InSubject, TFunction<void(EMessageSeverity::Type, const FString&)> InLogFunction) const override;

protected:

	mutable int32 LastFrameIndex;
	bool bIsApplyingOutputs;
};
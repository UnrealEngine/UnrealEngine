// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimGenOfflinePoseGenerator.h"
#include "AnimGenOfflinePoseGeneratorEditor.h"
#include "Channels/MovieSceneAudioTriggerChannel.h"
#include "AnimGenOfflineRegressionFixtures.generated.h"

UCLASS(Hidden, Transient)
class UAnimGenOfflineRegressionGenerator : public UAnimGenOfflinePoseGenerator
{
	GENERATED_BODY()

public:
	virtual bool GetSupportsTargetPoses() const override;
	virtual FMovieSceneAudioTriggerChannel* GetTargetPoseChannel() override;
	virtual void RegisterChannels(FMovieSceneChannelProxyData& Channels) override;
	virtual FSoftObjectPath GetGenerationSkeletalMeshPath() const override;
	virtual FSoftObjectPath GetControlRigAssetPath() const override;

	virtual void AnalyzeWarnings(const UAnimGenOfflineGeneratorSection& Section, TArray<FAnimGenOfflineGenerationWarning>& OutWarnings) const override;
	bool bTestWarning = false;
	bool bBlockGeneration = false;
	mutable int32 NumWarningAnalyses = 0;

	UPROPERTY()
	FSoftObjectPath TestControlRigAssetPath;

	FString WorkerMode = TEXT("success");
	int32 NumTestFrames = 3;
	int32 NumTestVariations = 1;
	int32 NumFinalized = 0;

private:
	UPROPERTY()
	FMovieSceneAudioTriggerChannel TargetPoseChannel;
};

UCLASS(Hidden, Transient)
class UAnimGenOfflineRegressionEditor : public UAnimGenOfflinePoseGeneratorEditor
{
	GENERATED_BODY()

public:
	static UAnimGenOfflinePoseGeneratorEditor* MakeInstance(UObject* Outer);
	virtual bool SupportsAsyncGeneration() const override;
	virtual bool CanStartGeneration(bool bInteractive) override;
	virtual bool GatherInputs(UAnimGenOfflineGeneratorSection& Section, const FReferenceSkeleton& RefSkeleton,
		ISequencer& Sequencer, FAnimGenOfflineInferenceInput& OutInput, bool bCanReuseTrajectory) override;
	virtual void GetInferenceWorkerConfig(FString& OutScriptPath, TArray<FString>& OutPythonPaths) const override;
	virtual int32 FinalizeFrameData(UAnimGenOfflineGeneratorSection& Section, const FReferenceSkeleton& RefSkeleton,
		const FAnimGenOfflineInferenceInput& Input, const FAnimGenOfflineInferenceOutput& Output,
		FAnimGenOfflineFrameData& OutFrameData) override;

	int32 NumFinalized = 0;
};

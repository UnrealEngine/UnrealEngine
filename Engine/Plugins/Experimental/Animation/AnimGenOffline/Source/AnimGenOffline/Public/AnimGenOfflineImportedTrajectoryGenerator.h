// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimGenOfflineTrajectoryGenerator.h"
#include "AnimGenOfflineImportedTrajectoryGenerator.generated.h"

#define UE_API ANIMGENOFFLINE_API

class UAnimSequence;

UCLASS(MinimalAPI, DisplayName="Imported Trajectory")
class UAnimGenOfflineImportedTrajectoryGenerator final : public UAnimGenOfflineTrajectoryGenerator
{
	GENERATED_BODY()

public:
	//~ Begin UAnimGenOfflineTrajectoryGenerator overrides.
	UE_API virtual bool GenerateTrajectorySpline(UMovieScene* MovieScene,
	                                             UCineSplineComponent& SplineComponent,
	                                             UAnimGenOfflineGeneratorSection& GeneratorSection,
	                                             UMovieScene3DAttachSection& AttachSection) override;
	virtual bool IsReadyToGenerateTrajectory() const override;
	//~ End UAnimGenOfflineTrajectoryGenerator overrides.

	UE_API void SetAnimSequence(const TSoftObjectPtr<UAnimSequence>& InAnimSequence);

	UE_API TSoftObjectPtr<UAnimSequence>& GetAnimSequence();

	UE_API static bool SampleRootTransforms(const UAnimSequence& SourceAnimSequence,
	                                        TArray<FTransform>& OutTransforms,
	                                        double MaxDuration,
	                                        double& OutSampleSpacing,
	                                        double& OutDuration);

private:
	// The animation sequence to extract the trajectory from. This is extracted from the root node.
	UPROPERTY(EditAnywhere, Category="")
	TSoftObjectPtr<UAnimSequence> AnimSequence;

	// Spline point reduction settings.
	UPROPERTY(EditAnywhere, Category = "")
	FAnimGenOfflineReductionSettings ReductionSettings = UE::AnimGenOffline::ReductionSettingsEnabled;
};

#undef UE_API

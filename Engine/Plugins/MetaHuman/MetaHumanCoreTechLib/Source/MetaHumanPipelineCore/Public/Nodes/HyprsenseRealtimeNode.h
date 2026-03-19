// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HyprsenseUtils.h"

#include "Pipeline/Node.h"
#include "Pipeline/PipelineData.h"
#include "HAL/ThreadSafeBool.h"
#include "HyprsenseRealtimeNode.generated.h"

#define UE_API METAHUMANPIPELINECORE_API

namespace UE::NNE
{
	class IModelInstanceRunSync;	
}

UENUM()
enum class EHyprsenseRealtimeNodeDebugImage : uint8
{
	None = 0,
	Input UMETA(DisplayName = "Input Video"),
	FaceDetect,
	Headpose,
	Trackers,
	Solver
};

UENUM()
enum class EHyprsenseRealtimeNodeState : uint8
{
	Unknown = 0,
	OK,
	NoFace,
	SubjectTooFar,
};

UENUM()
enum class EHyprsenseRealtimeNodeModelConfiguration : uint8
{
	Default = 0,
	StereoHMC
};



USTRUCT(BlueprintType)
struct FMonocularAnimationPipelineModels
{
	GENERATED_BODY()

	UE_API FMonocularAnimationPipelineModels();

	// set the model configuration for the realtime animation pipeline models
	UE_API void SetModelConfiguration(EHyprsenseRealtimeNodeModelConfiguration InModelConfiguration);

	// The model which will be used for initial face detection
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath FaceDetector;

	// The model which will be used for face headpose calculation
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath FaceHeadPoseTracker;

	// The model which will be used for solving
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Properties, meta = (AllowedClasses = "/Script/NNE.NNEModelData"))
	FSoftObjectPath FaceSolver;

	// are all model paths set?
	UE_API bool IsValid() const;
};


namespace UE::MetaHuman::Pipeline
{

class FHyprsenseRealtimeNode : public FNode, public FHyprsenseUtils
{
public:

	UE_API FHyprsenseRealtimeNode(const FString& InName);

	UE_API void SetModels(const FMonocularAnimationPipelineModels& InModels);

	UE_API virtual bool Start(const TSharedPtr<FPipelineData>& InPipelineData) override;
	UE_API virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;

	UE_API bool LoadModels();

	enum ErrorCode
	{
		FailedToInitialize = 0,
		FailedToDetect,
		FailedToTrack,
		FailedToSolve
	};

	UE_API void SetDebugImage(EHyprsenseRealtimeNodeDebugImage InDebugImage);
	UE_API EHyprsenseRealtimeNodeDebugImage GetDebugImage();

	UE_API void SetFocalLength(float InFocalLength);
	UE_API float GetFocalLength();

	UE_API void SetHeadStabilization(bool bInHeadStabilization);
	UE_API bool GetHeadStabilization() const;

	UE_API void SetNNEBackend(const FString& InNNEBackend);
	UE_API FString GetNNEBackend(void) const;

private:


	struct FModelValidationResult
	{
		// FaceDetector matched output size (second dimension of its outputs)
		uint32 DetectorOutputCount = 0;

		// FaceSolver matched input size
		uint32 SolverInputSizeY = 0;
		uint32 SolverInputSizeX = 0;
	};


	EHyprsenseRealtimeNodeDebugImage DebugImage = EHyprsenseRealtimeNodeDebugImage::None;
	FCriticalSection DebugImageMutex;

	float FocalLength = -1;
	FCriticalSection FocalLengthMutex;

	FThreadSafeBool bHeadStabilization = true;

	TSharedPtr<UE::NNE::IModelInstanceRunSync> FaceDetector = nullptr;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> Headpose = nullptr;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> Solver = nullptr;
	FString NNEBackend;

	const uint32 HeadposeInputSizeX = 256;
	const uint32 HeadposeInputSizeY = 256;

	// size of solver input can vary
	uint32 SolverInputSizeX = 256;
	uint32 SolverInputSizeY = 512;

	// number of face detector outputs can vary
	uint32 DetectorOutputCount = 4212;

	bool bFaceDetected = false;
	TArray<FVector2D> TrackingPoints;
	FVector HeadTranslation = FVector::ZeroVector;

	const float FaceScoreThreshold = 0.5;

	const float LandmarkAwareSmoothingThresholdInCm = 1.5f;
	TArray<FVector2D> PreviousTrackingPoints;
	FTransform PreviousTransform;
	UE_API FTransform LandmarkAwareSmooth(const TArray<FVector2D>& InTrackingPoints, const FTransform& InTransform, const float InFocalLength);

	UE_API Matrix23f GetTransformFromPoints(const TArray<FVector2D>& InPoints, const FVector2D& InSize, bool bInIsStableBox, Matrix23f& OutTransformInv) const;

	UE_API bool CheckModels(TSharedPtr<UE::NNE::IModelInstanceRunSync> InDetector, TSharedPtr<UE::NNE::IModelInstanceRunSync> InHeadpose, TSharedPtr<UE::NNE::IModelInstanceRunSync> InSolver, FModelValidationResult& OutValidationResult) const;

	FMonocularAnimationPipelineModels MonocularAnimationPipelineModels;
};

}

#undef UE_API

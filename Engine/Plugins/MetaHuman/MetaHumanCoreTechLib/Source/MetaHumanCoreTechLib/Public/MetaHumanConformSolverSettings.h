// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MetaHumanConformSolverSettings.generated.h"

UENUM(BlueprintType)
enum class EWeightScheduleCurve : uint8
{
	Static,
	Linear,
	Quadratic,
	Log
};

USTRUCT(BlueprintType)
struct FWeightSchedule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weights")
	float Start = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weights", meta = (EditCondition = "Curve != EWeightScheduleCurve::Static"))
	float End = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weights")
	EWeightScheduleCurve Curve = EWeightScheduleCurve::Static;
};


USTRUCT(BlueprintType)
struct FBodyConformSolveSettings
{
	GENERATED_BODY();
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pipeline Solve")
	FString PipelineName;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pipeline Solve")
	FString HeadPipelineName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bSolvePose = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bSymmetricalSolve = false;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bApplyScaleAlignToTarget = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bEnforceAnatomicalPose = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	int Iterations = 9;

	// ICP geometry weight schedule
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpGeometryWeight = { 7.611f, 100.0f, EWeightScheduleCurve::Linear };

	// ICP search tolerance schedule
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpSearchTolerance = { 30.0f, 10.0f, EWeightScheduleCurve::Linear };

	// Normal compatibility schedule
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpNormalCompatibility = { 0.92f, 0.92f, EWeightScheduleCurve::Static };

	// Keypoint weight schedule
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpKeyPointWeight = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	// Landmark 2D weight schedule
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpLandmarksWeight = { 0.2f, 0.01f, EWeightScheduleCurve::Quadratic };

	// Regularization weight schedules
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationGlobalControls = { 0.682f, 0.671f, EWeightScheduleCurve::Quadratic };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationLocalControls = { 0.517f, 0.299f, EWeightScheduleCurve::Quadratic };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationProportions = { 0.517f, 0.517f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationPose = { 2.238f, 0.895f, EWeightScheduleCurve::Quadratic };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	int CurveResampling = 5;

	// Face Solve parameters
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	int FaceIterations = 3;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceIcpWeight = { 10.0f, 20.0f, EWeightScheduleCurve::Linear };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceIcpSearchTolerance = { 30.0f, 1.0f, EWeightScheduleCurve::Linear };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceNormalCompatibility = { 0.8f, 0.8f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceKeypointWeight = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceLandmark2DWeight = { 0.1f, 0.1f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule ModelRegularization = { 100.0f, 100.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule PatchSmoothness = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	float LandmarkDamping = 0.01f;

	// Seam smoothing parameters
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	float SeamLaplacian = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	int SeamRings = 3;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	int SeamIterations = 5;
};

USTRUCT(BlueprintType)
struct FRefinementSettings
{
	GENERATED_BODY();
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	int Iterations = 2;

	// Constraints
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float VertexWeight = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float KeypointWeight = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Landmark2DWeight = 0.0f;

	// Regularization
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Laplacian = 0.8f;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Bending = 0.0f;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Strain = 0.053f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float VertexOffsetReg = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float VertexRegularization = 1e-4f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float DistanceTolerance = 2.0f;

};

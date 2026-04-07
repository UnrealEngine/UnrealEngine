// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MetaHumanConformSolverSettings.generated.h"

UENUM()
enum class EWeightScheduleCurve : uint8
{
	Static,
	Linear,
	Quadratic,
	Log
};

USTRUCT()
struct FWeightSchedule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Weights")
	float Start = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Weights", meta = (EditCondition = "Curve != EWeightScheduleCurve::Static"))
	float End = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Weights")
	EWeightScheduleCurve Curve = EWeightScheduleCurve::Static;
};


USTRUCT()
struct FBodyConformSolveSettings
{
	GENERATED_BODY();
	
	UPROPERTY(EditAnywhere, Category = "Pipeline Solve")
	FString PipelineName;
	
	UPROPERTY(EditAnywhere, Category = "Pipeline Solve")
	FString HeadPipelineName;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	bool bSolvePose = true;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	bool bSymmetricalSolve = false;
	
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	bool bApplyScaleAlignToTarget = false;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	bool bEnforceAnatomicalPose = false;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	int Iterations = 9;

	// ICP geometry weight schedule
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule IcpGeometryWeight = { 7.611f, 100.0f, EWeightScheduleCurve::Linear };

	// ICP search tolerance schedule
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule IcpSearchTolerance = { 30.0f, 10.0f, EWeightScheduleCurve::Linear };

	// Normal compatibility schedule
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule IcpNormalCompatibility = { 0.92f, 0.92f, EWeightScheduleCurve::Static };

	// Keypoint weight schedule
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule IcpKeyPointWeight = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	// Landmark 2D weight schedule
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule IcpLandmarksWeight = { 0.754f, 0.754f, EWeightScheduleCurve::Static };

	// Regularization weight schedules
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule RegularizationGlobalControls = { 0.682f, 0.671f, EWeightScheduleCurve::Quadratic };

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule RegularizationLocalControls = { 0.517f, 0.299f, EWeightScheduleCurve::Quadratic };

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule RegularizationProportions = { 0.517f, 0.517f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	FWeightSchedule RegularizationPose = { 2.238f, 0.895f, EWeightScheduleCurve::Quadratic };

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	int CurveResampling = 5;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float AnchorUnmasked = 0.0f;

	// Face Solve parameters
	UPROPERTY(EditAnywhere, Category = "Face Solve")
	int FaceIterations = 3;
	
	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule FaceIcpWeight = { 0.008f, 0.008f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule FaceIcpSearchTolerance = { 30.0f, 1.0f, EWeightScheduleCurve::Linear };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule FaceNormalCompatibility = { 0.8f, 0.8f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule FaceKeypointWeight = { 100.0f, 100.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule FaceLandmark2DWeight = { 0.01f, 0.01f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule ModelRegularization = { 100.0f, 100.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	FWeightSchedule PatchSmoothness = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	float SeamLaplacian = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	float NeckSeam = 10.0f;

	UPROPERTY(EditAnywhere, Category = "Face Solve")
	float LandmarkDamping = 0.01f;
};

USTRUCT()
struct FRefinementSettings
{
	GENERATED_BODY();
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	int Iterations = 2;

	// Constraints
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float VertexWeight = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Refinement")
	float KeypointWeight = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Landmark2DWeight = 0.0f;

	// Regularization
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Laplacian = 0.8f;
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Bending = 0.0f;
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Strain = 0.053f;

	UPROPERTY(EditAnywhere, Category = "Refinement")
	float VertexOffsetReg = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Refinement")
	float VertexRegularization = 1e-4f;

	UPROPERTY(EditAnywhere, Category = "Refinement")
	float AnchorUnmasked = 0.0f;
};

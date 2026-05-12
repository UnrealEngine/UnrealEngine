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
	
	/* Name of the solver pipeline to use. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pipeline Solve")
	FString PipelineName;

	/* Whether to solve for body pose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bSolvePose = true;

	/* Enforces left - right body symmetry during fitting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bSymmetricalSolve = false;
	
	/* Whether to enforce an anatomically plausible pose during solve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	bool bEnforceAnatomicalPose = false;

	/* Number of fitting passes. More = finer result but slower. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	int Iterations = 9;

	/* How strongly the surface tries to match the scan. Higher = tighter fit to scan geometry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpGeometryWeight = { 7.611f, 100.0f, EWeightScheduleCurve::Linear };

	/* Maximum distance (mm) to consider a scan point as a match. Ramps down each iteration for progressively tighter matching. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpSearchTolerance = { 30.0f, 10.0f, EWeightScheduleCurve::Linear };

	/* Rejects scan points whose surface normal disagrees with the model normal. Lower = more permissive matching. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpNormalCompatibility = { 0.92f, 0.92f, EWeightScheduleCurve::Static };

	/* How strongly detected body keypoints (shoulders, hips, etc.) pull the rig into pose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpKeyPointWeight = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	/* How strongly 2D landmark positions guide the fit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule IcpLandmarksWeight = { 0.2f, 0.01f, EWeightScheduleCurve::Quadratic };

	/* Resistance to overall shape change. Higher = stays closer to the base model shape. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationGlobalControls = { 0.682f, 0.671f, EWeightScheduleCurve::Quadratic };

	/* Resistance to local surface deformation. Higher = smoother surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationLocalControls = { 0.517f, 0.299f, EWeightScheduleCurve::Quadratic };

	/* Resistance to changing body proportions. Higher = preserves original proportions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationProportions = { 0.517f, 0.517f, EWeightScheduleCurve::Static };

	/* Resistance to changing joint angles. Higher = stays closer to detected pose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	FWeightSchedule RegularizationPose = { 2.238f, 0.895f, EWeightScheduleCurve::Quadratic };

	/* Number of points used to resample curve constraints. Higher = more accurate curve matching. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Solve")
	int CurveResampling = 5;

	/* Number of fitting passes for face solve. More = finer result but slower. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	int FaceIterations = 3;
	
	/* How strongly the face surface tries to match the scan. Higher = tighter fit to scan geometry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceIcpWeight = { 10.0f, 20.0f, EWeightScheduleCurve::Linear };

	/* Maximum distance (mm) to consider a scan point as a match for face solve. Ramps down each iteration for progressively tighter matching. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceIcpSearchTolerance = { 30.0f, 1.0f, EWeightScheduleCurve::Linear };

	/* Rejects scan points whose surface normal disagrees with the model normal for face solve. Lower = more permissive matching. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceNormalCompatibility = { 0.8f, 0.8f, EWeightScheduleCurve::Static };

	/* How strongly detected face keypoints (eye corners, nose tip, etc.) pull the rig into pose for face solve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceKeypointWeight = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	/* How strongly 2D face landmark positions guide the face fit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule FaceLandmark2DWeight = { 0.1f, 0.1f, EWeightScheduleCurve::Static };

	/* Regularization strength for the face patch blend model. Higher = less face deformation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule ModelRegularization = { 100.0f, 100.0f, EWeightScheduleCurve::Static };

	/* Smoothness penalty for face patch deformation. Higher = smoother face patches. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	FWeightSchedule PatchSmoothness = { 1.0f, 1.0f, EWeightScheduleCurve::Static };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	float LandmarkDamping = 0.01f;

	/* Laplacian smoothness regularization on vertex offsets for the neck seam. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	float SeamLaplacian = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	int SeamRings = 3;

	/* Number of fitting passes for the neck seam. More = finer result but slower. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Solve")
	int SeamIterations = 5;
};

USTRUCT(BlueprintType)
struct FRefinementSettings
{
	GENERATED_BODY();
	
	/* Number of fitting passes. More = finer result but slower. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	int Iterations = 2;

	/* Weight of the vertex position constraint relative to other constraints. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float VertexWeight = 0.5f;

	/* How strongly detected body keypoints (shoulders, hips, etc.) pull the rig into pose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float KeypointWeight = 0.0f;

	/* How strongly 2D face landmark positions guide the face fit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Landmark2DWeight = 0.0f;

	/* Laplacian smoothness regularization on vertex offsets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Laplacian = 0.8f;
	
	/* Bending resistance for triangle mesh deformation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Bending = 0.0f;
	
	/* Strain regularization resisting stretching and compression. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float Strain = 0.053f;

	/* Regularization penalizing the magnitude of per-vertex offsets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float VertexOffsetReg = 0.0f;

	/* Small regularization term on vertex variables for numerical stability. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float VertexRegularization = 1e-4f;

	/* Maximum distance (mm) to consider a scan point as a match. Ramps down each iteration for progressively tighter matching. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Refinement")
	float DistanceTolerance = 2.0f;

};

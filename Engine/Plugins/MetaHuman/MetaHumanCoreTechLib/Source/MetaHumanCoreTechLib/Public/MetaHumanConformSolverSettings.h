// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MetaHumanConformSolverSettings.generated.h"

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
	bool bApplyScaleToTarget = true;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	bool bEnforceAnatomicalPose = false;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float IcpGeometryWeight = 0.001f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float IcpKeyPointWeight = 1.0f;
	
	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float IcpLandmarksWeight = 0.1f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float IcpSearchTolerance = 20.0f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")	
	float IcpNormalCompatibility = 0.92f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	int Iterations = 9;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	int InnerIterations = 1;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	int MinIterations = 3;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float Epsilon1 = 1e-3f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float Epsilon2 = 1e-3f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float RegularizationGlobalControls = 0.086f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float RegularizationLocalControls = 0.155f;

	UPROPERTY(EditAnywhere, Category = "Body Solve")
	float RegularizationPose = 0.301f;
	
	UPROPERTY(EditAnywhere, Category = "Face Solve")
	int FaceIterations = 1;
	
	UPROPERTY(EditAnywhere, Category = "Face Solve")
	float ModelRegularization = 0.01f;
	
	UPROPERTY(EditAnywhere, Category = "Face Solve")
	float PatchSmoothness = 0.001f;
};

USTRUCT()
struct FRefinementSettings
{
	GENERATED_BODY();
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Laplacian = 0.0f;
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Bending = 0.0f;
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float Strain = 0.053f;

	UPROPERTY(EditAnywhere, Category = "Refinement")
	int VertexIterations = 2;
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float VertexRegularization = 1e-4f;
	
	UPROPERTY(EditAnywhere, Category = "Refinement")
	float VertexEpsilon = 1e-4f;
};

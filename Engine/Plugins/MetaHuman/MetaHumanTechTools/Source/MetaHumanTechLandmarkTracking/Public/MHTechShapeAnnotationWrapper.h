// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The purpose of this file it to define an interface to rlibv functionality that can
// be called by UE. Dont use dlib etc types here since that complicated the compile.

#pragma once

#include "CoreMinimal.h"

#include "MHTechContourState.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

enum class EMHTechCurveDisplayMode : uint8
{
	Visualization,
	Editing
};

class FMHTechShapeAnnotationWrapper
{
public:
	UE_API FMHTechShapeAnnotationWrapper();
	UE_API ~FMHTechShapeAnnotationWrapper();

	/** Returns a list of control vertices for a curve. Start and end points are not included */
	UE_API TArray<FVector2D> GetControlVerticesForCurve(
		const TArray<FVector2D>& InLandmarkData, const FString& InCurveName, EMHTechCurveDisplayMode InDisplayMode) const;

	/** Returns point data that represents a Catmull-Rom spline, generated from contour data */
	UE_API TMap<FString, TArray<FVector2D>> GetDrawingSplinesFromContourData(const TObjectPtr<class UMHTechContourState> InContourData);

private:
	/** Initializes keypoints and keypoint curves in the form that rlibv::shapeAnnotation requires to generate curves */
	void InitializeMHTechShapeAnnotation(const TObjectPtr<class UMHTechContourState> InContourData);

	class FImpl;
	TPimplPtr<FImpl> Impl;
};

#undef UE_API

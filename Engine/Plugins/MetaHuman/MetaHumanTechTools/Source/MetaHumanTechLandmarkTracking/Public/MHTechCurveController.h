// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Framework/DelayedDrag.h"
#include "MHTechContourState.h"
#include "MHTechShapeAnnotationWrapper.h"
#include "UObject/StrongObjectPtr.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

DECLARE_MULTICAST_DELEGATE_OneParam(FOnMHTechCurvesSelectedDelegate, bool bClearPointSelection)

DECLARE_DELEGATE_RetVal(TSet<int32>&, FOnMHTechGetViewportPointSelectionDelegate)

class FMHTechCurveController
{
public:
	UE_API FMHTechCurveController(TObjectPtr<UMHTechContourState> InCurveData, EMHTechCurveDisplayMode InMode = EMHTechCurveDisplayMode::Editing);

	/** Sets up the curve list from config along with default data to be displayed */
	UE_API void InitializeContoursFromConfig(const FFrameTrackingContourData& InDefaultContourData, const FString& InConfigVersion);

	/** Updates the tracking contour data present in config & relevant data to display those curves */
	UE_API void UpdateFromContourData(const FFrameTrackingContourData& InTrackingData, const bool bUpdateVisibility);

	/** Updates individual curves, keeping reduced data of other curves intact */
	UE_API void UpdateIndividualCurves(const FFrameTrackingContourData& InTrackingData);

	/** Removes all contour data, invalidating the initialization from config */
	UE_API void ClearContourData();

	/** Moves selected points by a provided offset */
	UE_API void OffsetSelectedPoints(const TSet<int32>& InSelectedPoints, const FVector2D& InOffset);

	/** Moves a single point to a mouse cursor in image space */
	UE_API void MoveSelectedPoint(const FVector2D& InNewPosition, const int32 InPointId);

	/** Update the original dense points data to represent the modified curve */
	UE_API void UpdateDensePointsAfterDragging(const TSet<int32>& InDraggedIds);

	/** Updates the selection of contour data & emits the signal for relevant updates */
	UE_API void SetCurveSelection(const TSet<FString>& InSelectedCurves, bool bClearPointSelection);

	/** Updates the selection of contour data based of individually selected points */
	UE_API void ResolveCurveSelectionFromSelectedPoints(const TSet<int32>& InSelectedPoints);

	/** Triggers relevant updates to draw data after the undo operation */
	UE_API void HandleUndoOperation();

	/** Clears generated curve draw caches while preserving tracking data, editable control vertices and configuration. */
	UE_API void ClearDrawData();

	/** Resolves end point selection when these points belong to multiple curves */
	UE_API void ResolvePointSelectionOnCurveVisibilityChanged(const TArray<FString>& InCurveNames, bool bInSingleCurve, bool bInIsHiding);

	/** Checks if the curve is selected or active */
	UE_API TPair<bool, bool> GetCurveSelectedAndActiveStatus(const FString& InCurve);

	UE_API void GenerateCurvesFromControlVertices();
	UE_API void GenerateDrawDataForDensePoints();

	/** Scoped operation for adding or removing the key */
	UE_API bool AddRemoveKey(const FVector2D& InPointPosition, const FString& InCurveName, bool bInAdd);

	UE_API TArray<FString> GetCurveNamesForPointId(const int32 InPointId);
	UE_API TArray<int32> GetPointIdsWithEndPointsForCurve(const FString& InCurveName) const;
	UE_API TMap<FString, TArray<FVector2D>> GetDensePointsForVisibleCurves() const;
	UE_API TMap<FString, TArray<FVector2D>> GetFullSplineDataForVisibleCurves() const;
	UE_API TArray<FMHTechControlVertex> GetAllVisibleControlVertices();

	FSimpleMulticastDelegate& TriggerContourUpdate()
	{
		return UpdateContourDelegate;
	}

	FOnMHTechCurvesSelectedDelegate& GetCurvesSelectedDelegate()
	{
		return OnCurvesSelectedDelegate;
	}

	FOnMHTechGetViewportPointSelectionDelegate& ViewportPointSelectionRetrieverDelegate()
	{
		return OnGetViewportPointSelection;
	}

	const TObjectPtr<UMHTechContourState> GetContourData()
	{
		return ContourData.Get();
	}

private:
	void CreateControlVertices();
	void RecreateControlVertexIds();
	void RecreateCurvesFromReducedData();
	void ClearCurveSelection();
	void GenerateCurveDataPostTrackingDataChange();
	void ModifyViewportEndPointSelectionForCurveVisibility(const FString& InCurveName, const FString& InEndPointName);

	bool CurveIsVisible(const FString& InCurveName) const;
	int32 GetCurveInsertionIndex(const FVector2D& InInsertionPos, const FString& InCurveName);
	float GetDistanceToNearestVertex(const FVector2D& InPosition, const FString& InCurveName, int32& outIndex);

	TArray<FString> GetCurveNamesForEndPoints(const FString& InEndPointName) const;
	TArray<FVector2D> GetPointAtPosition(const FVector2D& InScreenPosition) const;
	TMap<FString, TArray<FVector2D>> GetCurveDisplayDataForEditing() const;
	TMap<FString, TArray<FVector2D>> GetCurveDisplayDataForVisualization() const;
	FMHTechReducedContour GetReducedContourForTrackingContour(const TPair<FString, FTrackingContour>& InContour);

	TStrongObjectPtr<UMHTechContourState> ContourData;
	FMHTechShapeAnnotationWrapper MHTechShapeAnnotationWrapper;

	static constexpr int32 LinesPerCircle = 33;
	static constexpr int32 PointSize = 5;
	static constexpr float CurveAddRemoveThreshold = 2.5f;
	static constexpr float SelectionCaptureRange = 40.0f;

	const EMHTechCurveDisplayMode DisplayMode;
	FSimpleMulticastDelegate UpdateContourDelegate;
	FOnMHTechCurvesSelectedDelegate OnCurvesSelectedDelegate;
	FOnMHTechGetViewportPointSelectionDelegate OnGetViewportPointSelection;
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Components/SplineComponent.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "SplineToolset.generated.h"

/**
 * One point of a spline component.
 */
USTRUCT(BlueprintType)
struct FSplinePointInfo
{
	GENERATED_BODY()

	/** Position of the point in the spline, starting at 0. */
	UPROPERTY()
	int32 Index = 0;

	/** Location relative to the spline component. */
	UPROPERTY(meta = (Spatial))
	FVector LocalLocation = FVector::ZeroVector;

	/** Location in world space. */
	UPROPERTY(meta = (Spatial))
	FVector WorldLocation = FVector::ZeroVector;

	/** Tangent of the curve arriving at the point, relative to the spline component. */
	UPROPERTY(meta = (Spatial))
	FVector ArriveTangent = FVector::ZeroVector;

	/** Tangent of the curve leaving the point, relative to the spline component. */
	UPROPERTY(meta = (Spatial))
	FVector LeaveTangent = FVector::ZeroVector;

	/** How the curve is interpolated through the point. */
	UPROPERTY()
	TEnumAsByte<ESplinePointType::Type> Type = ESplinePointType::Curve;
};

/**
 * Provides tools for reading and editing the points of a spline component. Each edit updates the
 * spline, is recorded as one undo transaction, and marks the spline as overriding its actor's
 * construction script, as editing the spline in the level viewport does.
 */
UCLASS(BlueprintType, MinimalAPI)
class USplineToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns the points of a spline component, in order.
	 * @param Spline The spline component to query.
	 * @return Every point with its location, tangents and type.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SplineToolset")
	static TArray<FSplinePointInfo> GetSplinePoints(USplineComponent* Spline);

	/**
	 * Moves a point of a spline placed in a level. A point whose type computes its tangents
	 * automatically (Curve, CurveClamped) has them recomputed.
	 * @param Spline The spline component to modify.
	 * @param Index The index of the point to move. Raises if it is not a point of the spline.
	 * @param Location The new location of the point.
	 * @param bWorldSpace True means Location is in world space. False means relative to the
	 *        spline component.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SplineToolset")
	static void SetSplinePointLocation(
		USplineComponent* Spline, int32 Index, const FVector& Location, bool bWorldSpace);

	/**
	 * Sets the arrive and leave tangents of a point of a spline placed in a level, and changes the
	 * point's type to CurveCustomTangent so they are kept.
	 * @param Spline The spline component to modify.
	 * @param Index The index of the point. Raises if it is not a point of the spline.
	 * @param ArriveTangent The tangent of the curve arriving at the point.
	 * @param LeaveTangent The tangent of the curve leaving the point.
	 * @param bWorldSpace True means the tangents are in world space. False means relative to the
	 *        spline component.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SplineToolset")
	static void SetSplinePointTangents(
		USplineComponent* Spline, int32 Index, const FVector& ArriveTangent,
		const FVector& LeaveTangent, bool bWorldSpace);

	/**
	 * Sets how the curve of a spline placed in a level is interpolated through a point.
	 * @param Spline The spline component to modify.
	 * @param Index The index of the point. Raises if it is not a point of the spline.
	 * @param Type The new point type.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SplineToolset")
	static void SetSplinePointType(
		USplineComponent* Spline, int32 Index, TEnumAsByte<ESplinePointType::Type> Type);

	/**
	 * Inserts a point into a spline placed in a level. The new point has the Curve type, so its
	 * tangents are computed from its neighbors.
	 * @param Spline The spline component to modify.
	 * @param Index The index the new point takes. The point at that index and those after it move
	 *        up by one. Equal to the point count to append. Raises if it is negative or larger.
	 * @param Location The location of the new point.
	 * @param bWorldSpace True means Location is in world space. False means relative to the
	 *        spline component.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SplineToolset")
	static void AddSplinePoint(
		USplineComponent* Spline, int32 Index, const FVector& Location, bool bWorldSpace);

	/**
	 * Removes a point from a spline placed in a level. Raises instead of removing the only point.
	 * @param Spline The spline component to modify.
	 * @param Index The index of the point to remove. Raises if it is not a point of the spline.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SplineToolset")
	static void RemoveSplinePoint(USplineComponent* Spline, int32 Index);

private:
	/**
	 * Returns whether Spline's points may be edited, raising if not: it must be a component
	 * placed in a writable level, not a template, not in an editor preview scene, and not have
	 * points generated by its construction script.
	 */
	static bool RequireEditableSpline(USplineComponent* Spline);

	/** Returns whether Index names a point of Spline, raising if not. */
	static bool RequirePointIndex(const USplineComponent* Spline, int32 Index);

	/**
	 * Runs Edit on Spline inside an undo transaction titled Description, then updates the spline
	 * and notifies the editor the way the spline visualizer does after an edit.
	 */
	static void EditSpline(
		USplineComponent* Spline, const FText& Description, TFunctionRef<void()> Edit);
};

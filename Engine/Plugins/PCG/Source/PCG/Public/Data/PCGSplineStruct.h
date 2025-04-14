// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Metadata/PCGMetadataCommon.h"

#include "CoreMinimal.h"
#include "Components/SplineComponent.h"

#include "PCGSplineStruct.generated.h"

UENUM()
enum class EPCGSplineStructProperties : uint8
{
	Position         UMETA(Tooltip = "Location component of the control point's transform in world coordinates."),
	Rotation         UMETA(Tooltip = "Rotation component of the control point's transform in world coordinates."),
	Scale            UMETA(Tooltip = "Scale component of the control point's transform in world coordinates."),
	Transform        UMETA(Tooltip = "Control point's world transform."),
	ArriveTangent    UMETA(Tooltip = "Arrive Tangent at the control point."),
	LeaveTangent     UMETA(Tooltip = "Leave Tangent at the control point."),
	InterpType       UMETA(Tooltip = "Type of interpolation at the control point for position (same as set on the spline control point). Underlying enum: ESplinePointType."),
	LocalPosition    UMETA(Tooltip = "Location component of the control point's transform."),
	LocalRotation    UMETA(Tooltip = "Rotation component of the control point's transform."),
	LocalScale       UMETA(Tooltip = "Scale component of the control point's transform."),
	LocalTransform   UMETA(Tooltip = "Control point's transform."),
};

UENUM()
enum class EPCGSplineDataProperties : uint8
{
	SplineTransform	 UMETA(Tooltip = "Transform of the spline.", PCG_MetadataDomain="Data"),
	IsClosed		 UMETA(Tooltip = "If the spline is closed.", PCG_MetadataDomain="Data")
};

enum class EPCGControlPointsAccessorTarget
{
	Location,
	Rotation,
	Scale,
	Transform
};

/** Subset of the Spline Component API in a standalone struct */
USTRUCT()
struct PCG_API FPCGSplineStruct
{
	GENERATED_BODY()

	void Initialize(const USplineComponent* InSplineComponent);
	void Initialize(const TArray<FSplinePoint>& InSplinePoints, bool bIsClosedLoop, const FTransform& InTransform, TArray<PCGMetadataEntryKey> InOptionalEntryKeys = {});
	void ApplyTo(USplineComponent* InSplineComponent) const;

	FTransform GetTransform() const { return Transform; }

	// Spline-related methods
	void AddPoint(const FSplinePoint& InSplinePoint, bool bUpdateSpline); 
	void AddPoints(const TArray<FSplinePoint>& InSplinePoints, bool bUpdateSpline);
	void UpdateSpline();

	int GetNumberOfSplineSegments() const;
	int GetNumberOfPoints() const;
	bool IsClosedLoop() const { return bClosedLoop; }
	FVector::FReal GetSplineLength() const;
	FBox GetBounds() const;

	const FInterpCurveVector& GetSplinePointsScale() const;
	const FInterpCurveQuat& GetSplinePointsRotation() const;
	const FInterpCurveVector& GetSplinePointsPosition() const;
	const FInterpCurveFloat& GetSplineRepramTable() const;

	FVector GetRightVectorAtSplineInputKey(float InKey, ESplineCoordinateSpace::Type CoordinateSpace) const;
	FTransform GetTransformAtSplineInputKey(float InKey, ESplineCoordinateSpace::Type CoordinateSpace, bool bUseScale = false) const;
	FVector GetLocationAtSplineInputKey(float InKey, ESplineCoordinateSpace::Type CoordinateSpace) const;
	FQuat GetQuaternionAtSplineInputKey(float InKey, ESplineCoordinateSpace::Type CoordinateSpace) const;
	FVector GetScaleAtSplineInputKey(float InKey) const;

	FVector::FReal GetDistanceAlongSplineAtSplinePoint(int32 PointIndex) const;
	FVector GetLocationAtDistanceAlongSpline(FVector::FReal Distance, ESplineCoordinateSpace::Type CoordinateSpace) const;
	FTransform GetTransformAtDistanceAlongSpline(FVector::FReal Distance, ESplineCoordinateSpace::Type CoordinateSpace, bool bUseScale = false) const;

	/** Given a threshold, returns a list of vertices along the spline segment that, treated as a list of segments (polyline), matches the spline shape. Taken from USplineComponent. */
	bool ConvertSplineSegmentToPolyLine(int32 SplinePointStartIndex, ESplineCoordinateSpace::Type CoordinateSpace, const float MaxSquareDistanceFromSpline, TArray<FVector>& OutPoints) const;

	/** Given a threshold, returns a list of vertices along the spline that, treated as a list of segments (polyline), matches the spline shape. Taken from USplineComponent. */
	bool ConvertSplineToPolyLine(ESplineCoordinateSpace::Type CoordinateSpace, const float MaxSquareDistanceFromSpline, TArray<FVector>& OutPoints) const;
	
	float FindInputKeyClosestToWorldLocation(const FVector& WorldLocation) const;

	/** Return the index of the segment for a given InputKey, and the input key at the segment start.
	 * It's for future-proof-ness as even if there is no guarantee a segment start is at an integer input key, right now it is not well supported.
	 * If the input key is invalid, returns {INDEX_NONE, 0}.
	 */
	TTuple<int, float> GetSegmentStartIndexAndKeyAtInputKey(float InKey) const;

	/** Return the input key at segment start for the given segment. Takes into account if the spline is closed. */
	float GetInputKeyAtSegmentStart(int InSegmentIndex) const;

	/** To be called at any moment we want to access individual metadata, like with accessors. Does nothing if it was already allocated. */
	void AllocateMetadataEntries();
	TConstArrayView<PCGMetadataEntryKey> GetConstControlPointsEntryKeys() const { return ControlPointsEntryKeys; }
	TArrayView<PCGMetadataEntryKey> GetMutableControlPointsEntryKeys() { return ControlPointsEntryKeys; }
	
	// Replaces the component transform
	UPROPERTY()
	FTransform Transform = FTransform::Identity;

	UPROPERTY()
	FVector DefaultUpVector = FVector::UpVector;

	UPROPERTY()
	int32 ReparamStepsPerSegment = 10;

	UPROPERTY()
	bool bClosedLoop = false;

	UPROPERTY()
	FBoxSphereBounds LocalBounds = FBoxSphereBounds(EForceInit::ForceInit);

	UPROPERTY()
	FBoxSphereBounds Bounds = FBoxSphereBounds(EForceInit::ForceInit);

protected:
	UPROPERTY()
	FSplineCurves SplineCurves;
	
	UPROPERTY()
	TArray<int64> ControlPointsEntryKeys; // Needs to be int64 for UHT, but it is a PCGMetadataEntryKey

private:
	// Internal helper function called by ConvertSplineSegmentToPolyLine -- assumes the input is within a half-segment, so testing the distance to midpoint will be an accurate guide to subdivision. Taken from USplineComponent.
	bool DivideSplineIntoPolylineRecursiveWithDistancesHelper(float StartDistanceAlongSpline, float EndDistanceAlongSpline, ESplineCoordinateSpace::Type CoordinateSpace, const float MaxSquareDistanceFromSpline, TArray<FVector>& OutPoints, TArray<double>& OutDistancesAlongSpline) const;

	// Spline accessors need to access the Spline Curves, so make it friend.
	template <typename T, EPCGControlPointsAccessorTarget Target, bool bWorldCoordinates>
	friend class FPCGControlPointsAccessor;
};
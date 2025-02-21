// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Math/InterpCurve.h"

#include "Spline.generated.h"

struct FSplinePoint;
struct FSplineCurves;

/**
 * A general purpose, reflected spline.
 * The implementation can be configured at runtime.
 */
USTRUCT()
struct FSpline
{
	GENERATED_BODY()
	
	ENGINE_API FSpline();
	ENGINE_API FSpline(const FSpline& Other);
	ENGINE_API FSpline& operator=(const FSpline& Other);
	ENGINE_API ~FSpline();
	ENGINE_API static FSpline FromSplineCurves(const FSplineCurves& InSpline);
	
	/* Control Point Index Interface */
	
	/** Adds point by parameter. The new point is inserted after all points with parameter values less than OR EQUAL to the new point's parameter.
	 * Nick would like to change this behavior in the future. See UE-250236. */
	ENGINE_API void AddPoint(const FSplinePoint& InPoint);
	/** Adds point by index. Provided parameter is ignored. The new point is inserted before all points with parameter values greater than the new point's parameter. */
	ENGINE_API void AddPointAtIndex(const FSplinePoint& InPoint, int32 Index);
	ENGINE_API FSplinePoint GetPoint(const int32 Index) const;
	ENGINE_API void RemovePoint(const int32 Index);
	
	ENGINE_API void SetLocation(int32 PointIndex, const FVector& InLocation);
	ENGINE_API FVector GetLocation(const int32 Index) const;
	
	ENGINE_API void SetInTangent(const int32 Index, const FVector& InTangent);
	ENGINE_API FVector GetInTangent(const int32 Index) const;
	
	ENGINE_API void SetOutTangent(const int32 Index, const FVector& OutTangent);
	ENGINE_API FVector GetOutTangent(const int32 Index) const;

	ENGINE_API void SetRotation(int32 PointIndex, const FQuat& InRotation);
	ENGINE_API FQuat GetRotation(const int32 Index) const;
	
	ENGINE_API void SetScale(int32 PointIndex, const FVector& InScale);
	ENGINE_API FVector GetScale(const int32 Index) const;
	
	ENGINE_API void SetSplinePointType(int32 PointIndex, EInterpCurveMode Type);
	ENGINE_API EInterpCurveMode GetSplinePointType(int32 PointIndex) const;

	ENGINE_API float GetSplinePointParameter(int32 PointIndex) const;
	
	/* Parameter Interface */

	ENGINE_API FVector Evaluate(float Param) const;
	ENGINE_API FVector EvaluateDerivative(float Param) const;
	ENGINE_API FQuat EvaluateRotation(float Param) const;
	ENGINE_API FVector EvaluateScale(float Param) const;
	template<typename T>
	T EvaluateAttribute(float Param, FName AttributeName) const
	{
		return T();
	}

	ENGINE_API float FindNearest(const FVector& InLocation) const;
	ENGINE_API float FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex) const;
	
	/* Misc Interface */
	
	bool operator==(const FSpline& Other) const
	{
		if (CurrentImplementation == Other.CurrentImplementation)
		{
			if (LegacyData && Other.LegacyData)
			{
				return *LegacyData == *Other.LegacyData;
			}

			// if (NewData && Other.NewData)
			// {
			// 	return *NewData == *Other.NewData;
			// }
		}

		return false;
	}
	
	bool operator!=(const FSpline& Other) const
	{
		return !(*this == Other);
	}
	
	friend ENGINE_API FArchive& operator<<(FArchive& Ar, FSpline& Spline)
	{
		Spline.Serialize(Ar);
		return Ar;
	}
	bool Serialize(FArchive& Ar);

	uint32 GetVersion() const { return Version; }
	
	/**
	 * These functions will potentially be slow when not using the legacy spline.
	 * This is because we will be forced to cache the underlying spline into
	 * a data structure that allows us to return a const ref.
	 */
	ENGINE_API const FInterpCurveVector& GetSplinePointsPosition() const;
	ENGINE_API const FInterpCurveQuat& GetSplinePointsRotation() const;
	ENGINE_API const FInterpCurveVector& GetSplinePointsScale() const;
	ENGINE_API const FInterpCurveFloat& GetSplineReparamTable() const;		// I may actually implement reparameterization with this interp curve for both spline backends.

	/** Returns the length of the specified spline segment up to the parametric value given */
	ENGINE_API float GetSegmentLength(const int32 Index, const float Param, bool bClosedLoop = false, const FVector& Scale3D = FVector(1.0f)) const;

	/** Returns total length along this spline */
	ENGINE_API float GetSplineLength() const;
	
	/** Returns the total number of control points on this spline. */
	ENGINE_API int32 GetNumControlPoints() const;
	
	/** Reset the spline to an empty spline. */
	ENGINE_API void Reset();
	
	/** Reset the rotation attribute channel to default values. */
	ENGINE_API void ResetRotation();
	
	/** Reset the scale attribute channel to default values. */
	ENGINE_API void ResetScale();
	
	/** Reset the spline to the default spline (2 points). */
	ENGINE_API void ResetToDefault();

	struct ENGINE_API FUpdateSplineParams
	{
		bool bClosedLoop = false;
		bool bStationaryEndpoints = false;
		int32 ReparamStepsPerSegment = 10;
		bool bLoopPositionOverride = false;
		float LoopPosition = 0.0f;
		const FVector Scale3D = FVector(1.0f);
	};
	
	/** Update the spline's internal data according to the passed-in params. */
	ENGINE_API void UpdateSpline(const FUpdateSplineParams& InParams);

private:
	
	class FLegacySpline
	{
		FInterpCurveVector PositionCurve;
		FInterpCurveQuat RotationCurve;
		FInterpCurveVector ScaleCurve;
		FInterpCurveFloat ReparamTable;
		
	public:

		ENGINE_API FLegacySpline();
		static FLegacySpline FromSplineCurves(const FSplineCurves& InSpline);
		
		/* Control Point Index Interface */

		void AddPoint(const FSplinePoint& InPoint);
		void AddPointAtIndex(const FSplinePoint& InPoint, int32 Index);
		FSplinePoint GetPoint(const int32 Index) const;
		void RemovePoint(int32 Index);
		
		void SetLocation(int32 PointIndex, const FVector& InLocation);
		FVector GetLocation(const int32 Index) const;
		
		void SetInTangent(const int32 Index, const FVector& InTangent);
		FVector GetInTangent(const int32 Index) const;
		
		void SetOutTangent(const int32 Index, const FVector& OutTangent);
		FVector GetOutTangent(const int32 Index) const;

		void SetRotation(int32 PointIndex, const FQuat& InRotation);
		FQuat GetRotation(const int32 Index) const;
		
		void SetScale(int32 PointIndex, const FVector& InScale);
		FVector GetScale(const int32 Index) const;
		
		void SetSplinePointType(int32 PointIndex, EInterpCurveMode Type);
		EInterpCurveMode GetSplinePointType(int32 PointIndex) const;

		float GetSplinePointParameter(int32 PointIndex) const;
		
		/* Parameter Interface */

		FVector Evaluate(float Param) const;
		FVector EvaluateDerivative(float Param) const;
		FQuat EvaluateRotation(float Param) const;
		FVector EvaluateScale(float Param) const;
		float FindNearest(const FVector& InLocation) const;
		float FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex) const;
		
		/* Misc Interface */
		
		bool operator==(const FLegacySpline& Other) const
		{
			return PositionCurve == Other.PositionCurve && RotationCurve == Other.RotationCurve && ScaleCurve == Other.ScaleCurve;
		}

		bool operator!=(const FLegacySpline& Other) const
		{
			return !(*this == Other);
		}
		
		friend ENGINE_API FArchive& operator<<(FArchive& Ar, FLegacySpline& Spline)
		{
			Spline.Serialize(Ar);
			return Ar;
		}
		bool Serialize(FArchive& Ar);
		
		FInterpCurveVector& GetSplinePointsPosition() { return PositionCurve; }
		const FInterpCurveVector& GetSplinePointsPosition() const { return PositionCurve; }
		FInterpCurveQuat& GetSplinePointsRotation() { return RotationCurve; }
		const FInterpCurveQuat& GetSplinePointsRotation() const { return RotationCurve; }
		FInterpCurveVector& GetSplinePointsScale() { return ScaleCurve; }
		const FInterpCurveVector& GetSplinePointsScale() const { return ScaleCurve; }
		FInterpCurveFloat& GetSplineReparamTable() { return ReparamTable; }
		const FInterpCurveFloat& GetSplineReparamTable() const { return ReparamTable; }

		/** Returns the length of the specified spline segment up to the parametric value given */
		float GetSegmentLength(const int32 Index, const float Param, bool bClosedLoop = false, const FVector& Scale3D = FVector(1.0f)) const;

		/** Returns total length along this spline */
		float GetSplineLength() const;
		
		/** Returns the total number of control points on this spline. */
		int32 GetNumControlPoints() const;
		
		/** Reset the spline to an empty spline. */
		void Reset();
		
		/** Reset the rotation attribute channel to default values. */
		void ResetRotation();
		
		/** Reset the scale attribute channel to default values. */
		void ResetScale();
		
		/** Reset the spline to the default spline (2 points). */
		void ResetToDefault();
		
		/** Update the spline's internal data according to the passed-in params. */
		void UpdateSpline(const FUpdateSplineParams& InParams);
	};
	
	static inline const FLegacySpline DummySpline;
	
	// Used for upgrade logic in spline component.
	// Not ideal, but allows us to automatically populate the proxy
	// at serialize time when we might otherwise not be able to.
	friend class USplineComponent;
#if WITH_EDITOR
	uint8 PreviousImplementation;
#endif
	uint8 CurrentImplementation;
	
	uint32 Version;
	
	struct {										// Invalid when CurrentImplementation is 0 or 3.
		TSharedPtr<FLegacySpline> LegacyData;		// Valid when CurrentImplementation is 1.
		//TSharedPtr<FHermiteSpline> NewData;		// Valid when CurrentImplementation is 2.
	};
	
	bool IsEnabled() const { return CurrentImplementation != 0; }
	bool IsLegacy() const { return CurrentImplementation == 1; }
	bool IsNew() const { return CurrentImplementation == 2; }

#if WITH_EDITOR
	bool WasEnabled() const { return PreviousImplementation != 0; }
	bool WasLegacy() const { return PreviousImplementation == 1; }
	bool WasNew() const { return PreviousImplementation == 2; }

	/** Called when the implementation is changed at editor time due to a console command. */
	void OnSplineImplementationChanged();
	FDelegateHandle OnSplineImplementationChangedHandle;
#endif
};

template<>
struct TStructOpsTypeTraits<FSpline> : public TStructOpsTypeTraitsBase2<FSpline>
{
	enum
	{
		WithSerializer				= true, // Enables the use of a custom Serialize method.
		WithIdenticalViaEquality	= true, // Enables the use of a custom equality operator.

		// todo: need to implement for copy/paste and duplicate.
		//WithExportTextItem			= true, // Enables the use of a custom ExportTextItem method.
		//WithImportTextItem			= true, // Enables the use of a custom ImportTextItem method.
	};
};
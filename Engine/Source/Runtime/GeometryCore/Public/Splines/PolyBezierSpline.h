// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "BSpline.h"
#include "Misc/ScopeExit.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{

namespace Private
{
	GEOMETRYCORE_API bool UseFindNearestUseSplineCulling();
}

template<typename VALUETYPE> class UE_EXPERIMENTAL(5.7, "New spline APIs are experimental.") TPolyBezierSpline;
	
/* Augments B-Spline interface */
template<typename VALUETYPE>
class TPolyBezierSpline :
	public TBSpline<VALUETYPE, 3>,
	private TSelfRegisteringSpline<TPolyBezierSpline<VALUETYPE>, VALUETYPE>
{
public:
	using Base = TBSpline<VALUETYPE, 3>;
	using Base::Degree;
	typedef typename Base::ValueType ValueType;
	using FWindow = typename Base::FWindow;
	using FWindowStore = typename Base::FWindowStore;
	using FFindWindowOverride = void(*)(FWindow& /*InOut*/,
										int32 /*SegmentIndex*/,
										const FInterval1f& /*SegmentRange*/,
										FWindowStore& /*Scratch*/);
	
	// Generate compile-time type ID for PolyBezier
	DECLARE_SPLINE_TYPE_ID(
		TEXT("PolyBezier"),
		*TSplineValueTypeTraits<VALUETYPE>::Name
	);
	
    TPolyBezierSpline() = default;
    virtual ~TPolyBezierSpline() override = default;
	
	TPolyBezierSpline(
		const ValueType& P0, 
		const ValueType& P1, 
		const ValueType& P2, 
		const ValueType& P3,
		EParameterizationPolicy Parameterization = EParameterizationPolicy::Uniform)
	: Base()
	{
		// Add the initial segment
		AddBezierSegmentInternal( 0, P0, P1, P2, P3, Parameterization);
		TPolyBezierSpline<VALUETYPE>::Reparameterize(Parameterization);
	}

    /**
	 * Factory method to create an empty spline with a default segment 
	 */
	static TPolyBezierSpline CreateDefault()
	{
		// Create a minimal valid default segment for serialization
		ValueType P0(0, 0, 0);
		ValueType P1(0.33f, 0, 0);
		ValueType P2(0.66f, 0, 0);
		ValueType P3(1, 0, 0);
		
		return TPolyBezierSpline(P0, P1, P2, P3, EParameterizationPolicy::Uniform);
	}

	// Static factory methods for common shapes    
    // Create a straight line between two points
    static TPolyBezierSpline<ValueType> CreateLine(
        const ValueType& Start, 
        const ValueType& End)
    {
        // Calculate control points for a straight line
        // For a straight line, the control points should be evenly spaced
        ValueType P0 = Start;
        ValueType P3 = End;
        ValueType Direction = (End - Start);
        ValueType P1 = Start + Direction * 0.33f;
        ValueType P2 = Start + Direction * 0.66f;
        
        TPolyBezierSpline<ValueType> Result(P0, P1, P2, P3);
        Result.Reparameterize(EParameterizationPolicy::Uniform);
        return Result;
    }
    
    // Create a circular arc with given center, radius, and angle range
    static TPolyBezierSpline<ValueType> CreateCircleArc(
        const ValueType& Center,
        float Radius,
        float StartAngle,
        float EndAngle,
        int32 NumSegments = 4)
    {
           // Ensure angles are in the right order
           if (EndAngle < StartAngle)
           {
               float Temp = StartAngle;
               StartAngle = EndAngle;
               EndAngle = Temp;
           }
           
           // Ensure reasonable segment count
           NumSegments = FMath::Max(1, NumSegments);
           
           // Calculate angle per segment
           float AngleSpan = EndAngle - StartAngle;
           float AnglePerSegment = AngleSpan / static_cast<float>(NumSegments);
           
           // For large angles per segment, increase segment count for better approximation
           if (AnglePerSegment > UE_PI/4)
           {
               NumSegments = FMath::CeilToInt(AngleSpan / (UE_PI/4));
               AnglePerSegment = AngleSpan / static_cast<float>(NumSegments);
           }
           
           // Pre-compute all points along the arc for exact positioning
           TArray<ValueType> Points;
           Points.SetNum(NumSegments + 1);
           
           for (int32 i = 0; i <= NumSegments; i++)
           {
               float Angle = StartAngle + (static_cast<float>(i) * AnglePerSegment);
               Points[i] = Center + ValueType(
                   Radius * FMath::Cos(Angle),
                   Radius * FMath::Sin(Angle),
                   0);
           }
           
           // Calculate first segment with precise tangents
           ValueType P0 = Points[0];
           ValueType P3 = Points[1];
           
           // Get normalized direction vectors from center to points
           ValueType Dir0 = Math::GetSafeNormal(P0 - Center);
           ValueType Dir3 = Math::GetSafeNormal(P3 - Center);
           
           // Calculate perpendicular vectors (normalized)
           ValueType Perp0 = ValueType(-Dir0.Y, Dir0.X, 0);
           ValueType Perp3 = ValueType(-Dir3.Y, Dir3.X, 0);
           
           // Calculate precise tangent scale
           float TangentScale = Radius * (4.0f / 3.0f) * 
                                    FMath::Tan(AnglePerSegment / 4.0f);
           
           // Create control points with exact perpendicular tangents
           ValueType P1 = P0 + Perp0 * TangentScale;
           ValueType P2 = P3 - Perp3 * TangentScale;
           
           // Create spline with first segment
           TPolyBezierSpline<ValueType> Result(P0, P1, P2, P3);
           
           // Add remaining segments with carefully calculated control points
           for (int32 i = 1; i < NumSegments; i++)
           {
               P0 = Points[i];
               P3 = Points[i+1];
               
               // Calculate exact perpendicular vectors for this segment
               Dir0 = Math::GetSafeNormal(P0 - Center);
               Dir3 = Math::GetSafeNormal(P3 - Center);
               Perp0 = ValueType(-Dir0.Y, Dir0.X, 0);
               Perp3 = ValueType(-Dir3.Y, Dir3.X, 0);
               
               // Create control points with exact perpendicular tangents
               P1 = P0 + Perp0 * TangentScale;
               P2 = P3 - Perp3 * TangentScale;
               
               Result.AppendBezierSegment(P1, P2, P3);
           }
           
           return Result;
    }
    
    // Create a complete circle
    static TPolyBezierSpline<ValueType> CreateCircle(
        const ValueType& Center,
        float Radius,
        int32 NumSegments = 4)
    {
		// Ensure reasonable segment count
		NumSegments = FMath::Max(4, NumSegments);
    
		// Create a full circle arc (0 to 2π)
		TPolyBezierSpline<ValueType> Result = 
			CreateCircleArc(Center, Radius, 0.0f, 2.0f * UE_PI, NumSegments);
    
		// Set as closed loop
		Result.SetClosedLoop(true);
		// Apply consistent parameterization
		Result.Reparameterize(EParameterizationPolicy::Centripetal);
		return Result;
    }
    
    // Create an ellipse with X and Y radii
    static TPolyBezierSpline<ValueType> CreateEllipse(
        const ValueType& Center,
        float RadiusX,
        float RadiusY,
        int32 NumSegments = 4)
    {
        // Ensure at least 4 segments for good quality
	    if (NumSegments < 4) NumSegments = 4;
	    
	    // Calculate angle per segment
	    const float AnglePerSegment = 2.0f * UE_PI / static_cast<float>(NumSegments);
	    
	    // Start with first point at angle 0
	    float CurrentAngle = 0.0f;
	    ValueType P0 = Center + ValueType(RadiusX * FMath::Cos(CurrentAngle), 
	                                      RadiusY * FMath::Sin(CurrentAngle), 0);
	    
	    // Calculate next point
	    CurrentAngle += AnglePerSegment;
	    ValueType P3 = Center + ValueType(RadiusX * FMath::Cos(CurrentAngle), 
	                                      RadiusY * FMath::Sin(CurrentAngle), 0);
	    
	    // Calculate correct tangent scale for this angle
	    const float TangentScale = (4.0f/3.0f) * FMath::Tan(AnglePerSegment / 4.0f);
	    
	    // Calculate tangent vectors (scaled appropriately for ellipse)
	    ValueType Tangent0 = ValueType(-RadiusX * FMath::Sin(0.0f), 
	                                  RadiusY * FMath::Cos(0.0f), 0) * TangentScale;
	    ValueType Tangent3 = ValueType(-RadiusX * FMath::Sin(CurrentAngle), 
	                                  RadiusY * FMath::Cos(CurrentAngle), 0) * TangentScale;
	    
	    ValueType P1 = P0 + Tangent0;
	    ValueType P2 = P3 - Tangent3;
	    
	    // Create the spline with the first segment
	    TPolyBezierSpline<ValueType> Result(P0, P1, P2, P3);
	    
	    // Add remaining segments
	    for (int32 i = 1; i < NumSegments; ++i)
	    {
	        P0 = P3; // Start from previous endpoint
	        Tangent0 = Tangent3; // Reuse previous tangent
	        
	        // Calculate next endpoint
	        CurrentAngle += AnglePerSegment;
	        P3 = Center + ValueType(RadiusX * FMath::Cos(CurrentAngle), 
	                               RadiusY * FMath::Sin(CurrentAngle), 0);
	        
	        // Calculate tangent at next point
	        Tangent3 = ValueType(-RadiusX * FMath::Sin(CurrentAngle), 
	                            RadiusY * FMath::Cos(CurrentAngle), 0) * TangentScale;
	        
	        // Calculate control points
	        P1 = P0 + Tangent0;
	        P2 = P3 - Tangent3;
	        
	        // Add the segment
	        Result.AppendBezierSegment(P1, P2, P3);
	    }
	    
	    // Set as closed loop
	    Result.SetClosedLoop(true);
	            
        // Apply consistent parameterization
        Result.Reparameterize(EParameterizationPolicy::Centripetal);
        
        return Result;
    }
	
	virtual bool Serialize(FArchive& Ar) override
	{
		Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

		if (!Base::Serialize(Ar))
		{
			return false;
		}

		if (Ar.IsLoading())
		{
			if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::PolyBezierSplineAnchorTripleLayout)
			{
				// At this point Values contains the legacy 4-point-per-seg layout.
				// Convert it in-place to the new anchor triple layout.
				MigrateLegacyBezierLayout();
			}
		}

		return true;
	}

	// ISplineInterface Implementation
	virtual void Clear() override { Base::Clear(); }
	virtual TUniquePtr<ISplineInterface> Clone() const override
    {
        TUniquePtr<TPolyBezierSpline> Clone = MakeUnique<TPolyBezierSpline>();
        
        // Copy base class members
        Clone->Values = this->Values;
        Clone->PairKnots = this->PairKnots;
        Clone->bIsClosedLoop = this->bIsClosedLoop;
        
        // Copy infinity modes
        Clone->PreInfinityMode = this->PreInfinityMode;
        Clone->PostInfinityMode = this->PostInfinityMode;
        
        return Clone;
    }
	
    float FindNearestOnSegment(const ValueType& Point, int32 SegmentIndex, float& OutSquaredDistance) const
    {
    	if (!IsValidSegmentIndex(SegmentIndex))
    	{
    		OutSquaredDistance = TNumericLimits<float>::Max();
    		return 0.0f;
    	}


		// Get Bezier control points for this segment
		TStaticArray<ValueType, 4> Coeffs = {};

		const ValueType* P0Ptr = nullptr;
		const ValueType* P1Ptr = nullptr;
		const ValueType* P2Ptr = nullptr;
		const ValueType* P3Ptr = nullptr;

		if (!IsClosingSegment(SegmentIndex))
		{
			P0Ptr = &Base::GetValue(P0Idx(SegmentIndex)); // A_s
			P1Ptr = &Base::GetValue(P1Idx(SegmentIndex)); // Out_s
			P2Ptr = &Base::GetValue(P2Idx(SegmentIndex)); // In_{s+1}
			P3Ptr = &Base::GetValue(P3Idx(SegmentIndex)); // A_{s+1}
		}
		else
		{
			const int32 NumAnchors = GetNumAnchorPoints();

			// Closing segment: A_last → A_0
			P0Ptr = &Base::GetValue(Close_P0Idx(NumAnchors)); // A_last
			P1Ptr = &Base::GetValue(Close_P1Idx(NumAnchors)); // Out_last
			P2Ptr = &Base::GetValue(Close_P2Idx());           // In_0
			P3Ptr = &Base::GetValue(Close_P3Idx());           // A_0
		}

		const ValueType& P0 = *P0Ptr;
		const ValueType& P1 = *P1Ptr;
		const ValueType& P2 = *P2Ptr;
		const ValueType& P3 = *P3Ptr;

    	// Setup coefficients in standard Bezier polynomial form relative to test point
    	Coeffs[0] = P0 - Point;                    // constant term
    	Coeffs[1] = (P1 - P0) * 3;                 // linear coefficient
    	Coeffs[2] = (P2 - P1*2 + P0) * 3;          // quadratic coefficient  
    	Coeffs[3] = P3 - P2*3 + P1*3 - P0;         // cubic coefficient

    	const float LocalT = Math::FindNearestPoint_Cubic(MakeArrayView(Coeffs), 0.0f, 1.0f, OutSquaredDistance);
    	return MapLocalSegmentParameterToGlobal(SegmentIndex, LocalT);
    }

	float PointDistanceSqToSegmentBBox(const ValueType &Point, int32 SegmentIndex) const
	{
		// Decide whether this is the synthetic closing segment

		// Get the control points
		const ValueType* P0Ptr = nullptr;
		const ValueType* P1Ptr = nullptr;
		const ValueType* P2Ptr = nullptr;
		const ValueType* P3Ptr = nullptr;

		if (!IsClosingSegment(SegmentIndex))
		{
			P0Ptr = &Base::GetValue(P0Idx(SegmentIndex));
			P1Ptr = &Base::GetValue(P1Idx(SegmentIndex));
			P2Ptr = &Base::GetValue(P2Idx(SegmentIndex));
			P3Ptr = &Base::GetValue(P3Idx(SegmentIndex));
		}
		else
		{
			const int32 NumAnchors = GetNumAnchorPoints();

			P0Ptr = &Base::GetValue(Close_P0Idx(NumAnchors)); // A_last
			P1Ptr = &Base::GetValue(Close_P1Idx(NumAnchors)); // Out_last
			P2Ptr = &Base::GetValue(Close_P2Idx());           // In_0
			P3Ptr = &Base::GetValue(Close_P3Idx());           // A_0
		}

		const ValueType& P0 = *P0Ptr;
		const ValueType& P1 = *P1Ptr;
		const ValueType& P2 = *P2Ptr;
		const ValueType& P3 = *P3Ptr;

		//	For cubics, convex hull is defined by control points, so use them to compute BBox. 
		ValueType BBoxMin = P0.ComponentMin(P1);
		ValueType BBoxMax = P0.ComponentMax(P1);

		BBoxMin = BBoxMin.ComponentMin(P2);
		BBoxMax = BBoxMax.ComponentMax(P2);

		BBoxMin = BBoxMin.ComponentMin(P3);
		BBoxMax = BBoxMax.ComponentMax(P3);

		// Get point on Bbox nearest to input point and compute distance sq
		ValueType PtOnBox = BBoxMin.ComponentMax(BBoxMax.ComponentMin(Point));
		return float(Math::SizeSquared(PtOnBox - Point));
	}

	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
	{
    	const int32 NumSegments = GetNumberOfSegments();
		float BestDistSq;
		float BestParam = FindNearestOnSegment(Point, 0, BestDistSq);
		
		float SegmentDistSq;
		if (Private::UseFindNearestUseSplineCulling())
		{
			for (int32 i = 1; i < NumSegments; ++i)
			{
				// For cubic spline: compute AABB and distance to point. 
				//	If distance > best result distance then reject segment. Saves a lot of computation (see FindNearestOnSegment)
				// 
				if (PointDistanceSqToSegmentBBox(Point, i) >= BestDistSq)
				{
					continue;
				}

				const float SplineParam = FindNearestOnSegment(Point, i, SegmentDistSq);
				if (SegmentDistSq < BestDistSq)
				{
					BestDistSq = SegmentDistSq;
					BestParam = SplineParam;
				}

				if (FMath::IsNearlyZero(BestDistSq))
				{
					break;
				}
			}
		}
		else
		{
			for (int32 i = 1; i < NumSegments; ++i)
			{
				const float SplineParam = FindNearestOnSegment(Point, i, SegmentDistSq);
				if (SegmentDistSq < BestDistSq)
				{
					BestDistSq = SegmentDistSq;
					BestParam = SplineParam;
				}
			}
		}
    	OutSquaredDistance = BestDistSq;
    	
    	return BestParam;
	}

    /** 
     * Evaluate nth derivative at parameter
     * @tparam Order - The derivative order (0 = position, 1 = first derivative, etc.)
     * @param Parameter - Parameter in spline space
     * @return nth derivative vector
     */
    template<int32 Order>
    ValueType EvaluateDerivative(float Parameter) const
    {
		FWindow Window;
		FWindowStore Scratch;
		FindWindow(Parameter, Window, Scratch);
		// If FindWindow fails, it will return an array of nullptr. InterpolateWindow assumes validity of elements.
		if (!Math::FSplineValidation::IsValidWindow<ValueType, Base::WindowSize>(Window) || // Cubic Bezier needs 4 points
				!Math::FSplineValidation::IsValidParameter(Parameter))
		{
			return Math::FSplineValidation::GetDefaultValue<ValueType>();
		}
		
        // Order 0 is just regular evaluation
	    if constexpr (Order == 0)
	    {
	        return InterpolateWindow(Window, Parameter);
	    }
    
    	// Convert global parameter to segment information
    	int32 SegmentIndex;
    	float LocalT;
		if (!MapGlobalParameterToLocalSegment(Parameter, SegmentIndex, LocalT))
		{
			return Math::FSplineValidation::GetDefaultValue<ValueType>();
		}
    	
		const float SegmentScale = GetSegmentParameterRange(SegmentIndex).Length();
	    
		// Compute the derivative with proper scaling
		return Math::TBezierDerivativeCalculator<ValueType, Order>::Compute(
	        Window, LocalT, SegmentScale);
    }

	/**
	 * MANIPULATION METHODS
	 */

	/**
	 * Replaces all control points in the spline with the provided points.
	 * For a cubic Bezier spline, the number of points must be a multiple of 4 (or 4N-1 for open splines).
	 * 
	 * @param Points - Array of new control points
	 * @param ParameterizationPolicy - How to distribute Knots for the new segments
	 * @return True if the points were successfully set
	 */
	bool SetControlPoints(
		const TArray<ValueType>& Points,
		EParameterizationPolicy ParameterizationPolicy)
	{
	   const int32 NumPoints = Points.Num();

	    // We expect Bezier quartets as input: P0,P1,P2,P3 per segment.
	    if (NumPoints < 4 || (NumPoints % 4) != 0)
	    {
	        UE_LOG(LogSpline, Warning,
	            TEXT("SetControlPoints expects 4*k Bezier control points (got %d)."), NumPoints);
	        return false;
	    }

	    // Remember desired closed state, then reset storage.
	    const bool bWasClosed = Base::IsClosedLoop();
	    Clear();

	    const int32 NumSegments = NumPoints / 4;
		
	    // First segment bootstraps two anchors
	    {
	        const ValueType& P0 = Points[0];
	        const ValueType& P1 = Points[1];
	        const ValueType& P2 = Points[2];
	        const ValueType& P3 = Points[3];

	        // A0
	        AppendAnchor(/*In0*/ P0, /*A0*/ P0, /*Out0*/ P1);
	        // A1
	        AppendAnchor(/*In1*/ P2, /*A1*/ P3, /*Out1*/ P3);
	    }

	    // Remaining segments
	    for (int32 s = 1; s < NumSegments; ++s)
	    {
	        const int32 b = 4 * s;
	        const ValueType& P0 = Points[b + 0];
	        const ValueType& P1 = Points[b + 1];
	        const ValueType& P2 = Points[b + 2];
	        const ValueType& P3 = Points[b + 3];

	        // Optionally warn if P0 doesn't match previous A (only a sanity message).
	        const ValueType& PrevA = this->Values[AnchorBase(s) + 1];
	        if (Math::SizeSquared(P0 - PrevA) > UE_KINDA_SMALL_NUMBER)
	        {
	            UE_LOG(LogSpline, Verbose,
	                TEXT("SetControlPoints: segment %d P0 differs from previous A (len^2=%g)."),
	                s, (double)Math::SizeSquared(P0 - PrevA));
	        }

	        // Out_s = P1
	        this->SetValue(AnchorBase(s) + 2, P1);

	        // Append A_{s+1} = P3 with In_{s+1}=P2, Out_{s+1}=A_{s+1} (placeholder until another seg arrives)
	        AppendAnchor(/*In*/ P2, /*A*/ P3, /*Out*/ P3);
	    }

	    // Apply desired loop state:
	    // - We DO NOT materialize a physical closing quartet anymore.
	    // - Closing segment is virtual: {A_last, Out_last, In_0, A_0}.
	    SetClosedLoop(bWasClosed);

	    // Build / rebuild knot vector once from scratch using the policy
	    // (You already do this today; keep it — it re-spaces and sets multiplicities.)
	    Reparameterize(ParameterizationPolicy);

	    return true;
	}

	/**
	 * Adds multiple Bezier segments to the spline.
	 * 
	 * @param Storage - Storage to add the segments to
	 * @param Points - Array of control points defining the new segments
	 * @param bAppend - If true, append to the end of spline; if false, prepend to the beginning
	 * @param ParameterizationPolicy - How to distribute Knots for the new segments
	 * @return True if the segments were successfully added
	 */
	bool AddBezierSegments(
		const TArray<ValueType>& Points,
		bool bAppend,
		EParameterizationPolicy ParameterizationPolicy)
	{
	    const int32 NumPoints = Points.Num();
	    
		// Need at least 2 points to add a valid segment
		if (NumPoints < 4)
		{
			UE_LOG(LogSpline, Warning, TEXT("AddBezierSegments requires at least 4 points to add a valid segment. Got %d points."), NumPoints);
			return false;
		}
	    
	    // If the spline is currently empty (even though it shouldn't be according to design), this is equivalent to SetControlPoints
	    if (this->Base::NumKeys() == 0)
	    {
	        return SetControlPoints(Points, ParameterizationPolicy);
	    }
	    
	    // Check points format based on append/prepend direction
	    if (bAppend)
	    {
	        // For appending, we expect 3N+1 points: P0 (shared with last existing point), then (P1,P2,P3) per segment
	        if (NumPoints % 3 != 1)
	        {
	            UE_LOG(LogSpline, Warning, TEXT("Invalid point count for appending segments. Expected 3N+1, got %d."), NumPoints);
	            return false;
	        }
	    }
	    else
	    {
	        // For prepending, we expect 3N+1 points: (P0,P1,P2) per segment, then P3 (shared with first existing point)
	        if (NumPoints % 3 != 1)
	        {
	            UE_LOG(LogSpline, Warning, TEXT("Invalid point count for prepending segments. Expected 3N+1, got %d."), NumPoints);
	            return false;
	        }
	    }
		const int32 NumAnchors = GetNumAnchorPoints();

	    // Check connection point
	    if (bAppend)
	    {
	        // First point of new segments should match the last existing anchor
	        const ValueType& FirstNewPoint = Points[0];
	    	const ValueType& LastExistingAnchor = this->Values[AnchorBase(NumAnchors - 1) + 1];
	        
	        // Check if the connection point is reasonably close
	        const double DistanceSquared = Math::SizeSquared(LastExistingAnchor, FirstNewPoint);
	        if (DistanceSquared > UE_KINDA_SMALL_NUMBER)
	        {
	            UE_LOG(LogSpline, Warning, TEXT("Connection point mismatch when appending segments. Distance: %f"),
	                FMath::Sqrt(static_cast<float>(DistanceSquared)));
	            // Continue anyway but log warning
	        }
	    }
	    else
	    {
	        // Last point of new segments should match the first point of existing spline
	        const ValueType& LastNewPoint = Points.Last();
	    	const ValueType& FirstExistingAnchor = this->Values[AnchorBase(0) + 1];
	        
	        // Check if the connection point is reasonably close
	        const double DistanceSquared = Math::SizeSquared(LastNewPoint, FirstExistingAnchor);
	        if (DistanceSquared > UE_KINDA_SMALL_NUMBER)
	        {
	            UE_LOG(LogSpline, Warning, TEXT("Connection point mismatch when prepending segments. Distance: %f"),
	                FMath::Sqrt(static_cast<float>(DistanceSquared)));
	            // Continue anyway but log warning
	        }
	    }
	    
	    if (bAppend)
	    {
	        // Append segments to the end of the spline
	        const int32 NumSegmentsToAdd = (NumPoints - 1) / 3;
	        
	        // Add each segment
	        for (int32 SegmentIndex = 0; SegmentIndex < NumSegmentsToAdd; ++SegmentIndex)
	        {
	            const int32 BaseIndex = 1 + SegmentIndex * 3; // Skip the first point (P0) for first segment
	            
	            // For each segment, we need P1, P2, P3 (P0 is the last point of existing spline)
	            const ValueType& P1 = Points[BaseIndex];
	            const ValueType& P2 = Points[BaseIndex + 1];
	            const ValueType& P3 = Points[BaseIndex + 2];
	            
	            // Use the existing AppendBezierSegment method
	            this->AppendBezierSegment(P1, P2, P3, ParameterizationPolicy);
	        }
	    }
	    else
	    {
	        // Prepend segments to the beginning of the spline
	        const int32 NumSegmentsToPrepend = (NumPoints - 1) / 3;
	        
	        // Prepend segments in order starting from the first segment
	        // For prepending, we need to work backwards since each PrependBezierSegment
	        // adds to the beginning
	        for (int32 i = NumSegmentsToPrepend - 1; i >= 0; --i)
	        {
	            const int32 BaseIndex = i * 3;
	            
	            // For each segment, we need P0, P1, P2 (P3 will connect to the existing spline)
	            const ValueType& P0 = Points[BaseIndex];
	            const ValueType& P1 = Points[BaseIndex + 1];
	            const ValueType& P2 = Points[BaseIndex + 2];
	            
	            // Use the existing PrependBezierSegment method
	            this->PrependBezierSegment(P0, P1, P2, ParameterizationPolicy);
	        }
	    }
	    
	    // Reparameterize the spline to ensure consistent parameterization
    	Reparameterize(ParameterizationPolicy);
	    
	    return true;
	}
    /**
     * Appends a Bezier segment using only 3 points (P1, P2, P3)
     * The start point (P0) is automatically inferred from the last point of the previous segment.
     * 
     * @param P1 First control point
     * @param P2 Second control point
     * @param P3 End point
     * @param ParameterizationPolicy How to distribute Knots
     * @return Index of the new segment
     */
    int32 AppendBezierSegment(
        const ValueType& P1, 
        const ValueType& P2, 
        const ValueType& P3, 
        EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
		const int32 NumAnchors = GetNumAnchorPoints();
		const int32 NumSegments = GetNumberOfSegments();
		
		// P0 = last anchor position A_{n-1}
		const int32 LastAnchor = NumAnchors - 1;
		const ValueType& P0 = this->Values[AnchorBase(LastAnchor) + 1];

		// Insert new segment after the current last one
		//   SegmentIndex == NumSegments means "append at tail"
		return AddBezierSegmentInternal(NumSegments, P0, P1, P2, P3, ParameterizationPolicy, true);
    }

    /**
     * Prepends a Bezier segment using only 3 points (P0, P1, P2)
     * The end point (P3) is automatically inferred from the first point of the existing spline.
     * 
     * @param P0 First control point
     * @param P1 Second control point
     * @param P2 Third control point
     * @param ParameterizationPolicy How to distribute Knots
     * @return Index of the new segment
     */
    int32 PrependBezierSegment(
		const ValueType& P0, 
		const ValueType& P1, 
		const ValueType& P2, 
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
	{
		const int32 NumAnchors = GetNumAnchorPoints();
		const int32 NumSegments = GetNumberOfSegments();
		
		// P3 = first anchor position A_0
		const ValueType& P3 = this->Values[AnchorBase(0) + 1];

		// Insert new segment before segment 0 / at the head
		return AddBezierSegmentInternal(0, P0, P1, P2, P3,
										ParameterizationPolicy,
										false); // Prepend to first segment
	}

	/**
	 * Inserts a point at the closest location on a segment to the given position.
	 * 
	 * @param SegmentIndex Index of the segment to split
	 * @param Position Position for the new point
	 * @param ParameterizationPolicy How to distribute Knots
	 * @return The index of the newly created point
	 */
	int32 InsertPointAtPosition(
		int32 SegmentIndex,
		const ValueType& Position,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
	{
		// Find the closest point on the segment to the given position
		float SquaredDistance;
		float LocalT = FindLocalParameterNearestToPosition(SegmentIndex, Position, SquaredDistance);
            
		// Insert at that local parameter
		return this->InsertPointAtSegmentParam(SegmentIndex, LocalT, Position, ParameterizationPolicy);
	}

	/**
	 * Inserts a point at a specific segment with local parameter.
	 * This splits the segment at the specified location and places the new point
	 * at the provided position, which may change the spline shape.
	 * 
	 * @param SegmentIndex Index of the segment to split
	 * @param LocalT Local parameter [0,1] within the segment
	 * @param Position Position for the new point
	 * @param ParameterizationPolicy How to distribute Knots
	 * @return The index of the newly created point
	 */
	int32 InsertPointAtSegmentParam(
	    int32 SegmentIndex,
	    float LocalT,
	    const ValueType& Position,
	    EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
	{
    	int32 NumSegments = GetNumberOfSegments();
	    // Validate inputs
	    if (NumSegments == 0)
	    {
	        // Special case for empty spline
	        int32 NewPointIndex;
	        if (InitializeFirstSegment(Position, NewPointIndex))
	            return NewPointIndex;
	    }
	    
	    SegmentIndex = FMath::Clamp(SegmentIndex, 0, NumSegments - 1);
	    
	    // Get the segment's parameter range
	    FInterval1f SegmentRange = GetSegmentParameterRange(SegmentIndex);
	    
	    // Convert local parameter to global parameter
	    float Parameter = SegmentRange.Min + LocalT * (SegmentRange.Max - SegmentRange.Min);
	    
	    return InsertPoint(Parameter, Position, ParameterizationPolicy);
	}
		
	/**
	 * Inserts a point at the specified parameter along the spline.
	 * This splits the segment at the parameter value and places the new point
	 * at the specified position, which may change the spline shape.
	 * 
	 * @param Storage - Storage to add the point to
	 * @param Parameter Parameter value where to split the spline
	 * @param Position Position for the new point (doesn't need to be on the original curve)
	 * @param ParameterizationPolicy How to distribute Knots
	 * @return The index of the newly created point
	 */
    int32 InsertPoint(
        float Parameter, 
        const ValueType& Position,
        EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
	    if (int32 NewPointIndex;
	    	InitializeFirstSegment(Position, NewPointIndex))
		{
			return NewPointIndex;
		}

		typename Base::FKnotSearchCache SearchCache{ this->PairKnots };

		// Make sure we have a valid parameter
		Parameter = Base::GetNearestAvailableKnotValue(Parameter, SearchCache);
		
        FInterval1f ParameterRange = GetParameterSpace();
		
		// Handle out-of-range Knots
		if (Parameter <= ParameterRange.Min)
		{
			// Prepend
			return PrependPoint(Position, ParameterizationPolicy);
		}
    
		if (Parameter >= ParameterRange.Max)
		{
			return AppendPoint(Position, ParameterizationPolicy);
		}

		int32 SegmentIndex;
		float LocalT;
		if (!MapGlobalParameterToLocalSegment(Parameter, SegmentIndex, LocalT))
		{
			return INDEX_NONE;
		}

		FWindow Window;
		if (!BuildRawWindowForSegment(SegmentIndex, Window))
		{
			return INDEX_NONE;
		}
		ValueType P0 = *Window[0];
		ValueType P1 = *Window[1];
		ValueType P2 = *Window[2];
		ValueType P3 = *Window[3];
		
        // Use De Casteljau algorithm to split the curve
        const float t = LocalT;
        const float mt = 1.0f - t;
        
        // Calculate split control points
        ValueType Q0 = P0;
        ValueType Q1 = P0 * mt + P1 * t;
        ValueType Q2 = (P0 * mt + P1 * t) * mt + (P1 * mt + P2 * t) * t;
        ValueType Q3 = Position;  // Use provided position for the split point
        
        ValueType R0 = Position;  // Use provided position for the split point
        ValueType R1 = (P1 * mt + P2 * t) * mt + (P2 * mt + P3 * t) * t;
        ValueType R2 = P2 * mt + P3 * t;
        ValueType R3 = P3;
        
        FInterval1f SegmentRange = GetSegmentParameterRange(SegmentIndex);
		float TargetSplitParam = SegmentRange.Interpolate(LocalT);

		if (TargetSplitParam == SegmentRange.Min)
		{
			TargetSplitParam = Param::NextDistinct(TargetSplitParam);
		}

		if (TargetSplitParam == SegmentRange.Max)
		{
			TargetSplitParam = Param::PrevDistinct(TargetSplitParam);
		}
		
		// Bail out if we lost usable range
		if (TargetSplitParam <= SegmentRange.Min || TargetSplitParam >= SegmentRange.Max)
		{
			return INDEX_NONE;
		}

		// --- Anchor/handle surgery in 3-tuple layout ---
		const int32 NumAnchors = GetNumAnchorPoints();
		if (NumAnchors < 2)
		{
			return INDEX_NONE;
		}

		// For segment s in an *open* spline, its anchors are A_s and A_{s+1}.
		// For closed, the closing segment (s == A-1) is between A_{A-1} and A_0.
		const bool bClosed = IsActuallyClosed();
		const int32 LeftAnchor = SegmentIndex;
		const int32 RightAnchor =
			(!bClosed)
			? (SegmentIndex + 1)
			: ((SegmentIndex + 1) % NumAnchors);

		// 1) Left side: Out_left = Q1
		SetHandleOutOfAnchor(LeftAnchor, Q1);

		// 2) Insert new anchor between left and right with (In_new, A_new, Out_new) = (Q2, Q3, R1)
		//    For open, this is simply at index RightAnchor.
		//    For closed, inserting at index RightAnchor still produces a valid cyclic order;
		//    the notion of "start anchor" is arbitrary on a loop.
		InsertAnchorAt(RightAnchor, /*In*/ Q2, /*A*/ Q3, /*Out*/ R1);

		// 3) Right side: old right anchor has shifted by +1 after the insert
		const int32 OldRightAnchorIndex =
			(!bClosed)
			? (RightAnchor + 1)
			: ((RightAnchor + 1) % (NumAnchors + 1)); // one more anchor now in closed loop

		SetHandleInOfAnchor(OldRightAnchorIndex, R2);

		// --- Insert a knot at the split location (incremental) ---

		this->InsertKnot(FKnot(TargetSplitParam, Degree));

		this->ApplyClampedKnotsMultiplicity();
		ApplyInternalKnotsMultiplicity();

		if (bClosed)
		{
			RefreshClosingKnot(ParameterizationPolicy); // optional helper to ensure closing boundary is consistent
		}

		// The new anchor is at index RightAnchor
		return RightAnchor;
    }

	/**
	* Removes a Bezier segment from the spline
	*
	* @param Storage - Storage to remove the segment from
	* @param SegmentIndex - Segment index to remove
	* @return true if successfully removed
	*/
    bool RemoveSegment(const int32 SegmentIndex)
    {
    	const int32 NumSegments = GetNumberOfSegments();
	    if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
	    {
	        return false;
	    }

    	// Calculate storage indices
    	const bool bIsLastSegment = (SegmentIndex == NumSegments - 1);
    
    	UE_LOG(LogSpline, Verbose, TEXT("Removing segment at index %d"), SegmentIndex);
    
        if (bIsLastSegment)
	    {
	    	return RemovePoint(GetNumberOfSegments());
	    }
	    else
	    {
	    	// in all other cases, removing the segment would be the same as removing the point at that index
	        return RemovePoint(SegmentIndex);
	    }
    }

	/**
	 * Removes a point from the spline.
	 * @param PointIndex - Index of the point to remove
	 * @return true if successfully removed
	 */
	bool RemovePoint(int32 PointIndex)
	{
		const int32 NumAnchors  = GetNumAnchorPoints();
	    const int32 NumSegments = GetNumberOfSegments();

	    if (NumAnchors == 0)
	    {
	        return false;
	    }

	    // In this model, "points" == anchors
	    if (PointIndex < 0 || PointIndex >= NumAnchors)
	    {
	        return false;
	    }

		auto RemoveAnchorTriple = [this](int32 AnchorIndex)
		{
			const int32 BaseIdx = AnchorBase(AnchorIndex);
			// Remove in reverse index order so earlier removes don't shift later indices
			this->RemoveValue(BaseIdx + 2); // Out_i
			this->RemoveValue(BaseIdx + 1); // A_i
			this->RemoveValue(BaseIdx + 0); // In_i
		};

		if (NumAnchors == 1)		// Special case: only 1 anchors → removing one leaves empty spline.
		{
			Base::Values.Reset();
	        this->PairKnots.Reset();
	        return true;
		}
	    else if (NumAnchors == 2)	// Special case: only 2 anchors → removing one leaves 1 anchor, no segments.
	    {
	        RemoveAnchorTriple(PointIndex);
	        // One anchor left, no segments: clear knots
	        this->PairKnots.Reset();
	        return true;
	    }

	    // ---- OPEN SPLINE CASE ----
	    if (!IsActuallyClosed())
	    {
	        // For open curves:
	        //  - anchors = NumSegments + 1
	        //  - boundary knots are indices [0 .. NumSegments]
	        //  - interior boundaries (between anchors j and j+1) correspond to knot index j+1?

	        // A) remove first point (anchor 0): drop first segment and knot 0
	        if (PointIndex == 0)
	        {
	            RemoveAnchorTriple(0);

	            // Remove start boundary knot
	            if (this->PairKnots.Num() > 0)
	            {
	                this->RemoveKnot(0);
	            }

	            this->ApplyClampedKnotsMultiplicity();
	            ApplyInternalKnotsMultiplicity();
	            return true;
	        }

	        // B) remove last point (anchor N-1): drop last segment and last boundary knot
	        if (PointIndex == NumAnchors - 1)
	        {
	            RemoveAnchorTriple(NumAnchors - 1);

	            // Remove end boundary knot (index == NumSegments)
	            if (this->PairKnots.Num() > 0)
	            {
	                const int32 EndKnotIndex = FMath::Clamp(NumSegments, 0, this->PairKnots.Num() - 1);
	                this->RemoveKnot(EndKnotIndex);
	            }

	            this->ApplyClampedKnotsMultiplicity();
	            ApplyInternalKnotsMultiplicity();
	            return true;
	        }

	        // C) remove internal point (0 < j < N-1): merge segments (j-1)->j and j->(j+1)
	        //    into one (j-1)->(j+1). Shape-wise we keep Out_{j-1} and In_{j+1};
	        //    dropping A_j's triple is enough.
	        RemoveAnchorTriple(PointIndex);

	        // Interior knot index aligned with the removed anchor index in the old scheme:
	        // - anchor j corresponds to a boundary between segments (j-1) and j
	        // - that boundary’s knot index is j
	        if (this->PairKnots.Num() > PointIndex)
	        {
	            this->RemoveKnot(PointIndex);
	        }

	        this->ApplyClampedKnotsMultiplicity();
	        ApplyInternalKnotsMultiplicity();
	        return true;
	    }

	    // ---- CLOSED SPLINE CASE ----
	    // For closed curves:
	    //  - anchors == segments
	    //  - all boundaries are "interior" (no clamped ends)
	    //  - removing anchor j merges two segments (j-1)->j and j->(j+1)
	    //    into one (j-1)->(j+1); we keep Out_{j-1} and In_{j+1} and just drop A_j.
	    {
	        const int32 RemoveAnchorIdx = PointIndex % NumAnchors;
	        RemoveAnchorTriple(RemoveAnchorIdx);

	        // In the old closed implementation, a point removal deleted the
	        // corresponding boundary knot at the same index.
	        if (this->PairKnots.Num() > RemoveAnchorIdx)
	        {
	            this->RemoveKnot(RemoveAnchorIdx);
	        }

	        // No clamped ends in closed curve: all remaining knots should be interior-style.
	        ApplyInternalKnotsMultiplicity();
	        return true;
	    }
	}

    /**
	 * Updates a single control point within a Bezier segment
	 * @param Storage - Storage to update the point in
	 * @param SegmentIndex - Which cubic Bezier segment (each has 4 points)
	 * @param PointIndex - Which point in the segment (0=P0, 1=P1, 2=P2, 3=P3)
	 * @param NewValue - New position for the control point
	 * @return true if successfully updated
	 */
    bool UpdateSegmentPoint(
    	const int32 SegmentIndex,
    	const int32 PointIndex,
    	const ValueType& NewValue)
    {
		const int32 NumSegments = GetNumberOfSegments();
		if (SegmentIndex < 0 || SegmentIndex >= NumSegments ||
			PointIndex  < 0 || PointIndex  > 3)
		{
			return false;
		}

		int32 BezierIndices[4];
		GetBezierIndices(SegmentIndex, BezierIndices[0], BezierIndices[1], BezierIndices[2], BezierIndices[3]);
		int32 ValueIndex = BezierIndices[PointIndex];
		this->SetValue(ValueIndex, NewValue);
		return true;
    }

    /**
     * Updates all control points of a Bezier segment at once
     * @param SegmentIndex - Which cubic Bezier segment to update
     * @param P0 - Start point of segment
     * @param P1 - First control point
     * @param P2 - Second control point
     * @param P3 - End point of segment
     * @return true if successfully updated
     */
    bool UpdateSegment(
    	int32 SegmentIndex,
    	const ValueType& P0,
    	const ValueType& P1, 
        const ValueType& P2,
        const ValueType& P3)
    {
        const int32 NumSegments = GetNumberOfSegments();
        if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
        {
            return false;
        }

		int32 Idx0, Idx1, Idx2, Idx3;
		GetBezierIndices(SegmentIndex, Idx0, Idx1, Idx2, Idx3);
		
		this->SetValue(Idx0, P0);
		this->SetValue(Idx1, P1);
		this->SetValue(Idx2, P2);
		this->SetValue(Idx3, P3);

		return true;
    }

	/**
	 * Anchor points are unique segment endpoints.
	 * All segments have 2 corresponding anchor points.
	 * For a closed spline, the final segment's anchor points are the first and last points.
	 */
	int32 GetNumAnchorPoints() const { return Base::Values.Num() / 3; }

	void SetAnchorPoint(int32 AnchorIndex, const ValueType& NewPosition)
	{
		if (AnchorIndex < 0 || AnchorIndex >= GetNumAnchorPoints())
		{
			return;
		}
		const int32 AnchorValueIndex = AnchorBase(AnchorIndex) + 1;
		Base::SetValue(AnchorValueIndex, NewPosition);
	}

	ValueType GetAnchorPoint(int32 AnchorIndex) const
	{
		if (AnchorIndex < 0 || AnchorIndex >= GetNumAnchorPoints())
		{
			return ValueType();
		}
		const int32 AnchorValueIndex = AnchorBase(AnchorIndex) + 1;
		return Base::GetValue(AnchorValueIndex);
	}
	
	/** Returns the number of Bezier segments in the spline */
	virtual int32 GetNumberOfSegments() const override
	{
		const int32 NumAnchors = GetNumAnchorPoints();
		return IsActuallyClosed() ? NumAnchors : FMath::Max(0, NumAnchors - 1);
	}

	/**
	 * Maps a segment index to its parameter range
	 * @param SegmentIndex - Index of the segment (0-based)
	 * @return True if the segment index is valid and mapping succeeded
	 */
	virtual FInterval1f GetSegmentParameterRange(int32 SegmentIndex) const override
	{
		FInterval1f SegmentRange;

		const int32 NumSegments = GetNumberOfSegments();
		if (SegmentIndex < 0 || SegmentIndex >= NumSegments || Base::PairKnots.Num() == 0 || !Base::PairKnots.IsValidIndex(SegmentIndex))
		{
			return SegmentRange;
		}

		SegmentRange.Min = Base::PairKnots[SegmentIndex].Value;

		if (!IsActuallyClosed())
		{
			// Open: knots are standard boundaries, so we still use i+1.
			if (SegmentIndex + 1 < Base::PairKnots.Num())
			{
				SegmentRange.Max = Base::PairKnots[SegmentIndex + 1].Value;
			}
			return SegmentRange;
		}

		// Closed: PairKnots holds starts of each segment; the final segment
		// closes the loop at Min + LoopKnotDelta.
		if (SegmentIndex < NumSegments - 1)
		{
			SegmentRange.Max = Base::PairKnots[SegmentIndex + 1].Value;
		}
		else
		{
			SegmentRange.Max = SegmentRange.Min + LoopKnotDelta;
		}

		return SegmentRange;
	}

	// Parameterization methods
	/**
	 * Reparameterizes the spline based on the provided points and mode
	 * @param Mode - New parameterization mode
	 * @param Points - Array of control points to use for reparameterization
	 * @return 
	 */
	virtual void Reparameterize(EParameterizationPolicy Mode = EParameterizationPolicy::Centripetal) override
	{
		const TArray<ValueType>& Points = this->Values;
		const int32 NumValues = Points.Num();

		GenerateDistanceKnotsForBezier(Mode);
    	
		UE_LOG(LogSpline, Verbose, TEXT("Set knot vector (Reparameterize) - Points: %d, Knots: %d, Mode: %d"),
					   NumValues,  this->PairKnots.Num(), static_cast<int32>(Mode));
		
		Base::PrintKnotVector();
	}
	
	virtual FInterval1f GetParameterSpace() const override
	{
		if (Base::PairKnots.Num() == 0)
		{
			return FInterval1f::Empty();
		}

		const float Min = Base::PairKnots[0].Value;
		const float LastKnot = Base::PairKnots.Last().Value;

		if (!IsActuallyClosed())
		{
			return FInterval1f(Min, LastKnot);
		}

		// Closed: closing boundary is last real knot + LoopKnotDelta
		return FInterval1f(Min, LastKnot + LoopKnotDelta);
	}

	/**
	 * Gets the parameter value for a specific Bezier control point
	 * Index is a *logical* Bezier control index:
	 * Index = SegmentIndex * 4 + LocalPointIndex (0..3)
	 * @param Index - Index of the Bezier control point
	 * @return Parameter value at the specified control point
	 */
	virtual float GetParameter(int32 Index) const override
	{
		const int32 NumSegments = GetNumberOfSegments();
		if (NumSegments <= 0)
		{
			return 0.f;
		}

		const int32 MaxLogicalIndex = NumSegments * 4;
		if (Index < 0 || Index > MaxLogicalIndex || Base::PairKnots.IsEmpty())
		{
			return 0.f;
		}
		
        int32 SegmentIndex = Index / 4;
        int32 LocalPointIndex = Index % 4;
    
		// Logical "one past last" control index – treat as the domain end.
		if (SegmentIndex >= NumSegments)
		{
			const FInterval1f Domain = GetParameterSpace();
			return Domain.Max;
		}

		// Use the segment parameter range helper, which already knows how to
		// handle the closing segment for closed loops.
		const FInterval1f Range = GetSegmentParameterRange(SegmentIndex);

        const float T = static_cast<float>(LocalPointIndex) / 3.0f;
        return Range.Interpolate(T);
	}

	/**
	* Sets the parameter value for a specific Bezier control point
	* Index is a *logical* Bezier control index:
	* Index = SegmentIndex * 4 + LocalPointIndex (0..3)
	* @param Index - Index of the Bezier control point
	* @param NewParameter - New parameter value to set
	* @return The index of the bezier point that was actually updated, or INDEX_NONE if failed
	*/ 
	virtual int32 SetParameter(int32 Index, float NewParameter) override
	{
		const int32 NumSegments = GetNumberOfSegments();
		if (NumSegments <= 0)
		{
			return INDEX_NONE;
		}

		// Max logical control index is 4 * NumSegments:
		// For open: P0..P3 of each seg -> 4 * NumSegments controls, with
		// the last P3 coincident with the last anchor.
		const int32 MaxLogicalIndex = NumSegments * 4;
		if (Index < 0 || Index > MaxLogicalIndex)
		{
			return INDEX_NONE;
		}
		
		constexpr int32 PointsPerSegment = 4;
		const int32 SegmentIndex = Index / PointsPerSegment;
		const int32 LocalPointIndex = Index % PointsPerSegment;

		const bool bClosingBoundary = IsClosingSegment(SegmentIndex) && (LocalPointIndex != 0); // P1/P2/P3 of last seg

		float OldParameter = 0.f;
		int32 OldParameterIndex = INDEX_NONE;

		if (!bClosingBoundary)
		{
			// Legacy behaviour: real knot index
			OldParameterIndex = (LocalPointIndex == 0) ? SegmentIndex : SegmentIndex + 1;
			if (!Base::PairKnots.IsValidIndex(OldParameterIndex))
			{
				return INDEX_NONE;
			}
			OldParameter = Base::PairKnots[OldParameterIndex].Value;
		}
		else
		{
			// Closing boundary: virtual "last + delta"
			if (Base::PairKnots.Num() == 0)
			{
				return INDEX_NONE;
			}

			const float LastKnot = Base::PairKnots.Last().Value;
			OldParameter = LastKnot + LoopKnotDelta;
		}
    
		// Early exit if parameter isn't changing
		if (OldParameter == NewParameter)
		{
			return Index;
		}
		
		UE_LOG(LogSpline, Verbose, TEXT("\t"));
		UE_LOG(LogSpline, Verbose, TEXT("Before SetParameter(%d, %f):"), Index, NewParameter);
		Base::Dump();
		
		// Prevent reuse of an existing knot.
		const float DesiredNewParameter = NewParameter;
		typename Base::FKnotSearchCache SearchCache{ this->PairKnots };
		const float ActualNewParameter = this->GetNearestAvailableKnotValue(DesiredNewParameter, SearchCache);

		const float DesiredToOldDistance = FMath::Abs(DesiredNewParameter - OldParameter);
		const float DesiredToActualNewDistance = FMath::Abs(DesiredNewParameter - ActualNewParameter);

		if (DesiredToActualNewDistance > DesiredToOldDistance)
		{
			// If our nearest valid knot is further away from the desired value than our current value is, we need to just keep our current value
			return Index;
		}
		
		int32 ReturnIndex = INDEX_NONE;

		// --- handle closing boundary separately ---------------------------------
		if (bClosingBoundary)
		{
			// We are moving the virtual closing boundary of the last segment.
			const float LastKnot = Base::PairKnots.Last().Value;
			const float NewLoopDelta = NewParameter - LastKnot;

			// Must remain a forward-advancing interval.
			if (NewLoopDelta <= 0.f)
			{
				return Index;
			}

			LoopKnotDelta = NewLoopDelta;
			Base::MarkFlatKnotsCacheDirty();

			UE_LOG(LogSpline, Verbose, TEXT("\t"));
			UE_LOG(LogSpline, Verbose, TEXT("After SetParameter(%d, %f) [closing]:"),
				Index, NewParameter);
			Base::Dump();

			return Index;
		}
		// -----------------------------------------------------------------------------

		if (LocalPointIndex == 0) // P0
		{
			int32 LeftSegmentIndex = SegmentIndex - 1;
			int32 RightSegmentIndex = SegmentIndex;
			
			Base::SetKnot(OldParameterIndex, NewParameter);

			int32 Segment = SegmentIndex;
			if (NewParameter < OldParameter)
			{
				while (LeftSegmentIndex >= 0 && GetSegmentParameterRange(LeftSegmentIndex).Min > GetSegmentParameterRange(LeftSegmentIndex).Max)
				{
					FlipSegment(LeftSegmentIndex);
					LeftSegmentIndex--;
					RightSegmentIndex--;
					Segment = RightSegmentIndex;
				}
			}
			else if (NewParameter > OldParameter)
			{
				while (RightSegmentIndex <= NumSegments - 1 && GetSegmentParameterRange(RightSegmentIndex).Min > GetSegmentParameterRange(RightSegmentIndex).Max)
				{
					FlipSegment(RightSegmentIndex);
					LeftSegmentIndex++;
					RightSegmentIndex++;
					Segment = RightSegmentIndex;
				}
			}
			
			ReturnIndex = Segment * PointsPerSegment + LocalPointIndex;
		}
		else if (LocalPointIndex == 3) // P3
		{
			int32 LeftSegmentIndex = SegmentIndex;
			int32 RightSegmentIndex = SegmentIndex + 1;
			
			Base::SetKnot(OldParameterIndex, NewParameter);

			int32 Segment = SegmentIndex;
			if (NewParameter < OldParameter)
			{
				while (LeftSegmentIndex >= 0 && GetSegmentParameterRange(LeftSegmentIndex).Min > GetSegmentParameterRange(LeftSegmentIndex).Max)
				{
					FlipSegment(LeftSegmentIndex);
					LeftSegmentIndex--;
					RightSegmentIndex--;
					Segment = LeftSegmentIndex;
				}
			}
			else if (NewParameter > OldParameter)
			{
				while (RightSegmentIndex <= NumSegments - 1 && GetSegmentParameterRange(RightSegmentIndex).Min > GetSegmentParameterRange(RightSegmentIndex).Max)
				{
					FlipSegment(RightSegmentIndex);
					LeftSegmentIndex++;
					RightSegmentIndex++;
					Segment = LeftSegmentIndex;
				}
			}
			
			ReturnIndex = Segment * PointsPerSegment + LocalPointIndex;
		}

		UE_LOG(LogSpline, Verbose, TEXT("\t"));
		UE_LOG(LogSpline, Verbose, TEXT("After SetParameter(%d, %f):"), Index, NewParameter);
		Base::Dump();
		
		return ReturnIndex;
	}
	
	void FlipSegment(int32 Segment)
	{
		const int32 NumSegments = GetNumberOfSegments();
		const int32 NumAnchors  = GetNumAnchorPoints();
		if (Segment < 0 || Segment >= NumSegments || NumAnchors < 2)
		{
			return;
		}

		UE_LOG(LogSpline, Verbose, TEXT("\t"));
		UE_LOG(LogSpline, Verbose, TEXT("Before FlipSegment(%d):"), Segment);
		Base::Dump();
		
		// 1) Flip this segment's Bezier window: P0<->P3, P1<->P2
		{
			int32 Idx0, Idx1, Idx2, Idx3;
			GetBezierIndices(Segment, Idx0, Idx1, Idx2, Idx3);

			ValueType P0 = this->GetValue(Idx0);
			ValueType P1 = this->GetValue(Idx1);
			ValueType P2 = this->GetValue(Idx2);
			ValueType P3 = this->GetValue(Idx3);

			this->SetValue(Idx0, P3);
			this->SetValue(Idx1, P2);
			this->SetValue(Idx2, P1);
			this->SetValue(Idx3, P0);
		}

		// 2) Fix left neighbor (Segment-1): keep its out-tangent but move its end point to match
	    if (Segment > 0 || (IsActuallyClosed() && Segment == 0))
	    {
	    	const int32 LeftSeg =
			 (Segment > 0) ? (Segment - 1) : (NumSegments - 1); // wrap in closed case

	    	int32 ThisIdx0, ThisIdx1, ThisIdx2, ThisIdx3;
	    	int32 LeftIdx0, LeftIdx1, LeftIdx2, LeftIdx3;

	    	GetBezierIndices(Segment, ThisIdx0, ThisIdx1, ThisIdx2, ThisIdx3);
	    	GetBezierIndices(LeftSeg, LeftIdx0, LeftIdx1, LeftIdx2, LeftIdx3);

	    	const ValueType ThisP0 = this->GetValue(ThisIdx0);
	    	const ValueType LeftP2 = this->GetValue(LeftIdx2);
	    	const ValueType LeftP3 = this->GetValue(LeftIdx3);

	    	const ValueType Delta = LeftP3 - LeftP2; // original out-tangent
	    	const ValueType NewEnd = ThisP0;
	    	const ValueType NewIn  = NewEnd - Delta;

	    	this->SetValue(LeftIdx3, NewEnd);
	    	this->SetValue(LeftIdx2, NewIn);
	    }

	    // 3) Fix right neighbor (Segment+1): keep its in-tangent but move its start point to match
	    if (Segment < NumSegments - 1 || IsClosingSegment(Segment))
	    {
	    	const int32 RightSeg =
			 (Segment < NumSegments - 1) ? (Segment + 1) : 0; // wrap in closed case

	    	int32 ThisIdx0, ThisIdx1, ThisIdx2, ThisIdx3;
	    	int32 RightIdx0, RightIdx1, RightIdx2, RightIdx3;

	    	GetBezierIndices(Segment, ThisIdx0, ThisIdx1, ThisIdx2, ThisIdx3);
	    	GetBezierIndices(RightSeg, RightIdx0, RightIdx1, RightIdx2, RightIdx3);

	    	const ValueType ThisP3  = this->GetValue(ThisIdx3);
	    	const ValueType RightP0 = this->GetValue(RightIdx0);
	    	const ValueType RightP1 = this->GetValue(RightIdx1);

	    	const ValueType Delta   = RightP0 - RightP1; // original in-tangent
	    	const ValueType NewStart = ThisP3;
	    	const ValueType NewOut   = NewStart - Delta;

	    	this->SetValue(RightIdx0, NewStart);
	    	this->SetValue(RightIdx1, NewOut);
	    }

	    // 4) Swap knot intervals for the flipped segment & its neighbor interval
	    Base::SwapKnots(Segment, Segment + 1);

	    UE_LOG(LogSpline, Verbose, TEXT("\t"));
	    UE_LOG(LogSpline, Verbose, TEXT("After FlipSegment(%d):"), Segment);
	    Base::Dump();
	}
	
	virtual int32 FindIndexForParameter(float Parameter, float& OutLocalParam) const override
	{
		const int32 NumSegments = GetNumberOfSegments();
		if (NumSegments <= 0)
		{
			OutLocalParam = 0.0f;
			return 0;
		}

		int32 SegmentIndex = 0;
		float LocalT       = 0.0f;
		if (!MapGlobalParameterToLocalSegment(Parameter, SegmentIndex, LocalT))
		{
			return INDEX_NONE;
		}

		SegmentIndex = FMath::Clamp(SegmentIndex, 0, NumSegments - 1);
		OutLocalParam = LocalT;

		// This function historically returned a "control point index" = 4*segment,
		// i.e. the (virtual) P0 index of that segment. We preserve that contract.
		return SegmentIndex * 4;
	}
	
	virtual void SetClosedLoop(bool bShouldClose) override
	{
		// Skip if state isn't changing
		if (bShouldClose == this->IsClosedLoop())
			return;
        
		// Just flip the topology flag; do not add/remove any control points.
		Base::SetClosedLoop(bShouldClose);

		this->ApplyClampedKnotsMultiplicity();
		ApplyInternalKnotsMultiplicity();

		// Note:
		// - Knot topology (number and placement of knots) is rebuilt by Reparameterize()
		//   when the owning spline chooses to (eg, FTangentSpline::Reparameterize).
		// - We intentionally do NOT call AppendBezierSegment / RemoveSegment here anymore,
		//   because the closing segment is now virtual: {A_last, Out_last, In_0, A_0}.

	}

	/**
	 * Maps a local segment parameter [0,1] to global parameter space
	 * @param SegmentIndex - Index of the segment
	 * @param LocalParam - Local parameter within segment [0,1]
	 * @return Parameter value in global space, or 0 if segment is invalid
	 */
	float MapLocalSegmentParameterToGlobal(int32 SegmentIndex, float LocalParam) const
	{
		FInterval1f SegmentRange = GetSegmentParameterRange(SegmentIndex);
		return SegmentRange.Interpolate(LocalParam);
	}

	/**
	 * Maps a global parameter to a segment index and local parameter
	 * @param GlobalParam - Parameter in global space
	 * @param OutSegmentIndex - Output segment index
	 * @param OutLocalParam - Output local parameter [0,1]
	 * @return True if mapping succeeded
	 */
	bool MapGlobalParameterToLocalSegment(float GlobalParam, int32& OutSegmentIndex, float& OutLocalParam) const
	{
		const int32 NumSegments = GetNumberOfSegments();
		const UE::Geometry::FInterval1f ParameterSpace = GetParameterSpace();

		if (ParameterSpace.IsEmpty())
		{
			return false;
		}

		// Left end: snap onto first segment start
		if (GlobalParam <= ParameterSpace.Min)
		{
			OutSegmentIndex = 0;
			OutLocalParam = 0.0f;
			return true;
		}

		// Right end: snap onto last segment end
		if (GlobalParam >= ParameterSpace.Max)
		{
			OutSegmentIndex = NumSegments - 1;
			OutLocalParam = 1.0f;
			return true;
		}

		const float LastKnot = Base::PairKnots.Last().Value;

		// We can now assume GlobalParam is contained by ParameterSpace, no need for clamping.

		// Closed loop: handle the synthetic closing segment [LastKnot, LastKnot + LoopKnotDelta]
		if (GlobalParam >= LastKnot && ensure(IsActuallyClosed()))
		{
			OutSegmentIndex = NumSegments - 1;
			const float t = (GlobalParam - LastKnot) / FMath::Max(ParameterSpace.Max - LastKnot, UE_SMALL_NUMBER);
			OutLocalParam = FMath::Clamp(t, 0.0f, 1.0f);
			return true;
		}
        
		int32 SegmentIndex = INDEX_NONE;

		// todo: make CVar
		constexpr bool bEnableSegmentCaching = true;
		if (bEnableSegmentCaching && LastEvaluatedSegment != INDEX_NONE && LastEvaluatedSegment < Base::PairKnots.Num() - 1)
		{
			if (GlobalParam < Base::PairKnots[LastEvaluatedSegment + 1].Value && GlobalParam >= Base::PairKnots[LastEvaluatedSegment].Value)
			{
				// cache hit!
				SegmentIndex = LastEvaluatedSegment;
			}
		}
		
		if (SegmentIndex == INDEX_NONE)
		{
			// cache miss!
			int32 SegmentLow = 0;
			int32 SegmentHigh = Base::PairKnots.Num() - 2;
			SegmentIndex = SegmentLow + (SegmentHigh - SegmentLow) / 2;

			while (SegmentLow <= SegmentHigh)
			{
				int32 Mid = SegmentLow + (SegmentHigh - SegmentLow) / 2;
				const float& StartParam = Base::PairKnots[Mid].Value;
				const float& EndParam   = Base::PairKnots[Mid + 1].Value;

				if (GlobalParam >= StartParam && GlobalParam < EndParam)
				{
					SegmentIndex = Mid;
					break;
				}
				else if (GlobalParam < StartParam)
				{
					SegmentHigh = Mid - 1;
				}
				else
				{
					SegmentLow = Mid + 1;
				}
			}
		}
		
		OutSegmentIndex = SegmentIndex;
		LastEvaluatedSegment = SegmentIndex;
        
		// Calculate local parameter
		float SegmentLength = Base::PairKnots[SegmentIndex + 1].Value - Base::PairKnots[SegmentIndex].Value;
		if (SegmentLength > UE_SMALL_NUMBER)
		{
			OutLocalParam = (GlobalParam - Base::PairKnots[SegmentIndex].Value) / SegmentLength;
		}
		else
		{
			OutLocalParam = 0.0f;
		}
        
		return true;
	}

	int32 FindSegmentIndex(float Parameter, float &OutLocalParam) const
	{
		int32 ControlPointIdx = FindIndexForParameter(Parameter, OutLocalParam);
		return ControlPointIdx / 4; // Each segment has 4 control points
	}

	void GetBezierIndices(int32 SegmentIndex, int32& OutP0Idx, int32& OutP1Idx, int32& OutP2Idx, int32& OutP3Idx) const
	{
		if (!IsClosingSegment(SegmentIndex))
		{
			OutP0Idx = P0Idx(SegmentIndex);
			OutP1Idx = P1Idx(SegmentIndex);
			OutP2Idx = P2Idx(SegmentIndex);
			OutP3Idx = P3Idx(SegmentIndex);
		}
		else
		{
			const int32 NumAnchors = GetNumAnchorPoints();

			OutP0Idx = Close_P0Idx(NumAnchors);
			OutP1Idx = Close_P1Idx(NumAnchors);
			OutP2Idx = Close_P2Idx();
			OutP3Idx = Close_P3Idx();
		}
	}
	
	/** Per-anchor setters/getters */
	void SetHandleOutOfAnchor(int32 AnchorIdx, const ValueType& Out)
	{
		this->SetValue(AnchorBase(AnchorIdx) + 2, Out);
	}
	const ValueType& GetHandleOutOfAnchor(int32 AnchorIdx) const
	{
		return this->GetValue(AnchorBase(AnchorIdx) + 2);
	}
	
	void SetHandleInOfAnchor(int32 AnchorIdx, const ValueType& In)
	{
		this->SetValue(AnchorBase(AnchorIdx) + 0, In);
	}
	const ValueType& GetHandleInOfAnchor(int32 AnchorIdx) const
	{
		return this->GetValue(AnchorBase(AnchorIdx) + 0);
	}

	/** Per-anchor structural inserts */
	void InsertAnchorAt(int32 At, const ValueType& In, const ValueType& A, const ValueType& Out)
	{
		this->InsertValue(AnchorBase(At) + 0, In);
		this->InsertValue(AnchorBase(At) + 1, A);
		this->InsertValue(AnchorBase(At) + 2, Out);
	}

	/** Appends a new anchor point defined by its In, A, and Out values. */
	void AppendAnchor(const ValueType& In, const ValueType& A, const ValueType& Out)
	{
		this->AddValue(In);
		this->AddValue(A);
		this->AddValue(Out);
	}
	
	virtual int32 GetExpectedNumKnots() const override
	{
		const int32 NumSegments = GetNumberOfSegments();	

		if (NumSegments == 0)
		{
			return 0;
		}

		if (!IsActuallyClosed())
		{
			// Open cubic poly-Bézier:
			// start multiplicity = 4, end multiplicity = 4, each interior boundary = 3
			// Total = 4 + (NumSegments - 1) * 3 + 4
			return 4 + (NumSegments - 1) * 3 + 4;
		}
		else
		{
			// Closed cubic poly-Bézier:
			// all boundaries behave like "interior" → multiplicity = 3
			// There are NumSegments+1 boundaries including the wrap
			// Total = 3 * (NumSegments + 1)
			return 3 * (NumSegments + 1);
		}
	}

	virtual TArray<FKnot> GetKnotVector() const override
	{
		TArray<FKnot> KnotVector = Base::GetKnotVector();

		if (IsActuallyClosed() && ensureAlwaysMsgf(KnotVector.Num() > 0, TEXT("Knot vector is empty, cannot compute the closing knot.")))
		{
			KnotVector.Add(FKnot(KnotVector.Last().Value + LoopKnotDelta, Degree));
		}

		return KnotVector;
	}

	virtual bool SetKnotVector(const TArray<FKnot>& NewKnots) override
	{
		if (!this->ValidateKnotVector(NewKnots))
		{
			return false;
		}

		this->PairKnots = NewKnots;

		if (IsActuallyClosed())
		{
			const int32 LastIdx     = this->PairKnots.Num() - 1;
			const float ClosingKnot = this->PairKnots[LastIdx].Value;
			const float PrevKnot    = this->PairKnots[LastIdx - 1].Value;

			// Store the closing interval length and drop the closing knot.
			LoopKnotDelta = ClosingKnot - PrevKnot;
			ensure(LoopKnotDelta > 0.f);

			this->PairKnots.RemoveAt(LastIdx, 1, EAllowShrinking::Yes);
		}
		
		this->MarkFlatKnotsCacheDirty();

		UE_LOG(LogSpline, Verbose, TEXT("Set knot vector (Direct) - Unique Knots: %d"),
			   this->PairKnots.Num());

		this->PrintKnotVector();

		return true;
	}

	void SetFindWindowOverride(FFindWindowOverride Fn) { FindWindowOverrideFn = Fn; }
	
private:

	
	static constexpr int32 AnchorBase(int32 i){ return 3*i; }

	static constexpr int32 P0Idx(int32 s) { return AnchorBase(s) + 1; } // A_s
	static constexpr int32 P1Idx(int32 s) { return AnchorBase(s) + 2; } // Out_s
	static constexpr int32 P2Idx(int32 s) { return AnchorBase(s + 1); } // In_{s+1}
	static constexpr int32 P3Idx(int32 s) { return AnchorBase(s + 1) + 1; } // A_{s+1}
	// closing
	static constexpr int32 Close_P0Idx(int32 NumAnchors) { return AnchorBase(NumAnchors - 1) + 1; }
	static constexpr int32 Close_P1Idx(int32 NumAnchors) { return AnchorBase(NumAnchors - 1) + 2; }
	static constexpr int32 Close_P2Idx() { return AnchorBase(0); }
	static constexpr int32 Close_P3Idx() { return AnchorBase(0) + 1; }

	
	/**
	 * Builds the raw Bezier window for a segment index
	 * Returns false if segment is invalid.
	 */ 
	bool BuildRawWindowForSegment(int32 SegmentIndex, FWindow& OutWindow) const
	{
		OutWindow = {};

		const int32 NumAnchors = GetNumAnchorPoints();
		if (NumAnchors < 2)
		{
			return false;
		}

		const int32 NumSegments = GetNumberOfSegments();
		if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
		{
			return false;
		}

		auto I = [this](int32 idx){ return &this->Values[idx]; };

		if (!IsClosingSegment(SegmentIndex))
		{
			OutWindow[0] = I(P0Idx(SegmentIndex)); // A_s
			OutWindow[1] = I(P1Idx(SegmentIndex)); // Out_s
			OutWindow[2] = I(P2Idx(SegmentIndex)); // In_{s+1}
			OutWindow[3] = I(P3Idx(SegmentIndex)); // A_{s+1}
		}
		else
		{
			OutWindow[0] = I(Close_P0Idx(NumAnchors)); // A_last
			OutWindow[1] = I(Close_P1Idx(NumAnchors)); // Out_last
			OutWindow[2] = I(Close_P2Idx()); // In_0
			OutWindow[3] = I(Close_P3Idx()); // A_0
		}

		return Math::FSplineValidation::IsValidWindow<ValueType, Base::WindowSize>(OutWindow);
	}

	void RefreshClosingKnot(EParameterizationPolicy Policy)
	{
		if (!IsActuallyClosed())
		{
			LoopKnotDelta = 0.0f;
			return;
		}

		const ValueType& P0 = Base::Values[ AnchorBase(GetNumAnchorPoints() - 1) + 1 ]; // A_last
		const ValueType& P3 = Base::Values[ AnchorBase(0)                        + 1 ]; // A_0
		LoopKnotDelta = ComputeSegmentLength(P0, P3, Policy);

		Base::MarkFlatKnotsCacheDirty();
	}

	void MigrateLegacyBezierLayout()
	{
	    const int32 NumValues = Base::Values.Num();

		// Empty spline, no migration necessary.
		if (NumValues == 0)
		{
			return;
		}

		// Handle legacy case where we do not have a complete bezier segment to migrate:
		switch (NumValues)
		{
			// Idx 0 is position, other values are garbage.
			case 1: [[fallthrough]];
			case 2: [[fallthrough]];
			case 3:
			{
				ValueType In(ForceInitToZero);
				ValueType A = Base::Values[0];
				ValueType Out(ForceInitToZero);

				Base::Values = { In, A, Out };
				Base::PairKnots.Reset();
				Base::MarkFlatKnotsCacheDirty();

				return;
			}

			default:
				break;
		}

	    // Legacy layout (actual):
	    // [ P0, C0_0, C1_0, P1,
	    //   P1_Duplicate, C0_1, C1_1, P2,
	    //   P2_Duplicate, C0_2, C1_2, P3,
	    //   ...
	    //   P_{n-1}_Duplicate, C0_{n-1}, C1_{n-1}, Pn ]

		// We handle cases 0-3 above
	    checkf(NumValues >= 4,
	        TEXT("Legacy PolyBezier must have at least 1 segment (4 values minimum)"));

	    checkf(NumValues % 4 == 0,
	        TEXT("Legacy PolyBezier layout mismatch (NumValues = %d)"), NumValues);

		const bool bClosed = this->IsClosedLoop();

	    const int32 NumSegments = NumValues / 4;

	    const TArray<ValueType>& Legacy = this->Values;
		// For open: anchors = NumSegments + 1
		// For closed: anchors = NumSegments (closing segment is virtual)
		const int32 NumAnchors = bClosed ? NumSegments : (NumSegments + 1);
		
	    TArray<ValueType> NewValues;
	    NewValues.SetNumUninitialized(NumAnchors * 3);

	    // Anchor positions P_j
	    auto IndexP = [](int32 j) -> int32
	    {
	        // P0 is at index 0.
	        // For j > 0, P_j is the end of the (j-1)-th segment.
	        return (j == 0) ? 0 : (3 + 4 * (j - 1));
	    };

	    // Outgoing handle C0_j for segment j
	    auto IndexC0 = [](int32 segIdx) -> int32
	    {
	        // Segment segIdx starts at 4*segIdx:
	        // [ P_j_or_dup, C0_j, C1_j, P_{j+1} ]
	        return 1 + 4 * segIdx;
	    };

	    // Incoming handle C1_j for segment j
	    auto IndexC1 = [](int32 segIdx) -> int32
	    {
	        return 2 + 4 * segIdx;
	    };

	    for (int32 AnchorIdx = 0; AnchorIdx < NumAnchors; ++AnchorIdx)
	    {
	        ValueType In(ForceInitToZero);
	        ValueType A(ForceInitToZero);
	        ValueType Out(ForceInitToZero);

	        // A_j = P_j
	        const int32 PIndex = IndexP(AnchorIdx);
	        check(Legacy.IsValidIndex(PIndex));
	        A = Legacy[PIndex];

	    	// In_j
	    	if (!bClosed)
	    	{
	    		if (AnchorIdx == 0)
	    		{
	    			// No incoming segment, start flat.
	    			In = A;
	    		}
	    		else
	    		{
	    			// From previous segment's C1
	    			const int32 PrevSeg = AnchorIdx - 1;
	    			const int32 C1Index = IndexC1(PrevSeg);
	    			check(Legacy.IsValidIndex(C1Index));
	    			In = Legacy[C1Index];
	    		}
	    	}
	    	else
	    	{
	    		// Closed: every anchor has an incoming segment.
	    		const int32 PrevSeg = (AnchorIdx == 0) ? (NumSegments - 1) : (AnchorIdx - 1);
	    		const int32 C1Index = IndexC1(PrevSeg);
	    		check(Legacy.IsValidIndex(C1Index));
	    		In = Legacy[C1Index];
	    	}

	    	// Out_j
	    	if (!bClosed)
	    	{
	    		if (AnchorIdx < NumSegments)
	    		{
	    			const int32 C0Index = IndexC0(AnchorIdx);
	    			check(Legacy.IsValidIndex(C0Index));
	    			Out = Legacy[C0Index];
	    		}
	    		else
	    		{
	    			// Last anchor has no outgoing segment in open curves.
	    			Out = A;
	    		}
	    	}
	    	else
	    	{
	    		// Closed: every anchor has outgoing segment j
	    		const int32 Seg = AnchorIdx;
	    		const int32 C0Index = IndexC0(Seg);
	    		check(Legacy.IsValidIndex(C0Index));
	    		Out = Legacy[C0Index];
	    	}

	        const int32 NewBase = AnchorIdx * 3;
	        NewValues[NewBase + 0] = In;
	        NewValues[NewBase + 1] = A;
	        NewValues[NewBase + 2] = Out;
	    }

	    this->Values = MoveTemp(NewValues);

		// Fix up knot representation for closed loops.
		// Legacy data uses an explicit closing knot in PairKnots; the new
		// representation uses LoopKnotDelta instead.
		if (bClosed && this->PairKnots.Num() > 2)
		{
			const int32 LastIdx     = this->PairKnots.Num() - 1;
			const float ClosingKnot = this->PairKnots[LastIdx].Value;
			const float PrevKnot    = this->PairKnots[LastIdx - 1].Value;

			// Store the closing interval length and drop the closing knot.
			LoopKnotDelta = ClosingKnot - PrevKnot;

			this->PairKnots.RemoveAt(LastIdx, 1, EAllowShrinking::Yes);
		}
		
		// Values changed (and potentially PairKnots layout), so flat-knot cache is dirty.
	    this->MarkFlatKnotsCacheDirty();
	}

	/**
	 * Computes chord or centripetal distances between segment endpoints
	 * Uses those distances to build a proportional knot vector with the proper multiplicities for each Bézier segment.
	 * @param Mode - Knot generation mode to use
	 */
	void GenerateDistanceKnotsForBezier(EParameterizationPolicy Mode)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GenerateDistanceKnotsForBezier);

		// 3-tuple layout:
		// Values[3*i + 0] = In_i
		// Values[3*i + 1] = A_i
		// Values[3*i + 2] = Out_i

		const int32 NumAnchors  = GetNumAnchorPoints();
		const int32 NumSegments = GetNumberOfSegments();

		// Need at least one segment
		if (NumAnchors < 2 || NumSegments <= 0)
		{
			this->PairKnots.Reset();
			this->MarkFlatKnotsCacheDirty();
			return;
		}
			
		TArray<float> SegmentLengths;
		SegmentLengths.Reserve(NumSegments);
	        
		// For a Bezier spline, the control points don't all lie on the curve
		// So we need to compute chord lengths between segment endpoints only.
		// Segment i goes from A_i to A_{i+1} (open) or A_{(i+1)%N} (closed).
		const bool bClosed = IsActuallyClosed();

		for (int32 i = 0; i < NumSegments; ++i)
		{
			const int32 StartAnchorIdx = i;
			const int32 EndAnchorIdx   = bClosed
				? (i + 1) % NumAnchors
				: (i + 1); // for open, NumSegments == NumAnchors - 1, so this is always valid
	            
			const ValueType& P0 = this->Values[AnchorBase(StartAnchorIdx) + 1]; // A_i
			const ValueType& P3 = this->Values[AnchorBase(EndAnchorIdx)   + 1]; // A_{i+1} or A_0 (closed)

			SegmentLengths.Add(ComputeSegmentLength(P0, P3, Mode));
		}
        
		// Now create a knot vector that respects:
		// 1. Bezier segment structure (knot multiplicity)
		// 2. Proportional chord/centripetal lengths
        
		// This will only return Val if Offset is exactly 0.f. Otherwise, it is guaranteed to change in the direction of Offset.
		// We sacrifice a bit of accuracy for the assumption that Val will actually change.
		auto SafeAdd = [](float Val, float Offset) -> float
		{
			if (Offset == 0.f) return Val;
				
			const float Result = Val + Offset;
			if (Result != Val) return Result;

			// Guaranteed one-step progress even under FTZ/DAZ:
			return UE::Geometry::Spline::Param::Step(
				Val, Offset > 0.f ? UE::Geometry::Spline::Param::EDir::Right
								  : UE::Geometry::Spline::Param::EDir::Left);
		};
		
		// Reset pair knots
		this->PairKnots.Reset();
        
		typename Base::FValidKnotSearchParams SearchParams;
		SearchParams.bSearchLeft = false;	// we are appending repeatedly, we want insertion order to be predictable (always go after conflicting knots).

		typename Base::FKnotSearchCache SearchCache{ this->PairKnots };

		const auto InsertKnotAndUpdateCache = [&](uint32 InMultiplicity)
		{
			const float KnotValue = this->GetNearestAvailableKnotValue(SearchParams, SearchCache);
			SearchCache.KnotValuesSet.Add(Param::NormalizeKey(KnotValue));
			this->InsertKnot(FKnot(KnotValue, InMultiplicity));
		};

		constexpr int32 EndMult = Degree + 1;
		constexpr int32 InteriorMult = Degree;
        if (!bClosed)
        {
            // OPEN:  start mult=4, interior mult=3, end mult=4
            // Total knots = 4 + (NumSegments - 1) * 3 + 4
    
            // Add start knot with multiplicity EndMult = 4
            SearchParams.DesiredParameter = 0.f;
            InsertKnotAndUpdateCache(EndMult);
            
            // Calculate accumulated distances for internal knots
            float AccumLength = 0.0f;
            for (int32 i = 0; i < NumSegments - 1; ++i) 
            {
                if (i < SegmentLengths.Num())
                {
                    AccumLength = SafeAdd(AccumLength, SegmentLengths[i]);
                    
                    // Use accumulated length as the desired knot value
                    SearchParams.DesiredParameter = AccumLength;
                    
                    // Interior knots at segment boundaries with multiplicity 3
                    InsertKnotAndUpdateCache(InteriorMult);
                }
            }
    
            // Final end knot with multiplicity 4
            SearchParams.DesiredParameter = SafeAdd(
                AccumLength,
                SegmentLengths.Num() > 0 ? SegmentLengths.Last() : 0.0f);
    
            InsertKnotAndUpdateCache(EndMult);
        }
        else
        {
            // CLOSED:
            // All boundaries behave like interior ones, multiplicity = InteriorMult = 3.
		    // We create one boundary per segment (at its start) and store the
		    // total loop length in LoopKnotDelta instead of inserting a
		    // separate closing knot.
    
            float AccumLength = 0.0f;
    
            // Boundaries 0 .. NumSegments-1 at starts of each segment
            for (int32 BoundaryIdx = 0; BoundaryIdx < NumSegments; ++BoundaryIdx)
            {
                SearchParams.DesiredParameter = AccumLength;
                InsertKnotAndUpdateCache(InteriorMult);
    
                if (BoundaryIdx < SegmentLengths.Num())
                {
                	// If this is the closing segment (last one), remember its param length
                	if (BoundaryIdx == NumSegments - 1)
                	{
                		LoopKnotDelta = SegmentLengths[BoundaryIdx];
                	}

                	AccumLength = SafeAdd(AccumLength, SegmentLengths[BoundaryIdx]);
                }
            }
        	if (NumSegments == 0 || SegmentLengths.Num() == 0)
        	{
        		LoopKnotDelta = 0.0f;
        	}
        }
        // --------------------------------------------------------------------

		// Mark flat knots cache as dirty
		this->MarkFlatKnotsCacheDirty();
	}

    virtual void FindWindow(float Parameter, FWindow& OutWindow, FWindowStore& Scratch) const override
    {
		OutWindow = {};
		const int32 NumAnchors = GetNumAnchorPoints();
		if (NumAnchors < 2)
		{
			return;
		}

		int32 SegmentIndex;
		float LocalT;
		if (!MapGlobalParameterToLocalSegment(Parameter, SegmentIndex, LocalT))
		{
			return;
		}

		if (!BuildRawWindowForSegment(SegmentIndex, OutWindow))
		{
			return;
		}

		if (FindWindowOverrideFn)
		{
			const FInterval1f SegmentRange = GetSegmentParameterRange(SegmentIndex);
			FindWindowOverrideFn(OutWindow, SegmentIndex, SegmentRange, Scratch);
		}
    }

    virtual ValueType InterpolateWindow(TArrayView<const ValueType* const> Window, float Parameter) const override 
    {		
        if (Window.Num() < 4)
        {
			return Math::FSplineValidation::GetDefaultValue<ValueType>();
        }

    	int32 SegmentIndex;
    	float LocalT;
		if (!MapGlobalParameterToLocalSegment(Parameter, SegmentIndex, LocalT))
		{
			return Math::FSplineValidation::GetDefaultValue<ValueType>();
		}

        return TSplineInterpolationPolicy<ValueType>::InterpolateCubic(Window, LocalT);
    }

	/**
	 * Finds the local parameter on a segment closest to the given position
	 * 
	 * @param SegmentIndex Index of the segment
	 * @param Position Position to find closest point to
	 * @param OutSquaredDistance Output parameter for squared distance
	 * @return Local parameter [0,1] within the segment
	 */
	float FindLocalParameterNearestToPosition(
		int32 SegmentIndex,
		const ValueType& Position, 
		float& OutSquaredDistance) const
    {
    	int32 NumSegments = GetNumberOfSegments();
    	// Validate segment index
    	if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
    	{
    		OutSquaredDistance = TNumericLimits<float>::Max();
    		return 0.0f;
    	}
    
    	// Get global parameter nearest to position
    	float GlobalParam = FindNearestOnSegment(Position, SegmentIndex, OutSquaredDistance);
		
    	// Convert to local parameter
    	FInterval1f SegmentRange = GetSegmentParameterRange(SegmentIndex);
    	float SegmentLength = SegmentRange.Max - SegmentRange.Min;
    
    	if (SegmentLength == 0.f)
    		return 0.0f;
        
    	return (GlobalParam - SegmentRange.Min) / SegmentLength;
    }
	
	/**
	 * Checks if the spline is actually closed, which is semantically different from IsClosedLoop for 0 and 1 point splines.
	 */
	bool IsActuallyClosed() const
	{
		return this->IsClosedLoop() && GetNumAnchorPoints() > 1;
	}

	/**
	 * Checks if a segment index identifies the closing segment
	 * @param SegmentIndex - The index to check
	 * @return true if the segment is the closing segment
	 */
	bool IsClosingSegment(int32 SegmentIndex) const
	{
		return IsActuallyClosed() && (SegmentIndex == GetNumAnchorPoints() - 1);
	}

	/**
	 * Checks if a segment index is valid
	 * @param Index - Index to check
	 * @return true if the index is valid
	 */
	bool IsValidSegmentIndex(int32 Index) const
    {
    	int32 NumSegments = GetNumberOfSegments();
    	return Index >= 0 && Index < NumSegments;
    }

	/**
	 * Helper method to add the first segment to the spline
	 * @param ControlPoint - Bezier control point to insert
	 * @param OutPointIndex - Index of the newly created bezier anchor point
	 * @return true if the points were added, false otherwise
	 */
	bool InitializeFirstSegment(
		const ValueType& ControlPoint,
		int32& OutPointIndex)
    {
		const int32 NumAnchors = GetNumAnchorPoints();
		// 1) No anchors yet: create A0 only, no segment.
		if (NumAnchors == 0)
		{
			// Zero handles: In0 = A0, Out0 = A0
			AppendAnchor(/*In0*/ ControlPoint, /*A0*/ ControlPoint, /*Out0*/ ControlPoint);
			OutPointIndex = 0;
			return true;
		}

		// 2) One anchor exists, adding this point will create the first segment.
		if (NumAnchors == 1)
		{
			const ValueType& A0 = Base::Values[P0Idx(0)];

			// Simple auto-tangent guess between A0 and new point
			ValueType Dir = ControlPoint - A0;
			ValueType P0  = A0;
			ValueType P3  = ControlPoint;
			ValueType P1  = P0 + Dir * ValueType(0.33f);
			ValueType P2  = P0 + Dir * ValueType(0.66f);
	        
    		// Add the first segment
    		SetControlPoints({P0, P1, P2, P3}, EParameterizationPolicy::Centripetal);
    		OutPointIndex = 1;
    		return true;
    	}

		// 3) We already have at least one segment – let caller take the normal path.
    	return false;
    }

	/**
     * Prepends a point to the spline at the beginning.
     * The new point will be connected to the first segment.
     * @param Position The position of the new point
     * @param ParameterizationPolicy How to distribute Knots
     * @return Index of the new segment
     */
    int32 PrependPoint(
		const ValueType& Position,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
	{
		const ValueType& P3 = this->Values[AnchorBase(0) + 1];

		// Calculate reasonable auto-tangents
		ValueType Dir = P3 - Position;
		ValueType P1 = Position + Dir * 0.33f;
		ValueType P2 = Position + Dir * 0.66f;
    
		// Add the segment by reusing existing code
		int32 NewIndex = AddBezierSegmentInternal(0, Position, P1, P2, P3, ParameterizationPolicy, false);
		check (NewIndex == 0);
		return NewIndex;
	}

	/**
	 * Appends a point to the end of the spline.
	 * Creates a new cubic Bezier segment connecting the last point to the new point.
	 * 
	 * @param Position The position of the new point
	 * @param ParameterizationPolicy How to distribute Knots
	 * @return Index of the new segment
	 */
	int32 AppendPoint(
		const ValueType& Position,
		EParameterizationPolicy ParameterizationPolicy)
	{
		const int32 NumAnchors = GetNumAnchorPoints();
		const int32 LastAnchorIdx = NumAnchors - 1;

		// Append - create a point at the end
		const ValueType& P0 = this->Values[AnchorBase(LastAnchorIdx) + 1];

        
		// Calculate reasonable auto-tangents
		ValueType Dir = Position - P0;
		ValueType P1 = P0 + Dir * 0.33f;
		ValueType P2 = P0 + Dir * 0.66f;

		int32 NumSegments = GetNumberOfSegments();
		// Add the segment
		int32 NewIndex = AddBezierSegmentInternal(NumSegments, P0, P1, P2, Position, ParameterizationPolicy/*, StartParam*/);

		return NewIndex;
	}
	
	/**
	 * Helper to compute segment length based on parameterization policy
	 */
	float ComputeSegmentLength(
		const ValueType& P0,
		const ValueType& P3,
		EParameterizationPolicy ParameterizationPolicy)
    {
    	switch (ParameterizationPolicy)
    	{
    	case EParameterizationPolicy::ChordLength:
    		return static_cast<float>(Math::Distance(P0, P3));
    	case EParameterizationPolicy::Centripetal:
    		return static_cast<float>(Math::CentripetalDistance(P0, P3));
    	case EParameterizationPolicy::Uniform:
    	default:
			return 1.0f;
    	}
    }

	/**
	 * Applies multiplicity to the internal knots based on the spline's degree
	 */
	void ApplyInternalKnotsMultiplicity()
	{
		// fix internal knots to be clamped to Degree
		for (int32 i = 1; i < Base::PairKnots.Num() - 1; ++i)
		{
			Base::PairKnots[i].Multiplicity = Degree;
		}
	}

	int32 AddBezierSegmentInternal(
		int32 SegmentIndex,
		const ValueType& P0,
		const ValueType& P1, 
		const ValueType& P2, 
		const ValueType& P3,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal,
		bool bAppendToSegment = true) // true = connect to end, false = connect to start
	{
		const int32 NumAnchors  = GetNumAnchorPoints();
	    const int32 NumSegments = GetNumberOfSegments();

	    // Clamp requested slot into legal insertion range
	    SegmentIndex = FMath::Clamp(SegmentIndex, 0, NumSegments);

		auto FixKnots = [this](EParameterizationPolicy Policy)
		{
			this->ApplyClampedKnotsMultiplicity();
			ApplyInternalKnotsMultiplicity();

			if (IsActuallyClosed())
			{
				RefreshClosingKnot(Policy);
			}
		};

	    // Measure for spacing when we do need to place a new boundary knot
	    const float SegLen = ComputeSegmentLength(P0, P3, ParameterizationPolicy);

	    // ===== CASE A: first-ever segment (no anchors yet) =====
	    if (NumAnchors == 0)
	    {
	        // Seed A0 from P0.
	        // IMPORTANT: make In0 a zero-handle by setting it equal to A0.
	        // (We cannot infer a real incoming handle for A0 from {P0,P1,P2,P3} of the *first* segment.)
	        AppendAnchor(/*In0*/ P0, /*A0*/ P0, /*Out0*/ P1);

	        // Append A1 from {P2,P3}. Out1 is a zero-handle placeholder (equal to A1)
	        AppendAnchor(/*In1*/ P2, /*A1*/ P3, /*Out1*/ P3);

	        // Build a minimal clamped knot vector for 1 segment (open):
	        this->ResetKnotVector();
	        const int32 EndMult = Degree + 1;
	        this->InsertKnot(FKnot(0.0f, EndMult));
	        this->InsertKnot(FKnot(SegLen, EndMult));
	    	FixKnots(ParameterizationPolicy);

	        return 0; // the first (and only) segment index
	    }

	    // ===== CASE B: append at tail =====
	    const bool bAppendAtTail = bAppendToSegment && (SegmentIndex >= NumSegments);
	    if (bAppendAtTail)
	    {
	        const int32 Last = NumAnchors - 1;

	        // Set Out_last from P1
	        SetHandleOutOfAnchor(Last, P1);

	        // Add new tail anchor from {P2,P3}; Out_new is zero-handle until more segments arrive
	        AppendAnchor(/*In_n*/ P2, /*A_n*/ P3, /*Out_n*/ P3);

	        // Insert a new boundary knot at the end (incremental)
	        const float Kprev         = this->PairKnots.IsEmpty() ? 0.f : this->PairKnots.Last().Value;
	        const float NextByLength  = Kprev + SegLen;
	        const float NextByStep    = UE::Geometry::Spline::Param::NextDistinct(Kprev);
	        const float Knew          = FMath::Max(NextByLength, NextByStep);
	        this->InsertKnot(FKnot(Knew, Degree));

	    	FixKnots(ParameterizationPolicy);
	        return NumSegments; // newly appended segment index
	    }

	    // ===== CASE C: prepend at head =====
	    const bool bPrependAtHead = (!bAppendToSegment && SegmentIndex == 0);
	    if (bPrependAtHead)
	    {
	        // Insert new head anchor built from P0,P1
	        InsertAnchorAt(/*At*/ 0, /*In_-1*/ P0, /*A_-1*/ P0, /*Out_-1*/ P1);

	        // Old head is now anchor 1 — set its In_1 from P2
	        SetHandleInOfAnchor(/*i=1*/ 1, P2);

	        // Insert a boundary knot at the start (decremental)
	        const float Kfirst        = this->PairKnots.IsEmpty() ? 0.f : this->PairKnots[0].Value;
	        const float PrevByLength  = Kfirst - SegLen;
	        const float PrevByStep    = UE::Geometry::Spline::Param::PrevDistinct(Kfirst);
	        const float Knew          = FMath::Min(PrevByLength, PrevByStep);
	        this->InsertKnot(FKnot(Knew, Degree));

	    	FixKnots(ParameterizationPolicy);
	        return 0;
	    }

	    // ===== CASE D: insert in the middle (between A_s and A_{s+1}) =====
	    //   We don’t touch knots here; caller will InsertKnot(TargetParam).
	    {
	        const int32 s = FMath::Clamp(SegmentIndex, 0, FMath::Max(0, NumSegments - 1));

	        // Left anchor’s Out_s comes from P1
	        SetHandleOutOfAnchor(s, P1);

	        // Insert new anchor at s+1 from {P2,P3}; Out_new is zero-handle
	        InsertAnchorAt(/*At*/ s+1, /*In*/ P2, /*A*/ P3, /*Out*/ P3);

			FixKnots(ParameterizationPolicy);
	        return s;
	    }
	}

private:

	/** This is the last segment fetched by parameter. Used to accelerate predictable sampling patterns. */
	mutable int32 LastEvaluatedSegment = INDEX_NONE;
	
	/** Optional override for FindWindow*/
	FFindWindowOverride FindWindowOverrideFn = nullptr;

	/** Length of the closing segment’s parameter interval. Only meaningful when IsActuallyClosed() == true. */
	float LoopKnotDelta = 1.f;
};


template<> 
inline float TPolyBezierSpline<FQuat>::PointDistanceSqToSegmentBBox(const ValueType& Point, int32 SegmentIndex) const
{
	return 0;
}

template<> 
inline float TPolyBezierSpline<float>::PointDistanceSqToSegmentBBox(const ValueType& Point, int32 SegmentIndex) const
{
	return 0;
}

// Common type definitions
using FPolyBezierSpline2f = TPolyBezierSpline<FVector2f>;
using FPolyBezierSpline3f = TPolyBezierSpline<FVector3f>;
using FPolyBezierSpline2d = TPolyBezierSpline<FVector2d>;
using FPolyBezierSpline3d = TPolyBezierSpline<FVector3d>;
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE

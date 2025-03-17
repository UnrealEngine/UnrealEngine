// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BSpline.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
/**
 * Custom evaluator for PolyBezier splines.
 * Handles parameter mapping and control point selection for proper Bezier evaluation.
 */
template<typename T, int32 D>
class TPolyBezierEvaluator : public TBSplineEvaluator<T, D, 3>
{	
	using ValueType = typename TChooseVectorType<T, D>::Type;
	using Base = TBSplineEvaluator<T, D, 3>;

    
public:
    TPolyBezierEvaluator():
        Base()
    {
        this->SetClampedEnds(true);
    }

	/**
	 * Reparameterizes the spline based on the provided points and mode
	 * @param Mode - New parameterization mode
	 * @param Points - Array of control points to use for reparameterization
	 * @return 
	 */
	bool Reparameterize(EParameterizationPolicy Mode, TArrayView<const TStorageEntry<ValueType>> Points)
    {
        const int32 NumValues = Points.Num();

        const int32 NumKnots = this->GetExpectedNumKnots(NumValues);
                
        switch (Mode)
        {
            case EParameterizationPolicy::ChordLength:
            case EParameterizationPolicy::Centripetal:
        	    GenerateDistanceKnotsForBezier(Mode, Points, NumKnots);
                break;
            
            case EParameterizationPolicy::Uniform:
			default:
                GenerateBezierKnots(NumValues);
                break;
                
        }
    	
    	UE_LOG(LogSpline, Verbose, TEXT("Set Custom knot vector - Points: %d, Knots: %d, Mode: %d"),
					   NumValues,  this->KnotVector.Num(), static_cast<int32>(Mode));
    	for (int32 i = 0; i < this->KnotVector.Num(); ++i)
    	{
    		UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, this->KnotVector[i]);
    	}
        return true;
    }
    
    /**
     * Serializes evaluator data to/from an archive
     * @param Ar - Archive to serialize to/from
     */
    virtual void Serialize(FArchive& Ar) override
    {
        // Serialize base evaluator first
        Base::Serialize(Ar);
    }
    
    virtual TUniquePtr<TBaseEvaluator<ValueType>> Clone() const override
    {
        return MakeUnique<TPolyBezierEvaluator<T, D>>(*this);
    }
    
    virtual int32 GetDegree() const override { return 3; }

    virtual TArray<const ValueType*> FindWindow(TArrayView<const TStorageEntry<ValueType>> Entries, float Parameter) const override
    {
        TArray<const ValueType*> Window;
        if (Entries.Num() < 4)  // Need at least one complete Bezier segment
        {
            return Window;
        }

        // Map parameter to parent space and handle bounds
        const float ParentParam = this->MapToParentSpace(Parameter);
        
        // Find which segment we're in
    	const int32 NumSegments = Entries.Num() / 4;
        const float ClampedParam = FMath::Clamp(ParentParam, 0.0f, NumSegments);
        int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), static_cast<int32>(NumSegments) - 1);

        if (this->IsClosedLoop())
        {
            // For closed loop, wrap the segment index
            SegmentIndex = SegmentIndex % NumSegments;
            if (SegmentIndex < 0) SegmentIndex += NumSegments;
        }
        
        // Each Bezier segment has exactly 4 control points
        const int32 BaseIndex = SegmentIndex * 4;
        Window.Reserve(4);

        if (this->IsClosedLoop())
        {
            // Handle wrapping for closed loop
            const int32 NumPoints = Entries.Num();
            auto WrapIndex = [NumPoints](int32 Index) -> int32
            {
                return ((Index % NumPoints) + NumPoints) % NumPoints;
            };

            Window.Add(&Entries[WrapIndex(BaseIndex)].Value);     // P0 
            Window.Add(&Entries[WrapIndex(BaseIndex + 1)].Value); // P1
            Window.Add(&Entries[WrapIndex(BaseIndex + 2)].Value); // P2
            Window.Add(&Entries[WrapIndex(BaseIndex + 3)].Value); // P3
        }
        else
        {
            // Standard case - no wrapping
            if (BaseIndex + 3 >= Entries.Num())
            {
                return Window;
            }
            Window.Add(&Entries[BaseIndex].Value);     // P0 
            Window.Add(&Entries[BaseIndex + 1].Value); // P1
            Window.Add(&Entries[BaseIndex + 2].Value); // P2
            Window.Add(&Entries[BaseIndex + 3].Value); // P3
        }

        return Window;
    }

    virtual ValueType InterpolateWindow(TArrayView<const ValueType* const> Window, float Parameter) const override
    {
        if (Window.Num() < 4)
        {
            return ValueType();
        }

        // Map to parent space (segment space)
        const float ParentParam = this->MapToParentSpace(Parameter);

    	const int32 NumValues = this->GetNumValuesFromKnots();
    	int32 NumSegments = NumValues / 4;
        // If we're at the last point exactly, just return it
        if (ParentParam >= static_cast<float>(NumSegments))
        {
            return *Window[3];  // Last control point (P3) of final Bezier segment
        }
        
        // Get local parameter within segment [0,1]
        const float LocalT = FMath::Frac(ParentParam);

        // Calculate Bernstein basis functions
        const float t = LocalT;
        const float OneMinusT = 1.0f - t;
        const float t2 = t * t;
        const float OneMinusT2 = OneMinusT * OneMinusT;

        // Cubic Bernstein polynomials
        const float Basis[4] =
        {
            OneMinusT * OneMinusT2,     // (1-t)³
            3.0f * t * OneMinusT2,      // 3t(1-t)²
            3.0f * t2 * OneMinusT,      // 3t²(1-t)
            t * t2                      // t³
        };

        return TSplineInterpolationPolicy<ValueType>::InterpolateWithBasis(Window, Basis);
    }

    /** 
     * Evaluate nth derivative at parameter
     * @tparam Order - The derivative order (0 = position, 1 = first derivative, etc.)
     * @param Entries - Spline control points
     * @param Parameter - Parameter in normalized space [0,1]
     * @return nth derivative vector
     */
    template<int32 Order>
    ValueType EvaluateDerivative(
        TArrayView<const TStorageEntry<ValueType>> Entries,
        float Parameter) const
    {
        // Order 0 is just regular evaluation
	    if constexpr (Order == 0)
	    {
	        return InterpolateWindow(FindWindow(Entries, Parameter), Parameter);
	    }

	    // Map to parent space
	    const float MappedParam = Base::MapToParentSpace(Parameter);
	    
		// Get window for the current parameter
	    TArray<const ValueType*> Window = FindWindow(Entries, Parameter);
	    if (Window.Num() < 4)  // Need all 4 control points for a cubic Bezier
	    {
	        return ValueType();
	    }

    	int32 NumSegments = Entries.Num() / 4;
	    // Find segment index and local parameter
	    const float ClampedParam = FMath::Clamp(MappedParam, 0.0f, static_cast<float>(NumSegments));
	    int32 SegmentIndex;
		float LocalT;
    	
    	// Correctly handle exact segment boundary cases
    	if (ClampedParam == static_cast<float>(NumSegments)) 
    	{
    		// If exactly at the end of the last segment
    		LocalT = 1.0f;
    		SegmentIndex = NumSegments - 1;
    	}
    	else
    	{
    		SegmentIndex = FMath::FloorToInt(ClampedParam);
    		LocalT = ClampedParam - static_cast<float>(SegmentIndex);
    	}
		        
	    // For PolyBezier, each segment is normalized to unit parameter space
	    const float SegmentScale = 1.0f;
	    
	    // Compute the derivative with proper scaling
	    return Math::TBezierDerivativeCalculator<ValueType, Order>::Compute(
	        Window, LocalT, SegmentScale);
    }

	/**
	 * Alternative implementation that leverages B-spline properties for cubic Bezier curves
	 * A cubic Bezier curve is a B-spline of degree 3 with a specific knot vector
	 */
	template<int32 Order>
	ValueType EvaluateDerivativeAsBSpline(
		TArrayView<const TStorageEntry<ValueType>> Entries,
		float Parameter) const
    {
    	// Order 0 is just regular evaluation
    	if constexpr (Order == 0)
    	{
    		return InterpolateWindow(FindWindow(Entries, Parameter), Parameter);
    	}

    	// Map to parent space
    	const float MappedParam = Base::MapToParentSpace(Parameter);
    
    	// Find segment index and local parameter
    	int32 NumSegments = Entries.Num() / 4;
    	const float ClampedParam = FMath::Clamp(MappedParam, 0.0f, static_cast<float>(NumSegments));
    	const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), NumSegments - 1);
    	const float LocalT = ClampedParam - static_cast<float>(SegmentIndex); // Parameter [0,1] within segment
    
    	// For a cubic Bezier segment, construct the appropriate knot vector
    	TArray<float> KnotVector;
    	KnotVector.SetNum(8); // For a cubic B-spline with one segment
    
    	// Knot vector for this segment (clamped at both ends)
    	for (int32 i = 0; i < 4; ++i)
    		KnotVector[i] = 0.0f;  // [0,0,0,0]
    
    	for (int32 i = 4; i < 8; ++i)
    		KnotVector[i] = 1.0f;  // [1,1,1,1]
    
    	// Get control points for this segment
    	TArray<const ValueType*> Window = FindWindow(Entries, Parameter);
    
    	// For a cubic Bezier curve represented as a B-spline, the span is always 3
    	const int32 Span = 3;
    
    	// Compute the derivative using B-spline methods
    	return Math::TBSplineDerivativeCalculator<ValueType, Order>::Compute(
			Window, KnotVector, Span, LocalT, 3);
    }
	/**
	 * Override SetParentSpaceRange to update segment structure accordingly
	 * @param InStart - New start parameter
	 * @param InEnd - New end parameter
	 */
	virtual void SetParentSpaceRange(float InStart, float InEnd) override
    {
    	float OldStart = this->ParentStart;
    	float OldEnd = this->ParentEnd;
    
    	// Only proceed if there's an actual change
    	if (FMath::IsNearlyEqual(OldStart, InStart) && FMath::IsNearlyEqual(OldEnd, InEnd))
    	{
    		return;
    	}
    
    	// Call base implementation to update the parameter range
    	Base::SetParentSpaceRange(InStart, InEnd);
    
    }
	
    virtual float GetParentSpaceMapping(float NormalizedParam) const override
    {
    	int32 NumValues = this->GetNumValuesFromKnots();
        int32 NumSegments = NumValues / 4;
        return NormalizedParam * static_cast<float>(NumSegments);
    }

    virtual float GetNormalizedSpaceMapping(float ParentParam) const override
    {
    	int32 NumValues = this->GetNumValuesFromKnots();
    	int32 NumSegments = NumValues / 4;
        return NumSegments > 0 ? ParentParam / static_cast<float>(NumSegments) : 0.0f;
    }

	/**
	 * Helper to insert local knots for a segment boundary.
	 * For clamped splines, internal boundaries typically should have a multiplicity equal
	 * to the degree rather than the clamped endpoint multiplicity.
	 * @param StartParam - Start parameter of the segment
	 * @param EndParam - End parameter of the segment
	 */
	void InsertLocalKnots(float StartParam, float EndParam)
	{
		if (this->bClampEnds)
		{
			// Desired multiplicity for an internal knot might be Degree
			const int32 DesiredInternalMultiplicity = GetDegree();

			int32 StartMult = this->GetKnotMultiplicity(StartParam);
			if (StartMult < DesiredInternalMultiplicity)
			{
				this->InsertKnot(StartParam, DesiredInternalMultiplicity - StartMult);
			}

			int32 EndMult = this->GetKnotMultiplicity(EndParam);
			if (EndMult < DesiredInternalMultiplicity)
			{
				this->InsertKnot(EndParam, DesiredInternalMultiplicity - EndMult);
			}
		}
		else
		{
			// For unclamped splines, simply insert one knot at each boundary.
			this->InsertKnot(StartParam, 1);
			this->InsertKnot(EndParam, 1);
		}
	}
private:
	
    /**
     * Computes chord or centripetal distances between segment endpoints (P0 to P3).
     * Uses those distances to build a proportional knot vector with the proper multiplicities for each Bézier segment.
     * @param Mode - Knot generation mode to use
     * @param Points - Control points for distance-based generation
     * @param NumKnots - Total number of knots needed
     */
    void GenerateDistanceKnotsForBezier(EParameterizationPolicy Mode, TArrayView<const TStorageEntry<ValueType>> Points, int32 NumKnots)
    {
        // For a Bezier spline, the control points don't all lie on the curve
        // So we need to compute chord lengths between segment endpoints only
    	int NumSegments = Points.Num() / 4;
    	
        TArray<float> SegmentLengths;
        SegmentLengths.Reserve(NumSegments);
        float TotalLength = 0.0f;
        
        for (int32 i = 0; i < NumSegments; ++i)
        {
            const int32 StartIndex = i * 4;
            const int32 EndIndex = StartIndex + 3;
            
            if (EndIndex < Points.Num())
            {
                float Length;
                
                // Use appropriate distance calculation based on knot mode
                if (Mode == EParameterizationPolicy::Centripetal)
                {
                    // Square root of distance for centripetal mode
                    Length = FMath::Sqrt(static_cast<float>((Points[EndIndex].Value - Points[StartIndex].Value).Size()));
                }
                else // Chord length mode
                {
                    // Actual distance for chord length mode
                    Length = static_cast<float>((Points[EndIndex].Value - Points[StartIndex].Value).Size());
                }
                
                SegmentLengths.Add(Length);
                TotalLength += Length;
            }
        }
        
        // Now create a knot vector that respects:
        // 1. Bezier segment structure (knot multiplicity)
        // 2. Proportional chord/centripetal lengths
        
        TArray<float> DistanceKnots;
        DistanceKnots.SetNum(NumKnots);
        
        int32 CurrentKnot = 0;

        // Start knots with multiplicity 4
        for (int32 i = 0; i < 4; ++i)
        {
            DistanceKnots[CurrentKnot++] = 0.0f;
        }
        
        // Calculate accumulated distances for internal knots
        float AccumLength = 0.0f;
        for (int32 i = 0; i < NumSegments - 1; ++i) // -1 because we don't need knots at the very end
        {
            if (i < SegmentLengths.Num())
            {
                AccumLength += SegmentLengths[i];
                
                // Use normalized accumulated length as the knot value
                const float t = TotalLength > UE_SMALL_NUMBER ? 
                    (AccumLength / TotalLength) * static_cast<float>(NumSegments) : // Scale to match segment count
                    static_cast<float>(i + 1);										// Fallback to uniform if total length ~ 0
                
                // Interior knots at segment boundaries with multiplicity 3
                for (int32 j = 0; j < 3; ++j)
                {
                    DistanceKnots[CurrentKnot++] = t;
                }
            }
        }

        // End knots with multiplicity 4
        const float EndKnot = static_cast<float>(NumSegments);
        while (CurrentKnot < NumKnots)
        {
            DistanceKnots[CurrentKnot++] = EndKnot;
        }

        // Set the knot vector
        this->KnotVector = DistanceKnots;
    }

    /**
     * Generates a standard Bezier-compatible knot vector
     */
    void GenerateBezierKnots(int32 NumValues)
    {
    	int32 NumSegments = NumValues / 4;
        // For Bezier curves:
        // - Each segment has degree 3
        // - For closed loop, we need n + 2*p + 1 knots where:
        //   n = number of control points
        //   p = degree (3 for cubic Bezier)
        const int32 NumKnots = this->GetExpectedNumKnots(NumValues);             // normal case: n + p + 1 where p = 3
        
        // Set up knot vector with multiple knots at segment boundaries
        TArray<float> BezierKnots;
        BezierKnots.SetNum(NumKnots);
        
        int32 CurrentKnot = 0;

        // Start knots with multiplicity 4
        for (int32 i = 0; i < 4; ++i)
        {
            BezierKnots[CurrentKnot++] = 0.0f;
        }

        // For closed loop, add an extra segment to connect back to start
        const int32 NumSegmentsToProcess = this->IsClosedLoop() ? (NumSegments + 1) : NumSegments;

        // Interior knots at segment boundaries with multiplicity 3
        for (int32 i = 1; i < NumSegmentsToProcess; ++i)
        {
            const float t = static_cast<float>(i);
            for (int32 j = 0; j < 3; ++j)
            {
                BezierKnots[CurrentKnot++] = t;
            }
        }

        // End knots with multiplicity 4
        const float EndKnot = static_cast<float>(NumSegmentsToProcess);
        while (CurrentKnot < NumKnots)
        {
            BezierKnots[CurrentKnot++] = EndKnot;
        }

        // Set the knot vector
        this->KnotVector = BezierKnots;
    }
};

/**
 * A PolyBezier spline that represents a sequence of connected cubic Bezier curves.
 * Uses composition with BSpline and custom evaluator for implementation.
 */
template<typename ScalarType, int32 Dimensions>
class TPolyBezierSpline: public TSplineBase<ScalarType, Dimensions, TPolyBezierEvaluator<ScalarType, Dimensions>>
{
public:
    using ValueType = typename TChooseVectorType<ScalarType, Dimensions>::Type;
    using FEvaluator = TPolyBezierEvaluator<ScalarType, Dimensions>;
    using Base = TSplineBase<ScalarType, Dimensions, TPolyBezierEvaluator<ScalarType, Dimensions>>;

	/**
	 * Primary constructor that requires a cubic Bezier segment 
	 */
	TPolyBezierSpline(
		const ValueType& P0, 
		const ValueType& P1, 
		const ValueType& P2, 
		const ValueType& P3,
		EParameterizationPolicy Parameterization = EParameterizationPolicy::Uniform)
	: Base(MakeUnique<TPolyBezierEvaluator<ScalarType, Dimensions>>())
	{
		// Add the initial segment
		AddBezierSegmentInternal(P0, P1, P2, P3, 0, Parameterization);
		Reparameterize(Parameterization);
	}
    
    // Virtual destructor
    virtual ~TPolyBezierSpline() = default;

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
    static TPolyBezierSpline<ScalarType, Dimensions> CreateLine(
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
        
        TPolyBezierSpline<ScalarType, Dimensions> Result(P0, P1, P2, P3);
        Result.Reparameterize(EParameterizationPolicy::Uniform);
        return Result;
    }
    
    // Create a circular arc with given center, radius, and angle range
    static TPolyBezierSpline<ScalarType, Dimensions> CreateCircleArc(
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
           if (AnglePerSegment > PI/4)
           {
               NumSegments = FMath::CeilToInt(AngleSpan / (PI/4));
               AnglePerSegment = AngleSpan / static_cast<float>(NumSegments);
           }
           
           // Pre-compute all points along the arc for exact positioning
           TArray<ValueType> Points;
           Points.SetNum(NumSegments + 1);
           
           for (int32 i = 0; i <= NumSegments; i++)
           {
               ScalarType Angle = StartAngle + (static_cast<float>(i) * AnglePerSegment);
               Points[i] = Center + ValueType(
                   Radius * FMath::Cos(Angle),
                   Radius * FMath::Sin(Angle),
                   0);
           }
           
           // Calculate first segment with precise tangents
           ValueType P0 = Points[0];
           ValueType P3 = Points[1];
           
           // Get normalized direction vectors from center to points
           ValueType Dir0 = (P0 - Center).GetSafeNormal();
           ValueType Dir3 = (P3 - Center).GetSafeNormal();
           
           // Calculate perpendicular vectors (normalized)
           ValueType Perp0 = ValueType(-Dir0.Y, Dir0.X, 0);
           ValueType Perp3 = ValueType(-Dir3.Y, Dir3.X, 0);
           
           // Calculate precise tangent scale
           ScalarType TangentScale = Radius * (ScalarType(4.0)/ScalarType(3.0)) * 
                                    FMath::Tan(AnglePerSegment / ScalarType(4.0));
           
           // Create control points with exact perpendicular tangents
           ValueType P1 = P0 + Perp0 * TangentScale;
           ValueType P2 = P3 - Perp3 * TangentScale;
           
           // Create spline with first segment
           TPolyBezierSpline<ScalarType, Dimensions> Result(P0, P1, P2, P3);
           
           // Add remaining segments with carefully calculated control points
           for (int32 i = 1; i < NumSegments; i++)
           {
               P0 = Points[i];
               P3 = Points[i+1];
               
               // Calculate exact perpendicular vectors for this segment
               Dir0 = (P0 - Center).GetSafeNormal();
               Dir3 = (P3 - Center).GetSafeNormal();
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
    static TPolyBezierSpline<ScalarType, Dimensions> CreateCircle(
        const ValueType& Center,
        float Radius,
        int32 NumSegments = 4)
    {
		// Ensure reasonable segment count
		NumSegments = FMath::Max(4, NumSegments);
    
		// Create a full circle arc (0 to 2π)
		TPolyBezierSpline<ScalarType, Dimensions> Result = 
			CreateCircleArc(Center, Radius, 0.0f, 2.0f * PI, NumSegments);
    
		// Set as closed loop
		Result.SetClosedLoop(true);
    
		return Result;
    }
    
    // Create an ellipse with X and Y radii
    static TPolyBezierSpline<ScalarType, Dimensions> CreateEllipse(
        const ValueType& Center,
        float RadiusX,
        float RadiusY,
        int32 NumSegments = 4)
    {
        // Ensure at least 4 segments for good quality
	    if (NumSegments < 4) NumSegments = 4;
	    
	    // Calculate angle per segment
	    const float AnglePerSegment = 2.0f * PI / static_cast<float>(NumSegments);
	    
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
	    TPolyBezierSpline<ScalarType, Dimensions> Result(P0, P1, P2, P3);
	    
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

	/**
	 * Replaces all control points in the spline with the provided points.
	 * For a cubic Bezier spline, the number of points must be a multiple of 4 (or 4N-1 for open splines).
	 * 
	 * @param Points - Array of new control points
	 * @param ParameterizationPolicy - How to distribute parameters for the new segments
	 * @return True if the points were successfully set
	 */
	bool SetControlPoints(const TArray<ValueType>& Points, EParameterizationPolicy ParameterizationPolicy)
	{
	    // For a cubic Bezier spline, we need either:
	    // - 4N points for closed loop (4 points per segment)
	    // - 4N-1 points for open spline (last point is shared between segments)
	    const int32 NumPoints = Points.Num();
	    	    
	    // For open splines with 4N-1 points, the last control point of one segment 
	    // and the first control point of the next segment must be identical
	    const bool bIsClosedLoop = this->IsClosedLoop();

		// Need at least 2 points to add a valid segment
		if (NumPoints < 4)
		{
			UE_LOG(LogSpline, Warning, TEXT("SetControlPoints requires at least 4 points to add a valid segment. Got %d points."), NumPoints);
			return false;
		}
		
	    // Check if points array is valid for the spline type
	    if (bIsClosedLoop)
	    {
	        // For closed loops, we need a multiple of 4 points (complete segments)
	        if (NumPoints % 4 != 0)
	        {
	            UE_LOG(LogSpline, Warning, TEXT("Invalid point count for closed loop PolyBezier. Expected multiple of 4, got %d."), NumPoints);
	            return false;
	        }
	    }
	    else
	    {
	        // For open splines, we need 4N-1 points: 4 for first segment, 3 for each additional segment
	        // Equivalently: 1 + 3*NumSegments
	        // So NumSegments = (NumPoints - 1) / 3
	        // This means NumPoints - 1 must be divisible by 3
	        if ((NumPoints - 1) % 3 != 0 && NumPoints > 1)
	        {
	            UE_LOG(LogSpline, Warning, TEXT("Invalid point count for open PolyBezier. Expected 4N-1 (1 + 3*NumSegments), got %d."), NumPoints);
	            return false;
	        }
	    }
	    
	    // Clear existing points
	    this->Clear();
	    
	    // Calculate number of segments
	    int32 NumSegments;
	    if (bIsClosedLoop)
	    {
	        NumSegments = NumPoints / 4;
	    }
	    else
	    {
	        // For open splines: NumPoints = 1 + 3*NumSegments, so NumSegments = (NumPoints - 1) / 3
	        NumSegments = NumPoints > 0 ? (NumPoints - 1) / 3 + 1 : 0;
	    }
	    
	    // Add all segments
	    for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
	    {
	        const int32 BaseIndex = SegmentIndex * 4;
	        
	        // For each segment, we need 4 control points
	        ValueType P0, P1, P2, P3;
	        
	        if (SegmentIndex == 0 || bIsClosedLoop)
	        {
	            // For first segment or any segment in closed loop, get all 4 points
	            P0 = Points[BaseIndex % NumPoints];
	            P1 = Points[(BaseIndex + 1) % NumPoints];
	            P2 = Points[(BaseIndex + 2) % NumPoints];
	            P3 = Points[(BaseIndex + 3) % NumPoints];
	        }
	        else
	        {
	            // For subsequent segments in open spline, P0 is shared with the last P3
	            // and we only need 3 more points
	            P0 = this->GetValueAt(this->GetNumKeys() - 1); // Last point of previous segment
	            
	            // Get next 3 control points (P1, P2, P3) from the input array
	            // For segment i (i > 0), the points start at 1 + 3*(i-1)
	            const int32 InputStartIndex = 1 + 3 * (SegmentIndex - 1);
	            P1 = Points[InputStartIndex];
	            P2 = Points[InputStartIndex + 1];
	            P3 = Points[InputStartIndex + 2];
	        }
	        
	        // Add the segment
	        if (SegmentIndex == 0)
	        {
	            // For first segment, add all 4 points
	            this->AddBezierSegmentInternal(P0, P1, P2, P3, 0, ParameterizationPolicy);
	        }
	        else
	        {
	            // For subsequent segments, use AppendBezierSegment which only needs P1, P2, P3
	            this->AppendBezierSegment(P1, P2, P3, ParameterizationPolicy);
	        }
	    }
	    
	    // Set closed loop state and reparameterize
	    this->SetClosedLoop(bIsClosedLoop);
	    this->Reparameterize(ParameterizationPolicy);
	    
	    return true;
	}

	/**
	 * Adds multiple Bezier segments to the spline.
	 * 
	 * @param Points - Array of control points defining the new segments
	 * @param bAppend - If true, append to the end of spline; if false, prepend to the beginning
	 * @param ParameterizationPolicy - How to distribute parameters for the new segments
	 * @return True if the segments were successfully added
	 */
	bool AddBezierSegments(const TArray<ValueType>& Points, bool bAppend, EParameterizationPolicy ParameterizationPolicy)
	{
	    const int32 NumPoints = Points.Num();
	    
		// Need at least 2 points to add a valid segment
		if (NumPoints < 4)
		{
			UE_LOG(LogSpline, Warning, TEXT("AddBezierSegments requires at least 4 points to add a valid segment. Got %d points."), NumPoints);
			return false;
		}
	    
	    // If the spline is currently empty (even though it shouldn't be according to design), this is equivalent to SetControlPoints
	    if (this->GetNumKeys() == 0)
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
	    
	    // Check connection point
	    if (bAppend)
	    {
	        // First point of new segments should match the last point of existing spline
	        const ValueType& FirstNewPoint = Points[0];
	        const ValueType& LastExistingPoint = this->GetValueAt(this->GetNumKeys() - 1);
	        
	        // Check if the connection point is reasonably close
	        constexpr double ConnectionTolerance = 1e-4;
	        const double DistanceSquared = (LastExistingPoint - FirstNewPoint).SizeSquared();
	        if (DistanceSquared > ConnectionTolerance)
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
	        const ValueType& FirstExistingPoint = this->GetValueAt(0);
	        
	        // Check if the connection point is reasonably close
	        constexpr double ConnectionTolerance = 1e-4;
	        const double DistanceSquared = (LastNewPoint - FirstExistingPoint).SizeSquared();
	        if (DistanceSquared > ConnectionTolerance)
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
	    this->Reparameterize(ParameterizationPolicy);
	    
	    return true;
	}
    /**
     * Appends a Bezier segment using only 3 points (P1, P2, P3)
     * The start point (P0) is automatically inferred from the last point of the previous segment.
     * 
     * @param P1 First control point
     * @param P2 Second control point
     * @param P3 End point
     * @param ParameterizationPolicy How to distribute parameters
     * @return Index of the new segment
     */
    int32 AppendBezierSegment(
        const ValueType& P1, 
        const ValueType& P2, 
        const ValueType& P3, 
        EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
		// Get P0 from the last point of the previous segment
		ValueType P0 = Base::GetValueAt(Base::GetNumKeys() - 1);
    
		// Get current parameter range end
		float CurrentStart, CurrentEnd;
		this->GetEvaluator().GetParentSpaceRange(CurrentStart, CurrentEnd);
    
		// Use a parameter just past the current end to trigger append behavior
		float AppendParam = CurrentEnd + 0.1f;
    
		// Add segment with append behavior
		return AddBezierSegmentInternal(P0, P1, P2, P3, AppendParam, ParameterizationPolicy);
    }

    /**
     * Prepends a Bezier segment using only 3 points (P0, P1, P2)
     * The end point (P3) is automatically inferred from the first point of the existing spline.
     * 
     * @param P0 First control point
     * @param P1 Second control point
     * @param P2 Third control point
     * @param ParameterizationPolicy How to distribute parameters
     * @return Index of the new segment
     */
    int32 PrependBezierSegment(
		const ValueType& P0, 
		const ValueType& P1, 
		const ValueType& P2, 
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
	{
		// Get P3 from the first point of the existing spline
		ValueType P3 = Base::GetValueAt(0);
    
		// Get current parameter range start
		float CurrentStart, CurrentEnd;
		this->GetEvaluator().GetParentSpaceRange(CurrentStart, CurrentEnd);
    
		// Use a parameter just before the current start to trigger prepend behavior
		float PrependParam = CurrentStart - 0.1f;
    
		// Add segment with prepend behavior
		return AddBezierSegmentInternal(P0, P1, P2, P3, PrependParam, ParameterizationPolicy);
	}

    /**
     * Inserts a new point at the specified parameter along the spline.
     * Uses the specified parameterization policy to preserve attribute positions.
     * 
     * @param Parameter Parameter value [0,1] where to insert the point
     * @param Position Position for the new point
     * @param ParameterizationPolicy How to distribute parameters
     * @return The index of the newly created point
     */
    int32 InsertPoint(
        float Parameter, 
        const ValueType& Position,
        EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
        // Find segment to split
        const int32 NumSegments = GetNumSegments();
        if (NumSegments == 0)
        {
            // If no segments, just add this as the first point
            Base::AddValue(Position, 0.0f);
            return 0;
        }
        
        // Ensure parameter is in valid range
        Parameter = FMath::Clamp(Parameter, 0.0f, 1.0f);
            	
        float MappedParam = this->GetEvaluator().MapToParentSpace(Parameter);
    	const float ClampedParam = FMath::Clamp(MappedParam, 0.0f, static_cast<float>(NumSegments));
    	const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), NumSegments - 1);
    	const float LocalT = ClampedParam - static_cast<float>(SegmentIndex); // Parameter [0,1] within segment
    	
        // Get the control points of the segment to split
        const int32 BaseIndex = SegmentIndex * 4;
        ValueType P0 = Base::GetValueAt(BaseIndex);
        ValueType P1 = Base::GetValueAt(BaseIndex + 1);
        ValueType P2 = Base::GetValueAt(BaseIndex + 2);
        ValueType P3 = Base::GetValueAt(BaseIndex + 3);

    	float Param0 = Base::GetParameterAt(BaseIndex);
    	float Param3 = Base::GetParameterAt(BaseIndex + 3);
    	float SplitParam = Param0 + (Param3 - Param0) * LocalT;
    	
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
        
        // Store indices for return value calculation
        const int32 InsertedPointIndex = BaseIndex + 3;
        
        
		// Remove the original segment
		RemoveSegmentInternal(SegmentIndex);
		
        // Add the two new segments using the policy
        AddBezierSegmentInternal(Q0, Q1, Q2, Q3, Param0, ParameterizationPolicy);
        AddBezierSegmentInternal(R0, R1, R2, R3, SplitParam, ParameterizationPolicy);
        
		
    	// Insert the knot directly into the knot vector
    	this->GetEvaluator().InsertKnot(SplitParam);

        return InsertedPointIndex;
    }

    /**
     * Inserts a Bezier segment at the specified parameter
     * 
     * @param Parameter Parameter value [0,1] where to insert the segment
     * @param P1 First control point
     * @param P2 Second control point
     * @param P3 End point
     * @param ParameterizationPolicy How to distribute parameters
     * @return Index of the new segment
     */
    int32 InsertBezierSegment(
        float Parameter, 
        const ValueType& P1, 
        const ValueType& P2, 
        const ValueType& P3, 
        EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
        // Handle edge cases
        if (Parameter >= 1.0f)
        {
            // Add new segment at the end
            return AppendBezierSegment(P1, P2, P3, ParameterizationPolicy);
        }
        
        if (Parameter <= 0.0f)
        {
			// we treat P1, P2, P3 as the starting three control points, and connect to existing spline at the start
            return PrependBezierSegment(P1, P2, P3, ParameterizationPolicy);
        }
        
        // Normal case - insert at parameter
        const int32 NumSegments = GetNumSegments();
        
        // Find which segment contains this parameter
        const float SegmentLength = 1.0f / NumSegments;
        const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(Parameter / SegmentLength), NumSegments - 1);
        const float LocalParam = (Parameter - SegmentIndex * SegmentLength) / SegmentLength;
        
        // Evaluate position at the parameter
        ValueType PositionAtParam = this->Evaluate(Parameter);
        
        // Use the InsertPoint method to split the curve at the parameter
        int32 PointIndex = InsertPoint(Parameter, PositionAtParam, ParameterizationPolicy);
        
        // Add the new segment from the inserted point
        int32 Result = AddBezierSegmentInternal(PositionAtParam, P1, P2, P3, Parameter, ParameterizationPolicy);

    	// Update the knot vector by inserting the new boundary.
    	this->GetEvaluator().InsertLocalKnots(Parameter, Parameter);
    	
        return Result;
    }

    

    /**
     * Removes a Bezier segment from the spline
     * Prevents removing the last segment
     * @param SegmentIndex - Segment index to remove
     * @return true if successfully removed
     */
    bool RemoveSegment(const int32 SegmentIndex)
    {
		// Prevent removing the last segment
		if (GetNumSegments() <= 1)
		{
			UE_LOG(LogSpline, Warning, TEXT("Cannot remove the last segment from a spline"));
			return false;
		}
		
    	return RemoveSegmentInternal(SegmentIndex);
    }

    /**
	 * Updates a single control point within a Bezier segment
	 * @param SegmentIndex - Which cubic Bezier segment (each has 4 points)
	 * @param PointIndex - Which point in the segment (0=P0, 1=P1, 2=P2, 3=P3)
	 * @param NewValue - New position for the control point
	 * @return true if successfully updated
	 */
    bool UpdateSegmentPoint(const int32 SegmentIndex, const int32 PointIndex, const ValueType& NewValue)
    {
        const int32 NumSegments = GetNumSegments();
        if (SegmentIndex < 0 || SegmentIndex >= NumSegments ||
            PointIndex < 0 || PointIndex > 3)
        {
            return false;
        }

        // Convert segment+point index to global index in spline values
        const int32 GlobalIndex = SegmentIndex * 4 + PointIndex;
        return Base::UpdateValue(GlobalIndex, NewValue);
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
    bool UpdateSegment(int32 SegmentIndex, const ValueType& P0, const ValueType& P1, 
        const ValueType& P2, const ValueType& P3)
    {
        const int32 NumSegments = GetNumSegments();
        if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
        {
            return false;
        }

        const int32 BaseIndex = SegmentIndex * 4;
        bool bSuccess = true;
        bSuccess &= Base::UpdateValue(BaseIndex, P0);
        bSuccess &= Base::UpdateValue(BaseIndex + 1, P1);
        bSuccess &= Base::UpdateValue(BaseIndex + 2, P2);
        bSuccess &= Base::UpdateValue(BaseIndex + 3, P3);
    
        return bSuccess;
    }

    /** Returns the number of Bezier segments in the spline */
    virtual int32 GetNumSegments() const override
    {
        const int32 NumPoints = this->GetNumKeys();
        return NumPoints/4;
    }

    /**
     * Finds the closest point on the spline to the given point
     * @param Point - Target point to find nearest point for
     * @param OutSquaredDistance - Output squared distance to the nearest point
     * @return Parameter value of the nearest point [0,1]
     */
	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
    {
    	// Can use same structure as TBSpline since we're cubic
    	float BestDistSq = TNumericLimits<float>::Max();
    	float BestParam = 0.0f;

    	const int32 NumSegments = GetNumSegments();
    	for (int32 i = 0; i < NumSegments; ++i)
    	{
    		float SegmentDistSq;
    		const float LocalT = FindNearestOnSegment(Point, i, SegmentDistSq);
    		// Convert local [0,1] parameter to normalized spline parameter
    		const float SplineParam = (static_cast<float>(i) + LocalT) / static_cast<float>(NumSegments);
    		if (SegmentDistSq < BestDistSq)
    		{
    			BestDistSq = SegmentDistSq;
    			BestParam = SplineParam;
    		}
    	}

    	OutSquaredDistance = BestDistSq;
    	
    	return BestParam;
    }
	
    /**
     * Finds the closest point on a specific segment to the given point
     * @param Point - Target point to find nearest point for
     * @param SegmentIndex - Index of the segment to search
     * @param OutSquaredDistance - Output squared distance to the nearest point
     * @return Parameter value within the segment [0,1]
     */
	virtual float FindNearestOnSegment(const ValueType& Point, int32 SegmentIndex, float& OutSquaredDistance) const override
    {
    	if (!IsValidSegmentIndex(SegmentIndex))
    	{
    		OutSquaredDistance = TNumericLimits<float>::Max();
    		return 0.0f;
    	}

    	// Get Bezier control points for this segment
    	TArray<ValueType> Coeffs;
    	Coeffs.SetNum(4);
    	const int32 BaseIndex = SegmentIndex * 4;
        
    	// Get the control points
    	const ValueType& P0 = this->GetValueAt(BaseIndex);
    	const ValueType& P1 = this->GetValueAt(BaseIndex + 1);
    	const ValueType& P2 = this->GetValueAt(BaseIndex + 2);
    	const ValueType& P3 = this->GetValueAt(BaseIndex + 3);

    	// Setup coefficients in standard Bezier polynomial form relative to test point
    	Coeffs[0] = P0 - Point;                    // constant term
    	Coeffs[1] = 3 * (P1 - P0);                 // linear coefficient
    	Coeffs[2] = 3 * (P2 - 2*P1 + P0);          // quadratic coefficient  
    	Coeffs[3] = P3 - 3*P2 + 3*P1 - P0;         // cubic coefficient

    	return Math::FindNearestPoint_Cubic(Coeffs, 0.0f, 1.0f, OutSquaredDistance);
    }

    /**
     * Gets the endpoint of a segment
     * @param SegmentIndex - Index of the segment
     * @return The end point position
     */
    ValueType GetSegmentEndPoint(int32 SegmentIndex) const
    {
        if (!IsValidSegmentIndex(SegmentIndex))
        {
            return ValueType();
        }
        return Base::GetValueAt(SegmentIndex * 4 + 3);
    }
    
    /**
     * Checks if a segment index is valid
     * @param Index - Index to check
     * @return true if the index is valid
     */
    bool IsValidSegmentIndex(int32 Index) const
    {
        return Index >= 0 && Index < GetNumSegments();
    }

	/**
	 * Reparameterizes the spline based on a new policy
	 */
	void Reparameterize(EParameterizationPolicy Mode = EParameterizationPolicy::Centripetal)
    {
    	// Pass the control points to the evaluator when updating segment structure
    	// This allows distance-based knot generation to work properly
    	this->GetEvaluator().Reparameterize(Mode, this->Values.GetStorage().GetEntries());
    }
    
protected:
    virtual TSharedPtr<Base> CreateNewInstance() const override
    {
    	return MakeShared<TPolyBezierSpline>(CreateDefault());
    }

private:
	// Default constructor used for serialization
    TPolyBezierSpline()
		: Base(MakeUnique<TPolyBezierEvaluator<ScalarType, Dimensions>>())
	{
    	// Create a minimal valid default segment for serialization
    	ValueType P0(0, 0, 0);
    	ValueType P1(0.33f, 0, 0);
    	ValueType P2(0.66f, 0, 0);
    	ValueType P3(1, 0, 0);
    	AddBezierSegmentInternal(P0, P1, P2, P3, 0, EParameterizationPolicy::Uniform);
	}
	
	/**
	 * Computes an appropriate parameter for a new segment based on insertion position and parameterization policy
	 * @param P0 Start point of the segment
	 * @param P1 First control point
	 * @param P2 Second control point
	 * @param P3 End point of the segment
	 * @param RequestedParam The requested parameter (used to determine prepend vs append)
	 * @param ParameterizationPolicy The parameterization policy to use
	 * @return A properly computed parameter value for the segment
	 */
	float ComputeNewSegmentParameter(
	    const ValueType& P0,
	    const ValueType& P1, 
	    const ValueType& P2, 
	    const ValueType& P3,
	    float RequestedParam,
	    EParameterizationPolicy ParameterizationPolicy)
	{
	    // Get current parameter range
	    float CurrentStart, CurrentEnd;
	    this->GetEvaluator().GetParentSpaceRange(CurrentStart, CurrentEnd);
	    
	    // Handle special case for empty splines
	    bool bIsEmpty = (this->GetNumSegments() == 0);
	    
	    // If the spline is empty, just use the requested parameter (or 0 if near zero)
	    if (bIsEmpty)
	    {
	        return FMath::IsNearlyZero(RequestedParam) ? 0.0f : RequestedParam;
	    }
	    
	    // Check if parameter is within current range
	    if (RequestedParam >= CurrentStart && RequestedParam <= CurrentEnd)
	    {
	        // For insertion within the curve, use the requested parameter directly
	        return RequestedParam;
	    }
	    
	    // Handle out-of-bounds cases
	    float NewParam;
	    float SegmentLength;
	    
	    // Calculate segment length based on parameterization policy
	    switch (ParameterizationPolicy)
	    {
	    case EParameterizationPolicy::ChordLength:
	        SegmentLength = static_cast<float>((P3 - P0).Size());
	        break;
	    case EParameterizationPolicy::Centripetal:
	        SegmentLength = FMath::Sqrt(static_cast<float>((P3 - P0).Size()));
	        break;
	    case EParameterizationPolicy::Uniform:
	    default:
	        SegmentLength = 1.0f;
	        break;
	    }
	    
	    // Determine prepend or append
	    if (RequestedParam < CurrentStart)
	    {
	        // Prepend case - parameter before current start
	        NewParam = CurrentStart - SegmentLength;
	    }
	    else
	    {
	        // Append case - parameter after current end
	        NewParam = CurrentEnd + SegmentLength;
	        
	        // For uniform parameterization, use integer values for append
	        if (ParameterizationPolicy == EParameterizationPolicy::Uniform)
	        {
	            const int32 NumSegments = GetNumSegments();
	            NewParam = static_cast<float>(NumSegments + 1);
	        }
	    }
	    
	    return NewParam;
	}

	/**
	 * Computes the end parameter for a segment given the start parameter and policy
	 * @param StartParam - Start parameter for the segment
	 * @param StartPoint - Start point of the segment
	 * @param EndPoint - End point of the segment
	 * @param ParameterizationPolicy - Policy to use for parameterization
	 * @return End parameter for the segment
	 */
	float ComputeEndParameter(
		float StartParam,
		const ValueType& StartPoint,
		const ValueType& EndPoint,
		EParameterizationPolicy ParameterizationPolicy)
    {
    	float EndParam;
    
    	switch (ParameterizationPolicy)
    	{
    	case EParameterizationPolicy::ChordLength:
    		{
    			// Use actual distance between endpoints
    			const float Distance = static_cast<float>((EndPoint - StartPoint).Size());
    			EndParam = StartParam + Distance;
    		}
    		break;
        
    	case EParameterizationPolicy::Centripetal:
    		{
    			// Use square root of distance for better curvature distribution
    			const float Distance = FMath::Sqrt(static_cast<float>((EndPoint - StartPoint).Size()));
    			EndParam = StartParam + Distance;
    		}
    		break;
        
    	case EParameterizationPolicy::Uniform:
    	default:
    		EndParam = StartParam + 1.0f;  // Default for uniform
			break;
    	}
    
    	return EndParam;
    }
	
    /**
     * Internal implementation to add a Bezier segment with all 4 control points
     * @param P0 Start point
     * @param P1 First control point
     * @param P2 Second control point
     * @param P3 End point
     * @param StartParam Start parameter for the segment
     * @param ParameterizationPolicy How to distribute parameters
     * @return Index of the new segment
     */
	int32 AddBezierSegmentInternal(
		const ValueType& P0,
		const ValueType& P1, 
		const ValueType& P2, 
		const ValueType& P3,
		float StartParam,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
    	// Compute the appropriate start parameter based on requested value and policy
    	StartParam = ComputeNewSegmentParameter(P0, P1, P2, P3, StartParam, ParameterizationPolicy);
    
    	// Calculate endpoint parameter based on policy
    	float EndParam = ComputeEndParameter(StartParam, P0, P3, ParameterizationPolicy);

    	// Calculate intermediate control point parameters
    	float IntermediateParams[2] = {
    		StartParam + (EndParam - StartParam) * 0.33f,
			StartParam + (EndParam - StartParam) * 0.67f
		};

    	// Add the control points
    	int32 P0Index = Base::AddValue(P0, StartParam);
    	Base::AddValue(P1, IntermediateParams[0]);
    	Base::AddValue(P2, IntermediateParams[1]);
    	Base::AddValue(P3, EndParam);
    
    	this->GetEvaluator().InsertLocalKnots(StartParam, EndParam);

    	// Update parameter range
    	float CurrentStart, CurrentEnd;
    	this->GetEvaluator().GetParentSpaceRange(CurrentStart, CurrentEnd);
    
    	this->GetEvaluator().SetParentSpaceRange(
			FMath::Min(CurrentStart, StartParam),
			FMath::Max(CurrentEnd, EndParam)
		);
    
    	return P0Index / 4;
    }

    /**
     * Internal implementation to remove a Bezier segment
     * @param SegmentIndex - Index of the segment to remove
     * @return true if successfully removed
     */
    bool RemoveSegmentInternal(const int32 SegmentIndex)
    {
    	if (SegmentIndex < 0 || SegmentIndex >= GetNumSegments())
    	{
    		return false;
    	}

    	const int32 BaseIndex = SegmentIndex * 4;
    	// Get the parameters for the removed segment.
    	float StartParam = Base::GetParameterAt(BaseIndex);
    	float EndParam = Base::GetParameterAt(BaseIndex + 3);
    	
    	bool bSuccess = true;
    	bSuccess &= Base::RemoveValue(BaseIndex + 3);
    	bSuccess &= Base::RemoveValue(BaseIndex + 2);
    	bSuccess &= Base::RemoveValue(BaseIndex + 1);
    	bSuccess &= Base::RemoveValue(BaseIndex);

    	if (bSuccess)
    	{
    		// Remove the corresponding knots.
    		// Here we remove one occurrence at each boundary.
    		this->GetEvaluator().RemoveKnot(StartParam);
    		this->GetEvaluator().RemoveKnot(EndParam);
    	}
    	return bSuccess;
    }
};
	
// Common type definitions
using FPolyBezierSpline2f = TPolyBezierSpline<float, 2>;
using FPolyBezierSpline3f = TPolyBezierSpline<float, 3>;
using FPolyBezierSpline2d = TPolyBezierSpline<double, 2>;
using FPolyBezierSpline3d = TPolyBezierSpline<double, 3>;
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE
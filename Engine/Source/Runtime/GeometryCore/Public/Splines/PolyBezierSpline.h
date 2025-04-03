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

	template<typename ScalarType, int32 Dimensions>
	friend class TPolyBezierSpline;
    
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
    	
    	// Update parameter range
    	this->SetParentSpaceRange(this->GetKnotRange());
    	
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
       
        // Find which segment we're in
    	const int32 NumSegments = Entries.Num() / 4;

    	// Map parameter to parent space
        const float ParentParam = this->MapToParentSpace(Parameter);
        const float NormalizedParam = this->GetKnotRange().GetT(ParentParam);
        const float SegmentSpaceParam = NormalizedParam * static_cast<float>(NumSegments);
    	const float ClampedParam = FMath::Clamp(SegmentSpaceParam, 0.0f, NumSegments);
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

       	const int32 NumValues = this->GetNumValuesFromKnots();
    	int32 NumSegments = NumValues / 4;

    	// Map to parent space
        const float ParentParam = this->MapToParentSpace(Parameter);
        const float NormalizedParam = this->GetKnotRange().GetT(ParentParam);
        const float SegmentSpaceParam = NormalizedParam * static_cast<float>(NumSegments);
        // If we're at the last point exactly, just return it
        if (SegmentSpaceParam >= static_cast<float>(NumSegments))
        {
            return *Window[3];  // Last control point (P3) of final Bezier segment
        }
    	const float ClampedParam = FMath::Clamp(SegmentSpaceParam, 0.0f, NumSegments);
    	int32 SegmentIndex = FMath::FloorToInt(ClampedParam); 
    	const float LocalT = ClampedParam - static_cast<float>(SegmentIndex);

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
     * @param Parameter - Parameter in spline space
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
	    
		// Get window for the current parameter
	    TArray<const ValueType*> Window = FindWindow(Entries, Parameter);
	    if (Window.Num() < 4)  // Need all 4 control points for a cubic Bezier
	    {
	        return ValueType();
	    }

    	int32 NumSegments = Entries.Num() / 4;
    	// Map parameter to parent space
    	const float ParentParam = this->MapToParentSpace(Parameter);
    	const float NormalizedParam = this->GetKnotRange().GetT(ParentParam);
    	const float SegmentSpaceParam = NormalizedParam * static_cast<float>(NumSegments);
	    // Find segment index and local parameter
	    const float ClampedParam = FMath::Clamp(SegmentSpaceParam, 0.0f, static_cast<float>(NumSegments));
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

    	// Find segment index and local parameter
    	int32 NumSegments = Entries.Num() / 4;

    	// Map parameter to parent space
    	const float ParentParam = this->MapToParentSpace(Parameter);
    	const float NormalizedParam = this->GetKnotRange().GetT(ParentParam);
    	const float SegmentSpaceParam = NormalizedParam * static_cast<float>(NumSegments);
    	
    	const float ClampedParam = FMath::Clamp(SegmentSpaceParam, 0.0f, static_cast<float>(NumSegments));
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
	 * Helper to insert local knots for a segment boundary.
	 * For clamped splines, internal boundaries typically should have a multiplicity equal
	 * to the degree rather than the clamped endpoint multiplicity.
	 * @param StartParam - Start parameter of the segment
	 * @param EndParam - End parameter of the segment
	 * @param NumKeys - Total number of keys in the spline
	 */
	void InsertLocalKnots(float StartParam, float EndParam, int32 NumKeys)
	{
		if (this->bClampEnds)
		{
			// Get parameter range to determine if these are endpoints
			FInterval1f KnotRange = this->GetKnotRange();
			float CachedEndKnot = KnotRange.Max;
			// Check if StartParam is at the beginning of the knot range
			bool bIsStartParamEndKnot = StartParam <= KnotRange.Min || StartParam >= KnotRange.Max;
        
			// Check if EndParam is at the end of the knot range
			bool bIsEndParamEndKnot = EndParam <= KnotRange.Min || EndParam >= KnotRange.Max;
        
			// For endpoints, we want multiplicity of degree+1 for clamped splines
			const int32 EndpointMultiplicity = this->GetDegree() + 1;
        
			// For internal knots, we typically want multiplicity of degree
			const int32 InternalMultiplicity = this->GetDegree();

			int32 StartMult = this->GetKnotMultiplicity(StartParam);
			int32 DesiredStartMult = bIsStartParamEndKnot ? EndpointMultiplicity : InternalMultiplicity;

			
			if (StartMult < DesiredStartMult)
			{
				this->InsertKnot(StartParam, DesiredStartMult - StartMult);
			}
			else if (StartMult > DesiredStartMult)
			{
				this->RemoveKnot(StartParam, false, StartMult - DesiredStartMult);
			}

			int32 EndMult = this->GetKnotMultiplicity(EndParam);
			int32 DesiredEndMult = bIsEndParamEndKnot ? EndpointMultiplicity : InternalMultiplicity;
        
			if (EndMult < DesiredEndMult)
			{
				this->InsertKnot(EndParam, DesiredEndMult - EndMult);
			}
			else if (EndMult > DesiredEndMult)
			{
				this->RemoveKnot(EndParam, false, EndMult - DesiredEndMult);
			}
		}
		else
		{
			// For unclamped splines, simply insert one knot at each boundary.
			this->InsertKnot(StartParam, 1);
			this->InsertKnot(EndParam, 1);
		}
    	
    	this->FixEndKnots(NumKeys);
    	
    	// Update parent space range
    	this->SetParentSpaceRange(this->GetKnotRange());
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
                const float t = AccumLength;/*TotalLength > UE_SMALL_NUMBER ? 
                    (AccumLength / TotalLength) * static_cast<float>(NumSegments) : // Scale to match segment count
                    static_cast<float>(i + 1);										// Fallback to uniform if total length ~ 0*/
                
                // Interior knots at segment boundaries with multiplicity 3
                for (int32 j = 0; j < 3; ++j)
                {
                    DistanceKnots[CurrentKnot++] = t;
                }
            }
        }

        // End knots with multiplicity 4
        // const float EndKnot = static_cast<float>(NumSegments);
    	const float EndKnot = AccumLength + (SegmentLengths.Num() > 0 ? SegmentLengths.Last() : 0.0f);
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

	// Default constructor used for serialization
    TPolyBezierSpline()
    	: Base(MakeUnique<TPolyBezierEvaluator<ScalarType, Dimensions>>())
    {
        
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
			CreateCircleArc(Center, Radius, 0.0f, 2.0f * UE_PI, NumSegments);
    
		// Set as closed loop
		Result.SetClosedLoop(true);
		// Apply consistent parameterization
		Result.Reparameterize(EParameterizationPolicy::Centripetal);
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
	    const int32 NumPoints = Points.Num();
    
	    // Need at least 4 points for a valid cubic bezier segment
	    if (NumPoints < 4)
	    {
	        UE_LOG(LogSpline, Warning, TEXT("SetControlPoints requires at least 4 points to add a valid segment. Got %d points."), NumPoints);
	        return false;
	    }
	    
	    // Clear existing points
	    this->Clear();
	    
	    const bool bIsClosedLoop = this->IsClosedLoop();
	    
	    // For cubic Bezier curves, points come in groups of 4:
	    // P0 (start), P1 (control), P2 (control), P3 (end)
	    // Each complete segment requires 4 points
	    
	    // Calculate how many complete segments we have
	    int32 NumSegments = (NumPoints) / 4;
	    
	    // Make sure we have at least one complete segment
	    if (NumSegments < 1)
	    {
	        UE_LOG(LogSpline, Warning, TEXT("Not enough points to create a complete segment. Need at least 4 points."));
	        return false;
	    }
	    
	    // Add each segment
	    for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
	    {
	        const int32 BaseIndex = SegmentIndex * 4;
	        
	        // Ensure we have enough points for this segment
	        if (BaseIndex + 3 >= NumPoints)
	        {
	            break;
	        }
	        
	        // Extract the 4 control points for this segment
	        ValueType P0 = Points[BaseIndex];
	        ValueType P1 = Points[BaseIndex + 1];
	        ValueType P2 = Points[BaseIndex + 2];
	        ValueType P3 = Points[BaseIndex + 3];
	        
	        // Add the segment
	        if (SegmentIndex == 0)
	        {
	            // For the first segment, use AddBezierSegmentInternal
	            this->AddBezierSegmentInternal(P0, P1, P2, P3, 0.0f, ParameterizationPolicy);
	        }
	        else
	        {
	            // For subsequent segments, check if P0 matches the last point of the previous segment
	            ValueType LastPoint = this->GetValueAt(this->GetNumKeys() - 1);
	            
	            if ((P0 - LastPoint).SizeSquared() < UE_KINDA_SMALL_NUMBER)
	            {
	                // Points are the same, use AppendBezierSegment which only needs P1, P2, P3
	                this->AppendBezierSegment(P1, P2, P3, ParameterizationPolicy);
	            }
	            else
	            {
	                // Points don't match, use AddBezierSegmentInternal with appropriately computed parameter
	                float StartParam = this->GetParameterAt(this->GetNumKeys() - 1);
	                this->AddBezierSegmentInternal(P0, P1, P2, P3, StartParam, ParameterizationPolicy);
	            }
	        }
	    }
	    
	    // Update closed loop state if needed
	    if (bIsClosedLoop)
	    {
	        // If we're supposed to be a closed loop, make sure the last point connects to the first
	        ValueType FirstPoint = this->GetValueAt(0);
	        ValueType LastPoint = this->GetValueAt(this->GetNumKeys() - 1);
	        
	        // If not already a closed loop, add a segment to close it
	        if ((LastPoint - FirstPoint).SizeSquared() > UE_KINDA_SMALL_NUMBER && NumSegments > 0)
	        {
	            // Add a segment that connects back to the start
	            // We need to compute appropriate control points
	            int32 LastBaseIndex = (NumSegments - 1) * 4;
	            
	            // We'll try to maintain tangent continuity if possible
	            ValueType OutTangent = (Points[LastBaseIndex + 2] - Points[LastBaseIndex + 1]);
	            ValueType InTangent = (Points[1] - Points[0]);
	            
	            // Scale tangents to match segment length
	            float SegmentLength = static_cast<float>((FirstPoint - LastPoint).Size());
	            OutTangent = OutTangent.GetSafeNormal() * (SegmentLength * 0.33f);
	            InTangent = InTangent.GetSafeNormal() * (SegmentLength * 0.33f);
	            
	            // Create control points
	            ValueType P1 = LastPoint + OutTangent;
	            ValueType P2 = FirstPoint - InTangent;
	            
	            // Add the closing segment
	            this->AppendBezierSegment(P1, P2, FirstPoint, ParameterizationPolicy);
	        }
	        
	        this->SetClosedLoop(true);
	    }
	    else
	    {
	        this->SetClosedLoop(false);
	    }
	    
	    // Reparameterize for consistent parameter distribution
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
		float StartParam = Base::GetParameterAt(Base::GetNumKeys() - 1);
		
		// Add segment with append behavior
		return AddBezierSegmentInternal(P0, P1, P2, P3, StartParam, ParameterizationPolicy);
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
		
		FInterval1f ParameterRange = this->GetParameterRange();
    
		// Use a parameter just before the current start to trigger prepend behavior
		float PrependParam = ParameterRange.Min - 0.1f;
    
		// Add segment with prepend behavior
		return AddBezierSegmentInternal(P0, P1, P2, P3, PrependParam, ParameterizationPolicy, ParameterRange.Min);
	}

	/**
	 * Inserts a point at the specified parameter along the spline.
	 * This splits the segment at the parameter value and places the new point
	 * at the specified position, which may change the spline shape.
	 * 
	 * @param Parameter Parameter value where to split the spline
	 * @param Position Position for the new point (doesn't need to be on the original curve)
	 * @param ParameterizationPolicy How to distribute parameters
	 * @return The index of the newly created point
	 */
    int32 InsertPoint(
        float Parameter, 
        const ValueType& Position,
        EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
    {
		int32 NewPointIndex;
		if (InitializeFirstSegment(Parameter, Position, NewPointIndex)) return NewPointIndex;
		
        // Find segment to split
        const int32 NumSegments = GetNumSegments();
        
        FInterval1f ParameterRange = this->GetParameterRange();
		
		// Handle out-of-range parameters
		if (Parameter <= ParameterRange.Min)
		{
			// Prepend
			return PrependPoint(Position, ParameterizationPolicy);
		}
    
		if (Parameter >= ParameterRange.Max)
		{
			return AppendPoint(Position, ParameterizationPolicy);
		}

		const float NormalizedParam = ParameterRange.GetT(Parameter);
		const float SegmentSpaceParam = NormalizedParam * static_cast<float>(NumSegments);
    	const float ClampedParam = FMath::Clamp(SegmentSpaceParam, 0.0f, static_cast<float>(NumSegments));
    	const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), NumSegments - 1);
    	const float LocalT = ClampedParam - static_cast<float>(SegmentIndex); // Parameter [0,1] within segment
    	
        // Get the control points of the segment to split
        const int32 BaseIndex = SegmentIndex * 4;
        ValueType P0 = Base::GetValueAt(BaseIndex);
        ValueType P1 = Base::GetValueAt(BaseIndex + 1);
        ValueType P2 = Base::GetValueAt(BaseIndex + 2);
        ValueType P3 = Base::GetValueAt(BaseIndex + 3);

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
        
        float OriginalStartParam = Base::GetParameterAt(BaseIndex);
        float OriginalEndParam = Base::GetParameterAt(BaseIndex+3);
		float TargetSplitParam = OriginalStartParam + LocalT * (OriginalEndParam - OriginalStartParam);
    
		// Instead of removing the original segment, let's directly insert a knot with multiplicity 3
		// at the split point, which is the proper structure for an internal Bezier junction
		this->GetEvaluator().InsertKnot(TargetSplitParam, 3);
    
		// Now we can safely remove the control points
		// We're not touching the knot structure anymore - just the control points
		for (int32 i = 0; i < 4; ++i)
		{
			Base::RemoveValue(BaseIndex);
		}
		
        // Add the two new segments using the policy
        AddBezierSegmentInternal(Q0, Q1, Q2, Q3, OriginalStartParam, ParameterizationPolicy, TargetSplitParam);
		return AddBezierSegmentInternal(R0, R1, R2, R3, TargetSplitParam, ParameterizationPolicy, OriginalEndParam);
    }

    /**
     * Inserts a Bezier segment at the specified parameter
     * 
     * @param Parameter Parameter value where to insert the segment (Spline Space)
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
		FInterval1f ParameterRange = this->GetParameterRange();
        // Handle edge cases
        if (Parameter >= ParameterRange.Max)
        {
            // Add new segment at the end
            return AppendBezierSegment(P1, P2, P3, ParameterizationPolicy);
        }
        
        if (Parameter <= ParameterRange.Min)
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
    	this->GetEvaluator().InsertLocalKnots(Parameter, Parameter, Base::GetNumKeys());
    	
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
	
	virtual FInterval1f GetParameterRange() const override
	{
		return Base::GetEvaluator().GetKnotRange();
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
     * @return Parameter value of the nearest point in parent space
     */
	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
    {
    	float BestDistSq = TNumericLimits<float>::Max();
    	float BestParam = 0.0f;

    	const int32 NumSegments = GetNumSegments();
    	for (int32 i = 0; i < NumSegments; ++i)
    	{
    		float SegmentDistSq;
    		const float SplineParam = FindNearestOnSegment(Point, i, SegmentDistSq);
    		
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
     * @return Parameter value within spline space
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

    	float LocalT = Math::FindNearestPoint_Cubic(Coeffs, 0.0f, 1.0f, OutSquaredDistance);
		// Convert local [0,1] parameter to normalized spline parameter
		const float SplineParamNormalized = (static_cast<float>(SegmentIndex) + LocalT) / static_cast<float>(GetNumSegments());
		const float SplineParam = this->GetParameterRange().Interpolate(SplineParamNormalized);
		return SplineParam;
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
		// Store current parameter range
		FInterval1f OldRange = this->GetParameterRange();
    
		// Reparameterize the curve
		this->GetEvaluator().Reparameterize(Mode, Base::Values.GetStorage().GetEntries());
    
		// Get new parameter range
		FInterval1f NewRange = this->GetParameterRange();
    
		// Update parameter values in storage
		this->ReparameterizeStorage(OldRange, NewRange);
    }
	/**
	 * Clears all values from the spline including custom attribute channels and knot vector
	 */
	virtual void Clear()
	{
		Base::Clear();
		this->GetEvaluator().KnotVector.Reset();
	}
protected:
    virtual TSharedPtr<Base> CreateNewInstance() const override
    {
    	return MakeShared<TPolyBezierSpline>(CreateDefault());
    }
	
	/**
	 * Helper method to add the first segment to the spline
	 * @param Parameter - Parameter value where to insert the point (Spline Space)
	 * @param ControlPoint - Bezier control point to insert
	 * @param PointIndex - Index of the newly created bezier control point
	 * @return true if the points were added, false otherwise
	 */
	bool InitializeFirstSegment(float Parameter, const ValueType& ControlPoint, int32& PointIndex)
    {
    	if (Base::GetNumKeys() < 3)
    	{
    		// First point - just store it directly
    		PointIndex = Base::AddValue(ControlPoint, Parameter);
    		return true;
    	}

    	// Adding the fourth control point would create a segment
    	if (Base::GetNumKeys() == 3)
    	{
    		const ValueType& P0 = Base::GetValueAt(0);
    		const ValueType& P1 = Base::GetValueAt(1);
    		const ValueType& P2 = Base::GetValueAt(2);
    		const ValueType& P3 = ControlPoint;
	        
    		// Add the first segment
    		SetControlPoints( {P0, P1, P2, P3}, EParameterizationPolicy::Centripetal);
    		PointIndex = 3;
    		return true;
    	}
    	return false;
    }

	/**
     * Prepends a point to the spline at the beginning.
     * The new point will be connected to the first segment.
     * @param Position The position of the new point
     * @param ParameterizationPolicy How to distribute parameters
     * @return Index of the new segment
     */
    int32 PrependPoint(
		const ValueType& Position,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal)
	{    	
		// Get current parameter range start
		FInterval1f ParameterRange = this->GetParameterRange();
    
		// Use a parameter just before the current start
		float PrependParam = ParameterRange.Min - 0.1f;
    
		// Create a control point at the beginning
		ValueType P3 = Base::GetValueAt(0); // First point of the spline
    
		// Calculate reasonable auto-tangents
		ValueType Dir = P3 - Position;
		ValueType P1 = Position + Dir * 0.33f;
		ValueType P2 = Position + Dir * 0.66f;
    
		// Add the segment by reusing existing code
		int32 NewIndex = AddBezierSegmentInternal(Position, P1, P2, P3, PrependParam, ParameterizationPolicy, ParameterRange.Min);
		check (NewIndex == 0);
		return NewIndex;
	}

	/**
	 * Appends a point to the end of the spline.
	 * Creates a new cubic Bezier segment connecting the last point to the new point.
	 * 
	 * @param Position The position of the new point
	 * @param ParameterizationPolicy How to distribute parameters
	 * @return Index of the new segment
	 */
	int32 AppendPoint(const ValueType& Position, EParameterizationPolicy ParameterizationPolicy)
	{
		// Append - create a point at the end
		float StartParam = Base::GetParameterAt(Base::GetNumKeys() - 1);
		ValueType P0 = Base::GetValueAt(Base::GetNumKeys() - 1);
        
		// Calculate reasonable auto-tangents
		ValueType Dir = Position - P0;
		ValueType P1 = P0 + Dir * 0.33f;
		ValueType P2 = P0 + Dir * 0.66f;
        
		// Add the segment
		int32 NewIndex = AddBezierSegmentInternal(P0, P1, P2, Position, StartParam, ParameterizationPolicy);
		check (NewIndex == GetNumSegments() - 1)
		return NewIndex;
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
	    FInterval1f CurrentParameterRange = this->GetParameterRange();
	    
	    // Handle special case for empty splines
	    bool bIsEmpty = (this->GetNumSegments() == 0);
	    
	    // If the spline is empty, just use the requested parameter (or 0 if near zero)
	    if (bIsEmpty)
	    {
	        return FMath::IsNearlyZero(RequestedParam) ? 0.0f : RequestedParam;
	    }
	    
	    // Check if parameter is within current range
	    if (CurrentParameterRange.Contains(RequestedParam))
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
	    if (RequestedParam < CurrentParameterRange.Min)
	    {
	        // Prepend case - parameter before current start
	        NewParam = CurrentParameterRange.Min - SegmentLength;
	    }
	    else
	    {
	        // Append case - parameter after current end
	        NewParam = CurrentParameterRange.Max + SegmentLength;
	        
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
     * @param EndParam Optional End parameter for the segment
     * @param ParameterizationPolicy How to distribute parameters
     * @return Index of the new segment
     */
	int32 AddBezierSegmentInternal(
		const ValueType& P0,
		const ValueType& P1, 
		const ValueType& P2, 
		const ValueType& P3,
		float StartParam,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Centripetal,
		TOptional<float> EndParam = TOptional<float>())
    {
    	// Compute the appropriate start parameter based on requested value and policy
    	StartParam = ComputeNewSegmentParameter(P0, P1, P2, P3, StartParam, ParameterizationPolicy);
		float EndParamValue;
    	// If EndParam is provided, use it; otherwise, calculate it
    	if (!EndParam.IsSet() || EndParam.GetValue() < StartParam)
    	{
    		EndParamValue = ComputeEndParameter(StartParam, P0, P3, ParameterizationPolicy);
    	}
	    else
	    {
		    EndParamValue = EndParam.GetValue();
	    }

    	// Calculate intermediate control point parameters
    	float IntermediateParams[2] = {
    		StartParam + (EndParamValue - StartParam) * 0.33f,
			StartParam + (EndParamValue - StartParam) * 0.67f
		};

    	// Add the control points
    	int32 P0Index = Base::AddValue(P0, StartParam);
    	Base::AddValue(P1, IntermediateParams[0]);
    	Base::AddValue(P2, IntermediateParams[1]);
    	Base::AddValue(P3, EndParamValue);

    	this->GetEvaluator().InsertLocalKnots(StartParam, EndParamValue, Base::GetNumKeys());
    
    	return P0Index / 4;
    }

    /**
     * Internal implementation to remove a Bezier segment
     * @param SegmentIndex - Index of the segment to remove
     * @return true if successfully removed
     */
    bool RemoveSegmentInternal(const int32 SegmentIndex)
    {
    	const int32 NumSegments = GetNumSegments();
	    if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
	    {
	        return false;
	    }

	    // Handle special case - can't remove the only segment
	    if (NumSegments == 1)
	    {
	        UE_LOG(LogSpline, Warning, TEXT("Cannot remove the only segment from a spline"));
	        return false;
	    }

    	// Calculate storage indices
    	const int32 BaseIndex = SegmentIndex * 4;
    	const bool bIsFirstSegment = (SegmentIndex == 0);
    	const bool bIsLastSegment = (SegmentIndex == NumSegments - 1);
    
    	// Get the parameters at segment boundaries
    	auto& Storage = Base::Values.GetStorage().GetEntries();
    	float StartParam = Storage[BaseIndex].Parameter;
    	float EndParam = Storage[BaseIndex + 3].Parameter;
    
    	UE_LOG(LogSpline, Log, TEXT("Removing segment %d: Start=%f, End=%f"), 
			   SegmentIndex, StartParam, EndParam);
    
    	// Get references to the evaluator and knot vector
    	auto& Evaluator = this->GetEvaluator();
    	const TArray<float>& KnotVector = Evaluator.GetKnotVector();
    	const int32 Degree = Evaluator.GetDegree(); // Typically 3 for cubic
    
    	// Store new boundary parameters before removing anything
    	float NewStartParam = 0.0f;
    	float NewEndParam = 0.0f;
    
    	// For first segment, the new start parameter will be the end of removed segment
    	if (bIsFirstSegment && SegmentIndex + 1 < NumSegments)
    	{
    		NewStartParam = EndParam;
    	}
    	// For last segment, the new end parameter will be the start of removed segment
    	else if (bIsLastSegment && SegmentIndex > 0)
    	{
    		NewEndParam = StartParam;
    	}
    
    	// Now remove points from storage
    	bool bSuccess = true;
	    
	    if (bIsFirstSegment)
	    {
	        for (int32 i = 3; i >= 0; --i)
	        {
	            bSuccess &= Base::RemoveValue(BaseIndex + i);
	        }
	    	// Remove all knots at original start parameter
	    	Evaluator.RemoveKnot(StartParam, true);
	    	        
	    	// The new start parameter becomes the end parameter of the removed segment
        
	    	// First count existing multiplicity
	    	int32 NewStartMultiplicity = Evaluator.GetKnotMultiplicity(NewStartParam);
        
	    	// Calculate how many knots to add to reach desired multiplicity
	    	int32 DesiredMultiplicity = Degree + 1; // Typically 4 for cubic
	    	int32 KnotsToAdd = FMath::Max(0, DesiredMultiplicity - NewStartMultiplicity);
        
	    	UE_LOG(LogSpline, Log, TEXT("Adding %d knots at new start parameter %f to reach multiplicity %d"),
				   KnotsToAdd, NewStartParam, DesiredMultiplicity);
        
	    	// Insert knots to reach desired multiplicity
	    	for (int32 i = 0; i < KnotsToAdd; ++i)
	    	{
	    		Evaluator.InsertKnot(NewStartParam);
	    	}
	    }
	    else if (bIsLastSegment)
	    {
	    	for (int32 i = 3; i >= 0; --i)
	    	{
	    		bSuccess &= Base::RemoveValue(BaseIndex + i);
	    	}
	        
	    	// Remove all knots at original end parameter
	    	Evaluator.RemoveKnot(EndParam, true);
	    	Evaluator.FillEndKnots(NewEndParam, Base::GetNumKeys());
	    	
	    }
	    else
	    {
	        // Remove the internal segment's P0 (duplicate), P1, and P2 - keep P3 (which is P0 of next)
	        for (int32 i = 3; i >= 0; --i)
	        {
	            bSuccess &= Base::RemoveValue(BaseIndex + i - 1);
	        }
	    	// For internal segments, just remove all knots at the start parameter
	    	Evaluator.RemoveKnot(StartParam, true);
	    	
	    }
    	Evaluator.FixEndKnots(Base::GetNumKeys());
	    // Update parent space range to reflect the new knot vector
	    this->GetEvaluator().SetParentSpaceRange(this->GetEvaluator().GetKnotRange());
	    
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
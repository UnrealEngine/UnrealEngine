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

private:
    int32 NumSegments = 0;
    
public:
    TPolyBezierEvaluator():
        Base()
    {
        this->SetKnotGenerationMode(EBSplineKnotMode::Custom);
        this->SetClampedEnds(true);
    }

    bool UpdateSegmentStructure(int32 InNumSegments, int32 InNumValues)
    {
        NumSegments = InNumSegments;

        // For Bezier curves:
        // - Each segment has degree 3
        // - For closed loop, we need n + 2*p + 1 knots where:
        //   n = number of control points
        //   p = degree (3 for cubic Bezier)
        const int32 NumKnots = this->IsClosedLoop() ? 
            (InNumValues + (2 * 3) + 1) :  // closed loop: n + 2p + 1
            (InNumValues + 4);         // normal case: n + p + 1 where p = 3
        
        // Generate appropriate knot vector for PolyBezier
        TArray<float> BezierKnots;
        BezierKnots.SetNum(NumKnots);

        // Set up knot vector with multiple knots at segment boundaries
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

        return Base::SetCustomKnots(BezierKnots, InNumValues);
    }
    /**
     * Serializes evaluator data to/from an archive
     * @param Ar - Archive to serialize to/from
     */
    virtual void Serialize(FArchive& Ar) override
    {
        // Serialize base evaluator first
        Base::Serialize(Ar);
        
        // Serialize PolyBezier-specific data
        Ar << NumSegments;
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
        
        // If we're at the last point exactly, just return it
        if (ParentParam >= NumSegments)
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
            t * t2                       // t³
        };

        return TSplineInterpolationPolicy<ValueType>::InterpolateWithBasis(Window, Basis);
    }

    /** 
     * Evaluate nth derivative at parameter
     * @param Order - The derivative order (0 = position, 1 = first derivative, etc.)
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
	
    virtual float GetParentSpaceMapping(float NormalizedParam) const override
    {
        return NormalizedParam * static_cast<float>(NumSegments);
    }

    virtual float GetNormalizedSpaceMapping(float ParentParam) const override
    {
        return NumSegments > 0 ? ParentParam / static_cast<float>(NumSegments) : 0.0f;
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

    TPolyBezierSpline()
        : Base(MakeUnique<TPolyBezierEvaluator<ScalarType, Dimensions>>())
    {
    }
    
    // Virtual destructor
    virtual ~TPolyBezierSpline() = default;

    virtual void SetClosedLoop(bool bInClosedLoop) override
    {
        if (this->IsClosedLoop() != bInClosedLoop)
        {
            this->GetEvaluator().SetClosedLoop(bInClosedLoop);
            UpdateSegmentStructure();
        }
    }
    
    /**
     * Adds a new Bezier segment to the spline
     * @param P0 Start point
     * @param P1 First control point
     * @param P2 Second control point
     * @param P3 End point
     * @param bEnforceContinuity If true, enforces that the segment connects to the previous one
     * @return Index of the new segment
     */
    int32 AddBezierSegment(const ValueType& P0, const ValueType& P1, const ValueType& P2, const ValueType& P3, bool bEnforceContinuity = true)
    {
        const int32 NumPoints = Base::GetNumKeys();
        ValueType AdjustedP0 = P0;
    	
    	// Check continuity with previous segment if this isn't the first one
    	if (NumPoints > 0 && bEnforceContinuity)
    	{
    		const ValueType& LastPoint = Base::GetValueAt(NumPoints - 1);
    		if (!LastPoint.Equals(P0, UE_KINDA_SMALL_NUMBER))
    		{
    			UE_LOG(LogSpline, Warning, TEXT("PolyBezier segment start point doesn't match previous end point. Adjusting for continuity."));
    			AdjustedP0 = LastPoint; // Adjust the start point for continuity
    		}
    	}

    	// Add control points using base storage
    	const float SegmentT = static_cast<float>(NumPoints / 4);
    	Base::AddValue(AdjustedP0, SegmentT);
    	Base::AddValue(P1, SegmentT);
    	Base::AddValue(P2, SegmentT);
    	Base::AddValue(P3, SegmentT);

        // Update segment structure
        UpdateSegmentStructure();
        
        return NumPoints / 4;
    }

    /**
     * Removes a Bezier segment from the spline
     * @param SegmentIndex Segment index to remove
     * @return true if successfully removed
     */
    bool RemoveSegment(const int32 SegmentIndex)
    {
    	const int32 NumSegments = GetNumSegments();
    	if (SegmentIndex < 0 || SegmentIndex >= NumSegments)
    	{
    		return false;
    	}

    	const int32 BaseIndex = SegmentIndex * 4;
    	bool bSuccess = true;
    	bSuccess &= Base::RemoveValue(BaseIndex + 3);
    	bSuccess &= Base::RemoveValue(BaseIndex + 2);
    	bSuccess &= Base::RemoveValue(BaseIndex + 1);
    	bSuccess &= Base::RemoveValue(BaseIndex);

    	// Update segment structure
    	UpdateSegmentStructure();
    	
    	return bSuccess;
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
        return UpdateValue(GlobalIndex, NewValue);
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

	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
    {
    	// Can use same structure as TBSpline since we're cubic
    	float BestDistSq = TNumericLimits<float>::Max();
    	float BestParam = 0.0f;
    	int32 BestSegment = 0;

    	const int32 NumSegments = GetNumSegments();
    	for (int32 i = 0; i < NumSegments; ++i)
    	{
    		float SegmentDistSq;
    		const float LocalT = FindNearestOnSegment(Point, i, SegmentDistSq);
    		// Convert local [0,1] parameter to normalized spline parameter
    		const float SplineParam = (i + LocalT) / static_cast<float>(NumSegments);
    		if (SegmentDistSq < BestDistSq)
    		{
    			BestDistSq = SegmentDistSq;
    			BestParam = SplineParam;
    			BestSegment = i;
    		}
    	}

    	OutSquaredDistance = BestDistSq;
    	
    	return BestParam;
    }
	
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
    	const int32 BaseIndex = SegmentIndex * 4;  // Changed from *3 to *4
        
    	// Get the control points
    	const ValueType& P0 = this->GetValueAt(BaseIndex);
    	const ValueType& P1 = this->GetValueAt(BaseIndex + 1);
    	const ValueType& P2 = this->GetValueAt(BaseIndex + 2);
    	const ValueType& P3 = this->GetValueAt(BaseIndex + 3);

    	// Setup coefficients in standard Bezier polynomial form relative to test point
    	Coeffs[0] = P0 - Point;                    // constant term
    	Coeffs[1] = 3 * (P1 - P0);                 // linear coefficient
    	Coeffs[2] = 3 * (P2 - 2*P1 + P0);         // quadratic coefficient  
    	Coeffs[3] = P3 - 3*P2 + 3*P1 - P0;        // cubic coefficient

    	return Math::FindNearestPoint_Cubic(Coeffs, 0.0f, 1.0f, OutSquaredDistance);
    }

    /** Gets the endpoint of a segment */
    ValueType GetSegmentEndPoint(int32 SegmentIndex) const
    {
        if (!IsValidSegmentIndex(SegmentIndex))
        {
            return ValueType();
        }
        return Base::GetValueAt(SegmentIndex * 4 + 3);
    }
    bool IsValidSegmentIndex(int32 Index) const
    {
        return Index >= 0 && Index < GetNumSegments();
    }
    
protected:
    virtual TSharedPtr<Base> CreateNewInstance() const override
    {
        return MakeShared<TPolyBezierSpline>();
    }
private:
    void UpdateSegmentStructure()
    {
        const int32 NumPoints = this->GetNumKeys();
        
        this->GetEvaluator().UpdateSegmentStructure(GetNumSegments(), NumPoints);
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
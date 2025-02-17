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
    float NumSegments = 0.0f;
    
public:
    TPolyBezierEvaluator():
        Base()
    {
        this->SetKnotGenerationMode(EBSplineKnotMode::Custom);
        this->SetClampedEnds(true);
    }

    friend FArchive& operator<<(FArchive& Ar, TPolyBezierEvaluator& Evaluator)
    {
        // Serialize base evaluator first
        Ar << static_cast<Base&>(Evaluator);
        
        // Serialize PolyBezier-specific data
        Ar << Evaluator.NumSegments;
        
        return Ar;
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
        const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), static_cast<int32>(NumSegments) - 1);
        
        // Get the four control points for this segment
        const int32 BaseIndex = SegmentIndex * 4;
        if (BaseIndex + 3 >= Entries.Num())
        {
            return Window;
        }

        // Add the four Bezier control points to the window
        Window.Add(&Entries[BaseIndex].Value);     // P0 need 
        Window.Add(&Entries[BaseIndex + 1].Value); // P1
        Window.Add(&Entries[BaseIndex + 2].Value); // P2
        Window.Add(&Entries[BaseIndex + 3].Value); // P3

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

        TArray<float> Basis;
        Basis.SetNum(4);
        
        // Cubic Bernstein polynomials
        Basis[0] = OneMinusT * OneMinusT2;     // (1-t)³
        Basis[1] = 3.0f * t * OneMinusT2;      // 3t(1-t)²
        Basis[2] = 3.0f * t2 * OneMinusT;      // 3t²(1-t)
        Basis[3] = t * t2;                     // t³

        return TSplineInterpolationPolicy<ValueType>::InterpolateWithBasis(Window, Basis);
    }

    virtual bool SetCustomKnots(const TArray<float>& NewKnots, int32 InNumValues) override
    {
        // Update number of segments based on control points (4 points per segment)
        NumSegments = InNumValues / 4;
        
        // Generate appropriate knot vector for PolyBezier
        TArray<float> BezierKnots;
        const int32 RequiredKnots = InNumValues + 4;  // n + p + 1 where p = 3
        BezierKnots.SetNum(RequiredKnots);

        // Set up knot vector with multiple knots at segment boundaries
        int32 CurrentKnot = 0;

        // Start knots with multiplicity 4
        for (int32 i = 0; i < 4; ++i)
        {
            BezierKnots[CurrentKnot++] = 0.0f;
        }

        // Interior knots at segment boundaries with multiplicity 3
        for (int32 i = 1; i < NumSegments; ++i)
        {
            const float t = static_cast<float>(i);
            for (int32 j = 0; j < 3; ++j)
            {
                BezierKnots[CurrentKnot++] = t;
            }
        }

        // End knots with multiplicity 4
        const float EndKnot = static_cast<float>(NumSegments);
        while (CurrentKnot < RequiredKnots)
        {
            BezierKnots[CurrentKnot++] = EndKnot;
        }

        return Base::SetCustomKnots(BezierKnots, InNumValues);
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

        TArray<const ValueType*> Window = FindWindow(Entries, Parameter);
        const float MappedParam = Base::MapToParentSpace(Parameter);
        return Math::TBezierDerivativeCalculator<ValueType, Order>::Compute(Window, MappedParam);
    }
   
    virtual float GetParentSpaceMapping(float NormalizedParam) const override
    {
        return NormalizedParam * NumSegments;
    }

    virtual float GetNormalizedSpaceMapping(float ParentParam) const override
    {
        return NumSegments > 0.0f ? ParentParam / NumSegments : 0.0f;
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

    virtual TSharedPtr<Base> CreateNewInstance() const override
    {
        return MakeShared<TPolyBezierSpline>();
    }
    /**
     * Adds a new Bezier segment to the spline
     * @param P0 Start point
     * @param P1 First control point
     * @param P2 Second control point
     * @param P3 End point
     * @return Index of the new segment
     */
    int32 AddBezierSegment(const ValueType& P0, const ValueType& P1, const ValueType& P2, const ValueType& P3)
    {
        const int32 NumPoints = Base::GetNumKeys();
        
        // Validate continuity with previous segment if this isn't the first one
        if (NumPoints > 0)
        {
            const ValueType& LastPoint = Base::GetValueAt(NumPoints - 1);
            if (!LastPoint.Equals(P0))
            {
                UE_LOG(LogSpline, Warning, TEXT("PolyBezier segment start point doesn't match previous end point"));
                return INDEX_NONE;
            }
        }

        // Add control points using base storage
        const float SegmentT = static_cast<float>(NumPoints / 4);
        Base::AddValue(P0, SegmentT);
        Base::AddValue(P1, SegmentT);
        Base::AddValue(P2, SegmentT);
        Base::AddValue(P3, SegmentT);

        // Let evaluator handle knot vector update
        Base::GetEvaluator().SetCustomKnots(TArray<float>(), Base::GetNumKeys());
        
        return NumPoints / 4;
    }

    /**
 * Updates a single control point within a Bezier segment
 * @param SegmentIndex - Which cubic Bezier segment (each has 4 points)
 * @param PointIndex - Which point in the segment (0=P0, 1=P1, 2=P2, 3=P3)
 * @param NewValue - New position for the control point
 * @return true if successfully updated
 */
    bool UpdateSegmentPoint(int32 SegmentIndex, int32 PointIndex, const ValueType& NewValue)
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
    int32 GetNumSegments() const
    {
        return Base::GetNumKeys() / 4;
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
};

// Common type definitions
using FPolyBezierSpline2f = TPolyBezierSpline<float, 2>;
using FPolyBezierSpline3f = TPolyBezierSpline<float, 3>;
using FPolyBezierSpline2d = TPolyBezierSpline<double, 2>;
using FPolyBezierSpline3d = TPolyBezierSpline<double, 3>;
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE
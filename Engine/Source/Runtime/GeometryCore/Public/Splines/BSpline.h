// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Spline.h"
#include "BaseEvaluator.h"
#include "SplineMath.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
enum class EParameterizationPolicy 
{
	/** Equal spacing between knots regardless of control point positions */
	Uniform,        

	/** Spacing based on actual distances between control points - good for uneven point distribution */
	ChordLength,    

	/** Uses square root of distances - helps prevent loops and cusps in the curve */
	Centripetal,
};

// Forward declaration
template<typename ScalarType, int32 Dimensions, int32 Degree, typename EvaluatorType>
class TBSpline;

template <typename ScalarType, int32 Dimensions, int32 Degree>
class TBSplineEvaluator : public TBaseEvaluator<typename TChooseVectorType<ScalarType, Dimensions>::Type>
{
	static_assert(Degree > 0, "BSpline degree must be positive");
	
public:
	using ValueType = typename TChooseVectorType<ScalarType, Dimensions>::Type;
	using Base = TBaseEvaluator<ValueType>;
	
protected:
	/** Vector containing knot values that determine spline parameterization */
	TArray<float> KnotVector;
	
	/** Whether to clamp the endpoints for interpolation of first/last control points */
	bool bClampEnds = true;

public:
	TBSplineEvaluator() = default;
	virtual ~TBSplineEvaluator() override = default;

	virtual TUniquePtr<TBaseEvaluator<ValueType>> Clone() const override
	{
		return MakeUnique<TBSplineEvaluator>(*this);
	}

	virtual TArray<const ValueType*> FindWindow(TArrayView<const TStorageEntry<ValueType>> Entries, float Parameter) const override
	{
		TArray<const ValueType*> Window;
		if (Entries.Num() < Degree + 1)
		{
			return Window;
		}

		const float MappedParam = Base::MapToParentSpace(Parameter);
		int32 Span = FindKnotSpan(MappedParam);
		// For closed loop, we need to ensure the span wraps properly
		if (this->IsClosedLoop())
		{
			// For closed loop:
			// - Span needs to wrap around number of control points
			// - Window indices wrap around array
			const int32 NumPoints = Entries.Num();
			for (int32 i = 0; i <= Degree; ++i)
			{
				int32 Index = (Span - Degree + i) % NumPoints;
				if (Index < 0) Index += NumPoints;
				Window.Add(&Entries[Index].Value);
			}
		}
		else
		{
			// Get control points for the window
			for (int32 i = 0; i <= Degree; ++i)
			{
				const int32 Index = Span - Degree + i;
				if (Index >= 0 && Index < Entries.Num())
				{
					Window.Add(&Entries[Index].Value);
				}
			}
		}

		return Window;
	}

	virtual ValueType InterpolateWindow(TArrayView<const ValueType* const> Window, float Parameter) const override
	{
		TArray<float> Basis;
		const float MappedParam = Base::MapToParentSpace(Parameter);
		ComputeBasisFunctions(FindKnotSpan(MappedParam), MappedParam, Basis);
		return TSplineInterpolationPolicy<ValueType>::InterpolateWithBasis(Window, Basis);
	}
	
	virtual int32 GetDegree() const override
	{
		return Degree;
	}

	/**
	 * Serializes evaluator data to/from an archive
	 * @param Ar - Archive to serialize to/from
	 */
	virtual void Serialize(FArchive& Ar) override
	{
		// Serialize base evaluator first
		Base::Serialize(Ar);
        
		// Serialize BSpline-specific data
		Ar << KnotVector;
		Ar << bClampEnds;
        
	}
	/**
	 * Override SetParentSpaceRange to update knot vector accordingly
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
	    
		// Scale the knot vector regardless of mode
		if (KnotVector.Num() >= 2)
		{
			// Get the current effective knot range
			float KnotStart, KnotEnd;
			GetKnotRange(KnotStart, KnotEnd);
        
			const float OldRange = KnotEnd - KnotStart;
			const float NewRange = InEnd - InStart;
        
			if (!FMath::IsNearlyZero(OldRange) && !FMath::IsNearlyZero(NewRange))
			{
				const float Scale = NewRange / OldRange;
				const float Offset = InStart - KnotStart * Scale;
            
				// Scale the knot vector in place
				for (int32 i = 0; i < KnotVector.Num(); ++i)
				{
					KnotVector[i] = KnotVector[i] * Scale + Offset;
				}
            
				UE_LOG(LogSpline, Verbose, TEXT("BSpline knot vector scaled from range [%f,%f] to [%f,%f]"), 
					KnotStart, KnotEnd, InStart, InEnd);
			}
		}
	}

	/**
	 * Inserts a knot at the specified parameter value
	 * Note: This preserves curve shape exactly but may change parameterization properties
	 * 
	 * @param Parameter - Parameter value where the knot should be inserted
	 * @param Count - Number of times to insert the knot
	 */
	void InsertKnot(float Parameter, int32 Count = 1)
	{
		int32 InsertIndex = KnotVector.Num();  // Default to appending

		for (int32 i = 0; i < KnotVector.Num(); ++i)
		{
			if (KnotVector[i] >= Parameter)
			{
				// Ensure we insert *after* any existing repeated values
				while (i < KnotVector.Num() && FMath::IsNearlyEqual(KnotVector[i], Parameter))
				{
					i++;
				}
				InsertIndex = i;
				break;
			}
		}

		// Insert the parameter count times at the computed index
		for (int32 i = 0; i < Count; ++i)
		{
			KnotVector.Insert(Parameter, InsertIndex);
		}
	}

	/**
	 * Returns how many times a given knot value appears.
	 * @param Parameter - Knot value to check
	 * @return Number of times the knot appears
	 */
	int32 GetKnotMultiplicity(float Parameter) const
	{
	    int32 Count = 0;
	    for (const float& Knot : KnotVector)
	    {
	        if (FMath::IsNearlyEqual(Knot, Parameter))
	        {
	            ++Count;
	        }
	    }
	    return Count;
	}

	/**
	 * Removes a single occurrence of a knot value.
	 * For clamped endpoints, we avoid removing knots if doing so would drop the multiplicity
	 * below the required (Degree+1) at the endpoints.
	 * @param Parameter - Knot value to remove
	 * @param Count - Number of times to remove the knot
	 * @return true if the knot was removed
	 */
	bool RemoveKnot(float Parameter, int32 Count = 1)
	{
		bool bSuccess = true;
		for (int32 i = 0; i < Count; ++i)
		{
			int32 Multiplicity = GetKnotMultiplicity(Parameter);
			if (bClampEnds)
			{
				float KnotStart, KnotEnd;
				GetKnotRange(KnotStart, KnotEnd);
				// If the parameter is at an endpoint and the multiplicity is already clamped,
				// do not remove.
				if ((FMath::IsNearlyEqual(Parameter, KnotStart) || FMath::IsNearlyEqual(Parameter, KnotEnd)) &&
					Multiplicity <= (GetDegree() + 1))
				{
					UE_LOG(LogSpline, Warning, TEXT("Cannot remove clamped endpoint knot: %f"), Parameter);
					bSuccess &= false;
					continue;
				}
			}

			int32 KnotIndex = KnotVector.IndexOfByKey(Parameter);
			if (KnotIndex == INDEX_NONE)
			{
				bSuccess &= false;
				continue;
			}
			KnotVector.RemoveAt(KnotIndex);
			bSuccess &= true;
		}
	    return bSuccess;
	}
	
	/**
	 * Sets a custom knot vector and switches to custom knot mode
	 * @param NewKnots - Array of knot values. Must be non-decreasing and have correct length (n + p + 1)
	 * @param NumValues - Number of values (control points) in the spline
	 * @return True if the knot vector was valid and set successfully
	 */
	bool SetCustomKnots(const TArray<float>& NewKnots, int32 NumValues)
	{
		// For closed loops, we repeat the first Degree points at the end
		const int32 RequiredKnots = this->IsClosedLoop() ? 
			(NumValues + 2 * Degree + 1) : // Extra knots for closure
			(NumValues + Degree + 1);      // Standard case
		
		if (NewKnots.Num() < RequiredKnots)
		{
			UE_LOG(LogSpline, Warning, TEXT("Invalid knot vector size. Need %d knots, got %d."), 
				RequiredKnots, NewKnots.Num());
			return false;
		}

		// Verify knot vector is non-decreasing
		for (int32 i = 1; i < NewKnots.Num(); ++i)
		{
			if (NewKnots[i] < NewKnots[i - 1])
			{
				UE_LOG(LogSpline, Warning, TEXT("Invalid knot vector: knots must be non-decreasing."));
				return false;
			}
		}

		KnotVector = NewKnots;
		
		UE_LOG(LogSpline, Verbose, TEXT("Set Custom knot vector - Points: %d, Degree: %d, Knots: %d"),
			   NumValues, Degree, KnotVector.Num());
		for (int32 i = 0; i < KnotVector.Num(); ++i)
		{
			UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, KnotVector[i]);
		}
		
		return true;
	}

	TArray<float> GetKnotVector() const
	{
		return KnotVector;
	}


	/**
	 * Updates the knot vector based on current control points and settings
	 * 
	 * @param Points - Array of control points and their parameters
	 * @param ParameterizationPolicy - Policy for generating knot vector
	 */
	void UpdateKnotVector(const TArrayView<const TStorageEntry<ValueType>>& Points, EParameterizationPolicy ParameterizationPolicy)
	{
		int32 NumValues = Points.Num();
		if (NumValues < Degree + 1)
		{
			UE_LOG(LogSpline, Warning, TEXT("Not enough points for B-spline: %d (need >= %d)"),
				   NumValues, Degree + 1);
			return;
		}

		const int32 KnotCount = NumValues + Degree + 1;
		KnotVector.SetNum(KnotCount);

		switch (ParameterizationPolicy)
		{
		case EParameterizationPolicy::Uniform:
			GenerateUniformKnots(KnotCount, Points);
			break;
		case EParameterizationPolicy::ChordLength:
			GenerateChordLengthKnots(KnotCount, Points);
			break;
		case EParameterizationPolicy::Centripetal:
			GenerateCentripetalKnots(KnotCount, Points);
			break;
		}

		UE_LOG(LogSpline, Verbose, TEXT("Updated knot vector - Points: %d, Degree: %d, Knots: %d"),
			   Points.Num(), Degree, KnotCount);
		for (int32 i = 0; i < KnotCount; ++i)
		{
			UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, KnotVector[i]);
		}
	}
	
	/** 
	 * Sets whether the spline should be clamped at endpoints
	 * When true, the curve will interpolate the first and last control points
	 */
	void SetClampedEnds(bool bInClampEnds)
	{
		bClampEnds = bInClampEnds;
	}

	bool IsClampedEnds() const
	{
		return bClampEnds;
	}

	// Get the valid parameter range in knot space
	void GetKnotRange(float& OutStart, float& OutEnd) const
	{
		if (KnotVector.Num() < 2)
		{
			OutStart = 0.0f;  
			OutEnd = 1.0f;
			return;
		}
		if (bClampEnds)
		{
			// For clamped B-splines, the valid range is [Degree, NumKnots - Degree - 1]
			OutStart = KnotVector[Degree];
			OutEnd = KnotVector[KnotVector.Num() - Degree - 1];
		}
		else
		{
			// For unclamped B-splines, the valid range is [FirstKnot, LastKnot]
			OutStart = KnotVector[0];
			OutEnd = KnotVector.Last();
		}
	}

	// Convert from normalized [0,1] to knot space
	float ToKnotSpace(float NormalizedParam) const
	{
		float Start, End;
		GetKnotRange(Start, End);
		return FMath::Lerp(Start, End, NormalizedParam);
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
		const int32 Span = FindKnotSpan(MappedParam);
		
		return Math::TBSplineDerivativeCalculator<ValueType, Order>::Compute(
			Window, KnotVector, Span, MappedParam, Degree);
	}
	
protected:
	int32 GetNumValuesFromKnots() const
	{
		// For closed loops, expect at least 2*Degree+1 knots;
		// for open splines, expect at least Degree+1 knots.
		const int32 MinKnots = this->IsClosedLoop() ? (2 * Degree + 1) : Degree + 1;
		if (KnotVector.Num() < MinKnots)
		{
			UE_LOG(LogSpline, Warning, TEXT("GetNumValuesFromKnots: Insufficient knots. Expected at least %d but got %d."),
				   MinKnots, KnotVector.Num());
			return 0;
		}

		return this->IsClosedLoop() ? (KnotVector.Num() - (2 * Degree) - 1) : (KnotVector.Num() - Degree - 1);
	}
	int32 GetExpectedNumKnots(int32 NumValues) const
	{
		return this->IsClosedLoop()
				   ? (NumValues + (2 * Degree) + 1) // closed loop: n + 2p + 1
				   : (NumValues + Degree + 1);
	}
	virtual float GetParentSpaceMapping(float NormalizedParam) const override
	{
		if (KnotVector.Num() < 2) return NormalizedParam;

		return ToKnotSpace(NormalizedParam);
	}

	virtual float GetNormalizedSpaceMapping(float KnotParam) const override
	{
		if (KnotVector.Num() < 2) return KnotParam;

		float Start, End;
		GetKnotRange(Start, End);

		// Normalize the parameter
		const float Range = End - Start;
				
		if (FMath::IsNearlyZero(Range))
		{
			return 0.0f;
		}
		return (KnotParam - Start) / Range;
	}
	
private:
	/** Find knot span using binary search */
	int32 FindKnotSpan(float Parameter) const
	{
		// First, check that the knot vector is populated.
		if (KnotVector.Num() == 0)
		{
			return 0;  // Return a safe fallback.
		}

		const int32 NumValues = GetNumValuesFromKnots();
		if (NumValues <= 0)
		{
			UE_LOG(LogSpline, Error, TEXT("FindKnotSpan: Not enough knots to define a valid span."));
			return 0; // Safe fallback.
		}
		// Handle numerical precision at endpoints
		const float Epsilon = 1e-6f;

		// Handle the last knot explicitly for clamped endpoints
		if (Parameter >= KnotVector.Last() - Epsilon)
		{
			return NumValues - 1; // Last span index
		}

		if (Parameter <= KnotVector[Degree] + Epsilon)
		{
			return Degree; // First valid span
		}

		// Binary search for the span
		int32 Low = Degree;
		int32 High = KnotVector.Num() - Degree - 1;

		while (Low <= High)
		{
			const int32 Mid = (Low + High) / 2;

			if (Parameter >= KnotVector[Mid] && Parameter < KnotVector[Mid + 1])
			{
				return Mid;
			}

			if (Parameter < KnotVector[Mid])
			{
				High = Mid - 1;
			}
			else
			{
				Low = Mid + 1;
			}
		}

		// Shouldn't reach here; return fallback
		UE_LOG(LogSpline, Warning, TEXT("Fallback in FindKnotSpan for t=%f"), Parameter);
		return Degree;
	}

	/** Compute B-spline basis functions and their derivatives */
	void ComputeBasisFunctions(int32 Span, float Parameter, TArray<float>& OutBasis) const
	{
		Math::ComputeBSplineBasisFunctions(KnotVector, Span, Parameter, Degree, OutBasis);

		UE_LOG(LogSpline, VeryVerbose, TEXT("BSpline basis at t=%f, span=%d:"), Parameter, Span);
		for (int32 i = 0; i <= Degree; ++i)
		{
			UE_LOG(LogSpline, VeryVerbose, TEXT("  N_%d = %f"), i, OutBasis[i]);
		}
	}

	void ComputeDerivativeBasisFunctions(int32 Span, float u, TArray<float>& OutDerivBasis) const
	{
	    const int32 p = GetDegree();
	    OutDerivBasis.SetNum(p + 1);

	    // Get regular basis functions
	    TArray<float> N;
	    N.SetNum(p + 1);
	    TArray<float> left, right;
	    left.SetNum(p + 1);
	    right.SetNum(p + 1);
	    
	    // Initialize zeroth basis function
	    N[0] = 1.0f;

	    // Compute basis functions
	    for (int32 j = 1; j <= p; ++j)
	    {
	        left[j] = u - KnotVector[Span + 1 - j];
	        right[j] = KnotVector[Span + j] - u;
	        
	        float saved = 0.0f;
	        for (int32 r = 0; r < j; ++r)
	        {
	            float temp = N[r] / (right[r + 1] + left[j - r]);
	            N[r] = saved + right[r + 1] * temp;
	            saved = left[j - r] * temp;
	        }
	        N[j] = saved;
	    }

	    // Now compute derivatives using formula from NURBS book:
	    // N'(i,p) = p * (N(i,p-1)/(u(i+p)-u(i)) - N(i+1,p-1)/(u(i+p+1)-u(i+1)))
	    for (int32 j = 0; j <= p; ++j)
	    {
	        float diff1 = KnotVector[Span + p] - KnotVector[Span + j];
	        float diff2 = KnotVector[Span + j + p + 1] - KnotVector[Span + j + 1];
	        
	        if (FMath::Abs(diff1) < UE_SMALL_NUMBER)
	        {
	            OutDerivBasis[j] = 0.0f;
	            continue;
	        }
	        
	        float der1 = N[j] / diff1;
	        float der2 = (j + 1 <= p) ? N[j + 1] / diff2 : 0.0f;
	        OutDerivBasis[j] = p * (der1 - der2);
	    }
	}

	void ComputeSecondDerivativeBasisFunctions(int32 Span, float u, TArray<float>& OutSecondDerivBasis) const
	{
	    const int32 p = GetDegree();
	    OutSecondDerivBasis.SetNum(p + 1);

	    // First get first derivative basis
	    TArray<float> FirstDerivBasis;
	    ComputeDerivativeBasisFunctions(Span, u, FirstDerivBasis);

	    // Apply derivative formula again to get second derivatives
	    // N''(i,p) = p * (N'(i,p-1)/(u(i+p)-u(i)) - N'(i+1,p-1)/(u(i+p+1)-u(i+1)))
	    const float factor = p - 1;
	    for (int32 j = 0; j <= p; ++j)
	    {
	        float diff1 = KnotVector[Span + p] - KnotVector[Span + j];
	        float diff2 = KnotVector[Span + j + p + 1] - KnotVector[Span + j + 1];
	        
	        if (FMath::Abs(diff1) < UE_SMALL_NUMBER)
	        {
	            OutSecondDerivBasis[j] = 0.0f;
	            continue;
	        }
	        
	        float der1 = FirstDerivBasis[j] / diff1;
	        float der2 = (j + 1 <= p) ? FirstDerivBasis[j + 1] / diff2 : 0.0f;
	        OutSecondDerivBasis[j] = factor * (der1 - der2);
	    }
	}

	/** 
     * Generates a uniform knot vector with equal spacing
     * For clamped ends, multiplicity of degree+1 is used at endpoints
     */
	void GenerateUniformKnots(int32 KnotCount, const TArrayView<const TStorageEntry<ValueType>>& Points)
	{
		if (this->IsClosedLoop())
		{
			// For a closed B-spline of degree d with n points:
			// - Need additional d points wrapping from start
			// - Need n+2d+1 knots total
			// - Knot spacing should be uniform to maintain periodicity
			const int32 n = Points.Num();
			const int32 d = Degree; 
			const int32 NumKnots = n + 2*d + 1;
        
			KnotVector.SetNum(NumKnots);

			// For periodic B-splines, use uniform knot spacing
			for (int32 i = 0; i < NumKnots; ++i)
			{
				// Map to [0,n] range for n segments
				KnotVector[i] = static_cast<float>(i);
			}
		}
		else
		{
			KnotVector.SetNum(KnotCount);
			for (int32 i = 0; i < KnotCount; ++i)
			{
				if (bClampEnds)
				{
					if (i <= Degree)
					{
						// Multiple knots at start for endpoint interpolation
						KnotVector[i] = 0.0f;
					}
					else if (i >= KnotCount - Degree - 1)
					{
						// Multiple knots at end for endpoint interpolation
						KnotVector[i] = KnotCount - 2 * static_cast<float>(Degree);
					}
					else
					{
						// Uniform spacing for internal knots
						KnotVector[i] = i - static_cast<float>(Degree);
					}
				}
				else
				{
					// Simple uniform spacing when not clamped
					KnotVector[i] = static_cast<float>(i);
				}
			}
		}

	}

	/**
     * Generates a knot vector based on chord lengths between control points
     * This gives better parameterization when control points are unevenly spaced
     */
    void GenerateChordLengthKnots(int32 KnotCount, const TArrayView<const TStorageEntry<ValueType>>& Points)
{
    if (Points.Num() < 2)
    {
        GenerateUniformKnots(KnotCount, Points);
        return;
    }
    
    const int32 n = Points.Num();
    const int32 d = Degree;
    const int32 NumKnots = this->IsClosedLoop() ? (n + 2*d + 1) : KnotCount;
    KnotVector.SetNum(NumKnots);

    // Calculate chord lengths between consecutive points
    TArray<float> Chords;
    Chords.Reserve(Points.Num() - 1);
    float TotalLength = 0.0f;
    
    for (int32 i = 1; i < Points.Num(); ++i)
    {
        const float Length = static_cast<float>((Points[i].Value - Points[i-1].Value).Size());
        Chords.Add(Length);
        TotalLength += Length;
    }

    // For closed loop, add the closing segment length
    if (this->IsClosedLoop() && Points.Num() > 0)
    {
        const float ClosureLength = static_cast<float>((Points[0].Value - Points.Last().Value).Size());
        Chords.Add(ClosureLength);
        TotalLength += ClosureLength;
    }

    if (this->IsClosedLoop())
    {
        // For closed loop, generate periodic knot vector based on chord lengths
        for (int32 i = 0; i < NumKnots; ++i)
        {
            KnotVector[i] = static_cast<float>(i) * TotalLength / (n + d);
        }
    }
    else if (bClampEnds)
    {
        // For clamped ends, we need:
        // - First (Degree+1) knots equal to 0.0
        // - Last (Degree+1) knots equal to 1.0
        // - Middle knots based on chord lengths
        
        // First set all knots to 0
        for (int32 i = 0; i < KnotCount; ++i)
        {
            KnotVector[i] = 0.0f;
        }
        
        // Set the last (Degree+1) knots to 1.0
        for (int32 i = KnotCount - Degree - 1; i < KnotCount; ++i)
        {
            KnotVector[i] = 1.0f;
        }
        
        // Calculate internal knots based on accumulated chord lengths
        // We have (KnotCount - 2*(Degree+1)) internal knots to set
        const int32 NumInternalKnots = KnotCount - 2 * (Degree + 1);
        if (NumInternalKnots > 0)
        {
            // Compute normalized parameters at each control point
            TArray<float> Params;
            Params.SetNum(Points.Num());
            Params[0] = 0.0f;
            
            float AccumulatedLength = 0.0f;
            for (int32 i = 1; i < Points.Num(); ++i)
            {
                AccumulatedLength += Chords[i-1];
                Params[i] = (TotalLength > UE_SMALL_NUMBER) ? 
                    (AccumulatedLength / TotalLength) : 
                    (static_cast<float>(i) / static_cast<float>(Points.Num() - 1));
            }
            
            // Map these parameters to internal knots
            for (int32 i = 0; i < NumInternalKnots; ++i)
            {
                // Map i to appropriate parameter range
                const float t = static_cast<float>(i + 1) / static_cast<float>(NumInternalKnots + 1);
                // Map t to control point indices
                const int32 LowIndex = FMath::FloorToInt(t * (Points.Num() - 1));
                const int32 HighIndex = FMath::Min(LowIndex + 1, Points.Num() - 1);
                const float Alpha = t * (Points.Num() - 1) - LowIndex;
                
                // Interpolate parameters
                const float KnotValue = FMath::Lerp(Params[LowIndex], Params[HighIndex], Alpha);
                KnotVector[Degree + 1 + i] = KnotValue;
            }
        }
    }
    else
    {
        // Unclamped knots - simple uniform distribution based on chord lengths
        for (int32 i = 0; i < KnotCount; ++i)
        {
            const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
            KnotVector[i] = Param * TotalLength;
        }
    }
}

    /**
     * Generates a knot vector using centripetal parameterization
     * Uses square root of chord lengths which helps prevent cusps and unwanted loops
     * Often provides the most visually pleasing results for interactive curve editing
     */
    void GenerateCentripetalKnots(int32 KnotCount, const TArrayView<const TStorageEntry<ValueType>>& Points)
	{
	    if (Points.Num() < 2)
	    {
	        GenerateUniformKnots(KnotCount, Points);
	        return;
	    }

	    const int32 n = Points.Num();
	    const int32 d = Degree;
	    const int32 NumKnots = this->IsClosedLoop() ? (n + 2*d + 1) : KnotCount;
	    KnotVector.SetNum(NumKnots);
	    
	    TArray<float> Lengths;
	    Lengths.Reserve(Points.Num() - 1);
	    float TotalLength = 0.0f;
	    
	    for (int32 i = 1; i < Points.Num(); ++i)
	    {
	        // Square root of distance for centripetal parameterization
	        const float Length = FMath::Sqrt(static_cast<float>((Points[i].Value - Points[i-1].Value).Size()));
	        Lengths.Add(Length);
	        TotalLength += Length;
	    }
	    
	    // For closed loop, add the closing segment
	    if (this->IsClosedLoop() && Points.Num() > 0)
	    {
	        const float ClosureLength = FMath::Sqrt(static_cast<float>((Points[0].Value - Points.Last().Value).Size()));
	        Lengths.Add(ClosureLength);
	        TotalLength += ClosureLength;
	    }

	    if (this->IsClosedLoop())
	    {
	        // Generate periodic knot vector using centripetal parameterization
	        for (int32 i = 0; i < NumKnots; ++i)
	        {
	            KnotVector[i] = static_cast<float>(i) * TotalLength / (n + d);
	        }
	    }
	    else if (bClampEnds)
	    {
	        // For clamped ends, same approach as chord length but with square root distances
	        
	        // First set all knots to 0
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            KnotVector[i] = 0.0f;
	        }
	        
	        // Set the last (Degree+1) knots to 1.0
	        for (int32 i = KnotCount - Degree - 1; i < KnotCount; ++i)
	        {
	            KnotVector[i] = 1.0f;
	        }
	        
	        // Calculate internal knots based on accumulated centripetal parameters
	        const int32 NumInternalKnots = KnotCount - 2 * (Degree + 1);
	        if (NumInternalKnots > 0)
	        {
	            // Compute normalized parameters at each control point
	            TArray<float> Params;
	            Params.SetNum(Points.Num());
	            Params[0] = 0.0f;
	            
	            float AccumulatedLength = 0.0f;
	            for (int32 i = 1; i < Points.Num(); ++i)
	            {
	                AccumulatedLength += Lengths[i-1];
	                Params[i] = (TotalLength > UE_SMALL_NUMBER) ? 
	                    (AccumulatedLength / TotalLength) : 
	                    (static_cast<float>(i) / static_cast<float>(Points.Num() - 1));
	            }
	            
	            // Map these parameters to internal knots
	            for (int32 i = 0; i < NumInternalKnots; ++i)
	            {
	                // Map i to appropriate parameter range
	                const float t = static_cast<float>(i + 1) / static_cast<float>(NumInternalKnots + 1);
	                // Map t to control point indices
	                const int32 LowIndex = FMath::FloorToInt(t * (Points.Num() - 1));
	                const int32 HighIndex = FMath::Min(LowIndex + 1, Points.Num() - 1);
	                const float Alpha = t * (Points.Num() - 1) - LowIndex;
	                
	                // Interpolate parameters
	                const float KnotValue = FMath::Lerp(Params[LowIndex], Params[HighIndex], Alpha);
	                KnotVector[Degree + 1 + i] = KnotValue;
	            }
	        }
	    }
	    else
	    {
	        // Unclamped knots
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
	            KnotVector[i] = Param * TotalLength;
	        }
	    }
	}

};

template <typename ScalarType, int32 Dimensions, int32 Degree = 3,
			typename EvaluatorType = TBSplineEvaluator<ScalarType, Dimensions, Degree>>
class TBSpline : public TSplineBase<ScalarType, Dimensions, EvaluatorType>
{
	static_assert(Degree > 0, "BSpline degree must be positive");
    
	using Base = TSplineBase<ScalarType, Dimensions, EvaluatorType>;
	
protected:
	virtual TSharedPtr<Base> CreateNewInstance() const override
	{
		return MakeShared<TBSpline>();
	}
public:
	using typename Base::ValueType;
	explicit TBSpline(TUniquePtr<EvaluatorType> InEvaluator = nullptr)
			: Base(MoveTemp(InEvaluator))
	{
	}
	
	TBSpline(const TBSpline&) = default;
	TBSpline& operator=(const TBSpline&) = default;
	TBSpline(TBSpline&&) noexcept = default;
	TBSpline& operator=(TBSpline&&) noexcept = default;
	
	virtual ~TBSpline() override = default;


	/**
	 * Sets a custom knot vector for the spline
	 * @param NewKnots - Array of knot values. Must be non-decreasing and have length numPoints + degree + 1
	 * @return True if the knot vector was valid and set successfully
	 */
	void SetCustomKnots(const TArray<float>& NewKnots)
	{
		Base::GetEvaluator().SetCustomKnots(NewKnots, Base::GetNumKeys());
	}

	/**
	 * Reparameterizes the spline using a new knot generation mode
	 * @param Mode - New knot generation mode
	 */
	void Reparameterize(EParameterizationPolicy Mode = EParameterizationPolicy::Uniform)
	{
		Base::GetEvaluator().UpdateKnotVector(Base::Values.GetStorage().GetEntries(), Mode);

		// Update the parameter range to match the new knot range
    	float KnotStart, KnotEnd;
    	this->GetEvaluator().GetKnotRange(KnotStart, KnotEnd);
    
    	// Only update if the knot range is valid
    	if (KnotEnd > KnotStart)
    	{
    		float CurrentStart, CurrentEnd;
    		this->GetEvaluator().GetParentSpaceRange(CurrentStart, CurrentEnd);
        
    		// Check if the knot range is significantly different from parameter range
    		const float Tolerance = 0.01f; // Small tolerance to avoid frequent small updates
    		if (FMath::Abs(KnotStart - CurrentStart) > Tolerance || 
    			FMath::Abs(KnotEnd - CurrentEnd) > Tolerance)
    		{
    			// Update parameter range to match knot range
    			this->GetEvaluator().SetParentSpaceRange(KnotStart, KnotEnd);
    			UE_LOG(LogSpline, Verbose, TEXT("Updated parameter range to [%f,%f] to match knot range"),
    				KnotStart, KnotEnd);
    		}
    	}
	}

	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
	{
		float BestDistSq = TNumericLimits<float>::Max();
		float BestParam = 0.0f;

		// Test each segment
		const int32 NumSegments = GetNumSegments();
		for (int32 i = 0; i < NumSegments; ++i)
		{
			float SegmentDistSq;
			const float SegmentParam = FindNearestOnSegment(Point, i, SegmentDistSq);
			if (SegmentDistSq < BestDistSq)
			{
				BestDistSq = SegmentDistSq;
				BestParam = SegmentParam;
			}
		}

		OutSquaredDistance = BestDistSq;
		return BestParam;
	}

	virtual float FindNearestOnSegment(const ValueType& Point, int32 SegmentIndex, float& OutSquaredDistance) const override
	{
		//TODO: Implement this
		return 0.0f;
	}

	virtual int32 GetNumSegments() const override
	{
		const auto& KnotVector = this->GetEvaluator().GetKnotVector();
		const int32 NumPoints = this->GetNumKeys();

		// For B-splines, number of segments depends on:
		// - Whether it's closed loop
		// - Number of distinct internal knots

		if (this->IsClosedLoop())
		{
			return NumPoints;  // For closed loop, number of segments equals number of control points
		}
		else
		{
			// Number of segments = Number of distinct internal knot spans
			// For standard clamped B-spline: NumPoints - Degree
			return NumPoints - Degree;
		}
	}

	/**
	 * Sets whether the spline should interpolate its endpoints
	 * @param bInClampEnds - True to interpolate endpoints, false for unclamped curve
	 */
	void SetClampedEnds(bool bInClampEnds)
	{
		Base::GetEvaluator().SetClampedEnds(bInClampEnds);
	}
};

// Common type definitions
using FBSpline2f = TBSpline<float, 2>;
using FBSpline3f = TBSpline<float, 3>;
using FBSpline2d = TBSpline<double, 2>;
using FBSpline3d = TBSpline<double, 3>;

// Explicit degree type definitions if needed
using FQuadraticBSpline2f = TBSpline<float, 2, 2>;
using FCubicBSpline3f = TBSpline<float, 3, 3>;
using FQuarticBSpline3f = TBSpline<float, 3, 4>;
using FQuinticBSpline2d = TBSpline<double, 2, 5>;
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE	
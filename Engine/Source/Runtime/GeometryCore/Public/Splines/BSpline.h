// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cmath>
#include "Spline.h"
#include "InterpolationPolicies.h"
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

// Generate compile-time type ID for this BSpline specialization
// Using degree in the implementation name for uniqueness
template<int Degree>
struct BSplineNameSelector
{
	static constexpr const TCHAR* Name = TEXT("BSpline");
};

template<>
struct BSplineNameSelector<2>
{
	static constexpr const TCHAR* Name = TEXT("BSpline2");
};

template<>
struct BSplineNameSelector<3>
{
	static constexpr const TCHAR* Name = TEXT("BSpline3");
};
	
template <typename VALUETYPE, int32 DEGREE>
class TBSpline :
	public TSplineInterface<VALUETYPE>,
	private TSelfRegisteringSpline<TBSpline<VALUETYPE, DEGREE>, VALUETYPE>
{
public:
	static constexpr int32 Degree = DEGREE;
	using ValueType = typename TSplineInterface<VALUETYPE>::ValueType;

	DECLARE_SPLINE_TYPE_ID(
		BSplineNameSelector<DEGREE>::Name,
		*TSplineValueTypeTraits<VALUETYPE>::Name.ToString()
	);
	
	TBSpline() = default;
	virtual ~TBSpline() override = default;

	// ISplineInterface Implementation
	virtual void Clear() override
	{
		Values.Empty();
		Knots.Empty();
	}

	virtual bool IsEqual(const ISplineInterface* OtherSpline) const override
	{
		if (OtherSpline->GetTypeId() == GetTypeId())
		{
			const TBSpline* Other = static_cast<const TBSpline*>(OtherSpline);
			return operator==(*Other);
		}
		
		return false;
	}
	
	virtual bool Serialize(FArchive& Ar) override
	{
		// Call immediate parent's Serialize
		if (!TSplineInterface<ValueType>::Serialize(Ar))
		{
			return false;
		}
    	
		Ar << Values;
		Ar << Knots;
		Ar << bIsClosedLoop;
		Ar << bClampEnds;
		
		return true;
	}
	bool operator==(const TBSpline& Other) const
	{
		return	Values == Other.Values &&
				Knots == Other.Knots &&
				bIsClosedLoop == Other.bIsClosedLoop &&
				bClampEnds == Other.bClampEnds;
	}
	friend FArchive& operator<<(FArchive& Ar, TBSpline& BSpline)
	{
		BSpline.Serialize(Ar);
		return Ar;	
	}
	
	virtual FInterval1f GetParameterSpace() const override { return GetKnotRange(); }
	virtual void SetClosedLoop(bool bClosed) override { bIsClosedLoop = bClosed; }
	virtual bool IsClosedLoop() const override { return bIsClosedLoop; }
	virtual TUniquePtr<ISplineInterface> Clone() const override
	{
		TUniquePtr<TBSpline<VALUETYPE, DEGREE>> Clone = MakeUnique<TBSpline<VALUETYPE, DEGREE>>();
    
		// Copy all member variables
		Clone->Values = this->Values;
		Clone->Knots = this->Knots;
		Clone->bIsClosedLoop = this->bIsClosedLoop;
		Clone->bClampEnds = this->bClampEnds;
    
		// Copy infinity modes
		Clone->PreInfinityMode = this->PreInfinityMode;
		Clone->PostInfinityMode = this->PostInfinityMode;
    
		return Clone;
	}

	// TSplineInterface Implementation
	virtual ValueType EvaluateImpl(float Parameter) const override
	{
		int32 NumValues = NumKeys();
		if (NumValues == 0) return ValueType();
		if (NumValues == 1) return GetValue(0);

		// Get window using override or evaluator
		TArray<const ValueType*> Window = FindWindow(Parameter);
    	
		if (Window.Num() == 0) return ValueType();
        
		return InterpolateWindow(Window, Parameter);
	}
	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
	{ return 0;/* todo */ }

	int32 NumKeys() const { return Values.Num(); }
	const ValueType& GetValue(int32 Idx) const { return Values[Idx]; }
	int32 AddValue(const ValueType& NewValue)  { return Values.Add(NewValue); }
	bool SetValue(int32 Idx, const ValueType& NewValue)
	{
		if (!Values.IsValidIndex(Idx))
		{
			return false;
		}
		Values[Idx] = NewValue;
		return true;
	}
	int32 InsertValue(int32 Idx, const ValueType& NewValue)
	{
		if (Idx < 0 || Idx > Values.Num())
		{
			return Values.Add(NewValue);
		}
		return Values.Insert(NewValue, Idx);
	}
	virtual bool RemoveValue(int32 Index) 
	{
		if (Values.IsValidIndex(Index))
		{
			Values.RemoveAt(Index);
			return true;
		}
		return false;
	}
    
	// Parameterization methods
	virtual int32 SetParameter(int32 Index, float NewParameter)
	{
		UE_LOG(LogSpline, Warning, TEXT("SetParameter is disabled. Use Reparameterize() or a linear spline if you need manual control."));
		return INDEX_NONE;
	}
	
	// Returns parameter value for a control point index using Greville Abscissae
    virtual float GetParameter(int32 Index) const
	{
		if (Index < 0 || Index + Degree >= Knots.Num() - 1)
			return 0.0f;

		float Sum = 0.0f;
		for (int j = 1; j <= Degree; ++j)
		{
			Sum += Knots[Index + j];
		}
		return Sum / static_cast<float>(Degree);
	}

	// Find the control point index and local parameter for global parameter
	virtual int32 FindIndexForParameter(float Parameter, float& OutLocalParam) const
	{
		if (Knots.IsEmpty())
			return INDEX_NONE;
        
		// Clamp parameter to valid range
		const float FirstValidKnot = Knots[Degree];
		const float LastValidKnot = Knots[Knots.Num() - Degree - 1];

		// Check for exact match with last knot (for insertion at the end)
		if (FMath::IsNearlyEqual(Parameter, LastValidKnot))
		{
			OutLocalParam = 0.0f; // No interpolation needed for exact match
			return NumKeys(); // Return index for appending
		}
		// Handle parameter near the end
		else if (Parameter >= LastValidKnot - UE_SMALL_NUMBER)
		{
			OutLocalParam = 1.0f;
			return NumKeys() - 2; // Last segment index
		}
		
		if (Parameter <= FirstValidKnot + UE_SMALL_NUMBER)
		{
			OutLocalParam = 0.0f;
			return 0;
		}
    
    
		// Find the appropriate span
		int32 Span = FindKnotSpan(Parameter);
		if (Span < Degree || Span >= Knots.Num() - 1)
			return INDEX_NONE;
    
		int32 Index = Span - Degree;
    
		// Calculate local parameter within span, with protection against near-zero denominators
		float SpanStart = Knots[Span];
		float SpanEnd = Knots[Span + 1];
		float SpanLength = SpanEnd - SpanStart;
    
		if (SpanLength < UE_SMALL_NUMBER)
		{
			// For nearly identical knots, use 0 or 1 based on which end is closer
			OutLocalParam = (Parameter - SpanStart < SpanEnd - Parameter) ? 0.0f : 1.0f;
		}
		else
		{
			OutLocalParam = (Parameter - SpanStart) / SpanLength;
		}
    
		return Index;
	}
	// Knot vector management
	const TArray<float>& GetKnotVector() const { return Knots; }
	void ResetKnotVector() { Knots.Reset(); }
	/**
     * Gets the array of distinct knot values (without duplicates)
     * @return Array of distinct knot values in ascending order
     */
    TArray<float> GetDistinctKnotValues() const
    {
        TArray<float> DistinctKnots;
        
        if (Knots.Num() > 0)
        {
            // Add first knot
            DistinctKnots.Add(Knots[0]);
            
            // Add all subsequent knots that differ from the previous one
            for (int32 i = 1; i < Knots.Num(); ++i)
            {
                if (!FMath::IsNearlyEqual(Knots[i], Knots[i-1]))
                {
                    DistinctKnots.Add(Knots[i]);
                }
            }
        }
        
        return DistinctKnots;
    }
    
    /**
     * Finds which distinct knot span contains a parameter
     * @param Parameter - The parameter value to find
     * @param OutStartKnot - Output parameter for span start value
     * @param OutEndKnot - Output parameter for span end value
     * @return True if a valid span was found
     */
    bool FindDistinctKnotSpan(float Parameter, float& OutStartKnot, float& OutEndKnot) const
    {
        TArray<float> DistinctKnots = GetDistinctKnotValues();
        
        if (DistinctKnots.Num() < 2)
            return false;
            
        // Handle parameter outside range
        if (Parameter <= DistinctKnots[0])
        {
            OutStartKnot = DistinctKnots[0];
            OutEndKnot = DistinctKnots[1];
            return true;
        }
        
        if (Parameter >= DistinctKnots.Last())
        {
            OutStartKnot = DistinctKnots[DistinctKnots.Num() - 2];
            OutEndKnot = DistinctKnots.Last();
            return true;
        }
        
        // Find span containing parameter
        for (int32 i = 0; i < DistinctKnots.Num() - 1; ++i)
        {
            if (Parameter >= DistinctKnots[i] && Parameter < DistinctKnots[i + 1])
            {
                OutStartKnot = DistinctKnots[i];
                OutEndKnot = DistinctKnots[i + 1];
                return true;
            }
        }
        
        // Fallback - should not reach here
        OutStartKnot = DistinctKnots[0];
        OutEndKnot = DistinctKnots.Last();
        return false;
    }
	
	
    
	/** 
     * Generates a uniform knot vector with equal spacing
     * For clamped ends, multiplicity of degree+1 is used at endpoints
     */
	void GenerateUniformKnots(int32 KnotCount)
	{
    	int32 NumPoints = NumKeys();
		if (this->IsClosedLoop())
		{
			// For a closed B-spline of degree d with n points:
			// - Need additional d points wrapping from start
			// - Need n+2d+1 knots total
			// - Knot spacing should be uniform to maintain periodicity
			const int32 n = NumPoints;
			const int32 d = Degree; 
			const int32 NumKnots = n + 2*d + 1;
        
			Knots.SetNum(NumKnots);

			// For periodic B-splines, use uniform knot spacing
			for (int32 i = 0; i < NumKnots; ++i)
			{
				// Map to [0,n] range for n segments
				Knots[i] = static_cast<float>(i);
			}
		}
		else
		{
			Knots.SetNum(KnotCount);
			for (int32 i = 0; i < KnotCount; ++i)
			{
				if (bClampEnds)
				{
					if (i <= Degree)
					{
						// Multiple knots at start for endpoint interpolation
						Knots[i] = 0.0f;
					}
					else if (i >= KnotCount - Degree - 1)
					{
						// Multiple knots at end for endpoint interpolation
						Knots[i] = static_cast<float>(KnotCount - 2 * Degree);
					}
					else
					{
						// Uniform spacing for internal knots
						Knots[i] = static_cast<float>(i - Degree);
					}
				}
				else
				{
					// Simple uniform spacing when not clamped
					Knots[i] = static_cast<float>(i);
				}
			}
		}

	}

	/**
     * Generates a knot vector based on chord lengths between control points
     * This gives better parameterization when control points are unevenly spaced
     */
    void GenerateChordLengthKnots(int32 KnotCount)
	{
	    const TArray<ValueType>& Points = Values;
	    if (Points.Num() < 2)
	    {
	        GenerateUniformKnots(KnotCount);
	        return;
	    }
	    
	    const int32 n = Points.Num();
	    const int32 d = Degree;
	    const int32 NumKnots = this->IsClosedLoop() ? (n + 2*d + 1) : KnotCount;
	    Knots.SetNum(NumKnots);

	    // Calculate chord lengths between consecutive points
	    TArray<float> Chords;
	    Chords.Reserve(Points.Num() - 1);
	    float TotalLength = 0.0f;
	    
	    for (int32 i = 1; i < Points.Num(); ++i)
	    {
	        const float Length = static_cast<float>(Math::Distance(Points[i], Points[i-1]));
	        Chords.Add(Length);
	        TotalLength += Length;
	    }

	    // For closed loop, add the closing segment length
	    if (this->IsClosedLoop() && Points.Num() > 0)
	    {
	        const float ClosureLength = static_cast<float>(Math::Distance(Points[0], Points.Last()));
	        Chords.Add(ClosureLength);
	        TotalLength += ClosureLength;
	    }

	    if (this->IsClosedLoop())
	    {
	        // For closed loop, generate periodic knot vector based on chord lengths
	        for (int32 i = 0; i < NumKnots; ++i)
	        {
	            Knots[i] = static_cast<float>(i) * TotalLength / static_cast<float>(n + d);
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
	            Knots[i] = 0.0f;
	        }
	        
	        // Set the last (Degree+1) knots to 1.0
	        for (int32 i = KnotCount - Degree - 1; i < KnotCount; ++i)
	        {
	            Knots[i] = 1.0f;
	        }
	        
	        // Calculate internal knots based on accumulated chord lengths
	        // We have (KnotCount - 2*(Degree+1)) internal knots to set
	        const int32 NumInternalKnots = KnotCount - 2 * (Degree + 1);
	        if (NumInternalKnots > 0)
	        {
	            // Compute normalized Knots at each control point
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
	            
	            // Map these Knots to internal knots
	            for (int32 i = 0; i < NumInternalKnots; ++i)
	            {
	                // Map i to appropriate parameter range
	                const float t = static_cast<float>(i + 1) / static_cast<float>(NumInternalKnots + 1);
	                // Map t to control point indices
	                const int32 LowIndex = FMath::FloorToInt(t * static_cast<float>(Points.Num() - 1));
	                const int32 HighIndex = FMath::Min(LowIndex + 1, Points.Num() - 1);
	                const float Alpha = t * static_cast<float>(Points.Num() - 1 - LowIndex);
	                
	                // Interpolate Knots
	                const float KnotValue = FMath::Lerp(Params[LowIndex], Params[HighIndex], Alpha);
	                Knots[Degree + 1 + i] = KnotValue;
	            }
	        }
	    }
	    else
	    {
	        // Unclamped knots - simple uniform distribution based on chord lengths
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
	            Knots[i] = Param * TotalLength;
	        }
	    }
	}

    /**
     * Generates a knot vector using centripetal parameterization
     * Uses square root of chord lengths which helps prevent cusps and unwanted loops
     * Often provides the most visually pleasing results for interactive curve editing
     */
    void GenerateCentripetalKnots(int32 KnotCount)
	{
    	const TArray<ValueType>& Points = Values;
	    if (Points.Num() < 2)
	    {
	        GenerateUniformKnots(KnotCount);
	        return;
	    }

	    const int32 n = Points.Num();
	    const int32 d = Degree;
	    const int32 NumKnots = this->IsClosedLoop() ? (n + 2*d + 1) : KnotCount;
	    Knots.SetNum(NumKnots);
	    
	    TArray<float> Lengths;
	    Lengths.Reserve(Points.Num() - 1);
	    float TotalLength = 0.0f;
	    
	    for (int32 i = 1; i < Points.Num(); ++i)
	    {
	        // Square root of distance for centripetal parameterization
	    	const float Length = static_cast<float>(Math::CentripetalDistance(Points[i], Points[i-1]));
	        Lengths.Add(Length);
	        TotalLength += Length;
	    }
	    
	    // For closed loop, add the closing segment
	    if (this->IsClosedLoop() && Points.Num() > 0)
	    {
	        const float ClosureLength = static_cast<float>(Math::CentripetalDistance(Points[0], Points.Last()));
	        Lengths.Add(ClosureLength);
	        TotalLength += ClosureLength;
	    }

	    if (this->IsClosedLoop())
	    {
	        // Generate periodic knot vector using centripetal parameterization
	        for (int32 i = 0; i < NumKnots; ++i)
	        {
	            Knots[i] = static_cast<float>(i) * TotalLength / static_cast<float>(n + d);
	        }
	    }
	    else if (bClampEnds)
	    {
	        // For clamped ends, same approach as chord length but with square root distances
	        
	        // First set all knots to 0
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            Knots[i] = 0.0f;
	        }
	        
	        // Set the last (Degree+1) knots to 1.0
	        for (int32 i = KnotCount - Degree - 1; i < KnotCount; ++i)
	        {
	            Knots[i] = 1.0f;
	        }
	        
	        // Calculate internal knots based on accumulated centripetal Knots
	        const int32 NumInternalKnots = KnotCount - 2 * (Degree + 1);
	        if (NumInternalKnots > 0)
	        {
	            // Compute normalized Knots at each control point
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
	            
	            // Map these Knots to internal knots
	            for (int32 i = 0; i < NumInternalKnots; ++i)
	            {
	                // Map i to appropriate parameter range
	                const float t = static_cast<float>(i + 1) / static_cast<float>(NumInternalKnots + 1);
	                // Map t to control point indices
	                const int32 LowIndex = FMath::FloorToInt(t * static_cast<float>(Points.Num() - 1));
	                const int32 HighIndex = FMath::Min(LowIndex + 1, Points.Num() - 1);
	                const float Alpha = t * static_cast<float>(Points.Num() - 1 - LowIndex);
	                
	                // Interpolate Knots
	                const float KnotValue = FMath::Lerp(Params[LowIndex], Params[HighIndex], Alpha);
	                Knots[Degree + 1 + i] = KnotValue;
	            }
	        }
	    }
	    else
	    {
	        // Unclamped knots
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
	            Knots[i] = Param * TotalLength;
	        }
	    }
	}

	/**
	 * Inserts a knot at the specified parameter value
	 * 
	 * @param Parameter - Parameter value where the knot should be inserted
	 * @param Count - Number of times to insert the knot
	 */
	void InsertKnot(float Parameter, int32 Count = 1)
	{
		int32 InsertIndex = Knots.Num();  // Default to appending

		for (int32 i = 0; i < Knots.Num(); ++i)
		{
			if (Knots[i] >= Parameter)
			{
				// Ensure we insert *after* any existing repeated values
				while (i < Knots.Num() && FMath::IsNearlyEqual(Knots[i], Parameter))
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
			Knots.Insert(Parameter, InsertIndex);
		}
	}

	/**
	 * Replaces all instances of a knot.
	 * 
	 * @param OldParameter - Parameter value to search for
	 * @param NewParameter - Value to replace instances of OldParameter
	 */
	void ReplaceKnot(float OldParameter, float NewParameter)
	{
		for (int32 i = 0; i < Knots.Num(); ++i)
		{
			if (FMath::IsNearlyEqual(Knots[i], OldParameter))
			{
				Knots[i] = NewParameter;
			}
		}
	}

	/**
	 * Swaps all instances of two knots.
	 * 
	 * @param ParameterA - Values which should be replaced with ParameterB
	 * @param ParameterB - Values which should be replaced with ParameterA
	 */
	void SwapKnots(float ParameterA, float ParameterB)
	{
		for (int32 i = 0; i < Knots.Num(); ++i)
		{
			if (FMath::IsNearlyEqual(Knots[i], ParameterA))
			{
				Knots[i] = ParameterB;
			}
			else if (FMath::IsNearlyEqual(Knots[i], ParameterB))
			{
				Knots[i] = ParameterA;
			}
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
	    for (const float& Knot : Knots)
	    {
	        if (FMath::IsNearlyEqual(Knot, Parameter))
	        {
	            ++Count;
	        }
	    }
	    return Count;
	}

	// Given a parameter and an array of distinct knots (mult = 1),
	// find the parameter closest to DesiredParameter which corresponds to no distinct knots.
	static float GetNearestValidKnot(float DesiredParameter, const TArray<float>& Knots, float Epsilon = UE_KINDA_SMALL_NUMBER)
	{
		if (Knots.Num() == 0)
		{
			// If we have an empty knot vector, DesiredParameter is definitely valid.
			return DesiredParameter;
		}

		if (Knots.Num() == 1)
		{
			// If we have 1 knot, we can special case to simplify logic in the loop below.
			return DesiredParameter < Knots[0]
				? FMath::Min(DesiredParameter, Knots[0] - Epsilon)
				: FMath::Max(DesiredParameter, Knots[0] + Epsilon);
		}

		// A candidate is valid if it is not too close to any existing knots (including the knot which was used to generate the candidate)
		auto IsCandidateValid = [&Knots, Epsilon](const float Candidate) -> bool
		{
			for (const float Knot : Knots)
			{
				if (FMath::Abs(Candidate - Knot) < Epsilon)
				{
					return false;
				}
			}

			return true;
		};
		
		// Candidates are closest valid parameters to existing knots which are too close
		// to DesiredParameter to allow DesiredParameter to be considered a valid knot.
		TArray<float> Candidates;
		bool bDegenerate = false;
		for (int Idx = 0; Idx < Knots.Num(); ++Idx)
		{
			const float Knot = Knots[Idx];

			if (FMath::Abs(DesiredParameter - Knot) < Epsilon)
			{
				bDegenerate = true;
				UE_LOG(LogSpline, Warning, TEXT("Parameter %f is too close to existing knot value %f."), DesiredParameter, Knot);

				if (float Candidate = std::nextafter(Knot - Epsilon, -INFINITY); IsCandidateValid(Candidate))
				{
					Candidates.Add(Candidate);
				}

				if (float Candidate = std::nextafter(Knot + Epsilon, +INFINITY); IsCandidateValid(Candidate))
				{
					Candidates.Add(Candidate);
				}
			}
		}

		if (bDegenerate && Candidates.Num() == 0)
		{
			UE_LOG(LogSpline, Warning, TEXT("Parameter %f is invalid and no good alternatives were found, expect a degenerate segment."), DesiredParameter);
		}
		
		float BestCandidate = DesiredParameter;
		float BestCandidateDistanceToDesiredParameter = INFINITY;	// Set to infinity so that we take a candidate if one exists.
		
		for (const float Candidate : Candidates)
		{
			if (const float CandidateDistanceToDesiredParameter = FMath::Abs(DesiredParameter - Candidate);
				CandidateDistanceToDesiredParameter < BestCandidateDistanceToDesiredParameter)
			{
				BestCandidate = Candidate;
				BestCandidateDistanceToDesiredParameter = CandidateDistanceToDesiredParameter;
			}
		}

		return BestCandidate;
	}

	void RemoveKnotsCompletely(float Parameter, int32 ExpectedKnotCount)
	{
		// Remove all occurrences of the knot without checking multiplicity
		Knots.Remove(Parameter);

		// fix end knots if an end knot is removed
		FixEndKnots(ExpectedKnotCount);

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
		TArray OrigKnotVector = Knots;
		
		// First check if this is an endpoint knot
		FInterval1f KnotRange = GetKnotRange();
		bool bIsEndpoint = FMath::IsNearlyEqual(Parameter, KnotRange.Min) || 
						   FMath::IsNearlyEqual(Parameter, KnotRange.Max);
    
		bool bSuccess = false;
				
		// Find all knots with this parameter value
		TArray<int32> KnotIndices;
		for (int32 i = 0; i < Knots.Num(); ++i)
		{
			if (FMath::IsNearlyEqual(Knots[i], Parameter))
			{
				KnotIndices.Add(i);
			}
		}
		// Check current multiplicity
		int32 CurrentMultiplicity = KnotIndices.Num();
		if (CurrentMultiplicity == 0)
		{
			UE_LOG(LogSpline, Warning, TEXT("No knots found at parameter %f"), Parameter);
			return false;
		}

		// Calculate how many knots we can safely remove
		int32 MinRequiredMultiplicity = bIsEndpoint && bClampEnds ? (Degree + 1) : 1;
		int32 MaxRemovableKnots = FMath::Max(0, CurrentMultiplicity - MinRequiredMultiplicity);
		int32 KnotsToRemove = FMath::Min(Count, MaxRemovableKnots);

		if (KnotsToRemove <= 0)
		{
			if (bIsEndpoint && bClampEnds)
			{
				UE_LOG(LogSpline, Warning, TEXT("Cannot remove endpoint knot below required multiplicity: %f (current: %d, required: %d)"), 
					Parameter, CurrentMultiplicity, MinRequiredMultiplicity);
			}
			return false;
		}

		// Remove knots in reverse order to maintain valid indices
		
		for (int32 i = 0; i < KnotsToRemove; ++i)
		{
			// Always remove from the last found index to avoid shifting issues
			Knots.RemoveAt(KnotIndices[KnotIndices.Num() - 1 - i]);
			bSuccess = true;
		}
		
		// validate if removing completely adheres to knot vector requirements
		if (!UE::Geometry::Spline::Math::FSplineValidation::IsValidKnotVector(Knots, Degree))
		{
			UE_LOG(LogSpline, Warning, TEXT("Invalid knot vector after removing knot(s) %f"), Parameter);
			Knots = OrigKnotVector;
			return false;
		}
		return bSuccess;
	}
	
	/**
	 * Sets a custom knot vector 
	 * @param NewKnots - Array of knot values. Must be non-decreasing and have correct length (n + p + 1)
	 * @param NumValues - Number of values (control points) in the spline
	 * @return True if the knot vector was valid and set successfully
	 */
	bool SetCustomKnots(const TArray<float>& NewKnots)
	{
    	int32 NumValues = NumKeys();
		// For closed loops, we repeat the first Degree points at the end
		const int32 RequiredKnots = GetExpectedNumKnots();    
		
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

		Knots = NewKnots;
		
		UE_LOG(LogSpline, Verbose, TEXT("Set Custom knot vector - Points: %d, Degree: %d, Knots: %d"),
			   NumValues, Degree, Knots.Num());
		for (int32 i = 0; i < Knots.Num(); ++i)
		{
			UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, Knots[i]);
		}
		
		return true;
	}

	/**
	 * Updates the knot vector based on current control points and settings
	 * 
	 * @param Points - Array of control points and their Knots
	 * @param ParameterizationPolicy - Policy for generating knot vector
	 */

    virtual void Reparameterize(EParameterizationPolicy ParameterizationPolicy)
	{
    	const TArray<ValueType>& Points = Values;
		int32 NumValues = Points.Num();
		if (NumValues < Degree + 1)
		{
			UE_LOG(LogSpline, Warning, TEXT("Not enough points for B-spline: %d (need >= %d)"),
				   NumValues, Degree + 1);
			return;
		}

		const int32 KnotCount = NumValues + Degree + 1;
		Knots.SetNum(KnotCount);

		switch (ParameterizationPolicy)
		{
		case EParameterizationPolicy::Uniform:
			GenerateUniformKnots(KnotCount);
			break;
		case EParameterizationPolicy::ChordLength:
			GenerateChordLengthKnots(KnotCount);
			break;
		case EParameterizationPolicy::Centripetal:
			GenerateCentripetalKnots(KnotCount);
			break;
		}

		UE_LOG(LogSpline, Verbose, TEXT("Updated knot vector - Points: %d, Degree: %d, Knots: %d"),
			   Points.Num(), Degree, KnotCount);
		for (int32 i = 0; i < KnotCount; ++i)
		{
			UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, Knots[i]);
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
	FInterval1f GetKnotRange() const
	{
		if (Knots.Num() - Degree - 1 < 0)
		{
			return FInterval1f::Empty();
		}
		if (bClampEnds)
		{
			// For clamped B-splines, the valid range is [Degree, NumKnots - Degree - 1]
			return FInterval1f(Knots[Degree],Knots[Knots.Num() - Degree - 1]);
		}
		else
		{
			// For unclamped B-splines, the valid range is [FirstKnot, LastKnot]
			return FInterval1f(Knots[0], Knots.Last());
		}
	}
	
	void FixEndKnots(const int32 ExpectedKnots)
	{
		// Calculate how many knots to add to reach desired multiplicity
		int32 Diff = FMath::Abs(Knots.Num() - ExpectedKnots);
		if (Knots.Num() > ExpectedKnots)
		{
			Knots.SetNum(ExpectedKnots);
		}
		else if (Knots.Num() < ExpectedKnots)
		{
			float ClampedKnot = Knots.Last();
			for (int32 i = 0; i < Diff; ++i)
			{
				Knots.Add(ClampedKnot);
			}
		}
	}
	void FillEndKnots(float NewEndKnot, const int32 ExpectedKnots)
	{
		// Calculate how many knots to add to reach desired multiplicity
		int32 DesiredMultiplicity = ExpectedKnots - Knots.Num(); 
		int32 KnotsToAdd = FMath::Max(0, DesiredMultiplicity);
        
		UE_LOG(LogSpline, Log, TEXT("Adding %d knots at new end parameter %f to reach multiplicity %d"),
			   KnotsToAdd, NewEndKnot, DesiredMultiplicity);
        
		// Insert knots to reach desired multiplicity
		for (int32 i = 0; i < KnotsToAdd; ++i)
		{
			Knots.Add(NewEndKnot);
		}
	}
	
protected:
	
	virtual int32 GetExpectedNumKnots() const
	{
		const int32 NumValues = NumKeys();
		return this->IsClosedLoop()
				   ? (NumValues + (2 * Degree) + 1) // closed loop: n + 2p + 1
				   : (NumValues + Degree + 1);
	}
private:
	/** Find knot span using binary search */
	int32 FindKnotSpan(float Parameter) const
	{
		// First, check that the knot vector is populated.
		if (Knots.Num() == 0)
		{
			return 0;  // Return a safe fallback.
		}

		const int32 NumValues = NumKeys();
		if (NumValues <= 0)
		{
			UE_LOG(LogSpline, Error, TEXT("FindKnotSpan: Not enough knots to define a valid span."));
			return 0; // Safe fallback.
		}

		// Handle the last knot explicitly for clamped endpoints
		if (Parameter >= Knots.Last() - UE_SMALL_NUMBER)
		{
			return NumValues - 1; // Last span index
		}

		if (Parameter <= Knots[Degree] + UE_SMALL_NUMBER)
		{
			return Degree; // First valid span
		}

		// Binary search for the span
		int32 Low = Degree;
		int32 High = Knots.Num() - Degree - 1;

		while (Low <= High)
		{
			const int32 Mid = (Low + High) / 2;

			if (Parameter >= Knots[Mid] && Parameter < Knots[Mid + 1])
			{
				return Mid;
			}

			if (Parameter < Knots[Mid])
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

    virtual TArray<const ValueType*> FindWindow(float Parameter) const
    {
    	TArray<const ValueType*> Window;
    	if (NumKeys() < Degree + 1)
    	{
    		return Window;
    	}
    
    	int32 Span = FindKnotSpan(Parameter);
    	// For closed loop, we need to ensure the span wraps properly
    	if (this->IsClosedLoop())
    	{
    		// For closed loop:
    		// - Span needs to wrap around number of control points
    		// - Window indices wrap around array
    		const int32 NumPoints = NumKeys();
    		for (int32 i = 0; i <= Degree; ++i)
    		{
    			int32 Index = (Span - Degree + i) % NumPoints;
    			if (Index < 0) Index += NumPoints;
    			Window.Add(&GetValue(Index));
    		}
    	}
    	else
    	{
    		// Get control points for the window
    		for (int32 i = 0; i <= Degree; ++i)
    		{
    			const int32 Index = Span - Degree + i;
    			if (Index >= 0 && Index < NumKeys())
    			{
    				Window.Add(&GetValue(Index));
    			}
    		}
    	}

    	return Window;
    }

	virtual ValueType InterpolateWindow(TArrayView<const ValueType* const> Window, float Parameter) const
    {
    	TArray<float> Basis;
    	    
    	if (Knots.IsEmpty())
    		return ValueType();

    	TArray<float> KnotVector = GetKnotVector();
    	int32 Span = FindKnotSpan(Parameter);
				
    	Math::ComputeBSplineBasisFunctions(KnotVector, Span, Parameter, Degree, Basis);
    	return TSplineInterpolationPolicy<ValueType>::InterpolateWithBasis(Window, Basis);
    }
	
protected:
    TArray<ValueType> Values;
    TArray<float> Knots;
	bool bIsClosedLoop = false;
	
	/** Whether to clamp the endpoints for interpolation of first/last control points */
	bool bClampEnds = true;
};

// Common type definitions
using FBSpline2f = TBSpline<FVector2f, 2>;
using FBSpline3f = TBSpline<FVector3f, 3>;
using FBSpline2d = TBSpline<FVector2d, 2>;
using FBSpline3d = TBSpline<FVector3d, 3>;
// Explicit degree type definitions if needed
using FQuadraticBSpline2f = TBSpline<FVector2f, 2>;
using FCubicBSpline3f = TBSpline<FVector3f, 3>;
using FQuarticBSpline3f = TBSpline<FVector3f, 4>;
using FQuinticBSpline2d = TBSpline<FVector2d, 5>;
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE	
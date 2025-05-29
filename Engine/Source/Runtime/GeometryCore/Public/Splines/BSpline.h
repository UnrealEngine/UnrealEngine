// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cmath>
#include <limits>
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

struct FKnot
{
	float Value;
	uint32 Multiplicity;

	FKnot() : Value(0.0f), Multiplicity(1) {}
	FKnot(float InValue, uint32 InMultiplicity = 1) 
		: Value(InValue), Multiplicity(InMultiplicity) {}

	bool operator==(const FKnot& Other) const
	{
		return FMath::IsNearlyEqual(Value, Other.Value) && Multiplicity == Other.Multiplicity;
	}

	friend FArchive& operator<<(FArchive& Ar, FKnot& Knot)
	{
		Ar << Knot.Value;
		Ar << Knot.Multiplicity;
		return Ar;
	}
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

	void Dump() const
	{
		if constexpr (std::is_same_v<ValueType, float>)
		{
			UE_LOG(LogSpline, Verbose, TEXT("Values:"));
			for (int32 Index = 0; Index < Values.Num(); ++Index)
			{
				UE_LOG(LogSpline, Verbose, TEXT("  [%d] %f"), Index, Values[Index]);
			}
		}

		UE_LOG(LogSpline, Verbose, TEXT("Knots:"));
		for (int32 Index = 0; Index < PairKnots.Num(); ++Index)
		{
			const FKnot& Knot = PairKnots[Index];
			UE_LOG(LogSpline, Verbose, TEXT("  [%d] Value: %f, Multiplicity: %u"), Index, Knot.Value, Knot.Multiplicity);
		}
	}
	
	// ISplineInterface Implementation
	virtual void Clear() override
	{
		Values.Empty();
		PairKnots.Empty();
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
		Ar << PairKnots;
		Ar << bIsClosedLoop;
		Ar << bClampEnds;
		MarkFlatKnotsCacheDirty();
		return true;
	}
	bool operator==(const TBSpline& Other) const
	{
		return	Values == Other.Values &&
				PairKnots == Other.PairKnots &&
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
		Clone->PairKnots = this->PairKnots;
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
		EnsureFlatKnotsCache();
		if (Index < 0 || Index + Degree >= FlatKnots.Num() - 1)
			return 0.0f;

		float Sum = 0.0f;
		for (int j = 1; j <= Degree; ++j)
		{
			Sum += FlatKnots[Index + j];
		}
		return Sum / static_cast<float>(Degree);
	}

	// Find the control point index and local parameter for global parameter
	virtual int32 FindIndexForParameter(float Parameter, float& OutLocalParam) const
	{
		EnsureFlatKnotsCache();
        const TArray<float>& Knots = FlatKnots;
		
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
	const TArray<float>& GetKnotVector() const
	{
		EnsureFlatKnotsCache();
		return FlatKnots;
	}
	// Get the pair-based knot vector
    const TArray<FKnot>& GetPairKnots() const
    {
        return PairKnots;
    }
	void ResetKnotVector() { PairKnots.Reset(); FlatKnots.Reset(); }
	/**
     * Gets the array of distinct knot values (without duplicates)
     * @return Array of distinct knot values in ascending order
     */
    TArray<float> GetDistinctKnotValues() const
    {
		TArray<float> Distinct;
		for (const FKnot& Knot : PairKnots)
		{
			Distinct.Add(Knot.Value);
		}
		return Distinct;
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
		PairKnots.Reset();
		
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
        

			// For periodic B-splines, use uniform knot spacing
			for (int32 i = 0; i < NumKnots; ++i)
			{
				// Map to [0,n] range for n segments
				PairKnots.Add( FKnot(static_cast<float>(i), 1) );
			}
		}
		else
		{

			for (int32 i = 0; i < KnotCount; ++i)
			{
				float Value;
				if (bClampEnds)
				{
					if (i <= Degree)
					{
						// Multiple knots at start for endpoint interpolation
						Value = 0.0f;
					}
					else if (i >= KnotCount - Degree - 1)
					{
						// Multiple knots at end for endpoint interpolation
						Value = static_cast<float>(KnotCount - 2 * Degree);
					}
					else
					{
						// Uniform spacing for internal knots
						Value = static_cast<float>(i - Degree);
					}
				}
				else
				{
					// Simple uniform spacing when not clamped
					Value = static_cast<float>(i);
				}
				PairKnots.Add(FKnot(Value, 1));
			}
		}
		MarkFlatKnotsCacheDirty();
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
		PairKnots.Reset();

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
	            PairKnots.Add( FKnot(static_cast<float>(i) * TotalLength / static_cast<float>(n + d)));
	        }
	    }
	    else if (bClampEnds)
	    {
	        // For clamped ends, we need:
	        // - First (Degree+1) knots equal to 0.0
	        // - Last (Degree+1) knots equal to 1.0
	        // - Middle knots based on chord lengths
	        
	        // First set starting knots to 0
	    	PairKnots.Add(FKnot(0.0f, Degree+1));
	    	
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
	            	PairKnots.Add(FKnot(KnotValue, 1));
	            }
	        }
	    	// Set the last (Degree+1) knots to 1.0
	    	PairKnots.Add(FKnot(1.0f, Degree+1));

	    }
	    else
	    {
	        // Unclamped knots - simple uniform distribution based on chord lengths
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
	            PairKnots.Add( FKnot(Param * TotalLength));
	        }
	    }
		MarkFlatKnotsCacheDirty();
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
		PairKnots.Reset();
	    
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
	            PairKnots.Add( FKnot(static_cast<float>(i) * TotalLength / static_cast<float>(n + d)));
	        }
	    }
	    else if (bClampEnds)
	    {
	        // For clamped ends, same approach as chord length but with square root distances
	        
	    	// First set starting knots to 0
	    	PairKnots.Add(FKnot(0.0f, Degree+1));
	        	        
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
	                PairKnots.Add(FKnot(KnotValue));
	            }
	        }
	    	// Set the last (Degree+1) knots to 1.0
	    	PairKnots.Add(FKnot(1.0f, Degree+1));
	    }
	    else
	    {
	        // Unclamped knots
	        for (int32 i = 0; i < KnotCount; ++i)
	        {
	            const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
	            PairKnots.Add(FKnot(Param * TotalLength));
	        }
	    }
		MarkFlatKnotsCacheDirty();
	}

	/**
	 * Inserts a knot at the specified parameter value
	 * 
	 * @param Value - Knot value where the knot should be inserted
	 * @param Count - Number of times to insert the knot
	 */
	void InsertKnot(float Value, int32 Count = 1)
	{
		for (int32 i = 0; i < PairKnots.Num(); ++i)
		{
			if (PairKnots[i].Value == Value)  // exact match
			{
				PairKnots[i].Multiplicity += Count;
				MarkFlatKnotsCacheDirty();
				return;
			}
			else if (PairKnots[i].Value > Value)
			{
				PairKnots.Insert(FKnot(Value, Count), i);
				MarkFlatKnotsCacheDirty();
				return;
			}
		}

		PairKnots.Add(FKnot(Value, Count));
		MarkFlatKnotsCacheDirty();
	}

	/**
	 * Replaces all instances of a knot.
	 * 
	 * @param KnotIdx - Index of the knot to replace
	 * @param NewValue - Value to replace instances of OldValue
	 */
	void SetKnot(int32 KnotIdx, float NewValue)
	{
		if (KnotIdx < 0 || KnotIdx >= PairKnots.Num() || PairKnots[KnotIdx].Value == NewValue)
		{
			// Nothing to replace
			return;
		}

		PairKnots[KnotIdx].Value = NewValue;
	}

	/**
	 * Swaps all instances of two knots.
	 * 
	 * @param KnotIdxA - Index of first knot to swap.
	 * @param KnotIdxB - Index of second knot to swap.
	 */
	void SwapKnots(int32 KnotIdxA, int32 KnotIdxB)
	{
		if (KnotIdxA < 0 || KnotIdxB < 0 || KnotIdxA >= PairKnots.Num() || KnotIdxB >= PairKnots.Num())
		{
			return;
		}
		
		float OldA = PairKnots[KnotIdxA].Value;
		PairKnots[KnotIdxA].Value = PairKnots[KnotIdxB].Value;
		PairKnots[KnotIdxB].Value = OldA;
	}

	/**
	 * Returns how many times a given knot value appears.
	 * @param Value - Knot value to check
	 * @return Number of times the knot appears
	 */
	int32 GetKnotMultiplicity(float Value) const
	{
		for (const FKnot& Knot : PairKnots)
		{
			if (Knot.Value == Value)
			{
				return static_cast<int32>(Knot.Multiplicity);
			}
		}
		return 0;
	}

	
	
	bool RemoveKnotsCompletely(float Value, int32 ExpectedKnotCount)
	{
		const int32 Removed = PairKnots.RemoveAll([&](const FKnot& K)
		{
			return K.Value == Value;
		});

		if (Removed > 0)
		{
			// fix end knots if an end knot is removed
			FixEndKnots(ExpectedKnotCount);
			MarkFlatKnotsCacheDirty();
			return true;
		}

		return false;


	}
	/**
	 * Removes a single occurrence of a knot value.
	 * For clamped endpoints, we avoid removing knots if doing so would drop the multiplicity
	 * below the required (Degree+1) at the endpoints.
	 * @param Value - Knot value to remove
	 * @param Count - Number of times to remove the knot
	 * @return true if the knot was removed
	 */
	bool RemoveKnot(float Value, int32 Count = 1)
	{
		const TArray<FKnot> OriginalKnots = PairKnots;

		for (int32 i = 0; i < PairKnots.Num(); ++i)
		{
			if (PairKnots[i].Value == Value)
			{
				bool bIsEndpoint =
					(Value == GetKnotRange().Min && bClampEnds) ||
					(Value == GetKnotRange().Max && bClampEnds);

				uint32 MinRequiredMultiplicity = bIsEndpoint ? Degree + 1 : 1;
				uint32 Current = PairKnots[i].Multiplicity;

				if (Current <= MinRequiredMultiplicity)
				{
					UE_LOG(LogSpline, Warning, TEXT("Cannot remove knot %f below required multiplicity %u"), Value, MinRequiredMultiplicity);
					return false;
				}

				uint32 NewCount = Current - Count;
				if (NewCount < MinRequiredMultiplicity)
				{
					PairKnots.RemoveAt(i);
				}
				else
				{
					PairKnots[i].Multiplicity = NewCount;
				}

				// Validate
				TArray<float> Flat = ConvertPairToFlatKnots(PairKnots);
				if (!Math::FSplineValidation::IsValidKnotVector(Flat, Degree))
				{
					UE_LOG(LogSpline, Warning, TEXT("Knot removal resulted in invalid knot vector. Reverting."));
					PairKnots = OriginalKnots;
					return false;
				}

				MarkFlatKnotsCacheDirty();
				return true;
			}
		}

		return false;
	}

	/**
	 * Converts a pair-based knot vector to a flat knot vector
	 * @param PairKnots - The pair-based knot vector
	 * @return Flat knot vector with multiplicities expanded
	 */
	static TArray<float> ConvertPairToFlatKnots(const TArray<FKnot>& PairKnots)
	{
		TArray<float> FlatKnots;
		for (const FKnot& Knot : PairKnots)
		{
			for (uint32 i = 0; i < Knot.Multiplicity; ++i)
			{
				FlatKnots.Add(Knot.Value);
			}
		}
		return FlatKnots;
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

		// Convert flat knots to pair representation
		PairKnots.Reset();
    
		if (NewKnots.Num() > 0)
		{
			float CurrentValue = NewKnots[0];
			uint32 Multiplicity = 1;
        
			for (int32 i = 1; i < NewKnots.Num(); ++i)
			{
				if (FMath::IsNearlyEqual(NewKnots[i], CurrentValue))
				{
					// Same value, increase multiplicity
					Multiplicity++;
				}
				else
				{
					// Different value, add previous knot and start new one
					PairKnots.Add(FKnot(CurrentValue, Multiplicity));
					CurrentValue = NewKnots[i];
					Multiplicity = 1;
				}
			}
        
			// Add the last knot
			PairKnots.Add(FKnot(CurrentValue, Multiplicity));
		}
    
		// Mark the flat knots cache as dirty
		MarkFlatKnotsCacheDirty();
    
		UE_LOG(LogSpline, Verbose, TEXT("Set Custom knot vector - Points: %d, Degree: %d, Knots: %d"),
			   NumValues, Degree, NewKnots.Num());
		for (int32 i = 0; i < NewKnots.Num(); ++i)
		{
			UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, NewKnots[i]);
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
		PairKnots.Reset();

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

		// Mark the flat knots cache as dirty
		MarkFlatKnotsCacheDirty();

		UE_LOG(LogSpline, Verbose, TEXT("Updated knot vector - Points: %d, Degree: %d, Knots: %d"),
			   Points.Num(), Degree, PairKnots.Num());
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
		TArray<float> Knots = GetKnotVector();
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

	// Ensure we have the correct number of knots at the endpoints
	void FixEndKnots(const int32 ExpectedKnots)
	{
		if (PairKnots.Num() == 0)
			return;
        
		// Calculate current flat knot count
		int32 CurrentFlatCount = 0;
		for (const FKnot& Knot : PairKnots)
		{
			CurrentFlatCount += static_cast<int32>(Knot.Multiplicity);
		}
    
		// Calculate how many knots to add or remove
		int32 Diff = ExpectedKnots - CurrentFlatCount;
    
		if (Diff == 0)
		{
			// Nothing to do
			return;
		}
		else if (Diff > 0)
		{
			// Need to add knots - add them to the end with the same value as the last knot
			FKnot& LastKnot = PairKnots.Last();
			LastKnot.Multiplicity += static_cast<uint32>(Diff);
		}
		else // Diff < 0
		{
			// Need to remove knots - remove them from the end
			uint32 KnotsToRemove = static_cast<uint32>(-Diff);
        
			// Start removing from the last knot
			while (KnotsToRemove > 0 && PairKnots.Num() > 0)
			{
				FKnot& LastKnot = PairKnots.Last();
            
				if (LastKnot.Multiplicity <= KnotsToRemove)
				{
					// Remove the entire knot
					KnotsToRemove -= LastKnot.Multiplicity;
					PairKnots.RemoveAt(PairKnots.Num() - 1);
				}
				else
				{
					// Reduce multiplicity
					LastKnot.Multiplicity -= KnotsToRemove;
					KnotsToRemove = 0;
				}
			}
		}
    
		MarkFlatKnotsCacheDirty();
	}
	// Fill the end of the knot vector with the specified knot value
	void FillEndKnots(float NewEndKnot, const int32 ExpectedKnots)
	{
		// Calculate current flat knot count
		int32 CurrentFlatCount = 0;
		for (const FKnot& Knot : PairKnots)
		{
			CurrentFlatCount += static_cast<int32>(Knot.Multiplicity);
		}
    
		// Calculate how many knots to add
		int32 KnotsToAdd = FMath::Max(0, ExpectedKnots - CurrentFlatCount);
    
		if (KnotsToAdd == 0)
		{
			return;
		}
    
		UE_LOG(LogSpline, Log, TEXT("Adding %d knots at new end parameter %f"),
			   KnotsToAdd, NewEndKnot);
    
		// Check if the last knot has the same value
		if (PairKnots.Num() > 0 && FMath::IsNearlyEqual(PairKnots.Last().Value, NewEndKnot))
		{
			// If the last knot has the same value, just increase its multiplicity
			PairKnots.Last().Multiplicity += static_cast<uint32>(KnotsToAdd);
		}
		else
		{
			// Otherwise, add a new knot with the desired multiplicity
			PairKnots.Add(FKnot(NewEndKnot, static_cast<uint32>(KnotsToAdd)));
		}
    
		MarkFlatKnotsCacheDirty();
	}
	
protected:
	// Find a valid parameter value that doesn't conflict with existing knots
    float GetNearestValidKnot(float DesiredParameter, float ExcludeValue) const
    {
        if (PairKnots.Num() == 0)
        {
            return DesiredParameter;
        }

        // Get valid parameter space
        FInterval1f ParamSpace = GetParameterSpace();

        // Check if DesiredParameter conflicts with any existing knot (excluding ExcludeValue)
        bool bConflict = false;
        for (const FKnot& Knot : PairKnots)
        {
            if (Knot.Value != ExcludeValue && Knot.Value == DesiredParameter)
            {
                bConflict = true;
                break;
            }
        }

        // If no conflict found, parameter is already valid
        if (!bConflict)
        {
            return DesiredParameter;
        }

        // Find the closest valid parameter by walking outward alternately
        float Left = DesiredParameter;
        float Right = DesiredParameter;
        bool bSearchLeft = true;
        bool bSearchRight = true;
        
        // Continue as long as we have valid search directions
        while (bSearchLeft || bSearchRight)
        {
            // Try moving left if still in valid range
            if (bSearchLeft)
            {
                Left = std::nextafter(Left, -std::numeric_limits<float>::infinity());
                
                // Stop if we've moved outside the parameter space
                if (Left < ParamSpace.Min)
                {
                    bSearchLeft = false;
                    continue; // Skip to right search
                }
                
                // Check if this value conflicts with any knot (excluding ExcludeValue)
                bool bLeftValid = true;
                for (const FKnot& Knot : PairKnots)
                {
                    if (Knot.Value != ExcludeValue && Knot.Value == Left)
                    {
                        bLeftValid = false;
                        break;
                    }
                }
                
                if (bLeftValid)
                {
                    return Left; // Found valid parameter to the left
                }
            }
            
            // Try moving right if still in valid range
            if (bSearchRight)
            {
                Right = std::nextafter(Right, std::numeric_limits<float>::infinity());
                
                // Stop if we've moved outside the parameter space
                if (Right > ParamSpace.Max)
                {
                    bSearchRight = false;
                    continue; // Skip to next iteration
                }
                
                // Check if this value conflicts with any knot (excluding ExcludeValue)
                bool bRightValid = true;
                for (const FKnot& Knot : PairKnots)
                {
                    if (Knot.Value != ExcludeValue && Knot.Value == Right)
                    {
                        bRightValid = false;
                        break;
                    }
                }
                
                if (bRightValid)
                {
                    return Right; // Found valid parameter to the right
                }
            }
        }
        
        // If we couldn't find a valid parameter within range, return the closest boundary
        return (FMath::Abs(ParamSpace.Min - DesiredParameter) < FMath::Abs(ParamSpace.Max - DesiredParameter)) 
            ? ParamSpace.Min : ParamSpace.Max;
    }
	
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
		EnsureFlatKnotsCache();
		const TArray<float>& Knots = FlatKnots;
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
    	    
    	if (PairKnots.IsEmpty())
    		return ValueType();

    	TArray<float> KnotVector = GetKnotVector();
    	int32 Span = FindKnotSpan(Parameter);
				
    	Math::ComputeBSplineBasisFunctions(KnotVector, Span, Parameter, Degree, Basis);
    	return TSplineInterpolationPolicy<ValueType>::InterpolateWithBasis(Window, Basis);
    }
	
protected:
	// Ensure the flat knot cache is up to date
	void EnsureFlatKnotsCache() const
	{
		if (bFlatKnotsCacheDirty)
		{
			RebuildFlatKnotsCache();
			bFlatKnotsCacheDirty = false;
		}
	}
    
	// Rebuild the flat knot cache from the pair representation
	void RebuildFlatKnotsCache() const
	{
		FlatKnots.Reset();
		for (const FKnot& Knot : PairKnots)
		{
			for (uint32 i = 0; i < Knot.Multiplicity; ++i)
			{
				FlatKnots.Add(Knot.Value);
			}
		}
	}
    
	// Mark the flat knot cache as dirty
	void MarkFlatKnotsCacheDirty() const
	{
		bFlatKnotsCacheDirty = true;
	}
	
    TArray<ValueType> Values;

	// Knot representation in pair form having multiplicity
	TArray<FKnot> PairKnots;
    
	// Cached flattened knot vector for compatible algorithms
	mutable TArray<float> FlatKnots;
	mutable bool bFlatKnotsCacheDirty;
	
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
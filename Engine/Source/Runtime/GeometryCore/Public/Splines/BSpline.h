// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Spline.h"
#include "BaseEvaluator.h"


enum class EBSplineKnotMode 
{
	/** Equal spacing between knots regardless of control point positions */
	Uniform,        

	/** Spacing based on actual distances between control points - good for uneven point distribution */
	ChordLength,    

	/** Uses square root of distances - helps prevent loops and cusps in the curve */
	Centripetal,    

	/** User-provided custom knot vector */
	Custom          
};

// Forward declaration
template<typename ScalarType, int32 Dimensions, int32 Degree>
class TBSpline;

template <typename ScalarType, int32 Dimensions, int32 Degree>
class TBSplineEvaluator final : public TBaseEvaluator<typename TChooseVectorType<ScalarType, Dimensions>::Type>
{
	static_assert(Degree > 0, "BSpline degree must be positive");
	
public:
	using FValue = typename TChooseVectorType<ScalarType, Dimensions>::Type;
	using Base = TBaseEvaluator<FValue>;
	
private:
	
	/** Vector containing knot values that determine spline parameterization */
	TArray<float> KnotVector;

	/** Number of control points in the spline */
	int32 NumValues = 0;

	/** Method used to generate the knot vector */
	EBSplineKnotMode KnotMode = EBSplineKnotMode::Uniform;

	/** Whether to clamp the endpoints for interpolation of first/last control points */
	bool bClampEnds = true;

public:
	TBSplineEvaluator()
	{
	}

	virtual TArray<const FValue*> FindWindow(
		TArrayView<const FStorageEntry<FValue>> Entries,
		float Parameter) const override
	{
		TArray<const FValue*> Window;
		if (Entries.Num() < Degree + 1)
		{
			return Window;
		}

		const float MappedParam = Base::MapToParentSpace(Parameter);
		const int32 Span = FindKnotSpan(MappedParam);

		// Get control points based on knot vector
		for (int32 i = 0; i <= Degree; ++i)
		{
			const int32 Index = Span - Degree + i;
			if (Index >= 0 && Index < Entries.Num())
			{
				Window.Add(&Entries[Index].Value);
			}
		}

		return Window;
	}

	virtual FValue InterpolateWindow(TArrayView<const FValue* const> Window, float Parameter) const override
	{
		TArray<float> Basis;
		const float MappedParam = Base::MapToParentSpace(Parameter);
		ComputeBasisFunctions(FindKnotSpan(MappedParam), MappedParam, Basis);
		return TSplineInterpolationPolicy<FValue>::InterpolateWithBasis(Window, Basis);
	}

	virtual int32 GetDegree() const override
	{
		return Degree;
	}

	/**
	 * Sets a custom knot vector and switches to custom knot mode
	 * @param NewKnots - Array of knot values. Must be non-decreasing and have correct length (n + p + 1)
	 * @param InNumValues - Number of values (control points) in the spline
	 * @return True if the knot vector was valid and set successfully
	 */
	bool SetCustomKnots(const TArray<float>& NewKnots, int32 InNumValues)
	{
		NumValues = InNumValues;
		const int32 RequiredKnots = NumValues + Degree + 1;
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
		KnotMode = EBSplineKnotMode::Custom;
		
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
	 */
	void UpdateKnotVector(const TArrayView<const FStorageEntry<FValue>>& Points)
	{
		NumValues = Points.Num();
		if (NumValues < Degree + 1)
		{
			UE_LOG(LogSpline, Error, TEXT("Not enough points for B-spline: %d (need >= %d)"),
				   NumValues, Degree + 1);
			return;
		}

		const int32 KnotCount = NumValues + Degree + 1;
		KnotVector.SetNum(KnotCount);

		switch (KnotMode)
		{
		case EBSplineKnotMode::Uniform:
			GenerateUniformKnots(KnotCount);
			break;
		case EBSplineKnotMode::ChordLength:
			GenerateChordLengthKnots(KnotCount, Points);
			break;
		case EBSplineKnotMode::Centripetal:
			GenerateCentripetalKnots(KnotCount, Points);
			break;
		case EBSplineKnotMode::Custom:
			// Do nothing - use existing knot vector
				break;
		}
	}
	
	/** Changes the method used to generate knot vectors */
	void SetKnotGenerationMode(EBSplineKnotMode InMode)
	{
		KnotMode = InMode;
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
	
	EBSplineKnotMode GetKnotMode() const
	{
		return KnotMode;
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
	
protected:
	virtual float GetParentSpaceMapping(float NormalizedParam) const override
	{
		if (KnotVector.Num() < 2) return NormalizedParam;

		float Start, End;
		GetKnotRange(Start, End);

		// Map normalized parameter to parent space
		return FMath::Lerp(Start, End, NormalizedParam);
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
		// Validate we have enough knots
		const int32 MinKnots = NumValues + Degree + 1;
		if (KnotVector.Num() < MinKnots)
		{
			UE_LOG(LogSpline, Error, TEXT("Not enough knots for FindKnotSpan"));
			return 0;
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
		const int32 MinKnots = NumValues + Degree + 1;
		if (KnotVector.Num() < MinKnots)
		{
			UE_LOG(LogSpline, Warning, TEXT("Not enough knots in ComputeBasisFunctions. Have %d, need %d"),
			       KnotVector.Num(), MinKnots);
			return;
		}

		OutBasis.SetNum(Degree + 1);
		TArray<float> Left;
		TArray<float> Right;
		Left.SetNum(Degree + 1);
		Right.SetNum(Degree + 1);

		OutBasis[0] = 1.0f;

		for (int32 j = 1; j <= Degree; ++j)
		{
			// Validate array indices before access
			const int32 LeftIndex = Span + 1 - j;
			const int32 RightIndex = Span + j;

			if (LeftIndex < 0 || LeftIndex >= KnotVector.Num() ||
				RightIndex < 0 || RightIndex >= KnotVector.Num())
			{
				UE_LOG(LogSpline, Warning, TEXT("Invalid knot indices in ComputeBasisFunctions: LeftIndex=%d, RightIndex=%d"),
				       LeftIndex, RightIndex);
				continue;
			}

			Left[j] = Parameter - KnotVector[LeftIndex];
			Right[j] = KnotVector[RightIndex] - Parameter;

			float Saved = 0.0f;

			for (int32 r = 0; r < j; ++r)
			{
				float Temp;
				const float Denominator = Right[r + 1] + Left[j - r];
				if (FMath::Abs(Denominator) < UE_SMALL_NUMBER)
				{
					Temp = 0.0f;
				}
				else
				{
					Temp = OutBasis[r] / Denominator;
				}

				OutBasis[r] = Saved + Right[r + 1] * Temp;
				Saved = Left[j - r] * Temp;
			}

			OutBasis[j] = Saved;
		}

		UE_LOG(LogSpline, VeryVerbose, TEXT("BSpline basis at t=%f, span=%d:"), Parameter, Span);
		for (int32 i = 0; i <= Degree; ++i)
		{
			UE_LOG(LogSpline, VeryVerbose, TEXT("  N_%d = %f"), i, OutBasis[i]);
		}
	}

	/** 
     * Generates a uniform knot vector with equal spacing
     * For clamped ends, multiplicity of degree+1 is used at endpoints
     */
	void GenerateUniformKnots(int32 KnotCount)
	{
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
					KnotVector[i] = KnotCount - 2 * Degree;
				}
				else
				{
					// Uniform spacing for internal knots
					KnotVector[i] = i - Degree;
				}
			}
			else
			{
				// Simple uniform spacing when not clamped
				KnotVector[i] = static_cast<float>(i);
			}
		}

		UE_LOG(LogSpline, Verbose, TEXT("Updated knot vector - Points: %d, Degree: %d, Knots: %d"),
			   NumValues, Degree, KnotCount);
		for (int32 i = 0; i < KnotCount; ++i)
		{
			UE_LOG(LogSpline, Verbose, TEXT("  Knot[%d] = %f"), i, KnotVector[i]);
		}
	}

	/**
     * Generates a knot vector based on chord lengths between control points
     * This gives better parameterization when control points are unevenly spaced
     */
    void GenerateChordLengthKnots(int32 KnotCount, const TArrayView<const FStorageEntry<FValue>>& Points)
    {
        if (Points.Num() < 2)
        {
            GenerateUniformKnots(KnotCount);
            return;
        }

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

        // Generate knot vector based on accumulated chord lengths
        for (int32 i = 0; i < KnotCount; ++i)
        {
            if (bClampEnds)
            {
                if (i <= Degree)
                {
                    KnotVector[i] = 0.0f;
                }
                else if (i >= KnotCount - Degree - 1)
                {
                    KnotVector[i] = 1.0f;
                }
                else
                {
                    // Accumulate normalized chord lengths
                    const int32 Segment = (i - Degree);
                    float Param = 0.0f;
                    for (int32 j = 0; j < Segment; ++j)
                    {
                        Param += (TotalLength > UE_SMALL_NUMBER) ? 
                            (Chords[j] / TotalLength) : 
                            (1.0f / (float)(Points.Num() - 1));
                    }
                    KnotVector[i] = Param;
                }
            }
            else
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
    void GenerateCentripetalKnots(int32 KnotCount, const TArrayView<const FStorageEntry<FValue>>& Points)
	{
		if (Points.Num() < 2)
		{
			GenerateUniformKnots(KnotCount);
			return;
		}

		TArray<float> Lengths;
		Lengths.Reserve(Points.Num() - 1);
		float TotalLength = 0.0f;
        
		for (int32 i = 1; i < Points.Num(); ++i)
		{
			const float Length = FMath::Sqrt(static_cast<float>((Points[i].Value - Points[i-1].Value).Size()));
			Lengths.Add(Length);
			TotalLength += Length;
		}

		for (int32 i = 0; i < KnotCount; ++i)
		{
			if (bClampEnds)
			{
				if (i <= Degree)
				{
					KnotVector[i] = 0.0f;
				}
				else if (i >= KnotCount - Degree - 1)
				{
					KnotVector[i] = 1.0f;
				}
				else
				{
					const int32 Segment = (i - Degree);
					float Param = 0.0f;
					for (int32 j = 0; j < Segment; ++j)
					{
						Param += (TotalLength > UE_SMALL_NUMBER) ? 
							(Lengths[j] / TotalLength) : 
							(1.0f / (float)(Points.Num() - 1));
					}
					KnotVector[i] = Param;
				}
			}
			else
			{
				const float Param = static_cast<float>(i) / static_cast<float>(KnotCount - 1);
				KnotVector[i] = Param * TotalLength;
			}
		}
	}

};

template <typename ScalarType, int32 Dimensions, int32 Degree = 3>
class TBSpline : public TSplineBase<ScalarType, Dimensions>
{
	static_assert(Degree > 0, "BSpline degree must be positive");
    
	using Base = TSplineBase<ScalarType, Dimensions>;
	
protected:
	virtual TSharedPtr<Base> CreateNewInstance() const override
	{
		return MakeShared<TBSpline>();
	}
    
	virtual void OnClone(TSharedPtr<Base> NewSpline, ESplineCloneFlags CloneFlags) const override
	{
		TSharedPtr<TBSpline> TypedSpline = StaticCastSharedPtr<TBSpline>(NewSpline);
		TypedSpline->GetEvaluator().SetKnotGenerationMode(this->GetEvaluator().GetKnotMode());
		TypedSpline->GetEvaluator().SetClampedEnds(this->GetEvaluator().IsClampedEnds());
        
		if (this->GetEvaluator().GetKnotMode() == EBSplineKnotMode::Custom)
		{
			TypedSpline->SetCustomKnots(this->GetEvaluator().GetKnotVector());
		}
	}
	
public:
	using typename Base::FValue;

	TBSpline()
		: Base(MakeUnique<TBSplineEvaluator<ScalarType, Dimensions, Degree>>())
	{
	}

	TBSplineEvaluator<ScalarType, Dimensions, Degree>& GetEvaluator()
	{
		return this->template GetEvaluatorAs<TBSplineEvaluator<ScalarType, Dimensions, Degree>>();
	}

	const TBSplineEvaluator<ScalarType, Dimensions, Degree>& GetEvaluator() const
	{
		return this->template GetEvaluatorAs<TBSplineEvaluator<ScalarType, Dimensions, Degree>>();
	}

	/**
	 * Sets a custom knot vector for the spline
	 * @param NewKnots - Array of knot values. Must be non-decreasing and have length numPoints + degree + 1
	 * @return True if the knot vector was valid and set successfully
	 */
	void SetCustomKnots(const TArray<float>& NewKnots)
	{
		GetEvaluator().SetCustomKnots(NewKnots, Base::GetNumKeys());
	}

	/**
	 * Adds a new value to the spline and updates knot vector accordingly
	 * @param Value - The control point value to add
	 * @param Parameter - Parameter value for the point
	 * @return Index of the added value
	 */
	virtual int32 AddValue(const FValue& Value, float Parameter) override
	{
		const int32 Index = Base::AddValue(Value, Parameter);
		// Update knot vector unless using custom knots
		if (GetEvaluator().GetKnotMode() != EBSplineKnotMode::Custom)
		{
			GetEvaluator().UpdateKnotVector(Base::Values->GetStorage().GetEntries());
		}
		return Index;
	}
	
	/**
	 * Changes how the knot vector is generated
	 * @param Mode - The new knot generation mode
	 */
	void SetKnotGenerationMode(EBSplineKnotMode Mode)
	{
		GetEvaluator().SetKnotGenerationMode(Mode);
		GetEvaluator().UpdateKnotVector(Base::Values->GetStorage().GetEntries());
	}

	/**
	 * Sets whether the spline should interpolate its endpoints
	 * @param bInClampEnds - True to interpolate endpoints, false for unclamped curve
	 */
	void SetClampedEnds(bool bInClampEnds)
	{
		GetEvaluator().SetClampedEnds(bInClampEnds);
		GetEvaluator().UpdateKnotVector(Base::Values->GetStorage().GetEntries());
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
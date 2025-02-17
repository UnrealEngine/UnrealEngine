// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
namespace Math
{

/** Helper for validating types and inputs */
struct FSplineValidation
{
	/** Get the default/zero value for a type */
	template<typename T>
	static T GetDefaultValue()
	{
		if constexpr (TIsConstructible<T, EForceInit>::Value)
		{
			return T(ForceInit);
		}
		return T(); 
	}

	template<typename T>
	static bool IsValidWindow(TArrayView<const T* const> Window, int32 RequiredSize)
	{
		if (Window.Num() < RequiredSize)
		{
			return false;
		}
    
		// Check for null pointers
		for (const T* Ptr : Window)
		{
			if (!Ptr)
			{
				return false;
			}
		}
    
		return true;
	}

	static bool IsValidKnotVector(const TArray<float>& Knots, int32 Degree)
	{
		// Need at least 2*(degree+1) knots
		if (Knots.Num() < 2*(Degree + 1))
		{
			return false;
		}

		// Check monotonicity
		for (int32 i = 1; i < Knots.Num(); ++i)
		{
			if (Knots[i] < Knots[i-1])
			{
				return false;
			}
		}

		return true;
	}

	static bool IsValidParameter(float Parameter)
	{
		return !FPlatformMath::IsNaN(Parameter) && 
			   FPlatformMath::IsFinite(Parameter);
	}

	template<typename T>
	static bool IsValidGeometry(TArrayView<const T* const> Window, float Tolerance = KINDA_SMALL_NUMBER)
	{
		if (Window.Num() < 2) return false;

		// Check for degenerate/repeated points
		for (int32 i = 1; i < Window.Num(); ++i)
		{
			if ((*Window[i] - *Window[i-1]).SizeSquared() < Tolerance)
			{
				return false;
			}
		}

		return true;
	}
};
	
// Cached factorial table access
template <int32 N>
const TArray<double>& GetFactorialTable()
{
	static TArray<double> Table;
	if (Table.Num() == 0)
	{
		Table.SetNum(N + 1);
		Table[0] = 1.0;
		for (int32 i = 1; i <= N; ++i)
		{
			Table[i] = Table[i - 1] * i;
		}
	}
	return Table;
}

// Cached binomial coefficient table
template<int32 N>
const TArray<TArray<double>>& GetBinomialTable()
{
	static TArray<TArray<double>> Table;
	if (Table.Num() == 0)
	{
		Table.SetNum(N + 1);
		for (int32 i = 0; i <= N; ++i)
		{
			Table[i].SetNum(i + 1);
			Table[i][0] = Table[i][i] = 1.0;
			for (int32 j = 1; j < i; ++j)
			{
				Table[i][j] = Table[i-1][j-1] + Table[i-1][j];
			}
		}
	}
	return Table;
}

/** Template-based derivative calculators for spline types */

// Helper struct for shared derivative implementation
template<typename T>
struct TGenericDerivativeHelper
{
	template<int32 Order>
	static T Compute(TArrayView<const T* const> Window, float Parameter)
	{
		// Basic validation
		if (!FSplineValidation::IsValidWindow(Window, Order + 1))
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		if (!FSplineValidation::IsValidParameter(Parameter))
		{
#if ENABLE_NAN_DIAGNOSTIC
			logOrEnsureNanError(TEXT("Invalid parameter in derivative calculation"));
#endif
			return FSplineValidation::GetDefaultValue<T>();
		}
		
		// Get pre-computed binomial coefficients
		static const auto& BinomialTable = GetBinomialTable<20>();
		static const auto& FactorialTable = GetFactorialTable<20>();

		const int32 WindowSize = Window.Num();
		if (Order >= WindowSize || Order >= BinomialTable.Num())
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		// Optional geometry validation for higher derivatives
		if (Order > 1 && !FSplineValidation::IsValidGeometry(Window))
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		T Result = FSplineValidation::GetDefaultValue<T>();
		const float t = Parameter;
		const float mt = 1.0f - t;

		// Compute derivative using binomial expansion
		for (int32 i = 0; i <= WindowSize - Order - 1; ++i)
		{
			double Coeff = BinomialTable[WindowSize - 1][i];

			// Protect against overflow
			if (Coeff > DBL_MAX / (WindowSize - 1))
			{
				return FSplineValidation::GetDefaultValue<T>();
			}
			
			// Apply derivative scaling
			Coeff *= FactorialTable[WindowSize - 1] / FactorialTable[WindowSize - Order - 1];
        
			// Apply parameter terms with underflow protection
			if (mt > 0.0f) 
			{
				const float PowMT = FMath::Pow(mt, WindowSize - Order - 1 - i);
				if (FPlatformMath::IsFinite(PowMT))
				{
					Coeff *= PowMT;
				}
			}
			if (t > 0.0f)
			{
				const float PowT = FMath::Pow(t, i);
				if (FPlatformMath::IsFinite(PowT))
				{
					Coeff *= PowT;
				}
			}

			Result += *Window[i] * Coeff;
		}
		return Result;
	}
};

// B-spline specific calculations
template <typename T, int32 Order>
struct TBSplineDerivativeCalculator
{
	static T Compute(
		TArrayView<const T* const> Window,
		const TArray<float>& Knots,
		int32 Span,
		float Parameter,
		int32 Degree,
		const T& DefaultValue = FSplineValidation::GetDefaultValue<T>())
	{
		// Extended validation
		if (!FSplineValidation::IsValidWindow(Window, Degree + 1) ||
			!FSplineValidation::IsValidKnotVector(Knots, Degree) ||
			!FSplineValidation::IsValidParameter(Parameter))
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		// Validate span range
		if (Span < 0 || Span >= Knots.Num() - Degree - 1)
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		// For higher derivatives, check geometry
		if (Order > 1 && !FSplineValidation::IsValidGeometry(Window))
		{
			return FSplineValidation::GetDefaultValue<T>();
		}
		
		// Compute basis functions and derivatives using Oslo algorithm
		TArray<TArray<float>> Basis;
		ComputeBSplineBasisFunctions<Order>(
			Span, Parameter, Degree, Knots, Basis);

		// Validate basis computation succeeded
		if (Basis.Num() == 0 || Basis[Order].Num() == 0)
		{
			return FSplineValidation::GetDefaultValue<T>();
		}
		
		// Apply basis to control points
		T Result = FSplineValidation::GetDefaultValue<T>();
		for (int32 i = 0; i <= Degree - Order; ++i)
		{
			Result += *Window[i] * Basis[Order][i];
		}

		// Scale by factorial ratio
		static const auto& FactorialTable = GetFactorialTable<20>();
		const double Scale = FactorialTable[Degree] / FactorialTable[Degree - Order];
		if (Scale > 0.0 && Scale < DBL_MAX)
		{
			return Result * Scale;
		}
		
		return FSplineValidation::GetDefaultValue<T>();
	}
};

// Bezier curve specific calculations
template <typename T, int32 Order>
struct TBezierDerivativeCalculator
{
	static T Compute(TArrayView<const T* const> Window, float Parameter, float SegmentScale)
	{
		if constexpr (Order > 3) 
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		if (!FSplineValidation::IsValidWindow(Window, 4) ||  // Cubic Bezier needs 4 points
			!FSplineValidation::IsValidParameter(Parameter))
		{
			return FSplineValidation::GetDefaultValue<T>();
		}

		// Use existing basis computation
		TArray<float> Basis;
		ComputeBezierBasis<Order>(Parameter, Basis);
    
		// Apply basis to control points
		T Result = FSplineValidation::GetDefaultValue<T>();
		for (int32 i = 0; i < Window.Num(); ++i)
		{
			Result += *Window[i] * Basis[i];
		}

		// Apply segment scaling based on derivative order
		return Result * FMath::Pow(SegmentScale, Order);
	}
};

// B-spline basis functions with derivatives
template <int32 Order>
void ComputeBSplineBasisFunctions(
	int32 Span,
	float Parameter,
	int32 Degree,
	const TArray<float>& Knots,
	TArray<TArray<float>>& OutBasis)
{
	// Initialize workspace for Oslo algorithm
	OutBasis.SetNum(Order + 1);
	for (auto& Row : OutBasis)
	{
		Row.SetNum(Degree + 1);
	}

	// Allocate workspace arrays
	TArray<float> Nders;
	Nders.SetNum((Degree + 1) * 2);

	// Initialize zeroth-degree functions
	for (int32 j = 0; j <= Degree; ++j)
	{
		Nders[j] = 0.0f;
	}

	// Find index of knot interval containing Parameter
	const float eps = 1e-6f;
	int32 Index = Span - Degree;
	for (int32 j = 0; j <= Degree; ++j, ++Index)
	{
		if (Parameter >= Knots[Index] - eps &&
			Parameter < Knots[Index + 1] + eps)
		{
			Nders[j] = 1.0f;
			break;
		}
	}

	// Compute derivatives using optimized Oslo algorithm
	for (int32 k = 1; k <= Order; ++k)
	{
		const int32 Stride = Degree + 1;
		float* Previous = &Nders[0];
		float* Current = &Nders[Stride];

		// Clear current row
		FMemory::Memzero(Current, Stride * sizeof(float));

		for (int32 j = 0; j < Degree - k + 1; ++j)
		{
			const float OneOverDeltaKnot = 1.0f / (
				Knots[Span + j + Degree - k + 1] - Knots[Span + j]);
			Current[j] = Previous[j] * OneOverDeltaKnot;

			if (j > 0)
			{
				Current[j] -= Previous[j - 1] * OneOverDeltaKnot;
			}
		}

		// Scale by degree
		const float Scale = static_cast<const float>(Degree - k + 1);
		for (int32 j = 0; j < Degree - k + 1; ++j)
		{
			Current[j] *= Scale;
		}

		// Swap buffers for next iteration
		Swap(Previous, Current);
	}

	// Copy results to output basis
	const float* FinalDerivs = &Nders[((Order + 1) % 2) * (Degree + 1)];
	for (int32 i = 0; i <= Degree - Order; ++i)
	{
		OutBasis[Order][i] = FinalDerivs[i];
	}
}

// Bezier basis computation
template <int32 Order>
static void ComputeBezierBasis(float t, TArray<float>& OutBasis)
{
	OutBasis.SetNumZeroed(4); // Cubic Bezier

	const float mt = 1.0f - t;

	if constexpr (Order == 0)
	{
		// Position basis
		OutBasis[0] = mt * mt * mt;
		OutBasis[1] = 3.0f * mt * mt * t;
		OutBasis[2] = 3.0f * mt * t * t;
		OutBasis[3] = t * t * t;
	}
	else if constexpr (Order == 1)
	{
		// First derivative basis
		OutBasis[0] = -3.0f * mt * mt;
		OutBasis[1] = 3.0f * mt * (1.0f - 3.0f * t);
		OutBasis[2] = 3.0f * t * (2.0f - 3.0f * t);
		OutBasis[3] = 3.0f * t * t;
	}
	else if constexpr (Order == 2)
	{
		// Second derivative basis
		OutBasis[0] = 6.0f * mt;
		OutBasis[1] = -12.0f + 18.0f * t;
		OutBasis[2] = 6.0f - 18.0f * t;
		OutBasis[3] = 6.0f * t;
	}
	else if constexpr (Order == 3)
	{
		// Third derivative basis (constant)
		OutBasis[0] = -6.0f;
		OutBasis[1] = 18.0f;
		OutBasis[2] = -18.0f;
		OutBasis[3] = 6.0f;
	}
}
} // end namespace UE::Geometry::Spline::Math
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE

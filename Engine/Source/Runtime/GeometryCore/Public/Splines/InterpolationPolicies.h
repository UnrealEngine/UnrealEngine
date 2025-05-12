// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
#include "SplineMath.h"
#include "ParameterizedTypes.h"

namespace UE
{
namespace Geometry
{
namespace Spline
{
	
// Trait to detect if type T supports math operations needed for interpolation.
template<typename T, typename = void>
struct TIsMathInterpolable : std::false_type {};

template<typename T>
struct TIsMathInterpolable<T, std::void_t<
	decltype(FMath::Lerp(std::declval<T>(), std::declval<T>(), 0.5f)),
	decltype(std::declval<T>() + std::declval<T>()),
	decltype(std::declval<T>() * std::declval<float>())
	>> : std::true_type {};
/**
 * Base spline interpolation policy that works across all spline types
 * Extends the existing parameter-based interpolation with window-based methods
 */
template<typename T>
class TSplineInterpolationPolicy
{
public:
	// Keep existing parameter-based interpolation (used by attribute channels)
	static T Interpolate(TArrayView<const T* const> Window, float Parameter)
	{
		if (Window.Num() < 2)
		{
			return Window.Num() == 1 ? *Window[0] : T();
		}
		if constexpr (TIsMathInterpolable<T>::value)
		{
			return FMath::Lerp(*Window[0], *Window[1], Parameter);
		}
		else
		{
			// Fallback for non-math types:
			return Parameter < 0.5f ? *Window[0] : *Window[1];
		}
	}

	// Add window-based interpolation for spline implementations
	static T InterpolateWithBasis(TArrayView<const T* const> Window, TArrayView<const float> Basis)
	{
		if constexpr (TIsMathInterpolable<T>::value)
		{
			T Result = T();  // Assumes T() gives a neutral value (e.g. zero vector)
			int32 Count = FMath::Min(Window.Num(), Basis.Num());
			for (int32 i = 0; i < Count; ++i)
			{
				// Assumes T supports addition and multiplication by float.
				Result = Result + (*Window[i] * Basis[i]);
			}
			return Result;
		}
		else
		{
			// Fallback: simply return the first element if available.
			return Window.Num() > 0 ? *Window[0] : T();
		}
	}

	// Template-based n-th derivative calculation
	template<int32 Order>
	static T EvaluateDerivative(TArrayView<const T* const> Window, float Parameter)
	{
		if (Order == 0)
		{
			return Interpolate(Window, Parameter);
		}
		if constexpr (TIsMathInterpolable<T>::value)
		{
			// For math types, use the generic derivative helper.
			return Math::TGenericDerivativeHelper<T, Order>::Compute(Window, Parameter);
		}
		else
		{
			// For non-math types, derivatives are not meaningful.
			// Return a default constructed value.
			return T();
		}
	}
};

// Specialization only for int32
template<>
class TSplineInterpolationPolicy<int32>
{
public:
	static int32 Interpolate(TArrayView<const int32* const> Window, float Parameter)
    {
        if (Window.Num() < 2)
        {
            return Window.Num() == 1 ? *Window[0] : 0;
        }
        
        // Handle boundary cases
        if (Parameter <= 0.0f) return *Window[0];
        if (Parameter >= 1.0f) return *Window[1];
        
        // For intermediate values, explicitly convert to avoid implicit conversion warnings
        const float Start = static_cast<float>(*Window[0]);
        const float End = static_cast<float>(*Window[1]);
        const float Result = Start + Parameter * (End - Start);
        
        // Round to nearest integer
        return FMath::RoundToInt(Result);
    }
    
    static int32 InterpolateWithBasis(TArrayView<const int32* const> Window, TArrayView<const float> Basis)
    {
        float Result = 0.0f;
        for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
        {
            Result += static_cast<float>(*Window[i]) * Basis[i];
        }
        return FMath::RoundToInt(Result);
    }

	// Template-based n-th derivative calculation
	template<int32 Order>
	static int32 EvaluateDerivative(TArrayView<const int32* const> Window, float Parameter)
	{
		if (Order == 0)
		{
			return Interpolate(Window, Parameter);
		}
		return Math::TGenericDerivativeHelper<int32, Order>::Compute(Window, Parameter);
	}
};
	
// FLinearColor interpolation policy
template<>
class TSplineInterpolationPolicy<FLinearColor>
{
public:
	static FLinearColor Interpolate(TArrayView<const FLinearColor* const> Window, float Parameter)
	{
		if (Window.Num() < 2)
		{
			return Window.Num() == 1 ? *Window[0] : FLinearColor();
		}

		// Convert to linear color for better interpolation
		return FLinearColor::LerpUsingHSV(*Window[0],*Window[1], Parameter).ToFColor(true);
	}

	static FLinearColor InterpolateWithBasis(TArrayView<const FLinearColor* const> Window, TArrayView<const float> Basis)
	{
		// Convert all colors to linear space first
		TArray<FLinearColor> LinearColors;
		LinearColors.Reserve(Window.Num());
		for (const FLinearColor* Color : Window)
		{
			LinearColors.Add(*Color);
		}

		// Perform weighted sum in linear space
		FLinearColor Result = FLinearColor::Black;
		for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
		{
			Result += LinearColors[i] * Basis[i];
		}

		// Convert back to FColor
		return Result;
	}

	// Template-based n-th derivative calculation
	template<int32 Order>
	static FLinearColor EvaluateDerivative(TArrayView<const FLinearColor* const> Window, float Parameter)
	{
		if (Order == 0)
		{
			return Interpolate(Window, Parameter);
		}
		return Math::TGenericDerivativeHelper<FLinearColor, Order>::Compute(Window, Parameter);
	}
};

// FQuat interpolation policy
template<>
class TSplineInterpolationPolicy<FQuat>
{
public:
	// Existing parameter-based interpolation
	static FQuat Interpolate(TArrayView<const FQuat* const> Window, float Parameter)
	{
		if (Window.Num() < 2)
		{
			return Window.Num() == 1 ? *Window[0] : FQuat::Identity;
		}
		return FQuat::Slerp(*Window[0], *Window[1], Parameter);
	}

	// Window-based interpolation for spline implementations
	static FQuat InterpolateWithBasis(TArrayView<const FQuat* const> Window, TArrayView<const float> Basis)
	{
		FQuat Result(0.f, 0.f, 0.f, 0.f);
		float TotalWeight = 0.0f;

		for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
		{
			const float Weight = Basis[i];
			if (Weight > UE_SMALL_NUMBER)
			{
				const FQuat& Q = *Window[i];
				const double Dot = Result.W * Q.W + Result.X * Q.X + Result.Y * Q.Y + Result.Z * Q.Z;
				Result += (Dot >= 0.0f ? Q : -Q) * Weight;
				TotalWeight += Weight;
			}
		}

		if (TotalWeight > UE_SMALL_NUMBER)
		{
			Result.Normalize();
		}
		return Result;
	}

	// Template-based n-th derivative calculation
	template<int32 Order>
	static FQuat EvaluateDerivative(TArrayView<const FQuat* const> Window, float Parameter)
	{
		if (Order == 0)
		{
			return Interpolate(Window, Parameter);
		}

		// First derivative - angular velocity
		if (Order == 1)
		{
			// Adaptive h based on the difference between quaternions at Parameter and Parameter + base_h
			float base_h = 0.01f; // Start with a reasonable base value
			FQuat Q0 = Interpolate(Window, Parameter);
			FQuat Q1base = Interpolate(Window, Parameter + base_h);
			float diff = static_cast<float>(Q0.AngularDistance(Q1base)); // Use a suitable distance metric
			float h = base_h * FMath::Clamp(diff, 0.001f, 0.1f); // Adjust h based on the difference

			FQuat Q1 = Interpolate(Window, Parameter + h);
			return (Q1 * Q0.Inverse()).Log() * (1.0f / h);
		}

		// Second derivative - angular acceleration
		if (Order == 2)
		{
			// Use the same adaptive h as the first derivative, centered around the parameter
			float base_h = 0.01f;
			FQuat Q_m1 = Interpolate(Window, Parameter - base_h);
			FQuat Q_p1 = Interpolate(Window, Parameter + base_h);
			float diff = static_cast<float>(Q_m1.AngularDistance(Q_p1));
			float h = base_h * FMath::Clamp(diff / 2.0f, 0.001f, 0.1f);  // Divide diff by 2 for centering

			FQuat V0 = EvaluateDerivative<1>(Window, Parameter - h);
			FQuat V1 = EvaluateDerivative<1>(Window, Parameter + h);
			return (V1 * V0.Inverse()).Log() * (1.0f / (2.0f * h));
		}

		// Higher orders generally not meaningful for rotations
		return FQuat::Identity;
	}

};

// FTransform interpolation policy
template<>
class TSplineInterpolationPolicy<FTransform>
{
public:
	static FTransform Interpolate(TArrayView<const FTransform* const> Window, float Parameter)
	{
		if (Window.Num() < 2)
		{
			return Window.Num() == 1 ? *Window[0] : FTransform::Identity;
		}

		const FTransform& A = *Window[0];
		const FTransform& B = *Window[1];

		FTransform Result;
		Result.SetLocation(FMath::Lerp(A.GetLocation(), B.GetLocation(), Parameter));
		Result.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), Parameter));
		Result.SetScale3D(FMath::Lerp(A.GetScale3D(), B.GetScale3D(), Parameter));

		return Result;
	}

	static FTransform InterpolateWithBasis(TArrayView<const FTransform* const> Window, TArrayView<const float> Basis)
	{
		// Handle empty case
		if (Window.Num() == 0 || Basis.Num() == 0)
		{
			return FTransform::Identity;
		}

		// Interpolate components separately
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		FVector Scale = FVector(1.0f);

		float TotalRotWeight = 0.0f;

		// Weighted sum of locations
		for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
		{
			const float Weight = Basis[i];
			if (Weight > UE_SMALL_NUMBER)
			{
				Location += Window[i]->GetLocation() * Weight;
				Scale += Window[i]->GetScale3D() * Weight;

				// Handle rotation separately with proper quaternion blending
				const FQuat& Q = Window[i]->GetRotation();
				const double Dot = Rotation.W * Q.W + Rotation.X * Q.X + Rotation.Y * Q.Y + Rotation.Z * Q.Z;
				Rotation += (Dot >= 0.0f ? Q : -Q) * Weight;
				TotalRotWeight += Weight;
			}
		}

		// Normalize the quaternion if we accumulated any weights
		if (TotalRotWeight > UE_SMALL_NUMBER)
		{
			Rotation.Normalize();
		}

		return FTransform(Rotation, Location, Scale);
	}

	template<int32 Order>
	static FTransform EvaluateDerivative(TArrayView<const FTransform* const> Window, float Parameter)
	{
		if (Order == 0)
		{
			return Interpolate(Window, Parameter);
		}

		// Split into components
		TArray<FVector> Translations;
		TArray<FQuat> Rotations;
		TArray<FVector> Scales;
        
		Translations.SetNum(Window.Num());
		Rotations.SetNum(Window.Num());
		Scales.SetNum(Window.Num());
        
		for (int32 i = 0; i < Window.Num(); ++i)
		{
			Translations[i] = Window[i]->GetTranslation();
			Rotations[i] = Window[i]->GetRotation();
			Scales[i] = Window[i]->GetScale3D();
		}

		// Calculate derivatives for each component
		TArrayView<const FVector> TransView(Translations.GetData(), Translations.Num());
		TArrayView<const FQuat> RotView(Rotations.GetData(), Rotations.Num());
		TArrayView<const FVector> ScaleView(Scales.GetData(), Scales.Num());

		FVector TransResult = TSplineInterpolationPolicy<FVector>::EvaluateDerivative<Order>(TransView, Parameter);
		FQuat RotResult = TSplineInterpolationPolicy<FQuat>::EvaluateDerivative<Order>(RotView, Parameter);
		FVector ScaleResult = TSplineInterpolationPolicy<FVector>::EvaluateDerivative<Order>(ScaleView, Parameter);

		return FTransform(RotResult, TransResult, ScaleResult);
	}
};


// Base derivative calculator
template <typename T, int32 Order>
struct TDerivativePolicy
{
	static T Compute(TArrayView<const T* const> Window, float Parameter)
	{
		return TSplineInterpolationPolicy<T>::template EvaluateDerivative<Order>(Window, Parameter);
	}
};
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE
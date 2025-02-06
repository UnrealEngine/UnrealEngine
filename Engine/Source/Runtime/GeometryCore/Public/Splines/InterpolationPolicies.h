// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ParameterizedTypes.h"

/**
 * Common interpolation policies for built-in types
 */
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
        return FMath::Lerp(*Window[0], *Window[1], Parameter);
    }

    // Add window-based interpolation for spline implementations
    static T InterpolateWithBasis(TArrayView<const T* const> Window, TArrayView<const float> Basis)
    {
        T Result = T();
        for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
        {
            Result += *Window[i] * Basis[i];
        }
        return Result;
    }

    // Helper for auto-tangent computation
    static T BlendTangents(const T& A, const T& B, float Alpha = 0.5f)
    {
        return Interpolate({ &A, &B }, Alpha);
    }
};

// FColor interpolation policy
template<>
class TSplineInterpolationPolicy<FColor>
{
public:
    static FColor Interpolate(TArrayView<const FColor* const> Window, float Parameter)
    {
        if (Window.Num() < 2)
        {
            return Window.Num() == 1 ? *Window[0] : FColor();
        }
        
        // Convert to linear color for better interpolation
        return FLinearColor::LerpUsingHSV(
            FLinearColor(*Window[0]),
            FLinearColor(*Window[1]),
            Parameter
        ).ToFColor(true);
    }

    static FColor InterpolateWithBasis(TArrayView<const FColor* const> Window, TArrayView<const float> Basis)
    {
        // Convert all colors to linear space first
        TArray<FLinearColor> LinearColors;
        LinearColors.Reserve(Window.Num());
        for (const FColor* Color : Window)
        {
            LinearColors.Add(FLinearColor(*Color));
        }

        // Perform weighted sum in linear space
        FLinearColor Result = FLinearColor::Black;
        for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
        {
            Result += LinearColors[i] * Basis[i];
        }

        // Convert back to FColor
        return Result.ToFColor(true);
    }

    static FColor BlendTangents(const FColor& A, const FColor& B, float Alpha = 0.5f)
    {
        return FLinearColor::LerpUsingHSV(FLinearColor(A), FLinearColor(B), Alpha).ToFColor(true);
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
        return FLinearColor::LerpUsingHSV(
            *Window[0],
            *Window[1],
            Parameter
        ).ToFColor(true);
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

    static FLinearColor BlendTangents(const FLinearColor& A, const FLinearColor& B, float Alpha = 0.5f)
    {
        return FLinearColor::LerpUsingHSV(A, B, Alpha);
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
        FQuat Result = FQuat::Identity;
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

    static FQuat BlendTangents(const FQuat& A, const FQuat& B, float Alpha = 0.5f)
    {
        return FQuat::Slerp(A, B, Alpha);
    }
};

// FRotator interpolation policy
template<>
class TSplineInterpolationPolicy<FRotator>
{
public:
    static FRotator Interpolate(TArrayView<const FRotator* const> Window, float Parameter)
    {
        if (Window.Num() < 2)
        {
            return Window.Num() == 1 ? *Window[0] : FRotator::ZeroRotator;
        }
        
        return FMath::LerpRange(*Window[0], *Window[1], Parameter);
    }

    static FRotator InterpolateWithBasis(TArrayView<const FRotator* const> Window, TArrayView<const float> Basis)
    {
        // Convert to quaternions for better interpolation
        TArray<FQuat> Quats;
        Quats.Reserve(Window.Num());
        for (const FRotator* Rot : Window)
        {
            Quats.Add(Rot->Quaternion());
        }

        // Use quaternion interpolation
        FQuat Result = TSplineInterpolationPolicy<FQuat>::InterpolateWithBasis(
            MakeArrayView((const FQuat**)Quats.GetData(), Quats.Num()),
            Basis
        );

        return FRotator(Result);
    }

    static FRotator BlendTangents(const FRotator& A, const FRotator& B, float Alpha = 0.5f)
    {
        return FMath::LerpRange(A, B, Alpha);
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

    static FTransform BlendTangents(const FTransform& A, const FTransform& B, float Alpha = 0.5f)
    {
        FTransform Result;
        Result.SetLocation(FMath::Lerp(A.GetLocation(), B.GetLocation(), Alpha));
        Result.SetRotation(FQuat::Slerp(A.GetRotation(), B.GetRotation(), Alpha));
        Result.SetScale3D(FMath::Lerp(A.GetScale3D(), B.GetScale3D(), Alpha));
        return Result;
    }
};

// Specialization for vectors
template<>
class TSplineInterpolationPolicy<FVector3f>
{
public:
    // Classic two-point interpolation
    static FVector3f Interpolate(TArrayView<const FVector3f* const> Window, float Parameter)
    {
        if (Window.Num() < 2)
        {
            return Window.Num() == 1 ? *Window[0] : FVector3f::ZeroVector;
        }
        return FMath::Lerp(*Window[0], *Window[1], Parameter);
    }

    // Window-based interpolation for splines
    static FVector3f InterpolateWithBasis(TArrayView<const FVector3f* const> Window, TArrayView<const float> Basis)
    {
        FVector3f Result = FVector3f::ZeroVector;
        for (int32 i = 0; i < FMath::Min(Window.Num(), Basis.Num()); ++i)
        {
            Result += *Window[i] * Basis[i];
        }
        return Result;
    }

    static FVector3f BlendTangents(const FVector3f& A, const FVector3f& B, float Alpha = 0.5f)
    {
        return FMath::Lerp(A, B, Alpha);
    }
};
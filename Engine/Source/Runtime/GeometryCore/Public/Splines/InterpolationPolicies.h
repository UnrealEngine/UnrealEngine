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

	// Default derivative calculation
	static T CalculateDerivative(const T& Start, const T& End, float ParamSpaceScale)
    {
    	return (End - Start) * ParamSpaceScale;
    }

	// Default second derivative calculation
	static T CalculateSecondDerivative(const T& Start, const T& Mid, const T& End, float ParamSpaceScale)
    {
    	T FirstDeriv1 = Mid - Start;
    	T FirstDeriv2 = End - Mid;
    	return (FirstDeriv2 - FirstDeriv1) * ParamSpaceScale;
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

	static FLinearColor CalculateDerivative(const FLinearColor& Start, const FLinearColor& End, float ParamSpaceScale)
    {
    	return (End - Start) * ParamSpaceScale;
    }

	static FLinearColor CalculateSecondDerivative(const FLinearColor& Start, const FLinearColor& Mid, const FLinearColor& End, float ParamSpaceScale)
    {
    	FLinearColor FirstDeriv1 = Mid - Start;
    	FLinearColor FirstDeriv2 = End - Mid;
    	return (FirstDeriv2 - FirstDeriv1) * ParamSpaceScale;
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

	static FQuat CalculateDerivative(const FQuat& Start, const FQuat& End, float ParamSpaceScale)
    {
    	const double Dot = Start | End;
    	const FQuat TargetQuat = (Dot < 0) ? -End : End;
    	FQuat Delta = TargetQuat * Start.Inverse();
        
    	FVector Axis;
    	float Angle;
    	Delta.ToAxisAndAngle(Axis, Angle);
        
    	const FVector AngularVelocity = Axis * Angle * ParamSpaceScale;
    	return FQuat(AngularVelocity.X, AngularVelocity.Y, AngularVelocity.Z, 0.0f);
    }

	static FQuat CalculateSecondDerivative(const FQuat& Start, const FQuat& Mid, const FQuat& End, float ParamSpaceScale)
    {
    	auto CalcAngularVelocity = [](const FQuat& q0, const FQuat& q1) -> FVector
    	{
    		const double Dot = q0 | q1;
    		const FQuat TargetQuat = (Dot < 0) ? -q1 : q1;
    		FQuat Delta = TargetQuat * q0.Inverse();
            
    		FVector Axis;
    		float Angle;
    		Delta.ToAxisAndAngle(Axis, Angle);
    		return Axis * Angle;
    	};

    	FVector AngVel1 = CalcAngularVelocity(Start, Mid);
    	FVector AngVel2 = CalcAngularVelocity(Mid, End);
    	const FVector AngularVelocity = (AngVel2 - AngVel1) * ParamSpaceScale;
    	return FQuat(AngularVelocity.X, AngularVelocity.Y, AngularVelocity.Z, 0.0f);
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
	static FRotator CalculateDerivative(const FRotator& Start, const FRotator& End, float ParamSpaceScale)
    {
    	// Convert to quaternions for better interpolation
    	FQuat StartQuat = Start.Quaternion();
    	FQuat EndQuat = End.Quaternion();
        
    	// Use quaternion derivative calculation and convert back to rotator
    	FQuat QuatDeriv = TSplineInterpolationPolicy<FQuat>::CalculateDerivative(StartQuat, EndQuat, ParamSpaceScale);
    	return FRotator(QuatDeriv);
    }

	static FRotator CalculateSecondDerivative(const FRotator& Start, const FRotator& Mid, const FRotator& End, float ParamSpaceScale)
    {
    	// Convert to quaternions for better interpolation
    	FQuat StartQuat = Start.Quaternion();
    	FQuat MidQuat = Mid.Quaternion();
    	FQuat EndQuat = End.Quaternion();
        
    	// Use quaternion second derivative calculation and convert back to rotator
    	FQuat QuatSecondDeriv = TSplineInterpolationPolicy<FQuat>::CalculateSecondDerivative(StartQuat, MidQuat, EndQuat, ParamSpaceScale);
    	return FRotator(QuatSecondDeriv);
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

	static FTransform CalculateDerivative(const FTransform& Start, const FTransform& End, float ParamSpaceScale)
    {
    	FTransform Result;
    	Result.SetLocation((End.GetLocation() - Start.GetLocation()) * ParamSpaceScale);
        
    	// Use quaternion derivative for rotation
    	const FQuat& StartRot = Start.GetRotation();
    	const FQuat& EndRot = End.GetRotation();
    	Result.SetRotation(TSplineInterpolationPolicy<FQuat>::CalculateDerivative(StartRot, EndRot, ParamSpaceScale));
        
    	Result.SetScale3D((End.GetScale3D() - Start.GetScale3D()) * ParamSpaceScale);
    	return Result;
    }

	static FTransform CalculateSecondDerivative(const FTransform& Start, const FTransform& Mid, const FTransform& End, float ParamSpaceScale)
    {
    	FTransform Result;
        
    	// Location and scale use standard second derivative
    	FVector LocationDeriv1 = Mid.GetLocation() - Start.GetLocation();
    	FVector LocationDeriv2 = End.GetLocation() - Mid.GetLocation();
    	Result.SetLocation((LocationDeriv2 - LocationDeriv1) * ParamSpaceScale);

    	// Use quaternion second derivative for rotation
    	const FQuat& StartRot = Start.GetRotation();
    	const FQuat& MidRot = Mid.GetRotation();
    	const FQuat& EndRot = End.GetRotation();
    	Result.SetRotation(TSplineInterpolationPolicy<FQuat>::CalculateSecondDerivative(StartRot, MidRot, EndRot, ParamSpaceScale));

    	FVector ScaleDeriv1 = Mid.GetScale3D() - Start.GetScale3D();
    	FVector ScaleDeriv2 = End.GetScale3D() - Mid.GetScale3D();
    	Result.SetScale3D((ScaleDeriv2 - ScaleDeriv1) * ParamSpaceScale);

    	return Result;
    }
};
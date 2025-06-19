// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Math/Vector.h"
#include "Math/Quat.h"

namespace AnimationMath
{
	// Reference https://theorangeduck.com/page/spring-roll-call 

	FORCEINLINE float SpringHalfLifeToDamping(float HalfLife, float eps = 1e-5f)
	{
		return (4.0f * UE_LN2) / (HalfLife + eps);
	}

	FORCEINLINE float SpringDampingToHalfLife(float Damping)
	{
		return Damping / (4.0f * UE_LN2);
	}

	FORCEINLINE float SpringSmoothingTimeToHalfLife(float SmoothingTime)
	{
		return SmoothingTime / UE_LN2;
	}

	FORCEINLINE float SpringHalfLifeToSmoothingTime(float HalfLife)
	{
		return HalfLife * UE_LN2;
	}

	FORCEINLINE float SpringSmoothingTimeToDamping(float SmoothTime, float eps = 1e-5f)
	{
		return 4.0f / (SmoothTime + eps);
	}

	FORCEINLINE float SpringSmoothingTimeToStrength(float SmoothingTime)
	{
		return 2.0f / SmoothingTime;
	}

	FORCEINLINE FVector QuatToScaledAngleAxis(const FQuat& Q)
	{
		FQuat QLog = Q.Log();
		return 2.0f * FVector(QLog.X, QLog.Y, QLog.Z);
	}

	FORCEINLINE FQuat QuatFromScaledAngleAxis(FVector V)
	{
		V /= 2.0f;
		FQuat QLog(V.X, V.Y, V.Z, 0.0f);
		return QLog.Exp();
	}

	// Simplified version of FMath::CriticallyDampedSmoothing where v_goal is assumed to be 0
	template<typename T>
	void SimpleSpringDamper(
		T& x,
		T& v,
		T x_goal,
		float SmoothingTime,
		float dt)
	{
		float y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;
		T j0 = x - x_goal;
		T j1 = v + j0 * y;
		float eydt = FMath::InvExpApprox(y * dt);

		x = eydt * (j0 + j1 * dt) + x_goal;
		v = eydt * (v - j1 * y * dt);
	}

	// Specialized quaternion version, uses FVector for velocity
	inline void SimpleSpringDamperQuat(
		FQuat& InOutRotation,
		FVector& InOutAngularVelocityRadians,
		const FQuat& TargetRotation,
		float SmoothingTime,
		float DeltaTime)
	{
		float y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;

		FQuat diff = InOutRotation * TargetRotation.Inverse();
		diff.EnforceShortestArcWith(FQuat::Identity);
		FVector j0 = QuatToScaledAngleAxis(diff);
		FVector j1 = InOutAngularVelocityRadians + j0 * y;

		float eydt = FMath::InvExpApprox(y * DeltaTime);

		InOutRotation = QuatFromScaledAngleAxis(eydt * (j0 + j1 * DeltaTime)) * TargetRotation;
		InOutAngularVelocityRadians = eydt * (InOutAngularVelocityRadians - j1 * y * DeltaTime);
	}

	inline void SpringCharacterUpdate(
		FVector& InOutPosition,
		FVector& InOutVelocity,
		FVector& InOutAcceleration,
		const FVector& TargetVelocity,
		float SmoothingTime,
		float DeltaTime,
		float VDeadzone = 1e-2,
		float ADeadzone = 1e-4)
	{
		float y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;
		FVector j0 = InOutVelocity - TargetVelocity;
		FVector j1 = InOutAcceleration + j0 * y;
		float eydt = FMath::InvExpApprox(y * DeltaTime);

		InOutPosition = eydt * (((-j1) / (y * y)) + ((-j0 - j1 * DeltaTime) / y)) +
			(j1 / (y * y)) + j0 / y + TargetVelocity * DeltaTime + InOutPosition;
		InOutVelocity = eydt * (j0 + j1 * DeltaTime) + TargetVelocity;
		InOutAcceleration = eydt * (InOutAcceleration - j1 * y * DeltaTime);

		if ((TargetVelocity - InOutVelocity).SquaredLength() < FMath::Square(VDeadzone))
		{
			// We reached our target
			InOutVelocity = TargetVelocity;

			if (InOutAcceleration.SquaredLength() < FMath::Square(ADeadzone))
			{
				InOutAcceleration = FVector::ZeroVector;
			}
		}
	}

	// Specialized quaternion damper, similar to FMath::ExponentialSmoothingApprox but for quats
	FORCEINLINE FQuat Damper(const FQuat& CurrentRotation, const FQuat& TargetRotation, float SmoothingTime, float DeltaTime, float Eps = 1e-5f)
	{
		if (SmoothingTime < Eps)
			return TargetRotation;

		return FQuat::Slerp(CurrentRotation, TargetRotation, 1.0f - FMath::InvExpApprox((DeltaTime) / (SmoothingTime)));
	}
}
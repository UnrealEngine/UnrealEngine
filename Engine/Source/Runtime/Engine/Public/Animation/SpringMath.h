// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Math/Vector.h"
#include "Math/Quat.h"

namespace SpringMath
{
	// Reference https://theorangeduck.com/page/spring-roll-call 

	constexpr float SpringHalfLifeToDamping(float HalfLife, float eps = 1e-5f)
	{
		return (4.0f * UE_LN2) / (HalfLife + eps);
	}

	constexpr float SpringDampingToHalfLife(float Damping)
	{
		return Damping / (4.0f * UE_LN2);
	}

	constexpr float SpringSmoothingTimeToHalfLife(float SmoothingTime)
	{
		return SmoothingTime / UE_LN2;
	}

	constexpr float SpringHalfLifeToSmoothingTime(float HalfLife)
	{
		return HalfLife * UE_LN2;
	}

	constexpr float SpringSmoothingTimeToDamping(float SmoothingTime, float eps = 1e-5f)
	{
		return 4.0f / FMath::Max(SmoothingTime, eps);
	}

	constexpr float SpringSmoothingTimeToStrength(float SmoothingTime, float eps = 1e-5f)
	{
		return 2.0f / FMath::Max(SmoothingTime, eps);
	}

	constexpr float SpringStrengthToSmoothingTime(float Strength, float eps = 1e-5f)
	{
		return 2.0f / FMath::Max(Strength, eps);
	}

	constexpr float HalfLifeToLag(float HalfLife)
	{
		return HalfLife / UE_LN2;
	}

	constexpr float LagToHalfLife(float Lag)
	{
		return Lag * UE_LN2;
	}

	inline FVector QuatToScaledAngleAxis(const FQuat& Q)
	{
		FQuat QLog = Q.Log();
		return 2.0f * FVector(QLog.X, QLog.Y, QLog.Z);
	}

	inline FQuat QuatFromScaledAngleAxis(FVector V)
	{
		V /= 2.0f;
		FQuat QLog(V.X, V.Y, V.Z, 0.0f);
		return QLog.Exp();
	}

	/** Simplified version of FMath::CriticallyDampedSmoothing where v_goal is assumed to be 0
	 * 
	 * @tparam T The type to be damped 
	 * @param InOutX The value to be damped
	 * @param InOutV The speed of the value to be damped
	 * @param TargetX The goal to damp towards
	 * @param SmoothingTime The smoothing time to use for the spring. Longer times lead to more damped behaviour. A time of 0 will snap X to XGoal
	 * @param DeltaTime Timestep in seconds
	 */
	template<typename T>
	void SimpleSpringDamper(
		T& InOutX,
		T& InOutV,
		T TargetX,
		float SmoothingTime,
		float DeltaTime)
	{
		float y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;
		T j0 = InOutX - TargetX;
		T j1 = InOutV + j0 * y;
		float eydt = FMath::InvExpApprox(y * DeltaTime);

		InOutX = eydt * (j0 + j1 * DeltaTime) + TargetX;
		InOutV = eydt * (InOutV - j1 * y * DeltaTime);
	}

	/** Specialized quaternion version, uses FVector for angular velocity
	 * 
	 * @param InOutRotation The value to be damped
	 * @param InOutAngularVelocityRadians The angular velocity of the rotation in radians
	 * @param TargetRotation The target rotation to damp towards
	 * @param SmoothingTime he smoothing time to use for the spring. Longer times lead to more damped behaviour. A time of 0 will snap InOutRotation to TargetRotation
	 * @param DeltaTime 
	 */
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

	/** A velocity spring will damp towards a target that follows a fixed linear target velocity, allowing control of the interpolation speed
	 * while still giving a smoothed beheaviour. A SmoothingTime of 0 will give a linear interpolation between X and TargetX
	 * 
	 * @tparam TFloat The type of floating point to damp (e.g. float or double)
	 * @param InOutX The value to be damped
	 * @param InOutV The velocity of the value to be damped
	 * @param InOutXi The intermediate target of the value to be damped
	 * @param TargetX The target value of X to damp towards
	 * @param TargetV The desired linear velocity of X to achieve while damping towards X
	 * @param SmoothingTime The smoothing time to use while damping towards X. Higher values will give more smoothed behaviour. A value of 0 will give a linear interpolation of X to Target
	 * @param DeltaTime The timestep in seconds
	 */
	template <typename TFloat>
	void VelocitySpringDamper(
		TFloat& InOutX,
		TFloat& InOutV,
		TFloat& InOutXi,
		TFloat TargetX,
		TFloat TargetV,
		float SmoothingTime,
		float DeltaTime)
	{
		float halflife = SpringSmoothingTimeToHalfLife(SmoothingTime);
		static_assert(std::is_floating_point_v<TFloat>, "TFloat must be floating point");

		TFloat x_diff = ((TargetX - InOutXi) > 0.0f ? 1.0f : -1.0f) * TargetV;

		float t_goal_future = HalfLifeToLag(halflife);
		TFloat x_goal_future = fabs(TargetX - InOutXi) > t_goal_future * TargetV ? InOutXi + x_diff * t_goal_future : TargetX;

		SimpleSpringDamper(InOutX, InOutV, x_goal_future, halflife, DeltaTime);

		InOutXi = fabs(TargetX - InOutXi) > DeltaTime * TargetV ? InOutXi + x_diff * DeltaTime : TargetX;
	}

	/** A velocity spring will damp towards a target that follows a fixed linear target velocity, allowing control of the interpolation speed
	* while still giving a smoothed beheaviour. A SmoothingTime of 0 will give a linear interpolation between X and TargetX
	 * 
	 * @tparam TVector 
	 * @param InOutX The value to be damped
	 * @param InOutV The velocity of the value to be damped
	 * @param InOutXi The intermediate target of the value to be damped
	 * @param TargetX The target value of X to damp towards
	 * @param MaxV The max velocity to use for the intermediate target interpolation
	 * @param SmoothingTime The smoothing time to use while damping towards X. Higher values will give more smoothed behaviour. A value of 0 will give a linear interpolation of X to Target
	 * @param DeltaTime The timestep in seconds
	 */
	template <typename TVector>
	void VelocitySpringDamper(
		TVector& InOutX,
		TVector& InOutV,
		TVector& InOutXi,
		TVector TargetX,
		float MaxV,
		float SmoothingTime,
		float DeltaTime)
	{
		float halflife = SpringSmoothingTimeToHalfLife(SmoothingTime);
		TVector x_diff = TargetX - InOutXi;
		float x_diff_length = x_diff.Length();
		TVector x_diff_dir = x_diff_length > FLT_EPSILON ? x_diff / x_diff_length : TVector::ZeroVector;

		float t_goal_future = HalfLifeToLag(halflife);
		TVector x_goal_future = x_diff_length > t_goal_future * MaxV ? InOutXi + (x_diff_dir * MaxV) * t_goal_future : TargetX;

		SimpleSpringDamper(InOutX, InOutV, x_goal_future, halflife, DeltaTime);

		InOutXi = x_diff_length > DeltaTime * MaxV ? InOutXi + x_diff_dir * MaxV * DeltaTime : TargetX;
	}

	/** Update a position representing a character given a target velocity using a simple damped spring
	 * 
	 * @param InOutPosition 
	 * @param InOutVelocity 
	 * @param InOutAcceleration 
	 * @param TargetVelocity 
	 * @param SmoothingTime 
	 * @param DeltaTime 
	 * @param VDeadzone 
	 * @param ADeadzone 
	 */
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

	/** Gives predicted positions, velocities and accelerations for SpringCharacterUpdate
	 * 
	 * @param OutPredictedPositions 
	 * @param OutPredictedVelocities 
	 * @param OutPredictedAccelerations 
	 * @param PredictCount 
	 * @param CurrentPosition 
	 * @param CurrentVelocity 
	 * @param CurrentAcceleration 
	 * @param VGoal 
	 * @param SmoothingTime 
	 * @param SecondsPerPredictionStep 
	 * @param VDeadzone 
	 */
	inline void SpringCharacterPredict(
		TArrayView<FVector> OutPredictedPositions,
		TArrayView<FVector> OutPredictedVelocities,
		TArrayView<FVector> OutPredictedAccelerations,
		int PredictCount,
		const FVector& CurrentPosition,
		const FVector& CurrentVelocity,
		const FVector& CurrentAcceleration,
		const FVector& VGoal,
		float SmoothingTime,
		float SecondsPerPredictionStep,
		float VDeadzone)
	{
		for (int i = 0; i < PredictCount; i++)
		{
			OutPredictedPositions[i] = CurrentPosition;
			OutPredictedVelocities[i] = CurrentVelocity;
			OutPredictedAccelerations[i] = CurrentAcceleration;
		}

		for (int i = 0; i < PredictCount; i++)
		{
			const float PredictTime = (i + 1) * SecondsPerPredictionStep; // Note i+1 since we want index 0 to be the first prediction step
			SpringCharacterUpdate(OutPredictedPositions[i], OutPredictedVelocities[i], OutPredictedAccelerations[i], VGoal, SmoothingTime,
				PredictTime, VDeadzone);
		}
	}

	/** Update a position representing a character given a target velocity using a velocity spring
	 * 
	 * @tparam TVector 
	 * @param InOutPosition 
	 * @param InOutVelocity 
	 * @param InOutVelocityIntermediate 
	 * @param InOutAccel 
	 * @param TargetVelocity 
	 * @param SmoothingTime 
	 * @param MacAccel 
	 * @param DeltaTime 
	 */
	template <typename TVector>
	void VelocitySpringCharacterUpdate(
		TVector& InOutPosition,
		TVector& InOutVelocity,
		TVector& InOutVelocityIntermediate,
		TVector& InOutAccel,
		TVector TargetVelocity,
		float SmoothingTime,
		float MacAccel,
		float DeltaTime)
	{
		float halflife = SpringSmoothingTimeToHalfLife(SmoothingTime);
		TVector v_diff = TargetVelocity - InOutVelocityIntermediate;
		float v_diff_length = v_diff.Length();
		TVector v_diff_dir = v_diff_length > 0.0001f ? v_diff / v_diff_length : TVector::ZeroVector;

		float t_goal_future = HalfLifeToLag(halflife);
		TVector max_v_future = v_diff_length > t_goal_future * MacAccel ? InOutVelocityIntermediate + (v_diff_dir * MacAccel) * t_goal_future : TargetVelocity;

		float y = SpringHalfLifeToDamping(halflife) / 2.0f;
		TVector j0 = InOutVelocity - max_v_future;
		TVector j1 = InOutAccel + j0 * y;
		float eydt = FMath::InvExpApprox(y * DeltaTime);

		InOutPosition = eydt * (((-j1) / (y * y)) + ((-j0 - j1 * DeltaTime) / y)) +
			(j1 / (y * y)) + j0 / y + max_v_future * DeltaTime + InOutPosition;
		InOutVelocity = eydt * (j0 + j1 * DeltaTime) + max_v_future;
		InOutAccel = eydt * (InOutAccel - j1 * y * DeltaTime);
		InOutVelocityIntermediate = v_diff_length > DeltaTime * MacAccel ? InOutVelocityIntermediate + v_diff_dir * MacAccel * DeltaTime : TargetVelocity;
	}



	/** Specialized quaternion damper, similar to FMath::ExponentialSmoothingApprox but for quats
	 * 
	 * @param CurrentRotation 
	 * @param TargetRotation 
	 * @param SmoothingTime 
	 * @param DeltaTime 
	 * @param Eps 
	 * @return 
	 */
	FORCEINLINE FQuat SpringDamperQuat(const FQuat& CurrentRotation, const FQuat& TargetRotation, float SmoothingTime, float DeltaTime, float Eps = 1e-5f)
	{
		if (SmoothingTime < Eps)
			return TargetRotation;

		return FQuat::Slerp(CurrentRotation, TargetRotation, 1.0f - FMath::InvExpApprox((DeltaTime) / (SmoothingTime)));
	}

	/** Prediction of SpringDamperQuat
	 * 
	 * @param OutPredictedRotations 
	 * @param OutPredictedAngularVelocities 
	 * @param PredictorCount 
	 * @param CurrentRotation 
	 * @param CurrentAngularVelocity 
	 * @param TargetRotation 
	 * @param SmoothingTime 
	 * @param SecondsPerPredictionStep 
	 */
	inline void SimpleSpringDamperQuatPredict(TArrayView<FQuat> OutPredictedRotations, TArrayView<FVector> OutPredictedAngularVelocities,
	                                          int PredictorCount, const FQuat& CurrentRotation, const FVector& CurrentAngularVelocity,
	                                          const FQuat& TargetRotation, float SmoothingTime, float SecondsPerPredictionStep)
	{
		for (int i = 0; i < PredictorCount; i++)
		{
			OutPredictedRotations[i] = CurrentRotation;
			OutPredictedAngularVelocities[i] = CurrentAngularVelocity;
		}

		for (int i = 0; i < PredictorCount; i++)
		{
			const float PredictTime = (i + 1) * SecondsPerPredictionStep; // Note i+1 since we want index 0 to be the first prediction step
			SimpleSpringDamperQuat(OutPredictedRotations[i], OutPredictedAngularVelocities[i], TargetRotation, SmoothingTime, PredictTime);
		}
	}
}
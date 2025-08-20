// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "Math/Vector.h"
#include "Math/Quat.h"

namespace SpringMath
{
	// Reference https://theorangeduck.com/page/spring-roll-call 

	constexpr float SpringHalfLifeToDamping(float HalfLife, float Eps = 1e-5f)
	{
		return (4.0f * UE_LN2) / (HalfLife + Eps);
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

	constexpr float SpringSmoothingTimeToDamping(float SmoothingTime, float Eps = 1e-5f)
	{
		return 4.0f / FMath::Max(SmoothingTime, Eps);
	}

	constexpr float SpringSmoothingTimeToStrength(float SmoothingTime, float Eps = 1e-5f)
	{
		return 2.0f / FMath::Max(SmoothingTime, Eps);
	}

	constexpr float SpringStrengthToSmoothingTime(float Strength, float Eps = 1e-5f)
	{
		return 2.0f / FMath::Max(Strength, Eps);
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
		float Y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;
		T J0 = InOutX - TargetX;
		T J1 = InOutV + J0 * Y;
		float EyDt = FMath::InvExpApprox(Y * DeltaTime);

		InOutX = EyDt * (J0 + J1 * DeltaTime) + TargetX;
		InOutV = EyDt * (InOutV - J1 * Y * DeltaTime);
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
		float Y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;

		FQuat Diff = InOutRotation * TargetRotation.Inverse();
		Diff.EnforceShortestArcWith(FQuat::Identity);
		FVector J0 = QuatToScaledAngleAxis(Diff);
		FVector J1 = InOutAngularVelocityRadians + J0 * Y;

		float EyDt = FMath::InvExpApprox(Y * DeltaTime);

		InOutRotation = QuatFromScaledAngleAxis(EyDt * (J0 + J1 * DeltaTime)) * TargetRotation;
		InOutAngularVelocityRadians = EyDt * (InOutAngularVelocityRadians - J1 * Y * DeltaTime);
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
	void VelocitySpringDamperF(
		TFloat& InOutX,
		TFloat& InOutV,
		TFloat& InOutXi,
		TFloat TargetX,
		TFloat TargetV,
		float SmoothingTime,
		float DeltaTime)
	{
		float HalfLife = SpringSmoothingTimeToHalfLife(SmoothingTime);
		static_assert(std::is_floating_point_v<TFloat>, "TFloat must be floating point");

		TFloat XDiff = ((TargetX - InOutXi) > 0.0f ? 1.0f : -1.0f) * TargetV;

		float TGoalFuture = HalfLifeToLag(HalfLife);
		TFloat XGoalFuture = fabs(TargetX - InOutXi) > TGoalFuture * TargetV ? InOutXi + XDiff * TGoalFuture : TargetX;

		SimpleSpringDamper(InOutX, InOutV, XGoalFuture, HalfLife, DeltaTime);

		InOutXi = fabs(TargetX - InOutXi) > DeltaTime * TargetV ? InOutXi + XDiff * DeltaTime : TargetX;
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
		float HalfLife = SpringSmoothingTimeToHalfLife(SmoothingTime);
		TVector XDiff = TargetX - InOutXi;
		float XDiffLength = XDiff.Length();
		TVector XDiffDir = XDiffLength > FLT_EPSILON ? XDiff / XDiffLength : TVector::ZeroVector;

		float TGoalFuture = HalfLifeToLag(HalfLife);
		TVector XGoalFuture = XDiffLength > TGoalFuture * MaxV ? InOutXi + (XDiffDir * MaxV) * TGoalFuture : TargetX;

		SimpleSpringDamper(InOutX, InOutV, XGoalFuture, HalfLife, DeltaTime);

		InOutXi = XDiffLength > DeltaTime * MaxV ? InOutXi + XDiffDir * MaxV * DeltaTime : TargetX;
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
		float Y = SpringSmoothingTimeToDamping(SmoothingTime) / 2.0f;
		FVector J0 = InOutVelocity - TargetVelocity;
		FVector J1 = InOutAcceleration + J0 * Y;
		float EyDt = FMath::InvExpApprox(Y * DeltaTime);

		InOutPosition = EyDt * (((-J1) / (Y * Y)) + ((-J0 - J1 * DeltaTime) / Y)) +
			(J1 / (Y * Y)) + J0 / Y + TargetVelocity * DeltaTime + InOutPosition;
		InOutVelocity = EyDt * (J0 + J1 * DeltaTime) + TargetVelocity;
		InOutAcceleration = EyDt * (InOutAcceleration - J1 * Y * DeltaTime);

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
		float HalfLife = SpringSmoothingTimeToHalfLife(SmoothingTime);
		TVector VDiff = TargetVelocity - InOutVelocityIntermediate;
		float VDiffLength = VDiff.Length();
		TVector VDiffDir = VDiffLength > 0.0001f ? VDiff / VDiffLength : TVector::ZeroVector;

		float TGoalFuture = HalfLifeToLag(HalfLife);
		TVector MaxVFuture = VDiffLength > TGoalFuture * MacAccel ? InOutVelocityIntermediate + (VDiffDir * MacAccel) * TGoalFuture : TargetVelocity;

		float Y = SpringHalfLifeToDamping(HalfLife) / 2.0f;
		TVector J0 = InOutVelocity - MaxVFuture;
		TVector J1 = InOutAccel + J0 * Y;
		float EyDt = FMath::InvExpApprox(Y * DeltaTime);

		InOutPosition = EyDt * (((-J1) / (Y * Y)) + ((-J0 - J1 * DeltaTime) / Y)) +
			(J1 / (Y * Y)) + J0 / Y + MaxVFuture * DeltaTime + InOutPosition;
		InOutVelocity = EyDt * (J0 + J1 * DeltaTime) + MaxVFuture;
		InOutAccel = EyDt * (InOutAccel - J1 * Y * DeltaTime);
		InOutVelocityIntermediate = VDiffLength > DeltaTime * MacAccel ? InOutVelocityIntermediate + VDiffDir * MacAccel * DeltaTime : TargetVelocity;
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
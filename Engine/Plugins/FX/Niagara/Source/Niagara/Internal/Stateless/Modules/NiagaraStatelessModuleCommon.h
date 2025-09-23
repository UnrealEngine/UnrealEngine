// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stateless/NiagaraStatelessModule.h"

namespace NiagaraStateless
{
	//-TODO: Examine structure padding, FQuat4f / UObject*
	struct FPhysicsBuildData
	{
		static FName GetName() { return FName("FPhysicsBuildData"); }

		FNiagaraStatelessRangeFloat		MassRange = FNiagaraStatelessRangeFloat(1.0f);
		FNiagaraStatelessRangeFloat		DragRange = FNiagaraStatelessRangeFloat(0.0f);

		ENiagaraCoordinateSpace			VelocityCoordinateSpace = ENiagaraCoordinateSpace::Local;
		FNiagaraStatelessRangeVector3	VelocityRange = FNiagaraStatelessRangeVector3(FVector3f::ZeroVector);
		FNiagaraStatelessRangeFloat		LinearVelocityScale = FNiagaraStatelessRangeFloat(1.0f);

		ENiagaraCoordinateSpace			WindCoordinateSpace = ENiagaraCoordinateSpace::Local;
		FNiagaraStatelessRangeVector3	WindRange = FNiagaraStatelessRangeVector3(FVector3f::ZeroVector);

		ENiagaraCoordinateSpace			AccelerationCoordinateSpace = ENiagaraCoordinateSpace::Local;
		FNiagaraStatelessRangeVector3	AccelerationRange = FNiagaraStatelessRangeVector3(FVector3f::ZeroVector);

		FNiagaraStatelessRangeVector3	GravityRange = FNiagaraStatelessRangeVector3(FVector3f::ZeroVector);

		bool							bConeVelocity = false;
		ENiagaraCoordinateSpace			ConeCoordinateSpace = ENiagaraCoordinateSpace::Local;
		bool							bUseConeConeRotator = true;
		FNiagaraStatelessRangeRotator	ConeRotator = FNiagaraStatelessRangeRotator(FRotator3f::ZeroRotator);
		FNiagaraStatelessRangeVector3	ConeDirection = FNiagaraStatelessRangeVector3(FVector3f::XAxisVector);
		FNiagaraStatelessRangeFloat		ConeVelocityRange = FNiagaraStatelessRangeFloat(0.0f);
		float							ConeOuterAngle = 0.0f;
		float							ConeInnerAngle = 0.0f;
		float							ConeVelocityFalloff = 0.0f;

		bool							bPointVelocity = false;
		ENiagaraCoordinateSpace			PointCoordinateSpace = ENiagaraCoordinateSpace::Local;
		FNiagaraStatelessRangeFloat		PointVelocityRange = FNiagaraStatelessRangeFloat(0.0f);
		float							PointVelocityMax = 0.0f;
		FVector3f						PointOrigin = FVector3f::ZeroVector;

		bool							bNoiseEnabled = false;
		float							NoiseStrength = 0.0f;
		float							NoiseFrequency = 0.0f;
		FNiagaraStatelessRangeVector3	NoiseFieldOffset = FNiagaraStatelessRangeVector3(FVector3f::ZeroVector);
	};

	inline FQuat4f DirectionToQuat(FVector3f Direction)
	{
		Direction = Direction.GetSafeNormal(UE_KINDA_SMALL_NUMBER, FVector3f::ZAxisVector);

		const FVector3f Forward = FVector3f::ZAxisVector;
		const float Dot = FVector3f::DotProduct(Forward, Direction);
		if (Dot < -0.99999f)
		{
			return FQuat4f(FVector3f::YAxisVector, PI);
		}

		const FVector3f Axis = FVector3f::CrossProduct(Forward, Direction);
		const float Angle = FMath::Acos(Dot);
		FQuat4f Quat(Axis, Angle);
		Quat.Normalize();
		return Quat;
	}
}

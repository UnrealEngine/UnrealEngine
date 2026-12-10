// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#define EXPLICIT_VECTOR4 1

#include "Math/Vector.isph"

export void EulerStepVelocity(uniform FVector3f Velocity[],
								const uniform FVector3f Acceleration[],
								const uniform float InvM[],
								const uniform float Dt,
								const uniform int32 NumParticles)
{
	foreach(i = 0 ... NumParticles)
	{
		const uniform int32 Index = extract(i, 0);

		const varying float ParticleInvM = InvM[i];
		const varying FVector3f V = VectorLoad(&Velocity[Index]);
		const varying FVector3f A = VectorLoad(&Acceleration[Index]);

		VectorStore(&Velocity[Index], ParticleInvM != 0.f ? V + A * Dt : V);
	}
}

export void EulerStepPositionWithGlobalDamping(uniform FVector4f PAndInvM[],
								uniform FVector3f Velocity[],
								const uniform FVector3f X[],
								const uniform float DampingIntegrated,
								const uniform float DampingPowDt,
								const uniform int32 NumParticles)
{
	foreach(i = 0 ... NumParticles)
	{
		const uniform int32 Index = extract(i, 0);

		const varying FVector4f ParticlePAndInvM = VectorLoad(&PAndInvM[Index]);
		const varying FVector3f ParticleX = VectorLoad(&X[Index]);
		const varying FVector3f V = VectorLoad(&Velocity[Index]);

		if (ParticlePAndInvM.V[3] != 0.f)
		{
			const varying FVector3f P = ParticleX + V * DampingIntegrated;
			const varying FVector4f NewPAndInvM = {{ P.V[0], P.V[1], P.V[2], ParticlePAndInvM.V[3] }};
			VectorStore(&PAndInvM[Index], NewPAndInvM);
			VectorStore(&Velocity[Index], V * DampingPowDt);
		}
		else
		{
			VectorStore(&PAndInvM[Index], ParticlePAndInvM);
			VectorStore(&Velocity[Index], V);
		}
	}
}

export void PostStepUpdate(uniform FVector3f X[],
								uniform FVector3f Velocity[],
								uniform FVector3f VelocityPrev[],
								const uniform FVector4f PAndInvM[],
								const uniform float Dt,
								const uniform bool bUpdateX,
								const uniform int32 NumParticles)
{
	foreach(i = 0 ... NumParticles)
	{
		const uniform int32 Index = extract(i, 0);

		const varying FVector4f ParticlePAndInvM = VectorLoad(&PAndInvM[Index]);
		const varying FVector3f P = {{ ParticlePAndInvM.V[0], ParticlePAndInvM.V[1], ParticlePAndInvM.V[2] }};
		const varying FVector3f ParticleX = VectorLoad(&X[Index]);

		VectorStore(&VelocityPrev[Index], VectorLoad(&Velocity[Index]));
		VectorStore(&Velocity[Index], (P - ParticleX) / Dt);
		if (bUpdateX)
		{
			VectorStore(&X[Index], P);
		}
	}
}

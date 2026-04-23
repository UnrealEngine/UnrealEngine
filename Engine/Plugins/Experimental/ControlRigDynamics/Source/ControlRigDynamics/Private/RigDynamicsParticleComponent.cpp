// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsParticleComponent.h"

#include "RigDynamicsObjectVersion.h"

//======================================================================================================================
FArchive& operator <<(FArchive& Ar, FRigDynamicsParticleProperties& Data)
{
	Ar << Data.Radius;
	Ar << Data.Mass;
	Ar << Data.MovementType;
	Ar << Data.GravityMultiplier;
	Ar << Data.Strength;
	Ar << Data.DampingRatio;
	Ar << Data.ExtraDamping;
	Ar << Data.TargetVelocityInfluence;
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::TargetModeFloat)
	{
		Ar << Data.TargetMode;
	}
	else
	{
		// Ignore old data (we have no legacy assets)
		uint8 LegacyTargetMode = 1;
		Ar << LegacyTargetMode;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::AngleLimit)
	{
		Ar << Data.AngleLimit;
		Ar << Data.AngleLimitStrength;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::NoCollisionColliders)
	{
		Ar << Data.NoCollisionColliders;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::CollisionParticles)
	{
		Ar << Data.CollisionParticles;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::CollideWithColliders)
	{
		Ar << Data.bCollideWithColliders;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ParticleDrag)
	{
		Ar << Data.Drag;
	}
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::Confiners)
	{
		Ar << Data.Confiners;
	}
	return Ar;
}


//======================================================================================================================
void FRigDynamicsParticleComponent::Serialize(FArchive& Ar)
{
	if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::HelperStructs)
	{
		Ar << ParticleProperties;
	}
	else
	{
		Ar << ParticleProperties.Radius;
		Ar << ParticleProperties.Mass;
		Ar << ParticleProperties.MovementType;
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::GravityMultiplier)
		{
			Ar << ParticleProperties.GravityMultiplier;
		}
		Ar << ParticleProperties.Strength;
		Ar << ParticleProperties.DampingRatio;
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::ParticleExtraDamping)
		{
			Ar << ParticleProperties.ExtraDamping;
		}
		Ar << ParticleProperties.TargetVelocityInfluence;
		if (Ar.CustomVer(FRigDynamicsObjectVersion::GUID) >= FRigDynamicsObjectVersion::DynamicsTargetMode)
		{
			// Ignore old data (we have no legacy assets)
			uint8 LegacyTargetMode = 1;
			Ar << LegacyTargetMode;
		}
	}
}

//======================================================================================================================
void FRigDynamicsParticleComponent::Save(FArchive& Ar)
{
	Ar.UsingCustomVersion(FRigDynamicsObjectVersion::GUID);
	FRigBaseComponent::Save(Ar);
	Serialize(Ar);
}

//======================================================================================================================
void FRigDynamicsParticleComponent::Load(FArchive& Ar)
{
	FRigBaseComponent::Load(Ar);
	Serialize(Ar);
}

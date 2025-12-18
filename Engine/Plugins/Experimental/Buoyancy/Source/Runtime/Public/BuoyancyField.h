// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/VelocityField.h"
#include "BuoyancySubsystem.h"

using Chaos::Softs::FSolverVec3;
using Chaos::Softs::FSolverReal;

// Velocity field used solely for aerodynamics effects including water submersion
class FBuoyancyField : public Chaos::Softs::FVelocityAndPressureField
{
public:
	
	explicit FBuoyancyField(const Chaos::Softs::FCollectionPropertyConstFacade& PropertyCollection) : 
		Chaos::Softs::FVelocityAndPressureField(PropertyCollection),
		BuoyancyThicknessIndex(PropertyCollection),
		WaterDensityIndex(PropertyCollection),
		WaterTurbulenceRatioIndex(PropertyCollection)
	{
	}

	FBuoyancyField(
		const Chaos::Softs::FSolverParticlesRange& Particles,
		const Chaos::FTriangleMesh* TriangleMesh,
		const Chaos::Softs::FCollectionPropertyConstFacade& PropertyCollection,
		const TMap<FString, TConstArrayView<Chaos::FRealSingle>>& Weightmaps,
		Chaos::FSolverReal WorldScale)
		: Chaos::Softs::FVelocityAndPressureField(Particles, TriangleMesh, PropertyCollection, Weightmaps, WorldScale),
		BuoyancyThicknessIndex(PropertyCollection),
		WaterDensityIndex(PropertyCollection),
		WaterTurbulenceRatioIndex(PropertyCollection)
		
	{		
	}

	// Construct an uninitialized field. Mesh, properties, and velocity will have to be set for this field to be valid.
	FBuoyancyField() : Chaos::Softs::FVelocityAndPressureField(),
		BuoyancyThicknessIndex(ForceInit),
		WaterDensityIndex(ForceInit),
		WaterTurbulenceRatioIndex(ForceInit)
	{
	}

	~FBuoyancyField() {}

	BUOYANCY_API void Apply(Chaos::Softs::FSolverParticlesRange& InParticles, const Chaos::FSolverReal Dt) const;
	
	BUOYANCY_API void SetPropertiesAndBuoyancy(
		const Chaos::Softs::FCollectionPropertyConstFacade& PropertyCollection,
		const TMap<FString, TConstArrayView<Chaos::FRealSingle>>& Weightmaps,
		FSolverReal WorldScale,
		bool bEnableAerodynamics,
		const FSolverVec3& SolverWind,
		const Chaos::FRotation3& LocalSpaceRotation = Chaos::FRotation3::Identity,
		const Chaos::Softs::FSolverReal LocalSpaceScale = (Chaos::Softs::FSolverReal)1.,
		const Chaos::FSolverVec3 LocalSpaceLocation = FSolverVec3::ZeroVector,
		const Chaos::FRotation3& ReferenceSpaceRotation = Chaos::FRotation3::Identity
		);

	BUOYANCY_API bool PreSimulate_GameThread(float DeltaTime, const UWorld* World, const FBox BoundingBox);

	void SetSolverGravity(FSolverVec3 Gravity) { SolverGravity = Gravity; }

	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(BuoyancyThickness, float);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(WaterDensity, float);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(WaterTurbulenceRatio, float);

protected:

	FSolverVec3 CalculateForce(FSolverVec3 N, const FSolverVec3& SurfaceVelocity, const FSolverReal SubmergedTriArea, const FSolverVec3& FluidVelocity, const FSolverReal CdI, const FSolverReal CdO, const FSolverReal ClI, const FSolverReal ClO, const FSolverReal Cp, const FSolverReal MaxVelocitySquared) const
	{		
		checkSlow(MaxVelocitySquared > (FSolverReal)0);
				
		// Calculate the direction and the relative velocity of the triangle to the flow
		
		FSolverVec3 V = FluidVelocity - SurfaceVelocity;

		// Clamp the velocity
		const FSolverReal RelVelocitySquared = V.SquaredLength();
		if (RelVelocitySquared > MaxVelocitySquared)
		{
			V *= FMath::Sqrt(MaxVelocitySquared / RelVelocitySquared);
		}

		return CalculateForceLowLevel(V, N, QuarterWaterRho, (FSolverReal) 2. * SubmergedTriArea, CdI, CdO, ClI, ClO, Cp, WaterTurbulenceRatio);
	}

	bool bUseWaterBodies = true;

	FBuoyancyCollisionData WaterBodyCollisions;
	FSolverReal LocalSpaceScale = 1.f;
	FSolverVec3 LocalSpaceLocation = {0.f,0.f,0.f};
	FSolverVec3 SolverGravity = {0.f,0.f,0.f};
	FSolverReal BuoyancyTriThickness = .01f;
	FSolverReal WaterDensity = 1.f;
	FSolverReal WaterTurbulenceRatio = 1.f;

	FSolverReal WaterRho = 1.f;
	FSolverReal QuarterWaterRho = 1.f;

	UE_CHAOS_DECLARE_INDEXED_PROPERTYCOLLECTION_NAME(BuoyancyThickness, float);
	UE_CHAOS_DECLARE_INDEXED_PROPERTYCOLLECTION_NAME(WaterDensity, float);
	UE_CHAOS_DECLARE_INDEXED_PROPERTYCOLLECTION_NAME(WaterTurbulenceRatio, float);
};
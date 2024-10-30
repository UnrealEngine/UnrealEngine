// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsReplicationLOD.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PBDRigidsSolver.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include <Components/PrimitiveComponent.h>
#include "Chaos/ParticleDirtyFlags.h"
#include "Chaos/DebugDrawQueue.h"


namespace PhysicsReplicationLODCVars
{
	bool bEnabled = false;
	static FAutoConsoleVariableRef CVarEnabled(TEXT("p.ReplicationLOD.Enabled"), bEnabled, TEXT("Override a disabled PhysicsReplicationLOD to become enabled, can't disable an LOD that is set enabled via other means like project settings or API call."));

	float DistanceForResimulationMode = -1.0f;
	static FAutoConsoleVariableRef CVarDistanceForResimulationMode(TEXT("p.ReplicationLOD.DistanceForResimulationMode"), DistanceForResimulationMode, TEXT("Override distance where within resimulation will be recommended as the replication mode by LOD."));

	float DistanceForFullPrediction = -1.0f;
	static FAutoConsoleVariableRef CVarDistanceForFullPrediction(TEXT("p.ReplicationLOD.DistanceForFullPrediction"), DistanceForFullPrediction, TEXT("Override the distance where within full forward prediction to clients current timeline will be recommended."));

	float TimeOverDistance = -1.0f;
	static FAutoConsoleVariableRef CVaTimeOverDistance(TEXT("p.ReplicationLOD.TimeOverDistance"), TimeOverDistance, TEXT("Time/Distance LOD alignment value in milliseconds/centimeter. Used as Distance * TimeOverDistance = Time, where Time is how far behind the current timeline replication should run. Start outside of DistanceFullPrediction and clamped by the received states timeline so we don't extrapolate backwards."));

	bool bDrawDebugEnabled = false;
	static FAutoConsoleVariableRef CVarDrawDebug(TEXT("p.ReplicationLOD.DrawDebug.Enabled"), bDrawDebugEnabled, TEXT(""));

	float DrawDebugWorstLatency = 300.0f;
	static FAutoConsoleVariableRef CVarDrawDebugWorstLatency(TEXT("p.ReplicationLOD.DrawDebug.WorstLatency"), DrawDebugWorstLatency, TEXT("Used to calculate color gradient in debug draw from forward predicted to worst expected latency."));
}

// ----------- Game Thread API -----------

FPhysicsReplicationLOD::FPhysicsReplicationLOD(FPhysScene* InPhysicsScene)
	: bEnabled(false)
	, PhysScene(InPhysicsScene)
	, PhysicsReplicationLODAsync(nullptr)
{
	// Apply project settings
	FPhysicsReplicationLODSettings& LODSettings = UPhysicsSettings::Get()->PhysicsPrediction.PhysicsReplicationLODSettings;
	bEnabled = LODSettings.bEnablePhysicsReplicationLOD;

	if (Chaos::FPhysicsSolverBase* Solver = PhysScene->GetSolver())
	{
		// Create physics thread instance and cache project settings there
		PhysicsReplicationLODAsync = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsReplicationLODAsync>();
		PhysicsReplicationLODAsync->bEnabled = LODSettings.bEnablePhysicsReplicationLOD;
		PhysicsReplicationLODAsync->DefaultSettings = LODSettings;
	}
}

FPhysicsReplicationLOD::~FPhysicsReplicationLOD()
{
	if (PhysicsReplicationLODAsync)
	{
		if (Chaos::FPhysicsSolverBase* Solver = PhysScene->GetSolver())
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(PhysicsReplicationLODAsync);
		}
	}
}

void FPhysicsReplicationLOD::SetEnabled(const bool bInEnabled)
{
	bEnabled = bInEnabled;
	
	// Marshal over the enabled setting to the physics thread
	if (PhysicsReplicationLODAsync)
	{
		if (FPhysicsReplicationLODAsyncInput* AsyncInput = PhysicsReplicationLODAsync->GetProducerInputData_External())
		{
			AsyncInput->bEnabled = bEnabled;
		}
	}
}

bool FPhysicsReplicationLOD::IsEnabled() const
{
	return bEnabled || PhysicsReplicationLODCVars::bEnabled;
}

void FPhysicsReplicationLOD::RegisterFocalPoint_External(const UPrimitiveComponent* Component, FName BoneName)
{
	if (Component)
	{
		RegisterFocalPoint_External(Component->GetPhysicsObjectByName(BoneName));
	}
}

void FPhysicsReplicationLOD::UnregisterFocalPoint_External(const UPrimitiveComponent* Component, FName BoneName)
{
	if (Component)
	{
		UnregisterFocalPoint_External(Component->GetPhysicsObjectByName(BoneName));
	}
}

void FPhysicsReplicationLOD::RegisterFocalPoint_External(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	if (PhysicsObject && PhysicsReplicationLODAsync)
	{
		// Marshal registration over to physics thread
		if (FPhysicsReplicationLODAsyncInput* AsyncInput = PhysicsReplicationLODAsync->GetProducerInputData_External())
		{
			AsyncInput->PhysicsObjectsToRegister.Add(PhysicsObject);
		}
	}
}

void FPhysicsReplicationLOD::UnregisterFocalPoint_External(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	if (PhysicsObject && PhysicsReplicationLODAsync)
	{
		// Marshal deregistration over to physics thread
		if (FPhysicsReplicationLODAsyncInput* AsyncInput = PhysicsReplicationLODAsync->GetProducerInputData_External())
		{
			AsyncInput->PhysicsObjectsToUnregister.Add(PhysicsObject);
		}
	}
}

IPhysicsReplicationLODAsync* FPhysicsReplicationLOD::GetPhysicsReplicationLOD_Internal()
{
	return PhysicsReplicationLODAsync;
}



// ----------- Physics Thread API -----------

bool FPhysicsReplicationLODAsync::IsEnabled() const
{
	return (bEnabled || PhysicsReplicationLODCVars::bEnabled); 
}

void FPhysicsReplicationLODAsync::OnPostInitialize_Internal()
{
	Chaos::FPBDRigidsSolver& RigidsSolver = GetSolver()->CastChecked();
	
	// Register this physics replication LOD in the solver
	RigidsSolver.SetPhysicsReplicationLOD_Internal(this);
}

// ProcessInputs_Internal gets called before OnPreSimulate_Internal
void FPhysicsReplicationLODAsync::ProcessInputs_Internal(int32 PhysicsStep)
{
	// Process incoming marshaled data from game thread
	ConsumeAsyncInput();

	// Called here instead of in OnPreSimulate_Internal for execution order, since Physics Replication might query the LOD system inside its OnPreSimulate_Internal 
	CacheParticlesInFocalIslands();
}

void FPhysicsReplicationLODAsync::CacheParticlesInFocalIslands()
{
	Chaos::FPBDRigidsSolver& RigidsSolver = GetSolver()->CastChecked();

	ParticlesInFocalIslands.Reset();

	Chaos::Private::FPBDIslandManager& IslandManager = RigidsSolver.GetEvolution()->GetIslandManager();
	Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();

	const int32 FocalParticlesIndexMax = FocalParticles.Num() - 1;
	for (int32 i = FocalParticlesIndexMax; i >= 0; i--)
	{
		Chaos::FConstPhysicsObjectHandle FocalParticle = FocalParticles[i];
		Chaos::FGeometryParticleHandle* FocalParticleHandle = Interface.GetParticle(FocalParticle);
		
		if (!FocalParticleHandle)
		{
			// If focal particle is no longer valid, remove it
			FocalParticles.RemoveAt(i);
			continue;
		}

		// Get a list of particles from the same island as a focal particle is in, i.e. particles interacting with a resim particle
		for (const Chaos::FGeometryParticleHandle* InteractParticle : IslandManager.FindParticlesInIslands(IslandManager.FindParticleIslands(FocalParticleHandle)))
		{
			if (InteractParticle->GetParticleType() != Chaos::EParticleType::Static)
			{
				// Add all particles that are in the same island as a focal particle to an array
				ParticlesInFocalIslands.Add(InteractParticle->GetHandleIdx());
			}
		}
	}
}

void FPhysicsReplicationLODAsync::ConsumeAsyncInput()
{
	if (const FPhysicsReplicationLODAsyncInput* AsyncInput = GetConsumerInput_Internal())
	{
		if (AsyncInput->bEnabled.IsSet())
		{
			bEnabled = *AsyncInput->bEnabled;
		}

		Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
		for (Chaos::FConstPhysicsObjectHandle PhysicsObject : AsyncInput->PhysicsObjectsToRegister)
		{
			RegisterFocalPoint_Internal(PhysicsObject);
		}

		for (Chaos::FConstPhysicsObjectHandle PhysicsObject : AsyncInput->PhysicsObjectsToUnregister)
		{
			UnregisterFocalPoint_Internal(PhysicsObject);
		}
	}
}

void FPhysicsReplicationLODAsync::OnPreSimulate_Internal()
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (PhysicsReplicationLODCVars::bDrawDebugEnabled)
	{
		Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
		for (Chaos::FConstPhysicsObjectHandle FocalParticle : FocalParticles)
		{
			if (Chaos::FGeometryParticleHandle* FocalParticleHandle = Interface.GetParticle(FocalParticle))
			{
				FColor DebugColor = IsEnabled() ? FLinearColor::MakeFromHSV8(0, 150, 255).ToFColor(false) : FColor::Black;
				DebugColor.A = 255;
				const float DistanceForFullPrediction = PhysicsReplicationLODCVars::DistanceForFullPrediction > 0.0f ? PhysicsReplicationLODCVars::DistanceForFullPrediction : DefaultSettings.DistanceForFullPrediction;
				Chaos::FDebugDrawQueue::GetInstance().DrawDebugSphere(FocalParticleHandle->GetX(), DistanceForFullPrediction, 8, DebugColor, false, -1.0f, 0, 1.0f);
			}
		}
	}
#endif
}

void FPhysicsReplicationLODAsync::OnPhysicsObjectUnregistered_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	UnregisterFocalPoint_Internal(PhysicsObject);
}

void FPhysicsReplicationLODAsync::RegisterFocalPoint_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	if (!PhysicsObject)
	{
		return;
	}

	bool bIsRegistered = false;
	for (int32 i = 0; i < FocalParticles.Num(); i++)
	{
		if (FocalParticles[i] == PhysicsObject)
		{
			bIsRegistered = true;
			break;
		}
	}

	if (!bIsRegistered)
	{
		FocalParticles.Add(PhysicsObject);
	}
}

void FPhysicsReplicationLODAsync::UnregisterFocalPoint_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	int32 NumRemoved = FocalParticles.Remove(PhysicsObject);
}

FPhysicsRepLodData* FPhysicsReplicationLODAsync::GetLODData_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject, const uint32 LODFlags)
{
	LodData.Reset();

	if (FocalParticles.Num() == 0)
	{
		return nullptr;
	}

	Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
	const Chaos::FGeometryParticleHandle* ParticleHandle = Interface.GetParticle(PhysicsObject);
	if (!ParticleHandle)
	{
		return nullptr;
	}

	// If PhysicsObject is a focal particle, early out
	for (Chaos::FConstPhysicsObjectHandle FocalParticle : FocalParticles)
	{
		if (PhysicsObject == FocalParticle)
		{
			return nullptr;
		}
	}
	
	if (PerformIslandLOD(*ParticleHandle, LODFlags))
	{
		return &LodData;
	}
	
	if (PerformDistanceLOD(*ParticleHandle, LODFlags))
	{
		return &LodData;
	}
	
	return nullptr;
}

bool FPhysicsReplicationLODAsync::PerformIslandLOD(const Chaos::FGeometryParticleHandle& ParticleHandle, const uint32 LODFlags)
{
	if ((LODFlags & EPhysicsReplicationLODFlags::LODFlag_IslandCheck) == 0)
	{
		return false;
	}

	// Check if particle is in the same island as a focal particle
	if (ParticlesInFocalIslands.Contains(ParticleHandle.GetHandleIdx()))
	{
		Chaos::FPBDRigidsSolver& RigidsSolver = GetSolver()->CastChecked();

		LodData.DataAssigned = true;
		LodData.ReplicationMode = EPhysicsReplicationMode::Resimulation;
		LodData.AlignedFrame = RigidsSolver.GetCurrentFrame();
		LodData.AlignedTime = 0.0f;
	}
	return LodData.DataAssigned;
}

bool FPhysicsReplicationLODAsync::PerformDistanceLOD(const Chaos::FGeometryParticleHandle& ParticleHandle, const uint32 LODFlags)
{
	if ((LODFlags & EPhysicsReplicationLODFlags::LODFlag_DistanceCheck) == 0)
	{
		return false;
	}

	Chaos::FPBDRigidsSolver& RigidsSolver = GetSolver()->CastChecked();
	Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();

	const float DistanceForResimulationMode = PhysicsReplicationLODCVars::DistanceForResimulationMode > 0.0f ? PhysicsReplicationLODCVars::DistanceForResimulationMode : DefaultSettings.DistanceForResimulationMode;
	const float DistanceForFullPrediction = PhysicsReplicationLODCVars::DistanceForFullPrediction > 0.0f ? PhysicsReplicationLODCVars::DistanceForFullPrediction : DefaultSettings.DistanceForFullPrediction;
	const float TimeOverDistance = PhysicsReplicationLODCVars::TimeOverDistance > 0.0f ? PhysicsReplicationLODCVars::TimeOverDistance : DefaultSettings.TimeOverDistance;

	for (Chaos::FConstPhysicsObjectHandle FocalParticle : FocalParticles)
	{
		Chaos::FGeometryParticleHandle* FocalParticleHandle = Interface.GetParticle(FocalParticle);
		if (!FocalParticleHandle)
		{
			continue;
		}

		// Check distance towards focal particles
		const Chaos::FVec3 PosOffset = FocalParticleHandle->GetX() - ParticleHandle.GetX();
		const float Distance = PosOffset.Size();
		float TimeAlignment = FMath::Max((Distance - DistanceForFullPrediction), 0.0f) * TimeOverDistance;
		TimeAlignment = (TimeAlignment * 0.001f); // Convert from ms to s
		const float TickAlignment = TimeAlignment / RigidsSolver.GetAsyncDeltaTime();
		const int32 TickAlignmentDiscrete = FMath::Floor(TickAlignment);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		if (PhysicsReplicationLODCVars::bDrawDebugEnabled)
		{
			PhysicsReplicationLODCVars::DrawDebugWorstLatency = FMath::Max(PhysicsReplicationLODCVars::DrawDebugWorstLatency, 1.0f); // Clamp to above 1ms, to not divide by 0 or negative value
			float LodAlpha = (TimeAlignment * 1000.0f) / PhysicsReplicationLODCVars::DrawDebugWorstLatency; // Temporary solution for debug draw to use NumPredictedFrames
			LodAlpha = FMath::Min(LodAlpha, 1.0f); // Clamp to 1 or lower

			FColor DebugColor = FLinearColor::MakeFromHSV8((uint8)FMath::CeilToInt32((255.0f * 0.8f) * LodAlpha), 150, 255).ToFColor(false);
			DebugColor.A = 255;
			Chaos::FDebugDrawQueue::GetInstance().DrawDebugDirectionalArrow(ParticleHandle.GetX(), ParticleHandle.GetX() + PosOffset, 1.0f, DebugColor, false, 5, 0, 1.0f);
		}
#endif

		// Update LodData and keep the highest LOD data
		LodData.AlignedTime = FMath::Max(LodData.AlignedTime, TimeAlignment);
		LodData.AlignedFrame = FMath::Max(LodData.AlignedFrame, RigidsSolver.GetCurrentFrame() - TickAlignmentDiscrete);
		LodData.DataAssigned = true;

		if (Distance <= DistanceForResimulationMode)
		{
			LodData.ReplicationMode = EPhysicsReplicationMode::Resimulation;
			break; // Highest LOD reached, don't check further focal particles
		}
	}

	return LodData.DataAssigned;
}

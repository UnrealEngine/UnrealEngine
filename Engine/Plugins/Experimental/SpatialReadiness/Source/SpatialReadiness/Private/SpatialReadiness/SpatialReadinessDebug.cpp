// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialReadinessDebug.h"
#include "SpatialReadinessLog.h"
#include "SpatialReadinessSubsystem.h"
#include "SpatialReadinessSimCallback.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Chaos/ParticleHandle.h"
#include "Engine/World.h"

using Chaos::FSingleParticlePhysicsProxy;
using Chaos::FGeometryParticleHandle;
using Chaos::FAABB3;

TAutoConsoleVariable<bool> CVarSpatialReadinessDebugDraw(
	TEXT("p.SpatialReadiness.DebugDraw"),
	0,
	TEXT("Debug drawing for spatial readiness subsystem"),
	ECVF_Default);


static FAutoConsoleCommandWithWorld CmdSpatialReadinessPrint(
	TEXT("p.SpatialReadiness.Print"),
	TEXT("Command to log all current unready volumes and frozen rigid particles"),
	FConsoleCommandWithWorldDelegate::CreateStatic([](UWorld* World)
	{
#if !UE_BUILD_SHIPPING
		if (World == nullptr)
		{
			UE_LOG(LogSpatialReadiness, Log, TEXT("Can't print spatial readiness: no world"));
			return;
		}

		FPhysScene_Chaos* Scene = static_cast<FPhysScene_Chaos*>(World->GetPhysicsScene());
		if (Scene == nullptr)
		{
			UE_LOG(LogSpatialReadiness, Log, TEXT("Can't print spatial readiness: no physics scene"));
			return;
		}

		Chaos::FPhysicsSolver* Solver = Scene->GetSolver();
		if (Solver == nullptr)
		{
			UE_LOG(LogSpatialReadiness, Log, TEXT("Can't print spatial readiness: no solver"));
			return;
		}

		USpatialReadiness* SpatialReadiness = World->GetSubsystem<USpatialReadiness>();
		if (SpatialReadiness == nullptr)
		{
			UE_LOG(LogSpatialReadiness, Log, TEXT("Can't print spatial readiness: no spatial readiness subsystem"));
			return;
		}

		FSpatialReadinessSimCallback* SimCallback = SpatialReadiness->GetSimCallback();
		if (SimCallback == nullptr)
		{
			UE_LOG(LogSpatialReadiness, Log, TEXT("Can't print spatial readiness: no spatial readiness sim callback"));
			return;
		}

		int32 VolumeNum = 0;
		TStringBuilder<(1<<14)> Builder;
		Builder << "Unready Volumes (" << SimCallback->GetNumUnreadyVolumes_GT() << "):\n";
		SimCallback->ForEachVolumeData_GT([&Builder, &VolumeNum](const FUnreadyVolumeData_GT& Data)
		{
			FSingleParticlePhysicsProxy* Proxy = Data.Proxy;
			if (Proxy == nullptr)
			{
				return;
			}

			if (Proxy->GetMarkedDeleted())
			{
				return;
			}

			FGeometryParticleHandle* UnreadyVolume = Proxy->GetHandle_LowLevel();
			if (UnreadyVolume == nullptr)
			{
				return;
			}

			const FAABB3 Bounds = UnreadyVolume->WorldSpaceInflatedBounds();

			Builder << " " << (VolumeNum++) << ". " << Data.Description << " : " << *Bounds.ToString() << "\n";
		});

		Solver->EnqueueCommandImmediate([&Builder, SimCallback]()
		{
			int32 ParticleNum = 0;
			Builder << "\nFrozen Particles (" << SimCallback->GetNumUnreadyRigidParticles_PT() << "):\n";
			SimCallback->ForEachUnreadyRigidParticle_PT([&Builder, &ParticleNum](const Chaos::FPBDRigidParticleHandle* RigidParticle) -> bool
			{
				const FAABB3 Bounds = RigidParticle->WorldSpaceInflatedBounds();
				const FName DebugName = *RigidParticle->GetDebugName();
				Builder << " " << (ParticleNum++) << ". " << *DebugName.ToString() << " : " << *Bounds.ToString() << "\n";
				return true;
			});
		});

		UE_LOG(LogSpatialReadiness, Log, TEXT("%s"), *Builder);
#endif
	}));

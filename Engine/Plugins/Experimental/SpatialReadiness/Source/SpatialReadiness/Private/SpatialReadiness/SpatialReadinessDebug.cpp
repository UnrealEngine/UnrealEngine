// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialReadinessDebug.h"
#include "SpatialReadinessLog.h"
#include "SpatialReadinessSubsystem.h"
#include "SpatialReadinessSimCallback.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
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
	TEXT("Command to log all current unready volumes and their statuses"),
	FConsoleCommandWithWorldDelegate::CreateStatic([](UWorld* World)
	{
#if !UE_BUILD_SHIPPING
		if (World == nullptr)
		{
			UE_LOG(LogSpatialReadiness, Log, TEXT("Can't print spatial readiness: no world"));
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
		Builder << TEXT("Unready Volumes (" << SimCallback->GetNumUnreadyVolumes_GT() << "):\n");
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

		UE_LOG(LogSpatialReadiness, Log, TEXT("%s"), *Builder);
#endif
	}));

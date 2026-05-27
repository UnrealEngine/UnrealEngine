// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "ParticleEmitterInstances.h"
#include "ParticleHelper.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "UnrealEngine.h"
#include "UObject/UObjectIterator.h"

extern ENGINE_API bool GbEnableGameThreadLODCalculation;
extern ENGINE_API bool GTrackParticleRenderingStats;
extern ENGINE_API float GTimeBetweenParticleRenderStatCaptures;
extern ENGINE_API float GMinParticleDrawTimeToTrack;

#if STATS
static FAutoConsoleCommandWithOutputDevice GDumpParticleMemCommand(
	TEXT("DUMPPARTICLEMEM"),
	TEXT("Dumps particle memory stats."),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic([](FOutputDevice& Ar)
	{
		FParticleMemoryStatManager::DumpParticleMemoryStats(Ar);
	}));
#endif

static FAutoConsoleCommandWithOutputDevice GParticleMeshUsageCommand(
	TEXT("PARTICLEMESHUSAGE"),
	TEXT("Lists static meshes referenced by particle systems, sorted by resource size."),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic([](FOutputDevice& Ar)
	{
		// Mapping from static mesh to particle systems using it.
		TMultiMap<UStaticMesh*, UParticleSystem*> StaticMeshToParticleSystemMap;
		// Unique array of referenced static meshes, used for sorting and index into map.
		TArray<UStaticMesh*> UniqueReferencedMeshes;

		// Iterate over all mesh modules to find and keep track of mesh to system mappings.
		for (TObjectIterator<UParticleModuleTypeDataMesh> It; It; ++It)
		{
			UStaticMesh* StaticMesh = It->Mesh;
			if (StaticMesh)
			{
				UParticleSystem* ParticleSystem = nullptr;
				UObject* Outer = It->GetOuter();
				while (Outer && !ParticleSystem)
				{
					ParticleSystem = Cast<UParticleSystem>(Outer);
					Outer = Outer->GetOuter();
				}

				if (ParticleSystem)
				{
					StaticMeshToParticleSystemMap.AddUnique(StaticMesh, ParticleSystem);
					UniqueReferencedMeshes.AddUnique(StaticMesh);
				}
			}
		}

		struct FCompareUStaticMeshByResourceSize
		{
			FORCEINLINE bool operator()(UStaticMesh& A, UStaticMesh& B) const
			{
				const SIZE_T ResourceSizeA = A.GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal);
				const SIZE_T ResourceSizeB = B.GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal);
				return ResourceSizeB < ResourceSizeA;
			}
		};

		UniqueReferencedMeshes.Sort(FCompareUStaticMeshByResourceSize());

		int32 TotalSize = 0;
		for (int32 StaticMeshIndex = 0; StaticMeshIndex < UniqueReferencedMeshes.Num(); StaticMeshIndex++)
		{
			UStaticMesh* StaticMesh = UniqueReferencedMeshes[StaticMeshIndex];
			const SIZE_T StaticMeshResourceSize = StaticMesh->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal);
			TotalSize += StaticMeshResourceSize;
		}

		Ar.Logf(TEXT("%5i KByte of static meshes referenced by particle systems:"), TotalSize / 1024);
		for (int32 StaticMeshIndex = 0; StaticMeshIndex < UniqueReferencedMeshes.Num(); StaticMeshIndex++)
		{
			UStaticMesh* StaticMesh = UniqueReferencedMeshes[StaticMeshIndex];

			TArray<UParticleSystem*> ParticleSystems;
			StaticMeshToParticleSystemMap.MultiFind(StaticMesh, ParticleSystems);

			const SIZE_T StaticMeshResourceSize = StaticMesh->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal);

			Ar.Logf(TEXT("%5i KByte  %s"), StaticMeshResourceSize / 1024, *StaticMesh->GetFullName());
			for (int32 ParticleSystemIndex = 0; ParticleSystemIndex < ParticleSystems.Num(); ParticleSystemIndex++)
			{
				UParticleSystem* ParticleSystem = ParticleSystems[ParticleSystemIndex];
				Ar.Logf(TEXT("             %s"), *ParticleSystem->GetFullName());
			}
		}
	}));

namespace CascadeParticleConsoleCommands_Private
{
	class FParticleSystemUsage
	{
	public:
		UParticleSystem* Template = nullptr;
		int32 Count = 0;
		int32 ActiveTotal = 0;
		int32 MaxActiveTotal = 0;
		int32 StoredMaxActiveTotal = 0;

		TArray<int32> EmitterActiveTotal;
		TArray<int32> EmitterMaxActiveTotal;
		TArray<int32> EmitterStoredMaxActiveTotal;
	};
}

static FAutoConsoleCommandWithArgsAndOutputDevice GDumpParticleCountsCommand(
	TEXT("DUMPPARTICLECOUNTS"),
	TEXT("Dumps active particle counts. Optional args: USAGE (verbose + usage summary), USAGEONLY (usage summary only)."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic([](const TArray<FString>& Args, FOutputDevice& Ar)
	{
		using CascadeParticleConsoleCommands_Private::FParticleSystemUsage;

		TMap<UParticleSystem*, FParticleSystemUsage> UsageMap;

		const bool bTrackUsage = Args.Num() > 0 && Args[0].Equals(TEXT("USAGE"), ESearchCase::IgnoreCase);
		const bool bTrackUsageOnly = Args.Num() > 0 && Args[0].Equals(TEXT("USAGEONLY"), ESearchCase::IgnoreCase);

		for (TObjectIterator<UObject> It; It; ++It)
		{
			UParticleSystemComponent* PSysComp = Cast<UParticleSystemComponent>(*It);
			if (PSysComp)
			{
				FParticleSystemUsage* Usage = nullptr;

				if (bTrackUsageOnly == false)
				{
					Ar.Logf(TEXT("ParticleSystemComponent %s"), *(PSysComp->GetName()));
				}

				UParticleSystem* PSysTemplate = PSysComp->Template;
				if (PSysTemplate != nullptr)
				{
					if (bTrackUsage || bTrackUsageOnly)
					{
						FParticleSystemUsage* pUsage = UsageMap.Find(PSysTemplate);
						if (pUsage == nullptr)
						{
							FParticleSystemUsage TempUsage;
							TempUsage.Template = PSysTemplate;
							TempUsage.Count = 1;

							UsageMap.Add(PSysTemplate, TempUsage);
							Usage = UsageMap.Find(PSysTemplate);
							check(Usage);
						}
						else
						{
							Usage = pUsage;
							Usage->Count++;
						}
					}
					if (bTrackUsageOnly == false)
					{
						Ar.Logf(TEXT("\tTemplate         : %s"), *(PSysTemplate->GetPathName()));
					}
				}
				else
				{
					if (bTrackUsageOnly == false)
					{
						Ar.Logf(TEXT("\tTemplate         : %s"), TEXT("NULL"));
					}
				}

				int32 TotalActiveCount = 0;
				if (bTrackUsageOnly == false)
				{
					Ar.Logf(TEXT("\tEmitterCount     : %d"), PSysComp->EmitterInstances.Num());
				}

				if (PSysComp->EmitterInstances.Num() > 0)
				{
					for (int32 EmitterIndex = 0; EmitterIndex < PSysComp->EmitterInstances.Num(); EmitterIndex++)
					{
						FParticleEmitterInstance* EmitInst = PSysComp->EmitterInstances[EmitterIndex];
						if (EmitInst)
						{
							UParticleLODLevel* LODLevel = EmitInst->SpriteTemplate ? ToRawPtr(EmitInst->SpriteTemplate->LODLevels[0]) : nullptr;
							if (bTrackUsageOnly == false)
							{
								Ar.Logf(TEXT("\t\tEmitter %2d:\tActive = %4d\tMaxActive = %4d"),
									EmitterIndex, EmitInst->ActiveParticles, EmitInst->MaxActiveParticles);
							}
							TotalActiveCount += EmitInst->MaxActiveParticles;
							if (bTrackUsage || bTrackUsageOnly)
							{
								check(Usage);
								Usage->ActiveTotal += EmitInst->ActiveParticles;
								Usage->MaxActiveTotal += EmitInst->MaxActiveParticles;
								Usage->StoredMaxActiveTotal += EmitInst->MaxActiveParticles;
								if (Usage->EmitterActiveTotal.Num() <= EmitterIndex)
								{
									int32 CheckIndex;
									CheckIndex = Usage->EmitterActiveTotal.AddZeroed(1);
									check(CheckIndex == EmitterIndex);
									CheckIndex = Usage->EmitterMaxActiveTotal.AddZeroed(1);
									check(CheckIndex == EmitterIndex);
									CheckIndex = Usage->EmitterStoredMaxActiveTotal.AddZeroed(1);
									check(CheckIndex == EmitterIndex);
								}
								Usage->EmitterActiveTotal[EmitterIndex] = Usage->EmitterActiveTotal[EmitterIndex] + EmitInst->ActiveParticles;
								Usage->EmitterMaxActiveTotal[EmitterIndex] = Usage->EmitterMaxActiveTotal[EmitterIndex] + EmitInst->MaxActiveParticles;
								Usage->EmitterStoredMaxActiveTotal[EmitterIndex] = Usage->EmitterStoredMaxActiveTotal[EmitterIndex] + EmitInst->MaxActiveParticles;
							}
						}
						else
						{
							if (bTrackUsageOnly == false)
							{
								Ar.Logf(TEXT("\t\tEmitter %2d:\tActive = %4d\tMaxActive = %4d"), EmitterIndex, 0, 0);
							}
						}
					}
				}
				else if (PSysTemplate != nullptr)
				{
					for (int32 EmitterIndex = 0; EmitterIndex < PSysTemplate->Emitters.Num(); EmitterIndex++)
					{
						UParticleEmitter* Emitter = PSysTemplate->Emitters[EmitterIndex];
						if (Emitter)
						{
							int32 MaxActive = 0;

							for (int32 LODIndex = 0; LODIndex < Emitter->LODLevels.Num(); LODIndex++)
							{
								UParticleLODLevel* LODLevel = Emitter->LODLevels[LODIndex];
								if (LODLevel)
								{
									if (LODLevel->PeakActiveParticles > MaxActive)
									{
										MaxActive = LODLevel->PeakActiveParticles;
									}
								}
							}

							if (bTrackUsage || bTrackUsageOnly)
							{
								check(Usage);
								Usage->StoredMaxActiveTotal += MaxActive;
								if (Usage->EmitterStoredMaxActiveTotal.Num() <= EmitterIndex)
								{
									int32 CheckIndex;
									CheckIndex = Usage->EmitterActiveTotal.AddZeroed(1);
									check(CheckIndex == EmitterIndex);
									CheckIndex = Usage->EmitterMaxActiveTotal.AddZeroed(1);
									check(CheckIndex == EmitterIndex);
									CheckIndex = Usage->EmitterStoredMaxActiveTotal.AddZeroed(1);
									check(CheckIndex == EmitterIndex);
								}
								Usage->EmitterStoredMaxActiveTotal[EmitterIndex] = Usage->EmitterStoredMaxActiveTotal[EmitterIndex] + MaxActive;
							}
						}
					}
				}
				if (bTrackUsageOnly == false)
				{
					Ar.Logf(TEXT("\tTotalActiveCount : %d"), TotalActiveCount);
				}
			}
		}

		if (bTrackUsage || bTrackUsageOnly)
		{
			Ar.Logf(TEXT("PARTICLE USAGE DUMP:"));
			for (TMap<UParticleSystem*, FParticleSystemUsage>::TIterator It(UsageMap); It; ++It)
			{
				FParticleSystemUsage& Usage = It.Value();
				UParticleSystem* Template = Usage.Template;
				check(Template);

				Ar.Logf(TEXT("\tParticleSystem..%s"), *(Usage.Template->GetPathName()));
				Ar.Logf(TEXT("\t\tCount.....................%d"), Usage.Count);
				Ar.Logf(TEXT("\t\tActiveTotal...............%5d"), Usage.ActiveTotal);
				Ar.Logf(TEXT("\t\tMaxActiveTotal............%5d (%4d per instance)"), Usage.MaxActiveTotal, (Usage.MaxActiveTotal / Usage.Count));
				Ar.Logf(TEXT("\t\tPotentialMaxActiveTotal...%5d (%4d per instance)"), Usage.StoredMaxActiveTotal, (Usage.StoredMaxActiveTotal / Usage.Count));
				Ar.Logf(TEXT("\t\tEmitters..................%d"), Usage.EmitterActiveTotal.Num());
				check(Usage.EmitterActiveTotal.Num() == Usage.EmitterMaxActiveTotal.Num());
				for (int32 EmitterIndex = 0; EmitterIndex < Usage.EmitterActiveTotal.Num(); EmitterIndex++)
				{
					int32 EActiveTotal = Usage.EmitterActiveTotal[EmitterIndex];
					int32 EMaxActiveTotal = Usage.EmitterMaxActiveTotal[EmitterIndex];
					int32 EStoredMaxActiveTotal = Usage.EmitterStoredMaxActiveTotal[EmitterIndex];
					Ar.Logf(TEXT("\t\t\tEmitter %2d - AT = %5d, MT = %5d (%4d per emitter), Potential MT = %5d (%4d per emitter)"),
						EmitterIndex, EActiveTotal,
						EMaxActiveTotal, (EMaxActiveTotal / Usage.Count),
						EStoredMaxActiveTotal, (EStoredMaxActiveTotal / Usage.Count)
					);
				}
			}
		}
	}));

static FAutoConsoleCommandWithOutputDevice GTogglegtPsysLODCommand(
	TEXT("TOGGLEGTPSYSLOD"),
	TEXT("Toggles particle LOD determination between the game thread and render thread."),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic([](FOutputDevice& Ar)
	{
		GbEnableGameThreadLODCalculation = !GbEnableGameThreadLODCalculation;
		UE_LOG(LogParticles, Warning, TEXT("Particle LOD determination is now on the %s thread!"),
			GbEnableGameThreadLODCalculation ? TEXT("GAME") : TEXT("RENDER"));
	}));

static FAutoConsoleCommandWithArgsAndOutputDevice GTrackParticleRenderingStatsCommand(
	TEXT("TRACKPARTICLERENDERINGSTATS"),
	TEXT("Toggles particle rendering stat tracking. Optional args: [seconds-between-captures] [min-tracked-time]."),
	FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateStatic([](const TArray<FString>& Args, FOutputDevice& Ar)
	{
		if (Args.Num() > 0)
		{
			GTimeBetweenParticleRenderStatCaptures = FCString::Atof(*Args[0]);
		}

		if (Args.Num() > 1)
		{
			GMinParticleDrawTimeToTrack = FCString::Atof(*Args[1]);
		}

		GTrackParticleRenderingStats = !GTrackParticleRenderingStats;
		if (GTrackParticleRenderingStats)
		{
			if (GetCachedScalabilityCVars().DetailMode >= DM_High)
			{
				Ar.Logf(TEXT("Currently in at least high detail mode, note that particle stats will only be captured in medium or low detail modes (eg splitscreen)."));
			}
			Ar.Logf(TEXT("Enabled particle render stat tracking with %.1fs between captures, min tracked time of %.4fs, use DUMPPARTICLERENDERINGSTATS to save results."),
				GTimeBetweenParticleRenderStatCaptures, GMinParticleDrawTimeToTrack);
		}
		else
		{
			Ar.Logf(TEXT("Disabled particle render stat tracking."));
		}
	}));

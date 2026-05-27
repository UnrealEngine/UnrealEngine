// Copyright Epic Games, Inc. All Rights Reserved.

#include "CascadeRuntimeModule.h"
#include "CascadeFunctionLibrary.h"
#include "Engine/GameViewportClient.h"
#include "FXCommon.h"
#include "Kismet/GameplayStatics.h"
#include "Modules/ModuleManager.h"
#include "ParticleHelper.h"
#include "Particles/ParticleSystemComponent.h"
#include "UObject/UObjectIterator.h"

extern ENGINE_API bool GIsAllowingParticles;

void FCascadeRuntimeModule::StartupModule()
{
	using FSpawnAtLocationPtr = UParticleSystemComponent* (*)(const UObject*, UParticleSystem*, FVector, FRotator, FVector, bool, EPSCPoolMethod, bool);
	using FSpawnAttachedPtr = UParticleSystemComponent* (*)(UParticleSystem*, USceneComponent*, FName, FVector, FRotator, FVector, EAttachLocation::Type, bool, EPSCPoolMethod, bool);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UGameplayStatics::SetEmitterCallbacksInternal(
		static_cast<FSpawnAtLocationPtr>(&UCascadeFunctionLibrary::SpawnEmitterAtLocation),
		static_cast<FSpawnAttachedPtr>(&UCascadeFunctionLibrary::SpawnEmitterAttached));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	KillParticlesHandle = UGameViewportClient::OnKillParticlesRequested().AddLambda(
		[]()
		{
			for (TObjectIterator<UParticleSystemComponent> It; It; ++It)
			{
				UParticleSystemComponent* ParticleSystemComponent = *It;
				ParticleSystemComponent->DeactivateSystem();
				ParticleSystemComponent->KillParticlesForced();
			}
			GIsAllowingParticles = false;
		}
	);

#if STATS
	UpdateParticleMemoryStatsHandle = FEngineFXDelegates::OnUpdateParticleMemoryStats.AddStatic(&FParticleMemoryStatManager::UpdateStats);
#endif
}

void FCascadeRuntimeModule::ShutdownModule()
{
	UGameViewportClient::OnKillParticlesRequested().Remove(KillParticlesHandle);
#if STATS
	FEngineFXDelegates::OnUpdateParticleMemoryStats.Remove(UpdateParticleMemoryStatsHandle);
#endif

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UGameplayStatics::SetEmitterCallbacksInternal(nullptr, nullptr);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

IMPLEMENT_MODULE(FCascadeRuntimeModule, CascadeRuntime);

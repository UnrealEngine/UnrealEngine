// Copyright Epic Games, Inc. All Rights Reserved.

#include "CascadeRuntimeModule.h"
#include "CascadeFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Modules/ModuleManager.h"

void FCascadeRuntimeModule::StartupModule()
{
	using FSpawnAtLocationPtr = UParticleSystemComponent* (*)(const UObject*, UParticleSystem*, FVector, FRotator, FVector, bool, EPSCPoolMethod, bool);
	using FSpawnAttachedPtr = UParticleSystemComponent* (*)(UParticleSystem*, USceneComponent*, FName, FVector, FRotator, FVector, EAttachLocation::Type, bool, EPSCPoolMethod, bool);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UGameplayStatics::SetEmitterCallbacksInternal(
		static_cast<FSpawnAtLocationPtr>(&UCascadeFunctionLibrary::SpawnEmitterAtLocation),
		static_cast<FSpawnAttachedPtr>(&UCascadeFunctionLibrary::SpawnEmitterAttached));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void FCascadeRuntimeModule::ShutdownModule()
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UGameplayStatics::SetEmitterCallbacksInternal(nullptr, nullptr);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

IMPLEMENT_MODULE(FCascadeRuntimeModule, CascadeRuntime);

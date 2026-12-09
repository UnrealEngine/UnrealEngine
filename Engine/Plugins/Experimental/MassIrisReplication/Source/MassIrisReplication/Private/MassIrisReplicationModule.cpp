// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetTypes.h"
#include "MassNetObjectFactory.h"
#include "MassNetSimulationTagRegistry.h"
#include "MassMovementFragments.h"
#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"
#include "HAL/Platform.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogMassIrisReplication);

// The POD fast-path memcpys native-endian fragment bytes into a flat slot on the server and
// memcpys them back out on the client. The slot is the value of
// UMassNetGenericProxy::ReplicatedStateBuffer (a UPROPERTY TArray<uint8> with bIsPushBased=true).
// Iris replicates that property via FArrayPropertyNetSerializer, which serializes the array
// length and then each element through FUint8NetSerializer (WriteBits(value, 8) per byte).
// So per-byte transport is endian-agnostic, but the bytes *inside* the array are native-endian
// representations of FVector/FQuat/etc. memcpy'd on the server - a mixed-endian server/client
// pair would silently corrupt them. Every shipping platform today is little-endian; lock that
// assumption in. Fragments that need to opt out of the POD memcpy (non-POD types, lossy
// quantization, or cross-endian transport) implement IMassNetFragmentSerializer (see
// MassNetFragmentSerializer.h).
static_assert(PLATFORM_LITTLE_ENDIAN == 1
	, "MassIrisReplication assumes little-endian on both server and client.");

class FMassIrisReplicationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Ensure MassReplication module loads first so its factory (MassBubbleNetObjectFactory)
		// registers before ours. Factory IDs are assigned sequentially and must be consistent
		// between server and client. Without this, module load order can differ between
		// -server and -game, causing factory ID mismatches that break proxy replication.
		//
		// MassIrisReplication.uplugin sets LoadingPhase=Default and depends on MassGameplay
		// (also Default), which transitively pulls MassReplication in. LoadModuleChecked here
		// is the belt-and-suspenders guarantee: even if Default-phase ordering becomes
		// non-deterministic, this explicit load forces MassReplication to register first.
		FModuleManager::Get().LoadModuleChecked(TEXT("MassReplication"));

		using namespace UE::Net;
		FNetObjectFactoryRegistry::RegisterFactory(
			UMassNetObjectFactory::StaticClass()
			, UMassNetObjectFactory::GetFactoryName());

		// Register the default simulation tag so MassNetObjectFactory's PostInstantiation
		// path strips it from client-side template-spawned entities. Downstream gameplay
		// modules register additional tags (StateTree-driven AI, animation, custom movement,
		// abilities) from their own StartupModule via
		// FMassNetSimulationTagRegistry::Get().Register(...).
		//
		// Safe to call StaticStruct() here: MassIrisReplication core loads at LoadingPhase::Default, after
		// FEngineLoop::InitializeAssetRegistryAndUObjectSystem and ProcessNewlyLoadedUObjects
		// have run, so FMassCodeDrivenMovementTag's reflection is fully constructed.
		FMassNetSimulationTagRegistry::Get().Register(FMassCodeDrivenMovementTag::StaticStruct());
	}

	virtual void ShutdownModule() override
	{
		// FMassNetSimulationTagRegistry::Unregister logs the tag name via TagType->GetName(), which
		// dereferences the UScriptStruct. At UnloadModulesAtShutdown the UObject graph has already
		// been purged, so that reads freed memory; skip it since the registry is going away anyway.
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			FMassNetSimulationTagRegistry::Get().Unregister(FMassCodeDrivenMovementTag::StaticStruct());
		}

		using namespace UE::Net;
		FNetObjectFactoryRegistry::UnregisterFactory(
			UMassNetObjectFactory::GetFactoryName());
	}
};

IMPLEMENT_MODULE(FMassIrisReplicationModule, MassIrisReplication)

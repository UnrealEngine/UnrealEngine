// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityFragments.h"
#include "MassActorSubsystem.h"
#include "MassCharacterClientConfig.h"
#include "MassCharacterCVarRegistry.h"
#include "MassCharacterFragments.h"
#include "MassCharacterPawnConfigRegistry.h"
#include "MassCharacterTransformNetSerializer.h"
#include "MassLODFragments.h"
#include "MassNetProfileBuilder.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Modules/ModuleManager.h"

namespace UE::MassCharacters::Private
{
	/** Tag on every rule we register, so ShutdownModule can remove them all at once. */
	static FName GetExclusionSourceOwner()
	{
		// Built on first use, so it does not depend on static init order.
		static const FName SourceOwner("MassCharacters");
		return SourceOwner;
	}

	/**
	 * Crowd characters send their position through FMassCharacterReplicatedTransformFragment's custom
	 * serializer, so anything else carrying the same data is wasted bandwidth. These rules drop it.
	 * Every rule is scoped on that fragment, so archetypes without it replicate as usual.
	 */
	static void RegisterReplicationExclusions()
	{
		const UScriptStruct* Marker = FMassCharacterReplicatedTransformFragment::StaticStruct();
		const FName SourceOwner = GetExclusionSourceOwner();
		FMassNetReplicationExclusionRegistry& Registry = FMassNetReplicationExclusionRegistry::Get();

		// A string because Transform is protected here. The registry checks the name against reflection and
		// logs an Error if it ever stops matching.
		Registry.RegisterExcludedProperty(FTransformFragment::StaticStruct(), "Transform", Marker, SourceOwner);

		// The client recomputes these from its own viewpoint, so the server's values arrive stale.
		Registry.RegisterExcludedProperty(FMassViewerInfoFragment::StaticStruct()
			, GET_MEMBER_NAME_CHECKED(FMassViewerInfoFragment, ClosestViewerDistanceSq), Marker, SourceOwner);
		Registry.RegisterExcludedProperty(FMassViewerInfoFragment::StaticStruct()
			, GET_MEMBER_NAME_CHECKED(FMassViewerInfoFragment, ClosestDistanceToFrustum), Marker, SourceOwner);

		// Its only UPROPERTY is a TWeakObjectPtr, which never replicates. Excluding the whole fragment says
		// so on purpose and silences the per-archetype warning.
		Registry.RegisterExcludedFragment(FMassActorFragment::StaticStruct(), Marker, SourceOwner);
	}
}

class FMassCharactersRuntimeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Eagerly register the global (empty-prefix) cvar set so "mass.characters.*" exist at boot.
		FMassCharacterClientConfigBindings GlobalBindings;
		GlobalBindings.CVarPrefix = NAME_None;
		FMassCharacterCVarRegistry::RegisterPrefix(GlobalBindings);

		// Settings-driven entry point for projects that don't use a Game Feature plugin.
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(
			&FMassCharacterCVarRegistry::ScanAndRegisterFromSettings);

		// Queued from module startup, so a module restart queues it again.
		FMassCharacterTransformNetSerializer::QueueDeferredRegistration();

		// EndOfEngineInit, because the rules name types reflection has to know about first. Live coding
		// skips it: the exclusion snapshot is already built by then, so a repeat registration is dropped.
		FDelayedAutoRegisterHelper(
			EDelayedRegisterRunPhase::EndOfEngineInit,
			[]
			{
				UE::MassCharacters::Private::RegisterReplicationExclusions();
			},
			/*bRerunOnLiveCodingReload=*/ false);
	}

	virtual void ShutdownModule() override
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}

		// Sweeps any registry entries whose owning GFA didn't deactivate cleanly (editor restart,
		// abnormal teardown) so the strong refs to pawn-config assets don't outlive the module.
		FMassCharacterPawnConfigRegistry::Clear();

		// Drop cvars before the module image (owner of FieldName/HelpText literals) unloads.
		FMassCharacterCVarRegistry::UnregisterAll();

		FMassCharacterTransformNetSerializer::UnregisterIfActive();

		// Our rules should stop applying once the plugin is gone. A snapshot already built keeps its copies.
		FMassNetReplicationExclusionRegistry::Get().UnregisterBySource(
			UE::MassCharacters::Private::GetExclusionSourceOwner());
	}

private:
	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FMassCharactersRuntimeModule, MassCharactersRuntime)

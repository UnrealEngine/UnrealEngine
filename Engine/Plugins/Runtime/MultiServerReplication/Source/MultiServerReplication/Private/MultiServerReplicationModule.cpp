// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MultiServerReplicationModule.h"
#include "Modules/ModuleManager.h"
#include "UnrealEngine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "MultiServerReplicationTypes.h"

namespace UE::MultiServerProxy::Private
{
	bool bProxyEnabled = false;
	static FAutoConsoleVariableRef CVarProxyEnabled(
		TEXT("net.proxy.Enabled"),
		bProxyEnabled,
		TEXT("When true, configure this game server to behave as a multi-server proxy."));

	FString ProxyGameModeClassName;
	static FAutoConsoleVariableRef CVarProxyGameModeClassName(
		TEXT("net.proxy.GameModeClass"),
		ProxyGameModeClassName,
		TEXT("Class path of the game mode a proxy runs in place of the map's default game mode. Empty leaves the "
			 "map's default alone. Has no effect unless net.proxy.Enabled is also set, so a project can set it for "
			 "every process and only its proxies will act on it."));

	/**
	 * Replaces the map's default game mode on a proxy process.
	 *
	 * A proxy is a cache that passes state between clients and game servers, so it should not run the project's
	 * game mode: every replicated actor it spawns locally loses its authority, and AGameModeBase::Login and
	 * PostLogin are never reached. See AMultiServerProxyGameMode for the full reasoning.
	 *
	 * UGameInstance::CreateGameModeForURL seeds the game mode from AWorldSettings::DefaultGameMode, and runs
	 * after UWorld::InitWorld with no delegate in between, so OnPostWorldInitialization is the last point the
	 * override can be written. A "?game=" URL option is applied over that seed and still wins, which keeps a
	 * manual override available.
	 */
	static void OverrideProxyGameMode(UWorld* World, const UWorld::InitializationValues IVS)
	{
		if (!bProxyEnabled || ProxyGameModeClassName.IsEmpty())
		{
			return;
		}

		// EWorldType::Game is the cooked game/dedicated server world a proxy runs. This deliberately excludes
		// the editor, PIE and preview worlds, none of which can belong to a proxy.
		if (World == nullptr || World->WorldType != EWorldType::Game)
		{
			return;
		}

		AWorldSettings* WorldSettings = World->GetWorldSettings(/*bCheckStreamingPersistent*/ false, /*bChecked*/ false);
		if (WorldSettings == nullptr)
		{
			UE_LOGF(LogMultiServerReplication, Error,
				"Proxy cannot override the game mode on world %ls because it has no world settings.", *GetNameSafe(World));
			return;
		}

		UClass* ProxyGameModeClass = LoadClass<AGameModeBase>(nullptr, *ProxyGameModeClassName);
		if (ProxyGameModeClass == nullptr)
		{
			UE_LOGF(LogMultiServerReplication, Error,
				"Proxy could not load the game mode class '%ls' named by net.proxy.GameModeClass. Keeping the map's default game mode %ls.",
				*ProxyGameModeClassName, *GetNameSafe(WorldSettings->DefaultGameMode));
			return;
		}

		UE_LOGF(LogMultiServerReplication, Log,
			"Proxy is overriding the default game mode on world %ls from %ls to %ls.",
			*GetNameSafe(World), *GetNameSafe(WorldSettings->DefaultGameMode), *GetNameSafe(ProxyGameModeClass));

		WorldSettings->DefaultGameMode = ProxyGameModeClass;
	}

	enum class ENetDriverOverrideState
	{
		NoOverride,              // No -NetDriverOverrides specified
		ProxyDriverSpecified,    // ProxyNetDriver explicitly specified
		ConflictDetected         // Different driver specified for GameNetDriver
	};

	// Checks the -NetDriverOverrides command line argument for conflicts with proxy configuration.
	// Supports the same formats as the engine's NetDriverOverrides parsing:
	//   -NetDriverOverrides=DriverClassName (targets GameNetDriver by default)
	//   -NetDriverOverrides="DefName,DriverClassName"
	//   -NetDriverOverrides="DefName,DriverClassName,FallbackClassName"
	//   -NetDriverOverrides="DriverClassName;DefName2,DriverClassName2" (multiple entries)
	//
	// Returns the state of the -NetDriverOverrides command line argument.
	static ENetDriverOverrideState CheckForNetDriverOverrideConflict()
	{
		FString NetDriverOverridesValue;

		if (!FParse::Value(FCommandLine::Get(), TEXT("-NetDriverOverrides="), NetDriverOverridesValue))
		{
			return ENetDriverOverrideState::NoOverride;
		}

		// Parse entries separated by semicolons (same format as engine code)
		TArray<FString> OverrideEntries;
		NetDriverOverridesValue.ParseIntoArray(OverrideEntries, TEXT(";"), false);

		const FString ProxyNetDriverClassName = TEXT("/Script/MultiServerReplication.ProxyNetDriver");

		for (const FString& Entry : OverrideEntries)
		{
			TArray<FString> EntryParams;
			Entry.ParseIntoArray(EntryParams, TEXT(","), false);

			if (EntryParams.Num() == 0)
			{
				continue;
			}

			// Determine the target DefName and DriverClassName based on parameter count
			// If 1 parameter: targets GameNetDriver by default
			// If 2+ parameters: first param is DefName, second is DriverClassName
			FName TargetDefName = (EntryParams.Num() > 1) ? FName(*EntryParams[0]) : NAME_GameNetDriver;
			FString DriverClassName = (EntryParams.Num() > 1) ? EntryParams[1] : EntryParams[0];

			// Check if this override targets GameNetDriver
			if (TargetDefName == NAME_GameNetDriver)
			{
				if (DriverClassName.Equals(ProxyNetDriverClassName, ESearchCase::IgnoreCase))
				{
					return ENetDriverOverrideState::ProxyDriverSpecified;
				}
				else
				{
					// A different driver is specified - only a conflict if cvar is enabled
					if (bProxyEnabled)
					{
						return ENetDriverOverrideState::ConflictDetected;
					}
					else
					{
						return ENetDriverOverrideState::NoOverride;
					}
				}
			}
		}

		return ENetDriverOverrideState::NoOverride;
	}
}

void FMultiServerReplicationModule::StartupModule()
{
	FCoreDelegates::GetOnPostEngineInit().AddLambda([this]()
	{
		SetupProxy();
	});
}

void FMultiServerReplicationModule::SetupProxy()
{
	using namespace UE::MultiServerProxy::Private;

	// Check if -NetDriverOverrides command line argument conflicts with net.proxy.Enabled cvar
	ENetDriverOverrideState OverrideState = CheckForNetDriverOverrideConflict();

	switch (OverrideState)
	{
	case ENetDriverOverrideState::ConflictDetected:
		UE_LOGF(LogMultiServerReplication, Error,
			"Conflict detected: -NetDriverOverrides specifies a different driver for GameNetDriver, but net.proxy.Enabled cvar is set to true. " "The command line argument takes precedence. Disabling proxy mode and using the command line override.");

		bProxyEnabled = false;
		return;

	case ENetDriverOverrideState::ProxyDriverSpecified:
		bProxyEnabled = true;
		break;
	}

	// Apply the proxy override if the cvar is enabled and no conflicting command line override was found
	if (bProxyEnabled)
	{
		// SetupProxy runs from OnPostEngineInit, which is before the initial map load, so this is in place for
		// every world the proxy initializes.
		FWorldDelegates::OnPostWorldInitialization.AddStatic(&OverrideProxyGameMode);

		if (GEngine)
		{
			auto FindGameNetDriverPred = [](const FNetDriverDefinition& Def)
			{
				return Def.DefName == NAME_GameNetDriver;
			};

			FNetDriverDefinition* GameNetDriverDef = GEngine->NetDriverDefinitions.FindByPredicate(FindGameNetDriverPred);
			if (GameNetDriverDef)
			{
				GameNetDriverDef->DriverClassName = FName(TEXT("/Script/MultiServerReplication.ProxyNetDriver"));
				GameNetDriverDef->DriverClassNameFallback = FName(TEXT("/Script/MultiServerReplication.ProxyNetDriver"));
			}
		}
	}
}

bool FMultiServerReplicationModule::IsRunningAsProxy()
{
	// This function should not be called from the editor or PIE
	check(UE::GetPlayInEditorID() == INDEX_NONE);

	return UE::MultiServerProxy::Private::bProxyEnabled;
}

IMPLEMENT_MODULE(FMultiServerReplicationModule, MultiServerReplication);
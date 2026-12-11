// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProperties.h"
#include "IMediaModule.h"
#include "IMediaPlayerFactory.h"
#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"
#include "UObject/NameTypes.h"

/** What every open relies on from the player plug-ins registered with the Media module. */
BEGIN_DEFINE_SPEC(FMediaPlayerPluginAssumptionSpec, "Media.Player.Assumption", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaPlayerPluginAssumptionSpec)

void FMediaPlayerPluginAssumptionSpec::Define()
{
	Describe(TEXT("Plugins"), [this]()
	{
		It(TEXT("RegisteredPlayersAreFoundByTheirOwnNameAndGuid"), [this]()
		{
			IMediaModule* MediaModule = FModuleManager::LoadModulePtr<IMediaModule>("Media");
			if (!TestNotNull(TEXT("The Media module is loaded"), MediaModule))
			{
				return;
			}

			// The facade finds a player's factory by the plug-in GUID the player reports, and the desired player by name: a
			// plug-in that shares either with another one makes opens and GetPlayerName pick the wrong plug-in.
			const FString RunningPlatform(FPlatformProperties::IniPlatformName());
			TSet<FName> Names;
			TSet<FGuid> Guids;
			int32 NumForThisPlatform = 0;
			for (IMediaPlayerFactory* Factory : MediaModule->GetPlayerFactories())
			{
				const FName Name = Factory->GetPlayerName();
				const FGuid Guid = Factory->GetPlayerPluginGUID();
				TestTrue(*FString::Printf(TEXT("%s has a name"), *Factory->GetDisplayName().ToString()), !Name.IsNone());
				TestTrue(*FString::Printf(TEXT("%s has a valid plug-in GUID"), *Name.ToString()), Guid.IsValid());
				TestFalse(*FString::Printf(TEXT("%s's name is its own"), *Name.ToString()), Names.Contains(Name));
				TestFalse(*FString::Printf(TEXT("%s's plug-in GUID is its own"), *Name.ToString()), Guids.Contains(Guid));
				TestTrue(*FString::Printf(TEXT("%s is found by its name"), *Name.ToString()), MediaModule->GetPlayerFactory(Name) == Factory);
				TestTrue(*FString::Printf(TEXT("%s is found by its plug-in GUID"), *Name.ToString()), MediaModule->GetPlayerFactory(Guid) == Factory);
				Names.Add(Name);
				Guids.Add(Guid);
				NumForThisPlatform += Factory->SupportsPlatform(RunningPlatform) ? 1 : 0;
			}
			AddInfo(FString::Printf(TEXT("%d player plug-ins registered, %d for %s: %s"), Names.Num(), NumForThisPlatform, *RunningPlatform,
				*FString::JoinBy(Names, TEXT(", "), [](const FName& InName) { return InName.ToString(); })));
			TestTrue(TEXT("At least one player plug-in reports support for this platform"), NumForThisPlatform > 0);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

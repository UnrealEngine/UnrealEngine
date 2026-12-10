// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactInstallCommand.h"
#include "Misc/AutomationTest.h"

BEGIN_DEFINE_SPEC(FArtifactInstallCommandSpec, "ArtifactInstaller.Command", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FArtifactInstallCommandSpec)

void FArtifactInstallCommandSpec::Define()
{
	using namespace UE::ArtifactInstaller::Private;
	const FString RequiredArgs = TEXT("-Manifest=\"/Game/Manifests/Samples.Samples\"");

	It(TEXT("defaults to install without accepting EULAs"), [this, RequiredArgs]()
	{
		FArtifactInstallCommandArgs Args;
		FText Error;
		if (!TestTrue(TEXT("Parse succeeds"), ParseArtifactInstallCommandArgs(RequiredArgs, Args, Error))) { return; }
		TestEqual(TEXT("Manifest"), Args.InstallOptions.ManifestPath, FString(TEXT("/Game/Manifests/Samples.Samples")));
		TestTrue(TEXT("Install mode"), Args.Mode == EArtifactInstallCommandMode::Install);
		TestTrue(TEXT("No EULAs accepted"), Args.AcceptedEulas.IsEmpty());
	});

	It(TEXT("parses multiple versioned EULAs"), [this, RequiredArgs]()
	{
		FArtifactInstallCommandArgs Args;
		FText Error;
		const FString Params = RequiredArgs + TEXT(" -AcceptEula=\"first:1\" -AcceptEula=second:2147483647");
		if (!TestTrue(TEXT("Parse succeeds"), ParseArtifactInstallCommandArgs(Params, Args, Error))) { return; }
		if (!TestEqual(TEXT("Two acceptances"), Args.AcceptedEulas.Num(), 2)) { return; }
		TestEqual(TEXT("First ID"), Args.AcceptedEulas[0].Id, FString(TEXT("first")));
		TestEqual(TEXT("First version"), Args.AcceptedEulas[0].Version, 1);
		TestEqual(TEXT("Second ID"), Args.AcceptedEulas[1].Id, FString(TEXT("second")));
		TestEqual(TEXT("Second version"), Args.AcceptedEulas[1].Version, MAX_int32);
	});

	It(TEXT("rejects removed size confirmation and invalid acceptance"), [this, RequiredArgs]()
	{
		const TCHAR* InvalidSuffixes[] = {
			TEXT("-ConfirmDownloadSize"),
			TEXT("-ConfirmDownloadSize=10"),
			TEXT("-AcceptEula=terms"),
			TEXT("-AcceptEula=terms:0"),
			TEXT("-AcceptEula=terms:2147483648"),
			TEXT("-AcceptEula=terms:1 -AcceptEula=terms:2"),
			TEXT("-AcceptEula=\"terms:1"),
			TEXT("-AcceptAllEulas=true"),
			TEXT("\"\" -AcceptEula=terms:1"),
		};
		for (const TCHAR* Suffix : InvalidSuffixes)
		{
			FArtifactInstallCommandArgs Args;
			FText Error;
			TestFalse(Suffix, ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" ") + Suffix, Args, Error));
			TestFalse(TEXT("Explains why parsing failed"), Error.IsEmpty());
		}
	});

	It(TEXT("allows engine launch arguments only for the commandlet"), [this, RequiredArgs]()
	{
		FArtifactInstallCommandArgs Args;
		FText Error;
		const FString Params = TEXT("-unattended -Plugin=/External/Example.uplugin ") + RequiredArgs + TEXT(" -nullrhi");
		TestFalse(TEXT("Console rejects launch arguments"), ParseArtifactInstallCommandArgs(Params, Args, Error));
		TestTrue(TEXT("Commandlet ignores launch arguments"), ParseArtifactInstallCommandArgs(Params, Args, Error, true));
		TestFalse(TEXT("A known flag still needs a value"), ParseArtifactInstallCommandArgs(Params + TEXT(" -AcceptEula"), Args, Error, true));
		TestFalse(TEXT("Known flags cannot be duplicated"), ParseArtifactInstallCommandArgs(Params + TEXT(" -Manifest=/Game/Other.Other"), Args, Error, true));
		TestFalse(TEXT("Console rejects the removed flag"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -PluginName=Other"), Args, Error));
		TestTrue(TEXT("Commandlet ignores the removed flag"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -PluginName=Other"), Args, Error, true));
	});

	It(TEXT("parses check mode without allowing acceptance or legacy size confirmation"), [this, RequiredArgs]()
	{
		FArtifactInstallCommandArgs Args;
		FText Error;
		TestTrue(TEXT("Commandlet selects check"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -Check"), Args, Error, true));
		TestTrue(TEXT("Commandlet check mode"), Args.Mode == EArtifactInstallCommandMode::Check);
		TestTrue(TEXT("Console selects check"), ParseArtifactInstallCommandArgs(RequiredArgs, Args, Error, false, EArtifactInstallCommandMode::Check));
		TestTrue(TEXT("Console check mode"), Args.Mode == EArtifactInstallCommandMode::Check);
		TestFalse(TEXT("Check is a commandlet switch only"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -Check"), Args, Error));
		TestFalse(TEXT("Check takes no value"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -Check=false"), Args, Error, true));
		TestFalse(TEXT("Check cannot be repeated"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -Check -Check"), Args, Error, true));
		TestFalse(TEXT("Commandlet check rejects consent"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -AcceptEula=terms:1 -Check"), Args, Error, true));
		TestFalse(TEXT("Console check rejects consent"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -AcceptEula=terms:1"), Args, Error, false, EArtifactInstallCommandMode::Check));
		TestFalse(TEXT("Commandlet does not silently ignore removed confirmation"), ParseArtifactInstallCommandArgs(RequiredArgs + TEXT(" -ConfirmDownloadSize=10"), Args, Error, true));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

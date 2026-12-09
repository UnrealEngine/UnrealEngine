// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstallCommand.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "ArtifactInstallerModule"

class FArtifactInstallerModule : public IModuleInterface
{
public:
	// A retained DLL may keep the singleton alive across module reloads.
	virtual void StartupModule() override
	{
		check(IsInGameThread());
		FArtifactInstaller::Get().bShutdown = false;
		if (!IsRunningCommandlet())
		{
			using namespace UE::ArtifactInstaller::Private;
			CheckCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("ArtifactInstaller.Check"),
				TEXT("-Manifest=\"<asset-path>\" — Check the download size, free disk space, and required licence agreements."),
				FConsoleCommandWithArgsDelegate::CreateRaw(this, &FArtifactInstallerModule::RunConsoleCommand, EArtifactInstallCommandMode::Check));
			InstallCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("ArtifactInstaller.Install"),
				GetArtifactInstallCommandUsage(),
				FConsoleCommandWithArgsDelegate::CreateRaw(this, &FArtifactInstallerModule::RunConsoleCommand, EArtifactInstallCommandMode::Install));
		}
	}

	virtual void ShutdownModule() override
	{
		for (IConsoleCommand* Command : {CheckCommand, InstallCommand})
		{
			if (Command) { IConsoleManager::Get().UnregisterConsoleObject(Command, /*bKeepState=*/false); }
		}
		CheckCommand = nullptr;
		InstallCommand = nullptr;
		FArtifactInstaller::Get().Shutdown();
		ActiveConsoleRequest.Reset();
	}

private:
	void RunConsoleCommand(const TArray<FString>& InTokens, UE::ArtifactInstaller::Private::EArtifactInstallCommandMode InMode)
	{
		using namespace UE::ArtifactInstaller::Private;
		check(IsInGameThread());
		if (ActiveConsoleRequest)
		{
			ReportArtifactInstallCommandError(LOCTEXT("AlreadyRunning", "A console artifact installation is already running."));
			return;
		}

		FArtifactInstallCommandArgs Args;
		FText Error;
		if (!ParseArtifactInstallCommandArgs(FString::Join(InTokens, TEXT(" ")), Args, Error, /*bInAllowEngineArgs=*/false, InMode))
		{
			ReportArtifactInstallCommandError(Error);
			return;
		}

		FString ManifestPath = Args.InstallOptions.ManifestPath;
		const TSharedRef<FArtifactInstallRequest> Request = CreateArtifactInstallCommandRequest(MoveTemp(Args),
			[this, ManifestPath = MoveTemp(ManifestPath)](const FArtifactInstallCommandOutcome& InOutcome)
			{
				ActiveConsoleRequest.Reset();
				ReportArtifactInstallCommandOutcome(InOutcome, TEXTVIEW("ArtifactInstaller.Install"), ManifestPath);
			});
		ActiveConsoleRequest = Request;
		Request->Start();
	}

	IConsoleCommand* CheckCommand = nullptr;
	IConsoleCommand* InstallCommand = nullptr;
	TSharedPtr<FArtifactInstallRequest> ActiveConsoleRequest;
};

IMPLEMENT_MODULE(FArtifactInstallerModule, ArtifactInstaller)

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistryToolHashMappingCommandlet.h"

#include "Commandlets/Commandlet.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Logging/LogMacros.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SourceControlOperations.h"
#include "ToolsetRegistry/ToolHashMapping.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetRegistryToolHashMappingCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogToolsetRegistryToolHashMapping, Log, All);

namespace UE::ToolsetRegistry::Private
{
	FString ResolveOutputPath(const FString& Params)
	{
		FString OutputPath;
		FParse::Value(*Params, TEXT("Output="), OutputPath);
		if (OutputPath.IsEmpty())
		{
			OutputPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Build"), TEXT("ToolsetRegistry"), TEXT("ToolHashMapping.json"));
		}
		return FPaths::ConvertRelativePathToFull(OutputPath);
	}

	// Best-effort source control checkout; the IsReadOnly check in Main is the authoritative gate that decides whether to proceed with the write.
	ISourceControlProvider* RequestCheckOut(const FString& Path)
	{
		ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
		if (!SourceControlModule.IsEnabled())
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Warning, "-AutoCheckOut requested but source control is disabled. Pass -SCCProvider=<provider> on the command line so the commandlet can open the file for edit.");
			return nullptr;
		}

		ISourceControlProvider& Provider = SourceControlModule.GetProvider();
		const FSourceControlStatePtr State = Provider.GetState(Path, EStateCacheUsage::ForceUpdate);
		if (!State.IsValid() || !State->IsSourceControlled())
		{
			return nullptr;
		}
		if (State->IsCheckedOut() || State->IsAdded())
		{
			return nullptr;
		}

		if (Provider.Execute(ISourceControlOperation::Create<FCheckOut>(), Path) == ECommandResult::Succeeded)
		{
			return &Provider;
		}
		UE_LOGF(LogToolsetRegistryToolHashMapping, Warning, "Source control checkout failed for %ls; the read-only gate below will report the resulting write failure.", *Path);
		return nullptr;
	}

}

int32 UToolsetRegistryToolHashMappingCommandlet::Main(const FString& Params)
{
	// Match the convention of other ticking commandlets (e.g. UFileServerCommandlet): mark the engine as running so subsystems that gate behavior on `GIsRunning` advance correctly during the manual tick loop below.
	GIsRunning = true;

	const UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
	if (!Registry)
	{
		UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "ToolsetRegistry is unavailable.");
		return 1;
	}

	// Manually tick the engine so deferred toolset registrations can finish before enumeration.
	float TickEngineSeconds = 30.0f;
	FParse::Value(*Params, TEXT("TickEngineSeconds="), TickEngineSeconds);
	if (TickEngineSeconds > 0.0f)
	{
		UE_LOGF(LogToolsetRegistryToolHashMapping, Display, "Ticking the engine for %.2fs to let -ExecCmds, game feature activations, and toolset registrations complete.", TickEngineSeconds);

		const double EndTime = FPlatformTime::Seconds() + TickEngineSeconds;
		while (FPlatformTime::Seconds() < EndTime && !IsEngineExitRequested())
		{
			constexpr float DeltaTime = 0.05f;
			CommandletHelpers::TickEngine(nullptr, DeltaTime);
			FPlatformProcess::Sleep(DeltaTime);
		}
	}

	UE::ToolsetRegistry::FToolHashMapping Mapping;
	const FString OutputPath = UE::ToolsetRegistry::Private::ResolveOutputPath(Params);
	const FString OutputDir = FPaths::GetPath(OutputPath);
	if (!IFileManager::Get().MakeDirectory(*OutputDir, /*Tree=*/true))
	{
		UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Failed to create output directory: %ls", *OutputDir);
		return 1;
	}

	ISourceControlProvider* CheckoutProvider = nullptr;
	bool bWroteMapping = false;
	ON_SCOPE_EXIT
	{
		if (CheckoutProvider && !bWroteMapping)
		{
			const TSharedRef<FRevertUnchanged> Revert = ISourceControlOperation::Create<FRevertUnchanged>();
			if (!CheckoutProvider->CanExecuteOperation(Revert) || CheckoutProvider->Execute(Revert, OutputPath) != ECommandResult::Succeeded)
			{
				UE_LOGF(LogToolsetRegistryToolHashMapping, Warning, "Cannot revert the unused checkout for %ls.", *OutputPath);
			}
		}
	};

	if (IFileManager::Get().FileExists(*OutputPath))
	{
		if (FParse::Param(*Params, TEXT("AutoCheckOut")))
		{
			CheckoutProvider = UE::ToolsetRegistry::Private::RequestCheckOut(OutputPath);
		}
		if (IFileManager::Get().IsReadOnly(*OutputPath))
		{
			UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Mapping file is read-only: %ls. Run `p4 edit` (or pass -AutoCheckOut -SCCProvider=<provider> on the command line) before invoking.", *OutputPath);
			return 1;
		}
	}

	bWroteMapping = Mapping.UpdateFile(OutputPath, *Registry);
	if (!bWroteMapping)
	{
		UE_LOGF(LogToolsetRegistryToolHashMapping, Error, "Failed to write mapping to: %ls", *OutputPath);
		return 1;
	}

	UE_LOGF(LogToolsetRegistryToolHashMapping, Display, "Wrote %d tool hashes and %d toolset hashes to %ls", Mapping.GetToolCount(), Mapping.GetToolsetCount(), *OutputPath);

	if (FParse::Param(*Params, TEXT("Print")))
	{
		const FString Json = Mapping.ToJson();
		UE_LOGF(LogToolsetRegistryToolHashMapping, Display, "%ls", *Json);
	}

	return 0;
}

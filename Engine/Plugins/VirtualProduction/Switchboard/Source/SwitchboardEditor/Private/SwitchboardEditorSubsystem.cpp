// Copyright Epic Games, Inc. All Rights Reserved.

#include "SwitchboardEditorSubsystem.h"

#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SwitchboardEditorModule.h"
#include "SwitchboardEditorSettings.h"
#include "SwitchboardScriptInterop.h"
#include "UObject/Package.h"
#include "UObject/Stack.h"

#if !PLATFORM_WINDOWS
#include <filesystem>
#include <system_error>
#endif

namespace UE::Switchboard::Private
{
	/** Raises a script error when called from script; logs it otherwise. */
	void RaiseError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			UE_LOGF(LogSwitchboardPlugin, Error, "%ls", *Message);
		}
	}

	/** Raises and returns false unless Switchboard's virtual environment passes Switchboard's own verification. */
	bool EnsureSwitchboardInstalled()
	{
		// Blocks until the verification finishes (at most ~10 s), as the toolbar's launch does
		const FSwitchboardVerifyResult& VerifyResult = FSwitchboardEditorModule::Get().GetVerifyResult().Get();
		if (VerifyResult.Summary != FSwitchboardVerifyResult::ESummary::Success)
		{
			RaiseError(FString::Printf(TEXT("Switchboard isn't installed in '%s' (verification result %d); install Switchboard from the Switchboard toolbar menu."),
				*GetDefault<USwitchboardEditorSettings>()->VirtualEnvironmentPath.Path, static_cast<int32>(VerifyResult.Summary)));
			return false;
		}

		return true;
	}

	/** Path of the Python interpreter Switchboard runs in, as switchboard.bat / switchboard.sh start it. */
	FString GetSwitchboardInterpreterPath()
	{
		return ConcatPaths(GetDefault<USwitchboardEditorSettings>()->VirtualEnvironmentPath.Path,
#if PLATFORM_WINDOWS
			TEXT("Scripts"), TEXT("pythonw.exe")
#else
			TEXT("bin"), TEXT("python3")
#endif
		);
	}

	/** Normalized absolute path of an executable as process enumeration reports it (symlinks resolved outside Windows). */
	FString GetComparableExecutablePath(const FString& Path)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Path);
#if !PLATFORM_WINDOWS
		std::error_code ErrorCode;
		const std::filesystem::path Canonical = std::filesystem::canonical(std::filesystem::path(TCHAR_TO_UTF8(*Result)), ErrorCode);
		if (!ErrorCode)
		{
			Result = UTF8_TO_TCHAR(Canonical.string().c_str());
		}
#endif
		FPaths::NormalizeFilename(Result);
		return Result;
	}
}

void USwitchboardEditorSubsystem::LaunchSwitchboard(const FString& Arguments)
{
	using namespace UE::Switchboard::Private;

	if (!EnsureSwitchboardInstalled())
	{
		return;
	}

	if (!FSwitchboardEditorModule::Get().LaunchSwitchboard(Arguments))
	{
		RaiseError(FString::Printf(TEXT("Switchboard failed to start (%s); see the log for details."), *FSwitchboardEditorModule::GetSbExePath()));
	}
}

void USwitchboardEditorSubsystem::LaunchSwitchboardListener()
{
	using namespace UE::Switchboard::Private;

	const FString ListenerPath = GetDefault<USwitchboardEditorSettings>()->GetListenerPlatformPath();
	if (!FPaths::FileExists(ListenerPath))
	{
		RaiseError(FString::Printf(TEXT("SwitchboardListener isn't compiled (%s doesn't exist); build the SwitchboardListener program (Development), e.g. from the Switchboard toolbar's \"Launch Switchboard Listener\"."), *ListenerPath));
		return;
	}

	if (!FSwitchboardEditorModule::Get().LaunchListener())
	{
		RaiseError(FString::Printf(TEXT("SwitchboardListener failed to start (%s); see the log for details."), *ListenerPath));
	}
}

bool USwitchboardEditorSubsystem::IsSwitchboardRunning()
{
	using namespace UE::Switchboard::Private;

	const FString InterpreterPath = GetComparableExecutablePath(GetSwitchboardInterpreterPath());

	FPlatformProcess::FProcEnumerator ProcessEnumerator;
	while (ProcessEnumerator.MoveNext())
	{
		const FString ProcessPath = ProcessEnumerator.GetCurrent().GetFullPath();
		if (!ProcessPath.IsEmpty() && GetComparableExecutablePath(ProcessPath).Equals(InterpreterPath, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}

	return false;
}

bool USwitchboardEditorSubsystem::IsSwitchboardListenerRunning()
{
	return FPlatformProcess::IsApplicationRunning(*FPaths::GetBaseFilename(GetDefault<USwitchboardEditorSettings>()->GetListenerPlatformPath()));
}

void USwitchboardEditorSubsystem::CreateSwitchboardConfig(const FSwitchboardNewConfigUserOptions& Options)
{
	using namespace UE::Switchboard::Private;

	if (Options.NumEditorDevices < 0)
	{
		RaiseError(FString::Printf(TEXT("NumEditorDevices must be 0 or more (got %d)."), Options.NumEditorDevices));
		return;
	}

	if (!Options.DCRA.DCRA.IsNull())
	{
		const AActor* StageActor = Options.DCRA.DCRA.Get();
		const UClass* RootActorClass = FSwitchboardEditorModule::GetDisplayClusterRootActorClass();
		if (StageActor == nullptr || RootActorClass == nullptr || !StageActor->IsA(RootActorClass))
		{
			RaiseError(FString::Printf(TEXT("'%s' isn't a DisplayClusterRootActor in a loaded level."), *Options.DCRA.DCRA.ToString()));
			return;
		}

		// Switchboard reads the stage's config asset from disk
		const FString AssetPackageName = StageActor->GetClass()->GetPackage()->GetName();
		if (!FPackageName::DoesPackageExist(AssetPackageName))
		{
			RaiseError(FString::Printf(TEXT("The nDisplay config asset '%s' of '%s' isn't saved; save it first."), *AssetPackageName, *StageActor->GetActorNameOrLabel()));
			return;
		}
	}

	if (!EnsureSwitchboardInstalled())
	{
		return;
	}

	if (!FSwitchboardEditorModule::Get().CreateNewConfig(Options))
	{
		RaiseError(TEXT("Switchboard failed to start with the new config script; see the log for details."));
	}
}

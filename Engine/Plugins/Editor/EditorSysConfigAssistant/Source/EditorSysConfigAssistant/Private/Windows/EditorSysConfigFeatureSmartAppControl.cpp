// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorSysConfigFeatureSmartAppControl.h"

#include "Async/Async.h"
#include "Editor/EditorEngine.h"
#include "EditorSysConfigAssistantSubsystem.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Internationalization.h"

#if PLATFORM_WINDOWS

#include "Microsoft/MinimalWindowsApi.h"
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <winreg.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

extern UNREALED_API UEditorEngine* GEditor;

FText FEditorSysConfigFeatureSmartAppControl::GetDisplayName() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlAssistantName", "Smart App Control");
}

FText FEditorSysConfigFeatureSmartAppControl::GetDisplayDescription() const
{
	// Description embeds a rich-text hyperlink consumed by SRichTextBlock in the issue list row.
	return NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlAssistantDescription",
		"Smart App Control is enabled on your system. It performs a Microsoft cloud reputation check on every DLL the "
		"editor loads, which can significantly slow editor startup and module loading throughout a session. It is "
		"recommended that you turn Smart App Control off via Windows Security. Note that once disabled, Smart App "
		"Control cannot be turned back on without reinstalling Windows.\n\n"
		"Press the Apply button to open Windows Settings and then search for 'Smart App Control' to adjust your configuration.\n"
		"<a id=\"browser\" href=\"https://learn.microsoft.com/en-us/windows/apps/develop/smart-app-control/overview\">Learn more about Smart App Control</>");
}

FGuid FEditorSysConfigFeatureSmartAppControl::GetVersion() const
{
	static FGuid VersionGuid(0x7c3d9b2a, 0x4f8e4a1b, 0x9d6c2e58, 0xa1b3c4d5);
	return VersionGuid;
}

EEditorSysConfigFeatureRemediationFlags FEditorSysConfigFeatureSmartAppControl::GetRemediationFlags() const
{
	// ApplySysConfigChanges opens the Windows Settings deep-link directly via LaunchURL and thus RequiresElevation is intentionally NOT set.
	// RequiresManualResolution: the user has to toggle Smart App Control off inside Windows Security; we cannot verify that from the editor,
	// so the issue must remain in the list until the user explicitly ignores it.
	return EEditorSysConfigFeatureRemediationFlags::HasAutomatedRemediation
		| EEditorSysConfigFeatureRemediationFlags::RequiresManualResolution;
}

void FEditorSysConfigFeatureSmartAppControl::StartSystemCheck()
{
	Async(EAsyncExecution::TaskGraph, [this]()
		{
			UEditorSysConfigAssistantSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorSysConfigAssistantSubsystem>();
			if (!Subsystem)
			{
				return;
			}

			FString PolicyStateString;
			if (!FWindowsPlatformMisc::QueryRegKey(HKEY_LOCAL_MACHINE, TEXT("SYSTEM\\CurrentControlSet\\Control\\CI\\Policy"), TEXT("VerifiedAndReputablePolicyState"), PolicyStateString))
			{
				// Smart App Control is unavailable on this OS (pre-Win11 22H2 or unsupported hardware). Silent no-op per design.
				return;
			}

			uint32 PolicyState = 0;
			LexFromString(PolicyState, *PolicyStateString);
			// 0 = Off, 1 = Enforced, 2 = Evaluation. 
			// Both 1 and 2 perform expensive per-DLL reputation checks, so treat both as an issue.
			if (PolicyState != 1 && PolicyState != 2)
			{
				return;
			}

			FEditorSysConfigIssue NewIssue;
			NewIssue.Feature = this;
			NewIssue.Severity = EEditorSysConfigIssueSeverity::High;
			Subsystem->AddIssue(NewIssue);
		});
}

void FEditorSysConfigFeatureSmartAppControl::ApplySysConfigChanges(TArray<FString>& OutElevatedCommands)
{
	// Smart App Control is bound to Secure Boot/TPM at boot time and cannot be reliably disabled by writing to the registry.
	// The only supported path is for the user to toggle it off in Windows Security, so we deep-link there.
	// As far as I can tell there is no nice way to link the user directly to the setting's window for Smart App Control directly.
	FPlatformProcess::LaunchURL(TEXT("ms-settings:windowssecurity"), nullptr, nullptr);
}

#endif // PLATFORM_WINDOWS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigFeatureSmartAppControl.h"

#include "Async/Async.h"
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

FText FEditorSysConfigFeatureSmartAppControl::GetDisplayName() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlAssistantName", "Smart App Control");
}

FText FEditorSysConfigFeatureSmartAppControl::GetDisplayDescription() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlAssistantDescription",
		"Smart App Control performs a Microsoft cloud reputation check on every DLL the editor loads, which can "
		"significantly slow editor startup and module loading throughout a session. Once disabled, it cannot be "
		"turned back on without reinstalling Windows. "
		"<a id=\"browser\" href=\"https://learn.microsoft.com/en-us/windows/apps/develop/smart-app-control/overview\">Learn more</>");
}

FGuid FEditorSysConfigFeatureSmartAppControl::GetVersion() const
{
	static constexpr FGuid VersionGuid(0x7c3d9b2a, 0x4f8e4a1b, 0x9d6c2e58, 0xa1b3c4d5);
	return VersionGuid;
}

EEditorSysConfigFeatureRemediationFlags FEditorSysConfigFeatureSmartAppControl::GetRemediationFlags() const
{
	// ApplySysConfigChanges opens the Windows Settings deep-link directly via LaunchURL and thus RequiresElevation is intentionally NOT set.
	// RequiresManualResolution: the user has to toggle Smart App Control off inside Windows Security. We cannot
	// verify that from the editor, so the check is not re-run and the feature keeps its status until fixed or ignored.
	return EEditorSysConfigFeatureRemediationFlags::HasAutomatedRemediation
		| EEditorSysConfigFeatureRemediationFlags::RequiresManualResolution;
}

void FEditorSysConfigFeatureSmartAppControl::PerformSystemCheck()
{
	CheckStatus = EEditorSysConfigStatus::Pending;
	BroadcastOnChanged();

	const FGuid Version = GetVersion();
	Async(EAsyncExecution::TaskGraph, [Version]()
	{
		// VerifiedAndReputablePolicyState is 0 = Off, 1 = Enforced, 2 = Evaluation. A failed
		// read means Smart App Control is unavailable on this OS, which we treat the same as Off.
		FString PolicyStateString;
		const bool bAvailable = FWindowsPlatformMisc::QueryRegKey(HKEY_LOCAL_MACHINE, TEXT("SYSTEM\\CurrentControlSet\\Control\\CI\\Policy"), TEXT("VerifiedAndReputablePolicyState"), PolicyStateString);

		uint32 PolicyState = 0;
		if (bAvailable)
		{
			LexFromString(PolicyState, *PolicyStateString);
		}

		Async(EAsyncExecution::TaskGraphMainTick, [Version, bAvailable, PolicyState]()
		{
			// Resolve the feature by version rather than capturing this, so a feature unregistered while the
			// check ran is dropped instead of written through a stale pointer.
			IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version);
			if (!Feature)
			{
				return;
			}
			FEditorSysConfigFeatureSmartAppControl& Self = *static_cast<FEditorSysConfigFeatureSmartAppControl*>(Feature);

			// Both Enforced and Evaluation run expensive per-DLL reputation checks, so treat both as a failure.
			if (bAvailable && (PolicyState == 1 || PolicyState == 2))
			{
				Self.CheckStatus = EEditorSysConfigStatus::Fail;
				Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlValueEnabled", "Enabled");
				Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlStatusFail",
					"Smart App Control is enabled and is slowing module loading. Press Apply to open Windows Security, then turn Smart App Control off.");
			}
			else
			{
				Self.CheckStatus = EEditorSysConfigStatus::Pass;
				if (bAvailable)
				{
					Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlValueDisabled", "Disabled");
					Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlStatusPass", "Smart App Control is turned off.");
				}
				else
				{
					Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlValueUnavailable", "Not applicable");
					Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "SmartAppControlStatusUnavailable", "Smart App Control is not available on this system.");
				}
			}

			Self.BroadcastOnChanged();
		});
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

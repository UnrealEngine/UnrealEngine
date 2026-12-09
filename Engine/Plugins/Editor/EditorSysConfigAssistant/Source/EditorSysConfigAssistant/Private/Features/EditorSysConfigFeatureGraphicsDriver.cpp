// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigFeatureGraphicsDriver.h"

#include "Async/Async.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "RHI.h"
#include "RHIGPUDriverCheckResult.h"
#include "RHIGlobals.h"

#define LOCTEXT_NAMESPACE "EditorSysConfigFeatureGraphicsDriver"

namespace UE::EditorSysConfigAssistant::Private
{
	static IConsoleVariable* GetWarnOfBadDriversCVar()
	{
		static IConsoleVariable* CachedCVar = nullptr;
		if (!CachedCVar)
		{
			// A failed lookup is not cached, because it may not have been loaded yet.
			CachedCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.WarnOfBadDrivers"));
		}
		return CachedCVar;
	}
}

FEditorSysConfigFeatureGraphicsDriver::~FEditorSysConfigFeatureGraphicsDriver()
{
	if (WarnOfBadDriversChangedHandle.IsValid())
	{
		if (IConsoleVariable* CVar = UE::EditorSysConfigAssistant::Private::GetWarnOfBadDriversCVar())
		{
			CVar->OnChangedDelegate().Remove(WarnOfBadDriversChangedHandle);
		}
	}
}

FText FEditorSysConfigFeatureGraphicsDriver::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Graphics Driver");
}

FText FEditorSysConfigFeatureGraphicsDriver::GetDisplayDescription() const
{
	return LOCTEXT("DisplayDescription",
		"The driver for the GPU the editor is running on. Drivers on the engine's known-bad list can cause crashes, "
		"missing features, and poor performance.\n"
		"Add r.WarnOfBadDrivers=0 under the [ConsoleVariables] section of your Editor.ini, or under the [Startup] of "
		"ConsoleVariables.ini to silence both this card and the driver warning the engine shows at startup.");
}

FGuid FEditorSysConfigFeatureGraphicsDriver::GetVersion() const
{
	static constexpr FGuid VersionGuid(0x9f2e6b14, 0x3a7d4c88, 0xb5e19d20, 0x6c8f0a37);
	return VersionGuid;
}

EEditorSysConfigFeatureRemediationFlags FEditorSysConfigFeatureGraphicsDriver::GetRemediationFlags() const
{
	// ApplySysConfigChanges only opens a page via LaunchURL, so RequiresElevation is not set.
	// RequiresManualResolution: a driver is installed outside the editor, so the result cannot be verified here.
	return EEditorSysConfigFeatureRemediationFlags::HasAutomatedRemediation
		| EEditorSysConfigFeatureRemediationFlags::RequiresManualResolution;
}

bool FEditorSysConfigFeatureGraphicsDriver::IsCurrentStatusFixable() const
{
#if PLATFORM_MAC
	return FEditorSysConfigFeatureBase::IsCurrentStatusFixable();
#else
	// Apply opens the vendor's download page, so there is nothing for it to do for a vendor with no known page.
	return FEditorSysConfigFeatureBase::IsCurrentStatusFixable() && !DriverDownloadUrl.IsEmpty();
#endif
}

bool FEditorSysConfigFeatureGraphicsDriver::IsFeatureIgnored() const
{
	// Even though the feature does not support ignoring, it will be considered ignored if r.WarnOfBadDrivers (which is
	// the engine's opt-out for the startup driver warning) is off to silence the feature if the startup warning was
	const IConsoleVariable* CVar = UE::EditorSysConfigAssistant::Private::GetWarnOfBadDriversCVar();
	return CVar && CVar->GetInt() == 0;
}

void FEditorSysConfigFeatureGraphicsDriver::PerformSystemCheck()
{
	CheckStatus = EEditorSysConfigStatus::Pending;
	BroadcastOnChanged();

	// RunCheck only reads RHI globals set at init, so it stays on the game thread. It runs on the next game tick
	// so the card shows Pending until the result is ready.
	const FGuid Version = GetVersion();
	Async(EAsyncExecution::TaskGraphMainTick, [Version]()
	{
		if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version))
		{
			static_cast<FEditorSysConfigFeatureGraphicsDriver*>(Feature)->RunCheck();
		}
	});
}

void FEditorSysConfigFeatureGraphicsDriver::RunCheck()
{
	SubscribeToWarnOfBadDrivers();

	// Use the same query as the engine startup check.
	const FRHIGPUDriverCheckResult DriverCheck = RHIDetectBadDrivers();
	DriverDownloadUrl = DriverCheck.DriverDownloadUrl;

	FText Detail;

	switch (DriverCheck.Result)
	{
	case ERHIGPUDriverCheckResult::KnownIssues:
	{
		CheckStatus = EEditorSysConfigStatus::Fail;
		DisplayValue = LOCTEXT("ValueKnownIssues", "This driver has known issues");

#if PLATFORM_MAC
		Detail = LOCTEXT("RemedyMac", "On macOS the graphics driver is part of the operating system. Press Apply to open Software Update and install the latest macOS.");
#else
		if (DriverDownloadUrl.IsEmpty())
		{
			Detail = LOCTEXT("RemedyNoPage", "Install a newer driver from your GPU vendor.");
		}
		else if (!DriverCheck.bDriverIsUpdatable)
		{
			Detail = LOCTEXT("RemedyNotListed", "No newer driver is listed for this GPU. Press Apply to open the vendor download page and check for one.");
		}
		else if (!DriverCheck.SuggestedDriverVersion.IsEmpty())
		{
			// When the newest driver is flagged too, "or later" would point back at a bad driver, so this omits it.
			Detail = FText::Format(
				DriverCheck.bLatestDriverIsDenylisted
					? LOCTEXT("RemedyExactVersion", "Press Apply to open the vendor download page and install version {0}.")
					: LOCTEXT("RemedySuggested", "Press Apply to open the vendor download page and install version {0} or later."),
				FText::FromString(DriverCheck.SuggestedDriverVersion));
		}
		else if (DriverCheck.bLatestDriverIsDenylisted)
		{
			Detail = LOCTEXT("RemedyNoTarget", "No newer driver is currently recommended. Press Apply to open the vendor download page.");
		}
		else
		{
			Detail = LOCTEXT("RemedyLatest", "Press Apply to open the vendor download page and install the latest driver.");
		}
#endif
		break;
	}

	case ERHIGPUDriverCheckResult::NotApplicable:
		// Not covering this GPU is not a fault
		CheckStatus = EEditorSysConfigStatus::Info;
		DisplayValue = LOCTEXT("ValueCannotVerify", "Cannot be verified");
		Detail = LOCTEXT("DetailNotApplicable", "This GPU is from an older hardware generation that the editor's driver check does not cover, so its driver cannot be verified.");
		break;

	case ERHIGPUDriverCheckResult::NoKnownIssues:
		CheckStatus = EEditorSysConfigStatus::Pass;
		DisplayValue = LOCTEXT("ValueNoKnownIssues", "No known issues with this driver");
		break;

	case ERHIGPUDriverCheckResult::Unknown:
	default:
	{
		// RHIDetectBadDrivers returns Unknown both when there is no GPU vendor and when the driver details could not
		// be read, so the vendor id tells the two apart.
		const uint32 VendorId = GRHIVendorId;
		// Info, not Warning: an unreadable driver is worth reporting on the card, but the driver itself may be fine
		CheckStatus = EEditorSysConfigStatus::Info;
		if (VendorId == 0)
		{
			DisplayValue = LOCTEXT("ValueUnknown", "Unknown");
			Detail = LOCTEXT("DetailUnknown", "Graphics driver information is unavailable.");
		}
		else
		{
			DisplayValue = LOCTEXT("ValueNotChecked", "Not checked");
			Detail = LOCTEXT("DetailNotChecked", "The editor could not read this GPU's driver details, so the driver cannot be checked. Reinstall the GPU driver and restart the editor to try again.");
		}
		break;
	}
	}

	// GRHIAdapterName is the adapter the RHI renders with, which on a multi-GPU machine is the only one the driver check covered.
	const FString& AdapterName = GRHIAdapterName;
	FText Context;
	if (!AdapterName.IsEmpty())
	{
		const FString& UserDriverVersion = GRHIAdapterUserDriverVersion;
		const bool bHasVersion = !UserDriverVersion.IsEmpty() && UserDriverVersion != TEXT("Unknown");
		Context = bHasVersion
			? FText::Format(LOCTEXT("ContextGPUAndDriver", "GPU: {0}, driver {1}."), FText::FromString(AdapterName), FText::FromString(UserDriverVersion))
			: FText::Format(LOCTEXT("ContextGPU", "GPU: {0}."), FText::FromString(AdapterName));
	}

	if (!Context.IsEmpty() && !Detail.IsEmpty())
	{
		StatusDescription = FText::Format(LOCTEXT("StatusContextAndDetail", "{0}\n{1}"), Context, Detail);
	}
	else if (!Context.IsEmpty())
	{
		StatusDescription = Context;
	}
	else
	{
		StatusDescription = Detail;
	}

	BroadcastOnChanged();
}

void FEditorSysConfigFeatureGraphicsDriver::ApplySysConfigChanges(TArray<FString>& OutElevatedCommands)
{
#if PLATFORM_MAC
	// The graphics driver ships inside macOS, so open Software Update rather than a vendor page. The pane identifier
	// changed when System Preferences became System Settings in Ventura, so pick the one the running macOS understands.
	const TCHAR* SoftwareUpdateURL = FPlatformMisc::MacOSXVersionCompare(13, 0, 0) >= 0
		? TEXT("x-apple.systempreferences:com.apple.Software-Update-Settings.extension")
		: TEXT("x-apple.systempreferences:com.apple.preferences.softwareupdate");
	FPlatformProcess::LaunchURL(SoftwareUpdateURL, nullptr, nullptr);
#else
	// Drivers are installed outside the editor, so send the user to the vendor's download page rather than run a command.
	if (!DriverDownloadUrl.IsEmpty())
	{
		FPlatformProcess::LaunchURL(*DriverDownloadUrl.ToString(), nullptr, nullptr);
	}
#endif
}

void FEditorSysConfigFeatureGraphicsDriver::SubscribeToWarnOfBadDrivers()
{
	if (WarnOfBadDriversChangedHandle.IsValid())
	{
		return;
	}

	// Subscribed from RunCheck rather than construction, because the RHI registers the cvar after this module loads.
	if (IConsoleVariable* CVar = UE::EditorSysConfigAssistant::Private::GetWarnOfBadDriversCVar())
	{
		WarnOfBadDriversChangedHandle = CVar->OnChangedDelegate().AddRaw(this, &FEditorSysConfigFeatureGraphicsDriver::HandleWarnOfBadDriversChanged);
	}
}

void FEditorSysConfigFeatureGraphicsDriver::HandleWarnOfBadDriversChanged(IConsoleVariable* CVar)
{
	if (IsInGameThread())
	{
		BroadcastOnChanged();
		return;
	}

	// A console variable can be set from any thread, and BroadcastOnChanged is game-thread only. The hop resolves the
	// feature again rather than capturing this, so it does nothing if the feature unregisters first.
	const FGuid Version = GetVersion();
	Async(EAsyncExecution::TaskGraphMainTick, [Version]()
	{
		if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version))
		{
			static_cast<FEditorSysConfigFeatureGraphicsDriver*>(Feature)->BroadcastOnChanged();
		}
	});
}

#undef LOCTEXT_NAMESPACE

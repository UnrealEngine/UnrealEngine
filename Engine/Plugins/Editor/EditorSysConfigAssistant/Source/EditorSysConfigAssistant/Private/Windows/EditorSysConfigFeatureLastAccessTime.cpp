// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigFeatureLastAccessTime.h"

#include "Async/Async.h"
#include "Internationalization/Internationalization.h"

#if PLATFORM_WINDOWS

#include "Microsoft/MinimalWindowsApi.h"
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <winreg.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

FText FEditorSysConfigFeatureLastAccessTime::GetDisplayName() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "LastAccessTimeAssistantName", "Last Access Time Tracking");
}

FText FEditorSysConfigFeatureLastAccessTime::GetDisplayDescription() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "LastAccessTimeAssistantDescription",
		"Windows can record the time each file was last read. When this is enabled, it adds overhead to asset registry scans and other operations.\n"
		"It is recommended that you disable last access time tracking machine-wide. Previous versions of Windows have had this disabled by default.");
}

FGuid FEditorSysConfigFeatureLastAccessTime::GetVersion() const
{
	static constexpr FGuid VersionGuid(0xe1f5a6ac, 0x86b24293, 0x8413c9af, 0xdbf49c89);
	return VersionGuid;
}

EEditorSysConfigFeatureRemediationFlags FEditorSysConfigFeatureLastAccessTime::GetRemediationFlags() const
{
	return EEditorSysConfigFeatureRemediationFlags::HasAutomatedRemediation |
		EEditorSysConfigFeatureRemediationFlags::RequiresElevation;
}

void FEditorSysConfigFeatureLastAccessTime::PerformSystemCheck()
{
	CheckStatus = EEditorSysConfigStatus::Pending;
	BroadcastOnChanged();

	const FGuid Version = GetVersion();
	Async(EAsyncExecution::TaskGraph, [Version]()
	{
		bool bLastAccessDisabled = false;
		FString LastAccessUpdateValueString;
		if (FWindowsPlatformMisc::QueryRegKey(HKEY_LOCAL_MACHINE, TEXT("SYSTEM\\CurrentControlSet\\Control\\FileSystem"), TEXT("NtfsDisableLastAccessUpdate"), LastAccessUpdateValueString))
		{
			uint32 KeyValue = 0;
			LexFromString(KeyValue, *LastAccessUpdateValueString);
			// Lowest bit being set means last access time updates are disabled.
			bLastAccessDisabled = (KeyValue & 1) != 0;
		}

		Async(EAsyncExecution::TaskGraphMainTick, [Version, bLastAccessDisabled]()
		{
			// Resolve the feature by version rather than capturing this, so a feature unregistered while the
			// check ran is dropped instead of written through a stale pointer.
			IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version);
			if (!Feature)
			{
				return;
			}
			FEditorSysConfigFeatureLastAccessTime& Self = *static_cast<FEditorSysConfigFeatureLastAccessTime*>(Feature);

			if (bLastAccessDisabled)
			{
				Self.CheckStatus = EEditorSysConfigStatus::Pass;
				Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "LastAccessTimeValueDisabled", "Disabled");
				Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "LastAccessTimeStatusPass", "Last access time tracking is already disabled.");
			}
			else
			{
				Self.CheckStatus = EEditorSysConfigStatus::Fail;
				Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "LastAccessTimeValueEnabled", "Enabled");
				Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "LastAccessTimeStatusFail", "Last access time tracking is enabled and is slowing asset scans.");
			}

			Self.BroadcastOnChanged();
		});
	});
}

void FEditorSysConfigFeatureLastAccessTime::ApplySysConfigChanges(TArray<FString>& OutElevatedCommands)
{
	OutElevatedCommands.Add(TEXT("fsutil behavior set disableLastAccess 1"));
}
#endif // PLATFORM_WINDOWS

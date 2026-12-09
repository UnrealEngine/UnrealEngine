// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigFeatureUSNJournal.h"

#include "Async/Async.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Internationalization/Internationalization.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS

#include "Microsoft/MinimalWindowsApi.h"
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <winreg.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

const uint64 RecommendedJournalSizeBytes = 1 * 1024 * 1024 * 1024; /*1GiB*/
FText FEditorSysConfigFeatureUSNJournal::GetDisplayName() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "USNJournalAssistantName", "USN Journal Configuration");
}

FText FEditorSysConfigFeatureUSNJournal::GetDisplayDescription() const
{
	return NSLOCTEXT("EditorSysConfigAssistant", "USNJournalAssistantDescription",
		"The Update Sequence Number (USN) journal lets the editor detect file changes without rescanning. A small or missing journal on your project drive slows asset discovery and editor startup time.\n"
		"It is recommended that you create a 1 GiB USN journal on each drive you plan to store project files on.");
}

FGuid FEditorSysConfigFeatureUSNJournal::GetVersion() const
{
	static constexpr FGuid VersionGuid(0x52a34c4c, 0x93bb42c6, 0x96b5b787, 0x69b42f1c);

	return VersionGuid;
}

EEditorSysConfigFeatureRemediationFlags FEditorSysConfigFeatureUSNJournal::GetRemediationFlags() const
{
	return EEditorSysConfigFeatureRemediationFlags::HasAutomatedRemediation |
		EEditorSysConfigFeatureRemediationFlags::RequiresElevation;
}

void FEditorSysConfigFeatureUSNJournal::PerformSystemCheck()
{
	CheckStatus = EEditorSysConfigStatus::Pending;
	BroadcastOnChanged();

	const FGuid Version = GetVersion();
	Async(EAsyncExecution::TaskGraph, [Version]()
	{
		FString ProjectDir = FPaths::ProjectDir();
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		FString LocalVolumeName = PlatformFile.FileJournalGetVolumeName(ProjectDir);

		// The journal can only be sized on a root drive, not a network path such as //mount/.
		const bool bVolumeIsRootDrive = LocalVolumeName.Len() >= 2 && LocalVolumeName.EndsWith(TEXT(":"));
		// Zero means the journal is missing or could not be read; otherwise it is the current maximum size.
		const uint64 JournalMaximumSize = bVolumeIsRootDrive ? PlatformFile.FileJournalGetMaximumSize(*LocalVolumeName) : 0;
		const bool bJournalConfigured = JournalMaximumSize >= RecommendedJournalSizeBytes;

		Async(EAsyncExecution::TaskGraphMainTick, [Version, LocalVolumeName, bVolumeIsRootDrive, bJournalConfigured, JournalMaximumSize]()
		{
			// Resolve the feature by version rather than capturing this, so a feature unregistered while the
			// check ran is dropped instead of written through a stale pointer.
			IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version);
			if (!Feature)
			{
				return;
			}
			FEditorSysConfigFeatureUSNJournal& Self = *static_cast<FEditorSysConfigFeatureUSNJournal*>(Feature);

			Self.VolumeName = LocalVolumeName;

			if (!bVolumeIsRootDrive)
			{
				Self.CheckStatus = EEditorSysConfigStatus::Pass;
				Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "USNJournalValueNotApplicable", "Not applicable");
				Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "USNJournalStatusNotApplicable", "The project drive is not a local volume, so no USN journal is needed.");
			}
			else
			{
				FNumberFormattingOptions SizeFormat;
				SizeFormat.MaximumFractionalDigits = 1;
				const FText JournalSizeText = FText::AsMemory(JournalMaximumSize, &SizeFormat, nullptr, EMemoryUnitStandard::IEC);
				const FText RecommendedSizeText = FText::AsMemory(RecommendedJournalSizeBytes, &SizeFormat, nullptr, EMemoryUnitStandard::IEC);
				const FText SizeWithRecommendedText = FText::Format(NSLOCTEXT("EditorSysConfigAssistant", "USNJournalValueWithRecommended", "{0} ({1} recommended)"), JournalSizeText, RecommendedSizeText);

				if (bJournalConfigured)
				{
					Self.CheckStatus = EEditorSysConfigStatus::Pass;
					Self.DisplayValue = SizeWithRecommendedText;
					Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "USNJournalStatusPass", "The USN journal meets the recommended 1 GiB size.");
				}
				else
				{
					Self.CheckStatus = EEditorSysConfigStatus::Fail;
					if (JournalMaximumSize == 0)
					{
						Self.DisplayValue = NSLOCTEXT("EditorSysConfigAssistant", "USNJournalValueNoJournal", "No journal");
						Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "USNJournalStatusMissing", "The USN journal has not been created on this drive.");
					}
					else
					{
						Self.DisplayValue = SizeWithRecommendedText;
						Self.StatusDescription = NSLOCTEXT("EditorSysConfigAssistant", "USNJournalStatusTooSmall", "The USN journal is smaller than the recommended 1 GiB.");
					}
				}
			}

			Self.BroadcastOnChanged();
		});
	});
}

void FEditorSysConfigFeatureUSNJournal::ApplySysConfigChanges(TArray<FString>& OutElevatedCommands)
{
	OutElevatedCommands.Add(FString::Printf(TEXT("fsutil usn createjournal %s m=%" UINT64_FMT ""), *VolumeName, RecommendedJournalSizeBytes));
}
#endif // PLATFORM_WINDOWS

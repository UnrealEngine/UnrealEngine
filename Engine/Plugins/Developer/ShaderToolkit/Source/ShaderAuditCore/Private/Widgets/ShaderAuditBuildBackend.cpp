// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/ShaderAuditBuildBackend.h"

#include "Async/Async.h"
#include "DesktopPlatformModule.h"
#include "Dialog/SCustomDialog.h"
#include "HAL/PlatformMisc.h"
#include "IDesktopPlatform.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "NasSHKScanProgress.h"
#include "ShaderAuditProgress.h"
#include "ShaderAuditSession.h"
#include "Styling/CoreStyle.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/ShaderAuditNasBackend.h"
#include "Widgets/ShaderAuditZenBackend.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NasSHKBrowser"

namespace UE::ShaderAudit
{
	static FString GetCachePreferenceSection(FString& OutProjectPath)
	{
		OutProjectPath = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
		FPaths::NormalizeFilename(OutProjectPath);
		FPaths::CollapseRelativeDirectories(OutProjectPath);
		return FString::Printf(TEXT("Unreal Engine/Shader Audit/%08x"), FCrc::StrCrc32(*OutProjectPath));
	}

	TSharedRef<FShaderAuditBuildBackend> MakeBuildBackend(EShaderAuditBuildSource Source)
	{
		if (Source == EShaderAuditBuildSource::Zen)
		{
			return MakeShared<FShaderAuditZenBackend>();
		}
		return MakeShared<FShaderAuditNasBackend>();
	}

	void QueryBuildSourceAvailability(EShaderAuditBuildSource Source, TUniqueFunction<void(bool bAvailable)>&& OnDone)
	{
		if (Source == EShaderAuditBuildSource::Zen)
		{
			FShaderAuditZenBackend::QueryAvailability(MoveTemp(OnDone));
			return;
		}
		OnDone(true);
	}

	int32 FShaderAuditBuildBackend::NumDetachedCacheWrites = 0;

	FShaderAuditBuildBackend::FShaderAuditBuildBackend()
		: CacheDir(FNasSHKScanner::GetDefaultCacheDir())
		, BuildRoot(FNasSHKScanner::GetBuildRootFromConfig())
	{
		if (FPaths::IsProjectFilePathSet() && !FPaths::GetProjectFilePath().IsEmpty())
		{
			FString ProjectPath;
			const FString PreferenceSection = GetCachePreferenceSection(ProjectPath);
			FString StoredProjectPath;
			const bool bMatchingProject = FPlatformMisc::GetStoredValue(TEXT("Epic Games"), PreferenceSection, TEXT("ProjectPath"), StoredProjectPath)
				&& StoredProjectPath == ProjectPath;
			FString StoredCacheDir;
			if (bMatchingProject && FPlatformMisc::GetStoredValue(TEXT("Epic Games"), PreferenceSection, TEXT("CacheDir"), StoredCacheDir)
				&& !StoredCacheDir.IsEmpty())
			{
				CacheDir = FPaths::ConvertRelativePathToFull(StoredCacheDir);
				FPaths::NormalizeDirectoryName(CacheDir);
				FPaths::CollapseRelativeDirectories(CacheDir);
			}
			FString StoredIncludeBytecode;
			if (bMatchingProject && FPlatformMisc::GetStoredValue(TEXT("Epic Games"), PreferenceSection, TEXT("IncludeBytecode"), StoredIncludeBytecode))
			{
				bIncludeBytecode = StoredIncludeBytecode == TEXT("true");
			}
		}
	}

	// ------------------------------------------------------------------------
	// Local cache
	// ------------------------------------------------------------------------

	void FShaderAuditBuildBackend::ScanLocalCache()
	{
		check(IsInGameThread());
		bLocalScanInFlight = true;
		const uint32 Generation = ++LocalScanGeneration;
		BroadcastChanged();

		const TWeakPtr<FShaderAuditBuildBackend> WeakThis = AsShared();
		FNasSHKScanner::ScanAsync(FString(), CacheDir,
			[WeakThis, Generation](FNasScanResult Result)
			{
				const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin();
				if (This.IsValid() && This->LocalScanGeneration == Generation)
				{
					This->OnLocalScanComplete(MoveTemp(Result));
				}
			},
			nullptr, nullptr, nullptr);
	}

	void FShaderAuditBuildBackend::OnLocalScanComplete(FNasScanResult&& Result)
	{
		bLocalScanInFlight = false;
		MergeScanResult(Result);

		// Cached rows replace remote rows, so expanded groups may have new formats that still need bytecode.
		for (const FString& GroupKey : ExpandedGroups.Array())
		{
			StartBytecodeDiscovery(GroupKey);
		}
		BroadcastChanged();
	}

	void FShaderAuditBuildBackend::ResetLocalCache()
	{
		check(IsInGameThread());
		++LocalScanGeneration;
		FormatStates.Empty();
		bLocalScanInFlight = false;
	}

	void FShaderAuditBuildBackend::RefreshLocalCache(const FString& GroupKey)
	{
		check(IsInGameThread());
		// Keep the states of other rows so their in-flight Gather tasks keep their generation.
		for (auto GroupIt = Groups.CreateIterator(); GroupIt; ++GroupIt)
		{
			if (!GroupKey.IsEmpty() && GroupIt.Key() != GroupKey)
			{
				continue;
			}
			for (auto It = GroupIt.Value()->Formats.CreateIterator(); It; ++It)
			{
				if (FNasBuildGroup::IsFormatCached(It.Key()))
				{
					FormatStates.Remove(MakeFormatStateKey(GroupIt.Key(), It.Key()));
					It.RemoveCurrent();
				}
			}
			if (GroupIt.Value()->Formats.IsEmpty() && !ShouldKeepEmptyGroup(GroupIt.Key()))
			{
				ExpandedGroups.Remove(GroupIt.Key());
				GroupIt.RemoveCurrent();
			}
		}
		BroadcastChanged();
		ScanLocalCache();
	}

	bool FShaderAuditBuildBackend::TryMergeInventory(const FString& GroupKey, const FString& FormatKey, FSessionFileInventory&& Inventory, int32 Generation)
	{
		TSharedPtr<FNasBuildGroup>* GroupPtr = Groups.Find(GroupKey);
		if (!GroupPtr || !GroupPtr->IsValid())
		{
			return false;
		}

		FSessionFileInventory* Existing = (*GroupPtr)->Formats.Find(FormatKey);
		if (!Existing)
		{
			return false;
		}

		// Scanner data (generation 0) only replaces untouched rows. A Gather result must match its own pending
		// generation, so results from before a reset or a cache refresh can never restore or overwrite a row.
		const FString StateKey = MakeFormatStateKey(GroupKey, FormatKey);
		const int32 State = FormatStates.FindRef(StateKey);
		if (Generation == 0 ? State != 0 : State != -Generation)
		{
			return false;
		}

		*Existing = MoveTemp(Inventory);
		if (Generation > 0)
		{
			FormatStates.Add(StateKey, Generation);
		}
		return true;
	}

	void FShaderAuditBuildBackend::MergeScanResult(const FNasScanResult& Result)
	{
		for (const FNasBuildGroup& InGroup : Result.Groups)
		{
			const FString Key = InGroup.GetGroupKey();
			TSharedPtr<FNasBuildGroup>& ExistingPtr = Groups.FindOrAdd(Key);
			if (!ExistingPtr)
			{
				ExistingPtr = MakeShared<FNasBuildGroup>(InGroup);
				continue;
			}

			for (const TPair<FString, FSessionFileInventory>& Pair : InGroup.Formats)
			{
				if (!ExistingPtr->Formats.Contains(Pair.Key))
				{
					ExistingPtr->Formats.Add(Pair.Key, Pair.Value);
				}
				else
				{
					TryMergeInventory(Key, Pair.Key, FSessionFileInventory(Pair.Value), /*Generation=*/ 0);
				}
			}
		}
	}

	void FShaderAuditBuildBackend::AppendNasScanEntry(const FNasScanEntry& ScanEntry)
	{
		const FNasSHKEntry& Entry = ScanEntry.Entry;
		const FString GroupKey = FNasBuildGroup::MakeGroupKey(Entry.Branch, Entry.CL);
		const FString FormatKey = FNasBuildGroup::MakeFormatKey(Entry.TargetType, Entry.FormatName, false);
		if (FormatStates.FindRef(MakeFormatStateKey(GroupKey, FormatKey)) != 0)
		{
			return;
		}

		TSharedPtr<FNasBuildGroup>& Group = Groups.FindOrAdd(GroupKey);
		if (!Group.IsValid())
		{
			Group = MakeShared<FNasBuildGroup>();
			Group->Branch = Entry.Branch;
			Group->CL = Entry.CL;
		}

		FSessionFileInventory& Inventory = Group->Formats.FindOrAdd(FormatKey);
		if (Inventory.FileStats.Contains(Entry.FullPath))
		{
			return;
		}

		FFileStatData StatData = ScanEntry.StatData;
		StatData.FileSize = FMath::Max<int64>(0, StatData.FileSize);
		Inventory.FileStats.Add(Entry.FullPath, StatData);
		Inventory.SHKFiles.Add(Entry.FullPath);
		if (ScanEntry.StatData.FileSize > 0)
		{
			Inventory.SHKTotalBytes += ScanEntry.StatData.FileSize;
		}
	}

	void FShaderAuditBuildBackend::RemoveNasFormats()
	{
		for (auto GroupIt = Groups.CreateIterator(); GroupIt; ++GroupIt)
		{
			if (!GroupIt.Value().IsValid())
			{
				continue;
			}

			bool bRemovedFormat = false;
			for (auto FormatIt = GroupIt.Value()->Formats.CreateIterator(); FormatIt; ++FormatIt)
			{
				if (!FormatIt.Key().EndsWith(TEXT("|NAS")))
				{
					continue;
				}

				// Removing the state also drops the result of an in-flight Gather.
				FormatStates.Remove(MakeFormatStateKey(GroupIt.Key(), FormatIt.Key()));
				FormatIt.RemoveCurrent();
				bRemovedFormat = true;
			}

			if (bRemovedFormat && GroupIt.Value()->Formats.IsEmpty() && !ShouldKeepEmptyGroup(GroupIt.Key()))
			{
				GroupIt.RemoveCurrent();
			}
		}
	}

	void FShaderAuditBuildBackend::StartBytecodeDiscovery(const FString& GroupKey)
	{
		check(IsInGameThread());
		if (!ExpandedGroups.Contains(GroupKey))
		{
			return;
		}

		const TSharedPtr<FNasBuildGroup>* GroupPtr = Groups.Find(GroupKey);
		if (!GroupPtr || !GroupPtr->IsValid())
		{
			return;
		}

		const TWeakPtr<FShaderAuditBuildBackend> WeakThis = AsShared();
		bool bAnyStarted = false;
		// Gather hidden rows too: ResolveBestFormats compares the bytecode sizes of the cached and remote rows.
		for (const TPair<FString, FSessionFileInventory>& FormatPair : (*GroupPtr)->Formats)
		{
			const FString& FormatKey = FormatPair.Key;
			const FSessionFileInventory& Inventory = FormatPair.Value;
			if (Inventory.BytecodeTotalBytes >= 0 || Inventory.SHKFiles.IsEmpty() || IsFormatPending(GroupKey, FormatKey)
				|| (!FNasBuildGroup::IsFormatCached(FormatKey) && (BuildRoot.IsEmpty() || !AreRemoteRowsComplete())))
			{
				continue;
			}

			const int32 GatherGeneration = ++LastGatherGeneration;
			FormatStates.Add(MakeFormatStateKey(GroupKey, FormatKey), -GatherGeneration);
			bAnyStarted = true;

			// Pre-computed stats avoid re-statting files on the NAS.
			TSharedRef<TMap<FString, FFileStatData>> PrecomputedStats = MakeShared<TMap<FString, FFileStatData>>(Inventory.FileStats);
			Async(EAsyncExecution::TaskGraph, [SiblingPaths = Inventory.SHKFiles, PrecomputedStats, WeakThis, FormatKey, GroupKey, GatherGeneration]()
			{
				FSessionFileInventory Gathered = FSessionFileInventory::Gather(SiblingPaths, /*bShowProgress=*/ false, &PrecomputedStats.Get());
				Async(EAsyncExecution::TaskGraphMainThread, [WeakThis, FormatKey, GroupKey, GatherGeneration, Gathered = MoveTemp(Gathered)]() mutable
				{
					const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin();
					if (This.IsValid() && This->TryMergeInventory(GroupKey, FormatKey, MoveTemp(Gathered), GatherGeneration))
					{
						This->BroadcastChanged();
					}
				});
			});
		}

		if (bAnyStarted)
		{
			BroadcastChanged();
		}
	}

	bool FShaderAuditBuildBackend::IsFormatPending(const FString& GroupKey, const FString& FormatKey) const
	{
		const int32* State = FormatStates.Find(MakeFormatStateKey(GroupKey, FormatKey));
		return State && *State < 0;
	}

	bool FShaderAuditBuildBackend::IsGatherInFlight() const
	{
		for (const TPair<FString, int32>& Pair : FormatStates)
		{
			if (Pair.Value < 0)
			{
				return true;
			}
		}
		return false;
	}

	bool FShaderAuditBuildBackend::CanLoadFormat(const FString& GroupKey, const FString& FormatKey) const
	{
		return !bCacheOperationInProgress && !FScopedProgressTask::IsAnyActive() && !IsFormatPending(GroupKey, FormatKey)
			&& (FNasBuildGroup::IsFormatCached(FormatKey) || AreRemoteRowsComplete());
	}

	bool FShaderAuditBuildBackend::CanClearCache() const
	{
		return !bCacheOperationInProgress && !FScopedProgressTask::IsAnyActive() && !IsBusy() && NumDetachedCacheWrites == 0;
	}

	void FShaderAuditBuildBackend::Load(const FString& InGroupKey, const FString& InFormatKey)
	{
		// The keys may live in a row delegate that the modal load below can destroy.
		const FString GroupKey = InGroupKey;
		const FString FormatKey = InFormatKey;
		check(IsInGameThread());
		if (!CanLoadFormat(GroupKey, FormatKey))
		{
			return;
		}
		const TSharedRef<FShaderAuditBuildBackend> KeepAlive = AsShared();
		TGuardValue<bool> CacheOperationGuard(bCacheOperationInProgress, true);
		const TSharedPtr<FNasBuildGroup>* GroupPtr = Groups.Find(GroupKey);
		const FSessionFileInventory* Inventory = (GroupPtr && GroupPtr->IsValid()) ? (*GroupPtr)->Formats.Find(FormatKey) : nullptr;
		if (!Inventory || Inventory->SHKFiles.IsEmpty())
		{
			return;
		}

		// LoadFromInventory pumps Slate: the owner may release this backend and a refresh may replace the inventory.
		const FSessionFileInventory InventoryCopy = *Inventory;
		if (!FNasBuildGroup::IsFormatCached(FormatKey))
		{
			FSessionFileInventory RemoteInventory = InventoryCopy;
			bool bNeedsGather = RemoteInventory.CacheSubDir.IsEmpty() || RemoteInventory.BytecodeTotalBytes < 0;
			for (const FString& Path : RemoteInventory.SHKFiles)
			{
				bNeedsGather |= !RemoteInventory.FileStats.Contains(Path);
			}
			if (bNeedsGather)
			{
				const TMap<FString, FFileStatData> PrecomputedStats = RemoteInventory.FileStats;
				RemoteInventory = FSessionFileInventory::Gather(RemoteInventory.SHKFiles, false, &PrecomputedStats);
			}
			if (RemoteInventory.CacheSubDir.IsEmpty() || RemoteInventory.SessionName.IsEmpty()
				|| !FPaths::IsRelative(RemoteInventory.CacheSubDir) || RemoteInventory.CacheSubDir.Contains(TEXT(".."))
				|| RemoteInventory.CacheSubDir.Contains(TEXT("\\")))
			{
				UE_LOGF(LogTemp, Error, "Cannot cache remote shader format with an invalid cache layout.");
				CacheError = FString::Printf(TEXT("Cannot cache %s: invalid cache layout."), *FormatKey);
				RefreshLocalCache(GroupKey);
				return;
			}
			if (RemoteInventory.SHKFiles.IsEmpty())
			{
				CacheError = FString::Printf(TEXT("Cannot cache %s: its SHK files are missing or empty on the NAS."), *FormatKey);
				RefreshLocalCache(GroupKey);
				return;
			}

			const FString DestDir = FPaths::Combine(CacheDir, RemoteInventory.CacheSubDir);
			FSessionCacheOptions Options;
			Options.bIncludeSHK = true;
			Options.bIncludeBytecode = bIncludeBytecode && !RemoteInventory.BytecodeFiles.IsEmpty();
			if (CacheSessionFiles(RemoteInventory, DestDir, Options).SHKFiles.IsEmpty())
			{
				CacheError = FString::Printf(TEXT("Caching %s failed or was canceled. See the Output Log."), *FormatKey);
			}
			else
			{
				CacheError.Empty();
			}
			RefreshLocalCache(GroupKey);
			return;
		}

		TArray<TSharedPtr<FShaderAuditSession>> NewSessions = FShaderAuditSession::LoadFromInventory(InventoryCopy);
		FShaderAuditSession::GetSessions().Append(NewSessions);
		BroadcastSessionsLoaded();
	}

	bool FShaderAuditBuildBackend::ConfirmClear(const FText& Message) const
	{
		const TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(LOCTEXT("ClearCacheTitle", "Clear Cache"))
			.Content()
			[
				SNew(STextBlock)
				.Text(Message)
				.AutoWrapText(true)
			]
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("ClearBtn", "Clear")),
				SCustomDialog::FButton(LOCTEXT("CancelBtn2", "Cancel"))
			});
		return Dialog->ShowModal() == 0;
	}

	void FShaderAuditBuildBackend::ClearCache(const FString& InGroupKey, const FString& InFormatKey)
	{
		// The keys may live in a row delegate that the modal dialog below can destroy.
		const FString GroupKey = InGroupKey;
		const FString FormatKey = InFormatKey;
		check(IsInGameThread());
		if (!CanClearCache())
		{
			return;
		}
		// The confirmation dialog is modal and pumps Slate, so the owner may release this backend meanwhile.
		const TSharedRef<FShaderAuditBuildBackend> KeepAlive = AsShared();
		TGuardValue<bool> CacheOperationGuard(bCacheOperationInProgress, true);
		if (GroupKey.IsEmpty())
		{
			if (ConfirmClear(FText::Format(LOCTEXT("ClearAllMsg", "Delete all cached SHK files in:\n{0}"), FText::FromString(CacheDir))))
			{
				// CacheDir is user-chosen, so clear only the {Branch}-CL-{CL} folders of the cache layout.
				TArray<FString> BuildDirs;
				IFileManager::Get().IterateDirectory(*CacheDir, [&BuildDirs](const TCHAR* Path, bool bIsDirectory)
				{
					const FStringView CLMarker = TEXTVIEW("-CL-");
					const FString Name = FPaths::GetCleanFilename(Path);
					const int32 CLPos = Name.Find(CLMarker, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
					if (bIsDirectory && CLPos > 0 && FCString::Atoi(*Name.Mid(CLPos + CLMarker.Len())) != 0)
					{
						BuildDirs.Add(Path);
					}
					return true;
				});
				for (const FString& BuildDir : BuildDirs)
				{
					ClearCachedSessionDir(BuildDir);
				}
				RefreshLocalCache();
			}
			return;
		}

		const TSharedPtr<FNasBuildGroup>* GroupPtr = Groups.Find(GroupKey);
		if (!GroupPtr || !GroupPtr->IsValid())
		{
			return;
		}
		const FString Branch = (*GroupPtr)->Branch;
		const int32 Changelist = (*GroupPtr)->CL;
		const FString BuildDir = FPaths::Combine(CacheDir, FString::Printf(TEXT("%s-CL-%d"), *Branch, Changelist));

		FString DirToDelete = BuildDir;
		FText Message = FText::Format(LOCTEXT("ClearCLMsg", "Delete all cached files for CL {0}?"), FText::AsNumber(Changelist));
		if (!FormatKey.IsEmpty())
		{
			FString TargetType = FormatKey;
			int32 PipeIndex = INDEX_NONE;
			if (TargetType.FindChar(TEXT('|'), PipeIndex))
			{
				TargetType.LeftInline(PipeIndex);
			}
			if (TargetType.IsEmpty())
			{
				return;
			}
			DirToDelete = FPaths::Combine(BuildDir, TargetType);
			Message = FText::Format(LOCTEXT("ClearEntryMsg", "Delete cached files for CL {0} ({1})?"), FText::AsNumber(Changelist), FText::FromString(TargetType));
		}

		if (ConfirmClear(Message))
		{
			ClearCachedSessionDir(DirToDelete);
			RefreshLocalCache(GroupKey);
		}
	}

	bool FShaderAuditBuildBackend::IsCacheSettingsEditable() const
	{
		return !HasWorkInFlight() && !GetProgress().IsSet();
	}

	void FShaderAuditBuildBackend::SetCacheDir(const FString& InCacheDir)
	{
		if (!IsCacheSettingsEditable() || InCacheDir.TrimStartAndEnd().IsEmpty())
		{
			return;
		}
		FString CanonicalDir = FPaths::ConvertRelativePathToFull(InCacheDir.TrimStartAndEnd());
		FPaths::NormalizeDirectoryName(CanonicalDir);
		FPaths::CollapseRelativeDirectories(CanonicalDir);
		if (CanonicalDir.IsEmpty() || FPaths::IsRelative(CanonicalDir) || CacheDir.Equals(CanonicalDir, ESearchCase::IgnoreCase))
		{
			return;
		}
		CacheDir = MoveTemp(CanonicalDir);
		SaveCachePreferences();
		ResetLocalCache();
		RefreshLocalCache();
	}

	void FShaderAuditBuildBackend::SetIncludeBytecode(bool bInIncludeBytecode)
	{
		if (!IsCacheSettingsEditable() || bIncludeBytecode == bInIncludeBytecode)
		{
			return;
		}
		bIncludeBytecode = bInIncludeBytecode;
		SaveCachePreferences();
		BroadcastChanged();
	}

	void FShaderAuditBuildBackend::SaveCachePreferences() const
	{
		if (!FPaths::IsProjectFilePathSet() || FPaths::GetProjectFilePath().IsEmpty())
		{
			return;
		}
		FString ProjectPath;
		const FString PreferenceSection = GetCachePreferenceSection(ProjectPath);
		FPlatformMisc::SetStoredValue(TEXT("Epic Games"), PreferenceSection, TEXT("ProjectPath"), ProjectPath);
		FPlatformMisc::SetStoredValue(TEXT("Epic Games"), PreferenceSection, TEXT("CacheDir"), CacheDir);
		FPlatformMisc::SetStoredValue(TEXT("Epic Games"), PreferenceSection, TEXT("IncludeBytecode"), bIncludeBytecode ? TEXT("true") : TEXT("false"));
	}

	TSharedRef<SWidget> FShaderAuditBuildBackend::MakeLocalCacheSettingsRow()
	{
		const TWeakPtr<FShaderAuditBuildBackend> WeakThis = AsShared();
		TSharedPtr<SEditableTextBox> CacheDirBox;
		const TSharedRef<TWeakPtr<SEditableTextBox>> BoxRef = MakeShared<TWeakPtr<SEditableTextBox>>();
		const TSharedRef<SWidget> Settings = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("LocalCacheLabel", "Local cache:"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SAssignNew(CacheDirBox, SEditableTextBox)
					.Text(FText::FromString(CacheDir))
					.OnTextCommitted_Lambda([WeakThis, BoxRef](const FText& Text, ETextCommit::Type)
					{
						if (const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin())
						{
							This->SetCacheDir(Text.ToString());
							if (const TSharedPtr<SEditableTextBox> Box = BoxRef->Pin())
							{
								Box->SetText(FText::FromString(This->CacheDir));
							}
						}
					})
					.IsEnabled_Lambda([WeakThis]()
					{
						const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin();
						return This.IsValid() && This->IsCacheSettingsEditable();
					})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton)
					.Text(LOCTEXT("LocalCacheBrowse", "Browse..."))
					.IsEnabled_Lambda([WeakThis]()
					{
						const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin();
						return This.IsValid() && This->IsCacheSettingsEditable();
					})
					.OnClicked_Lambda([WeakThis, BoxRef]()
					{
						const TSharedPtr<SEditableTextBox> Box = BoxRef->Pin();
						IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
						if (DesktopPlatform && Box.IsValid())
						{
							FString SelectedDir;
							if (DesktopPlatform->OpenDirectoryDialog(nullptr, TEXT("Select shader cache directory"), Box->GetText().ToString(), SelectedDir))
							{
								if (const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin())
								{
									This->SetCacheDir(SelectedDir);
									Box->SetText(FText::FromString(This->CacheDir));
								}
							}
						}
						return FReply::Handled();
					})
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([WeakThis]()
				{
					const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin();
					return This.IsValid() && This->bIncludeBytecode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.IsEnabled_Lambda([WeakThis]()
				{
					const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin();
					return This.IsValid() && This->IsCacheSettingsEditable();
				})
				.OnCheckStateChanged_Lambda([WeakThis](ECheckBoxState State)
				{
					if (const TSharedPtr<FShaderAuditBuildBackend> This = WeakThis.Pin())
					{
						This->SetIncludeBytecode(State == ECheckBoxState::Checked);
					}
				})
				[
					SNew(STextBlock).Text(LOCTEXT("IncludeBytecodePreference", "Cache shader bytecode with remote SHKs"))
				]
			];
		*BoxRef = CacheDirBox;
		return Settings;
	}

	// ------------------------------------------------------------------------
	// Rows
	// ------------------------------------------------------------------------

	TArray<FString> FShaderAuditBuildBackend::GetBranchOptions() const
	{
		TSet<FString> Branches;
		for (const TPair<FString, TSharedPtr<FNasBuildGroup>>& Pair : Groups)
		{
			if (Pair.Value.IsValid())
			{
				Branches.Add(Pair.Value->Branch);
			}
		}
		TArray<FString> Sorted = Branches.Array();
		Sorted.Sort();
		return Sorted;
	}

	FShaderAuditRowLabel FShaderAuditBuildBackend::GetGroupBranchLabel(const FNasBuildGroup& Group) const
	{
		FShaderAuditRowLabel Label;
		Label.Text = FText::FromString(Group.Branch);
		return Label;
	}

	FShaderAuditRowLabel FShaderAuditBuildBackend::GetGroupFormatsLabel(const FNasBuildGroup& Group) const
	{
		FShaderAuditRowLabel Label;
		Label.Text = FText::Format(LOCTEXT("FormatCount", "   {0} format(s)"), FText::AsNumber(Group.GetNumFormats()));
		return Label;
	}

	FShaderAuditRowLabel FShaderAuditBuildBackend::GetGroupStatusLabel(const FNasBuildGroup& Group) const
	{
		// Match the rows: count the rows ResolveBestFormats shows, so a partial copy behind a remote row is not Cached.
		// Rows without SHKs are discovery placeholders.
		int32 NumFormats = 0;
		int32 NumCached = 0;
		for (const TPair<FString, FString>& BestPair : Group.ResolveBestFormats(bIncludeBytecode))
		{
			if (Group.Formats.FindChecked(BestPair.Value).SHKFiles.IsEmpty())
			{
				continue;
			}
			++NumFormats;
			NumCached += FNasBuildGroup::IsFormatCached(BestPair.Value) ? 1 : 0;
		}

		FShaderAuditRowLabel Label;
		if (NumCached > 0 && NumCached == NumFormats)
		{
			Label.Text = LOCTEXT("StatusCached", "Cached");
			Label.Color = FLinearColor::Green;
		}
		else if (Group.GetNumCachedFormats() > 0)
		{
			Label.Text = LOCTEXT("StatusPartial", "Partial");
			Label.Color = FLinearColor(0.8f, 0.7f, 0.2f);
		}
		else
		{
			Label.Text = GetSourceDisplayName();
		}
		return Label;
	}

	FShaderAuditRowLabel FShaderAuditBuildBackend::GetFormatStatusLabel(const FNasBuildGroup& Group, const FString& FormatKey) const
	{
		FShaderAuditRowLabel Label;
		if (FNasBuildGroup::IsFormatCached(FormatKey))
		{
			Label.Text = LOCTEXT("EntryCached", "Cached");
			Label.Color = FLinearColor::Green;
		}
		else
		{
			Label.Text = GetSourceDisplayName();
		}
		return Label;
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/ShaderAuditNasBackend.h"

#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "NasSHKScanProgress.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NasSHKBrowser"

namespace UE::ShaderAudit
{
	FShaderAuditNasBackend::FShaderAuditNasBackend()
		: NasDir(FNasSHKScanner::GetNasLocationFromConfig())
	{
	}

	FShaderAuditNasBackend::~FShaderAuditNasBackend()
	{
		StopNasScan();
	}

	FText FShaderAuditNasBackend::GetSourceDisplayName() const
	{
		return LOCTEXT("SourceNAS", "NAS");
	}

	void FShaderAuditNasBackend::Refresh()
	{
		check(IsInGameThread());
		const TSharedRef<FShaderAuditNasBackend> KeepAlive = StaticCastSharedRef<FShaderAuditNasBackend>(AsShared());
		StopNasScan();
		RemoveNasFormats();
		bScanCanceled = false;
		NasScanError.Empty();

		if (NasDir.IsEmpty())
		{
			bNasScanComplete = true;
		}
		else
		{
			bNasScanComplete = false;
			NasScanProgress = FNasSHKScanner::StartProgressScan(NasDir);
			const TSharedPtr<FNasScanProgress, ESPMode::ThreadSafe> ScanState = NasScanProgress;
			const TWeakPtr<FShaderAuditNasBackend> WeakThis = KeepAlive.ToWeakPtr();
			TArray<FNasScanEntry> Backlog;

			NasScanTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda([WeakThis, ScanState, Backlog = MoveTemp(Backlog), Cursor = 0, bWorkerDone = false, WorkerError = FString(),
					LastBroadcastSeconds = 0.0, bBroadcastPending = false](float) mutable
				{
					const TSharedPtr<FShaderAuditNasBackend> This = WeakThis.Pin();
					if (!This.IsValid() || This->NasScanProgress != ScanState)
					{
						return false;
					}

					const double StartSeconds = FPlatformTime::Seconds();
					int32 ProcessedCount = 0;
					while (ProcessedCount < 4096 && FPlatformTime::Seconds() - StartSeconds < 0.002)
					{
						if (Cursor >= Backlog.Num())
						{
							Backlog.Reset();
							Cursor = 0;
							ScanState->TakePending(Backlog, bWorkerDone, WorkerError);
						}

						if (Cursor >= Backlog.Num())
						{
							break;
						}

						This->AppendNasScanEntry(Backlog[Cursor]);
						++Cursor;
						++ProcessedCount;
					}

					if (bWorkerDone && Cursor >= Backlog.Num())
					{
						FTSTicker::GetCoreTicker().RemoveTicker(This->NasScanTickerHandle);
						This->NasScanTickerHandle.Reset();
						This->NasScanProgress.Reset();
						This->bNasScanComplete = true;
						This->bScanCanceled = false;
						This->NasScanError = MoveTemp(WorkerError);
						// Remote rows of expanded groups waited for their complete SHK list before gathering bytecode.
						for (const FString& GroupKey : This->GetExpandedGroups().Array())
						{
							This->StartBytecodeDiscovery(GroupKey);
						}
						This->BroadcastChanged();
						return false;
					}

					// Each broadcast rebuilds the panel rows, so batch the new entries.
					bBroadcastPending |= ProcessedCount > 0;
					const double NowSeconds = FPlatformTime::Seconds();
					if (bBroadcastPending && NowSeconds - LastBroadcastSeconds >= 0.5)
					{
						LastBroadcastSeconds = NowSeconds;
						bBroadcastPending = false;
						This->BroadcastChanged();
					}
					return true;
				}));
		}

		ScanLocalCache();
	}

	void FShaderAuditNasBackend::StopNasScan()
	{
		if (NasScanProgress)
		{
			NasScanProgress->Cancel();
			NasScanProgress.Reset();
		}
		if (NasScanTickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(NasScanTickerHandle);
			NasScanTickerHandle.Reset();
		}
	}

	void FShaderAuditNasBackend::Reset()
	{
		check(IsInGameThread());
		StopNasScan();
		ResetLocalCache();
		GetGroups().Empty();
		GetExpandedGroups().Empty();
		bNasScanComplete = true;
		bScanCanceled = false;
		NasScanError.Empty();
		CacheError.Empty();
		BroadcastChanged();
	}

	void FShaderAuditNasBackend::Cancel()
	{
		check(IsInGameThread());
		if (!IsBusy())
		{
			return;
		}
		StopNasScan();
		bNasScanComplete = true;
		bScanCanceled = true;
		BroadcastChanged();
	}

	bool FShaderAuditNasBackend::IsBusy() const
	{
		return !bNasScanComplete;
	}

	bool FShaderAuditNasBackend::AreRemoteRowsComplete() const
	{
		return bNasScanComplete && !bScanCanceled && NasScanError.IsEmpty();
	}

	FText FShaderAuditNasBackend::GetStatusText() const
	{
		int32 NumCached = 0;
		int32 NumRemote = 0;
		for (const TPair<FString, TSharedPtr<FNasBuildGroup>>& Pair : GetGroups())
		{
			if (!Pair.Value.IsValid())
			{
				continue;
			}
			if (Pair.Value->GetNumCachedFormats() > 0)
			{
				++NumCached;
			}
			else
			{
				++NumRemote;
			}
		}

		if (!CacheError.IsEmpty())
		{
			return FText::Format(LOCTEXT("StatusCacheFailed", "{0} cached, {1} remote ({2})"), FText::AsNumber(NumCached), FText::AsNumber(NumRemote), FText::FromString(CacheError));
		}
		if (!NasScanError.IsEmpty())
		{
			return FText::Format(LOCTEXT("StatusFailed", "{0} cached, {1} remote (NAS scan failed: {2}. Click Refresh to cache remote rows.)"), FText::AsNumber(NumCached), FText::AsNumber(NumRemote), FText::FromString(NasScanError));
		}
		if (bScanCanceled)
		{
			return FText::Format(LOCTEXT("StatusCanceled", "{0} cached, {1} remote (scan canceled. Click Refresh to cache remote rows.)"), FText::AsNumber(NumCached), FText::AsNumber(NumRemote));
		}
		return !bNasScanComplete
			? FText::Format(LOCTEXT("StatusScanning", "{0} cached, {1} remote (scanning NAS...)"), FText::AsNumber(NumCached), FText::AsNumber(NumRemote))
			: FText::Format(LOCTEXT("StatusDone", "{0} cached, {1} remote"), FText::AsNumber(NumCached), FText::AsNumber(NumRemote));
	}

	TSharedPtr<SWidget> FShaderAuditNasBackend::MakeSettingsWidget()
	{
		const bool bHasProject = FPaths::IsProjectFilePathSet() && !FPaths::GetProjectFilePath().IsEmpty();

		FString NasDisplayText;
		FLinearColor NasTextColor;
		if (!bHasProject)
		{
			NasDisplayText = TEXT("No project loaded -- launch with a .uproject path to read SHKFilesLocation from config");
			NasTextColor = FLinearColor(0.9f, 0.3f, 0.1f);
		}
		else if (NasDir.IsEmpty())
		{
			NasDisplayText = FString::Printf(TEXT("Not configured -- add SHKFilesLocation to [/Script/Engine.ShaderCompilerStats] in %sConfig/DefaultGame.ini"), *FPaths::ProjectDir());
			NasTextColor = FLinearColor(0.6f, 0.4f, 0.2f);
		}
		else
		{
			NasDisplayText = NasDir;
			NasTextColor = FLinearColor(0.5f, 0.5f, 0.5f);
		}

		FString BuildRootDisplayText;
		FLinearColor BuildRootTextColor;
		if (!bHasProject)
		{
			BuildRootDisplayText = TEXT("(no project)");
			BuildRootTextColor = FLinearColor(0.9f, 0.3f, 0.1f);
		}
		else if (GetBuildRoot().IsEmpty())
		{
			BuildRootDisplayText = TEXT("Not configured -- add BuildRoot to [NASBrowser] in Plugins/ShaderAudit/Config/ShaderAudit.ini (required for bytecode fetch)");
			BuildRootTextColor = FLinearColor(0.9f, 0.6f, 0.2f);
		}
		else
		{
			BuildRootDisplayText = GetBuildRoot();
			BuildRootTextColor = FLinearColor(0.5f, 0.5f, 0.5f);
		}

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 2.f)
			[
				MakeLocalCacheSettingsRow()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("NasPath", "NAS: {0}"), FText::FromString(NasDisplayText)))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FSlateColor(NasTextColor))
				.AutoWrapText(true)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("BuildRootPath", "Build Root: {0}"), FText::FromString(BuildRootDisplayText)))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FSlateColor(BuildRootTextColor))
				.AutoWrapText(true)
			];
	}
}

#undef LOCTEXT_NAMESPACE

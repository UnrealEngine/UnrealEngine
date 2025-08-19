// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Delegates/Delegate.h"
#include "IAudioInsightsModule.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	template <typename TAsset, typename TDashboardEntry>
	class TAssetProvider
	{
	public:
		UE_API TAssetProvider()
		{
			FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

			AssetRegistryModule.Get().OnAssetAdded().AddRaw(this, &TAssetProvider::HandleOnAssetAdded);
			AssetRegistryModule.Get().OnAssetRemoved().AddRaw(this, &TAssetProvider::HandleOnAssetRemoved);
			AssetRegistryModule.Get().OnFilesLoaded().AddRaw(this, &TAssetProvider::HandleOnFilesLoaded);

			FAudioDeviceManagerDelegates::OnAudioDeviceCreated.AddRaw(this, &TAssetProvider::HandleOnActiveAudioDeviceCreated);
			FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.AddRaw(this, &TAssetProvider::HandleOnActiveAudioDeviceDestroyed);

			FTraceAuxiliary::OnTraceStarted.AddRaw(this, &TAssetProvider::HandleOnTraceStarted);
		}

		UE_API virtual ~TAssetProvider()
		{
			if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>("AssetRegistry"))
			{
				AssetRegistryModule->Get().OnAssetAdded().RemoveAll(this);
				AssetRegistryModule->Get().OnAssetRemoved().RemoveAll(this);
				AssetRegistryModule->Get().OnFilesLoaded().RemoveAll(this);
			}

			FAudioDeviceManagerDelegates::OnAudioDeviceCreated.RemoveAll(this);
			FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.RemoveAll(this);

			FTraceAuxiliary::OnTraceStarted.RemoveAll(this);
		}

		UE_API void RequestEntriesUpdate()
		{
			UpdateAssetNames();
		}

		DECLARE_DELEGATE_OneParam(FOnAssetAdded, const TSharedPtr<TDashboardEntry>& /*DashboardEntry*/);
		FOnAssetAdded OnAssetAdded;

		DECLARE_DELEGATE_OneParam(FOnAssetRemoved, const uint32 /*AssetId*/);
		FOnAssetRemoved OnAssetRemoved;

		DECLARE_DELEGATE_OneParam(FOnAssetListUpdated, const TArray<TSharedPtr<TDashboardEntry>>& /*DashboardEntries*/);
		FOnAssetListUpdated OnAssetListUpdated;

	protected:
		UE_API virtual uint32 GetAssetId(const TSharedPtr<TDashboardEntry>& InEntry) const = 0;
		UE_API virtual void InitAssetEntry(TSharedPtr<TDashboardEntry>& InEntry, const FAssetData& InAssetData) = 0;

	private:
		void UpdateAssetNames()
		{
			// Get all assets
			TArray<FAssetData> AssetDataArray;

			FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
			AssetRegistryModule.Get().GetAssetsByClass(FTopLevelAssetPath(TAsset::StaticClass()), AssetDataArray);

			// Build AssetEntries
			AssetEntries.Reset();

			constexpr bool bShouldNotify = false;
			for (const FAssetData& AssetData : AssetDataArray)
			{
				AddAsset(AssetData, bShouldNotify);
			}

			AssetEntries.Sort([](const TSharedPtr<TDashboardEntry>& A, const TSharedPtr<TDashboardEntry>& B)
			{
				return A->GetDisplayName().CompareToCaseIgnored(B->GetDisplayName()) < 0;
			});

			OnAssetListUpdated.ExecuteIfBound(AssetEntries);
		}

		void AddAsset(const FAssetData& InAssetData, const bool bInShouldNotify)
		{
			const bool bIsAssetEntryAlreadAdded = AssetEntries.ContainsByPredicate(
				[AssetName = InAssetData.GetObjectPathString()](const TSharedPtr<TDashboardEntry>& DashboardEntry)
				{
					return DashboardEntry->Name == AssetName;
				});

			if (!bIsAssetEntryAlreadAdded)
			{
				TSharedPtr<TDashboardEntry>& DashboardEntry = AssetEntries.Add_GetRef(MakeShared<TDashboardEntry>());

				InitAssetEntry(DashboardEntry, InAssetData);

				if (bInShouldNotify)
				{
					OnAssetAdded.ExecuteIfBound(DashboardEntry);
				}
			}
		}

		void RemoveAsset(const FAssetData& InAssetData)
		{
			const TSharedPtr<TDashboardEntry>* FoundDashboardEntry = AssetEntries.FindByPredicate(
				[AssetName = InAssetData.GetObjectPathString()](const TSharedPtr<TDashboardEntry>& InDashboardEntry)
				{
					return InDashboardEntry->Name == AssetName;
				});

			if (FoundDashboardEntry)
			{
				const TSharedPtr<TDashboardEntry> DashboardEntry = *FoundDashboardEntry;

				if (DashboardEntry.IsValid())
				{
					const uint32 AssetId = GetAssetId(DashboardEntry);

					AssetEntries.Remove(DashboardEntry);

					OnAssetRemoved.ExecuteIfBound(AssetId);
				}
			}
		}

		void HandleOnAssetAdded(const FAssetData& InAssetData)
		{
			if (bAreFilesLoaded && InAssetData.AssetClassPath == FTopLevelAssetPath(TAsset::StaticClass()))
			{
				constexpr bool bShouldNotify = true;
				AddAsset(InAssetData, bShouldNotify);
			}
		}

		void HandleOnAssetRemoved(const FAssetData& InAssetData)
		{
			if (InAssetData.AssetClassPath == FTopLevelAssetPath(TAsset::StaticClass()))
			{
				RemoveAsset(InAssetData);
			}
		}

		void HandleOnFilesLoaded()
		{
			bAreFilesLoaded = true;
			UpdateAssetNames();
		}

		void HandleOnActiveAudioDeviceCreated(::Audio::FDeviceId InDeviceId)
		{
			UpdateAssetNames();
		}

		void HandleOnActiveAudioDeviceDestroyed(::Audio::FDeviceId InDeviceId)
		{
			if (GIsRunning)
			{
				UpdateAssetNames();
			}
		}

		void HandleOnTraceStarted(FTraceAuxiliary::EConnectionType TraceType, const FString& TraceDestination)
		{
			UpdateAssetNames();
		}

		bool bAreFilesLoaded = false;
		bool bAssetEntriesNeedRefreshing = false;

		TArray<TSharedPtr<TDashboardEntry>> AssetEntries;
	};
} // namespace UE::Audio::Insights

#undef UE_API

#endif // WITH_EDITOR

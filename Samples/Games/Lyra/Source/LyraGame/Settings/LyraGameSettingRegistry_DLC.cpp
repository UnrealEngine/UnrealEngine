// Copyright Epic Games, Inc. All Rights Reserved.

#include "LyraGameSettingRegistry.h"

#include "Containers/Ticker.h"
#include "GameSettingAction.h"
#include "GameSettingCollection.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Messaging/CommonGameDialog.h"
#include "Messaging/CommonMessagingSubsystem.h"
#include "Player/LyraLocalPlayer.h"
#include "PlatformDLC.h"
#include "PlatformDLCModule.h"

#define LOCTEXT_NAMESPACE "Lyra"

static constexpr float DLCStatusTickRate = 0.1f;

static TAutoConsoleVariable<bool> CVarShowDLCMenu(
	TEXT("Lyra.DLCMenu.Show"),
	false,
	TEXT("Whether to show the development-only DLC testing menu, if supported by the platform."));


namespace
{
	static TSharedPtr<IPlatformDLC> GetPlatformDLC()
	{
		IPlatformDLCModule* PlatformDLCModule = FModuleManager::GetModulePtr<IPlatformDLCModule>(TEXT("PlatformDLC"));
		if (PlatformDLCModule == nullptr)
		{
			return nullptr;
		}

		return PlatformDLCModule->GetPlatformDLC();
	}

	static FText BuildDLCStatusText(IPlatformDLC* PlatformDLC, FName Name, bool bDownloadPending)
	{
		if (PlatformDLC->IsMounted(Name))
		{
			return LOCTEXT("DLC_Mounted", "Status: Mounted");
		}

		if (PlatformDLC->IsDownloaded(Name))
		{
			return LOCTEXT("DLC_Downloaded", "Status: Downloaded");
		}

		uint64 Current = 0, Total = 0;
		if (PlatformDLC->GetDownloadSize(Name, Current, Total) && Current > 0 && Total > 0)
		{
			const int32 Pct = FMath::Clamp((int32)(100.0 * (double)Current / (double)Total), 0, 100);
			return FText::Format(LOCTEXT("DLC_Downloading", "Status: Downloading... {0}%"), FText::AsNumber(Pct));
		}

		if (bDownloadPending)
		{
			return LOCTEXT("DLC_StartingDownload", "Status: Downloading...");
		}

		return LOCTEXT("DLC_NotInstalled", "Status: Not Installed");
	}
}

void ULyraGameSettingRegistry::AddDLCPage(UGameSettingCollection* Screen, ULyraLocalPlayer* InLocalPlayer)
{
	if (!CVarShowDLCMenu.GetValueOnGameThread())
	{
		return;
	}

	TSharedPtr<IPlatformDLC> PlatformDLC = GetPlatformDLC();
	if (!PlatformDLC.IsValid() || PlatformDLC->GetAllDLCNames().IsEmpty())
	{
		return;
	}

	UGameSettingCollectionPage* DLCPage = NewObject<UGameSettingCollectionPage>();
	DLCPage->SetDevName(TEXT("DLCPage"));
	DLCPage->SetDisplayName(LOCTEXT("DLCPage_Name",         "Downloadable Content"));
	DLCPage->SetDescriptionRichText(LOCTEXT("DLCPage_Desc", "Manage downloadable content packages."));
	DLCPage->SetNavigationText(LOCTEXT("DLCPage_Nav", "Manage"));
	Screen->AddSetting(DLCPage);

	TArray<FName> DLCNames = PlatformDLC->GetAllDLCNames();

	for (const FName& DLCName : DLCNames)
	{
		UGameSettingCollection* Section = NewObject<UGameSettingCollection>();
		Section->SetDevName(FName(*FString::Printf(TEXT("DLC_%s"), *DLCName.ToString())));
		Section->SetDisplayName(FText::FromName(DLCName));
		DLCPage->AddSetting(Section);

		auto AddAction = [this, &Section, &DLCName](FName DevName, FText Label, FText Desc, TFunction<void(ULocalPlayer*)> OnExecute)
		{
			UGameSettingAction* Action = NewObject<UGameSettingAction>();
			Action->SetDevName(DevName);
			Action->SetDisplayName(FText::FromString(TEXT(" "))); // cannot have empty string
			Action->SetDescriptionRichText(Desc);
			Action->SetActionText(Label);
			Action->SetCustomAction(MoveTemp(OnExecute));
			Action->SetDynamicDetails(FGetGameSettingsDetails::CreateWeakLambda(this, [this, DLCName](ULocalPlayer&) -> FText
			{
				if (TSharedPtr<IPlatformDLC> PlatformDLC = GetPlatformDLC())
				{
					return BuildDLCStatusText(PlatformDLC.Get(), DLCName, PendingDLCDownloads.Contains(DLCName));
				}

				return FText::GetEmpty();
			}));
			Section->AddSetting(Action);
		};

		AddAction(
			FName(*FString::Printf(TEXT("DLC_%s_Download"), *DLCName.ToString())),
			LOCTEXT("DLC_Download",      "Download"),
			LOCTEXT("DLC_Download_Desc", "Download this DLC package."),
			[this, DLCName](ULocalPlayer*)
			{
				if (TSharedPtr<IPlatformDLC> PlatformDLC = GetPlatformDLC())
				{
					if (PlatformDLC->Download(DLCName))
					{
						PendingDLCDownloads.Add(DLCName);
					}
				}
			});

		AddAction(
			FName(*FString::Printf(TEXT("DLC_%s_Mount"), *DLCName.ToString())),
			LOCTEXT("DLC_Mount",      "Mount"),
			LOCTEXT("DLC_Mount_Desc", "Mount this DLC package so its content is available."),
			[DLCName](ULocalPlayer*)
			{
				if (TSharedPtr<IPlatformDLC> PlatformDLC = GetPlatformDLC())
				{
					PlatformDLC->Mount(DLCName);
				}
			});

		AddAction(
			FName(*FString::Printf(TEXT("DLC_%s_Launch"), *DLCName.ToString())),
			LOCTEXT("DLC_Launch",      "Launch"),
			LOCTEXT("DLC_Launch_Desc", "Open the DLC map, if mounted."),
			[DLCName](ULocalPlayer* LocalPlayer)
			{
				if (LocalPlayer != nullptr)
				{
					// DLC test map convention is that the map name matches the DLC plugin name
					const FString MapPath = FString::Printf(TEXT("/%s/%s"), *DLCName.ToString(), *DLCName.ToString());
					UGameplayStatics::OpenLevel(LocalPlayer, FName(*MapPath));
				}
			});

		AddAction(
			FName(*FString::Printf(TEXT("DLC_%s_Unmount"), *DLCName.ToString())),
			LOCTEXT("DLC_Unmount",      "Unmount"),
			LOCTEXT("DLC_Unmount_Desc", "Unmount this DLC package."),
			[DLCName](ULocalPlayer* LocalPlayer)
			{
				if (LocalPlayer == nullptr)
				{
					return;
				}

				TSharedPtr<IPlatformDLC> PlatformDLC = GetPlatformDLC();
				if (!PlatformDLC.IsValid())
				{
					return;
				}

				// Unmounting while inside the DLC map will likely crash in GC
				UWorld* World = LocalPlayer->GetWorld();
				if (World && World->GetMapName() == DLCName.ToString())
				{
					UCommonGameDialogDescriptor* Descriptor = UCommonGameDialogDescriptor::CreateConfirmationOkCancel(
						LOCTEXT("UnmountWarning_Header", "Unmount DLC?"),
						LOCTEXT("UnmountWarning_Body", "You are currently inside this DLC's map. Unmounting will likely crash the game. Are you sure?"));

					if (UCommonMessagingSubsystem* Messaging = LocalPlayer->GetSubsystem<UCommonMessagingSubsystem>())
					{
						Messaging->ShowConfirmation(Descriptor,
							FCommonMessagingResultDelegate::CreateWeakLambda(LocalPlayer, [PlatformDLC, DLCName](ECommonMessagingResult Result)
							{
								if (Result == ECommonMessagingResult::Confirmed)
								{
									PlatformDLC->Unmount(DLCName);
								}
							}));
					}
				}
				else
				{
					PlatformDLC->Unmount(DLCName);
				}
			});

		AddAction(
			FName(*FString::Printf(TEXT("DLC_%s_Uninstall"), *DLCName.ToString())),
			LOCTEXT("DLC_Uninstall",      "Uninstall"),
			LOCTEXT("DLC_Uninstall_Desc", "Remove this DLC package from local storage."),
			[this, DLCName](ULocalPlayer*)
			{
				if (TSharedPtr<IPlatformDLC> PlatformDLC = GetPlatformDLC())
				{
					PlatformDLC->Uninstall(DLCName);
					PendingDLCDownloads.Remove(DLCName);
				}
			});
	}

	if (DLCTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DLCTickHandle);
	}

	// periodically refresh the setting - this means the 'status' text is updated automatically
	DLCTickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateWeakLambda(this,
			[this, CapturedNames = MoveTemp(DLCNames)](float) -> bool
			{
				const FString Suffixes[] = { TEXT("_Download"), TEXT("_Mount"), TEXT("_Launch"), TEXT("_Unmount"), TEXT("_Uninstall") };
				for (const FName& DLCName : CapturedNames)
				{
					for (const FString& Suffix : Suffixes)
					{
						const FName DevName(*FString::Printf(TEXT("DLC_%s%s"), *DLCName.ToString(), *Suffix));
						if (UGameSetting* Setting = FindSettingByDevName(DevName))
						{
							Setting->OnSettingChangedEvent.Broadcast(Setting, EGameSettingChangeReason::DependencyChanged);
						}
					}
				}
				return true;
			}),
		DLCStatusTickRate);
}

#undef LOCTEXT_NAMESPACE

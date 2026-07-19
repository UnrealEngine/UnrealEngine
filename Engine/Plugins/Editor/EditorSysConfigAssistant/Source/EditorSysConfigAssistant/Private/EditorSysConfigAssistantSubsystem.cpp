// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorSysConfigAssistantSubsystem.h"

#include "Async/Async.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "EditorSysConfigAssistantModule.h"
#include "EditorSysConfigColumns.h"
#include "EditorSysConfigFeature.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/Function.h"
#include "UnrealEdMisc.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SEditorSysConfigAssistantFeatureGrid.h"
#include "Widgets/Notifications/SNotificationList.h"

#if PLATFORM_WINDOWS
#include "Microsoft/MinimalWindowsApi.h"
#include "Windows/WindowsPlatformMisc.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <winreg.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorSysConfigAssistantSubsystem)

#define LOCTEXT_NAMESPACE "EditorSysConfigAssistant"


static bool IsUsingCookedEditorContent()
{
	return FPaths::FileExists(*FPaths::Combine(FPaths::ProjectDir(), TEXT("EditorClientAssetRegistry.bin")));
}

namespace UE::EditorSysConfigAssistant::Private
{
	using namespace UE::Editor::DataStorage;

	/**
	 * Returns the feature's data storage row, adding one on first request. Returns an invalid row handle when the
	 * data storage features are not available yet.
	 */
	RowHandle GetOrCreateFeatureRow(IEditorSysConfigFeature* Feature)
	{
		check(IsInGameThread());
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage || !Feature)
		{
			return InvalidRowHandle;
		}

		const FMapKey Key(Feature->GetVersion().ToString(EGuidFormats::DigitsWithHyphens));
		const RowHandle ExistingRow = DataStorage->LookupMappedRow(FeatureRowMappingDomain, Key);
		if (DataStorage->IsRowAvailable(ExistingRow))
		{
			return ExistingRow;
		}

		const TableHandle Table = DataStorage->FindTable(FeatureDataTableName);
		if (Table == InvalidTableHandle)
		{
			// The factory has not registered the table yet
			return InvalidRowHandle;
		}

		const RowHandle Row = DataStorage->AddRow(Table);
		DataStorage->MapRow(FeatureRowMappingDomain, Key, Row);
		return Row;
	}

	/** Removes the row backing the feature with this version, if any. */
	void RemoveFeatureRow(const FGuid& Version)
	{
		check(IsInGameThread());
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return;
		}

		const FMapKey Key(Version.ToString(EGuidFormats::DigitsWithHyphens));
		const RowHandle Row = DataStorage->LookupMappedRow(FeatureRowMappingDomain, Key);
		if (DataStorage->IsRowAvailable(Row))
		{
			DataStorage->RemoveRow(Row);
			DataStorage->RemoveRowMapping(FeatureRowMappingDomain, Key);
		}
	}

	/**
	 * Runs Work on the game thread, inline when already there and queued otherwise. A modular feature can register
	 * or unregister on any thread, but the data storage and each feature's check are game thread only.
	 */
	void RunOnGameThread(TUniqueFunction<void()>&& Work)
	{
		if (IsInGameThread())
		{
			Work();
			return;
		}

		AsyncTask(ENamedThreads::GameThread, [Work = MoveTemp(Work)]()
		{
			Work();
		});
	}
}

bool UEditorSysConfigAssistantSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if IS_PROGRAM || !WITH_EDITOR
	return false;
#endif
	
	if (FApp::IsUnattended() || IsRunningCommandlet() || GIsRunningUnattendedScript || IsUsingCookedEditorContent() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	
	return Super::ShouldCreateSubsystem(Outer);
}

void UEditorSysConfigAssistantSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	LoadIgnoredFeatureVersions();

	FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddUObject(this,&UEditorSysConfigAssistantSubsystem::HandleAssistantInitializationEvent);
}

void UEditorSysConfigAssistantSubsystem::Deinitialize()
{
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
	UE::Editor::DataStorage::OnEditorDataStorageFeaturesEnabled().RemoveAll(this);

	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		DataStorage->OnUpdate().RemoveAll(this);
	}

	Super::Deinitialize();

	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.OnModularFeatureRegistered().RemoveAll(this);
	ModularFeatures.OnModularFeatureUnregistered().RemoveAll(this);

	IModularFeatures::FScopedLockModularFeatureList LockModularFeatureList;
	const TArray<IEditorSysConfigFeature*> SysConfigFeatures = ModularFeatures.GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());
	for (IEditorSysConfigFeature* SysConfigFeature : SysConfigFeatures)
	{
		SysConfigFeature->OnChanged().RemoveAll(this);
	}
}

void UEditorSysConfigAssistantSubsystem::HandleModularFeatureRegistered_AnyThread(const FName& InFeatureName, IModularFeature* InFeature)
{
	if (InFeatureName != IEditorSysConfigFeature::GetModularFeatureName())
	{
		return;
	}

	const FGuid Version = static_cast<IEditorSysConfigFeature*>(InFeature)->GetVersion();
	TWeakObjectPtr<UEditorSysConfigAssistantSubsystem> WeakSubsystem(this);
	UE::EditorSysConfigAssistant::Private::RunOnGameThread([Version, WeakSubsystem]()
	{
		// The register broadcast can arrive on any thread, so the feature is resolved on the game thread here
		IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version);
		if (!Feature || !WeakSubsystem.IsValid())
		{
			return;
		}

		UEditorSysConfigAssistantSubsystem* Subsystem = WeakSubsystem.Get();

		Feature->OnChanged().RemoveAll(Subsystem);
		Feature->OnChanged().AddUObject(Subsystem, &UEditorSysConfigAssistantSubsystem::HandleFeatureChanged, Feature);

		// Force a recheck in case the feature was re-registered and is stuck in a Pending state
		Feature->StartSystemCheck(/*bForceRecheck*/ true);

		// Create the row now so the UI shows Pending while the check runs.
		Subsystem->UpdateFeatureTedsData(Feature);
	});
}

void UEditorSysConfigAssistantSubsystem::HandleModularFeatureUnregistered_AnyThread(const FName& InFeatureName, IModularFeature* InFeature)
{
	if (InFeatureName != IEditorSysConfigFeature::GetModularFeatureName())
	{
		return;
	}

	const FGuid Version = static_cast<IEditorSysConfigFeature*>(InFeature)->GetVersion();
	UE::EditorSysConfigAssistant::Private::RunOnGameThread([Version]()
	{
		UE::EditorSysConfigAssistant::Private::RemoveFeatureRow(Version);
	});
}

void UEditorSysConfigAssistantSubsystem::HandleAssistantInitializationEvent()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	IModularFeatures::FScopedLockModularFeatureList LockModularFeatureList;
	TArray<IEditorSysConfigFeature*> SysConfigFeatures = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());

	for (IEditorSysConfigFeature* SysConfigFeature : SysConfigFeatures)
	{
		SysConfigFeature->OnChanged().AddUObject(this, &UEditorSysConfigAssistantSubsystem::HandleFeatureChanged, SysConfigFeature);
		SysConfigFeature->StartSystemCheck();
	}

	ModularFeatures.OnModularFeatureRegistered().AddUObject(this, &UEditorSysConfigAssistantSubsystem::HandleModularFeatureRegistered_AnyThread);
	ModularFeatures.OnModularFeatureUnregistered().AddUObject(this, &UEditorSysConfigAssistantSubsystem::HandleModularFeatureUnregistered_AnyThread);

	// Rows live in the editor data storage, which may come up after this point; build them once it is ready.
	using namespace UE::Editor::DataStorage;
	if (AreEditorDataStorageFeaturesEnabled())
	{
		UpdateAllFeatureTedsData();
	}
	else
	{
		OnEditorDataStorageFeaturesEnabled().AddUObject(this, &UEditorSysConfigAssistantSubsystem::HandleDataStorageFeaturesEnabled);
	}
}

void UEditorSysConfigAssistantSubsystem::HandleDataStorageFeaturesEnabled()
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return;
	}

	// The OnEditorDataStorageFeaturesEnabled broadcast fires before the factory registers the feature table,
	// so back-fill on the first storage update, which runs after every factory has registered.
	DataStorage->OnUpdate().AddWeakLambda(this, [this, DataStorage]()
	{
		UpdateAllFeatureTedsData();
		DataStorage->OnUpdate().RemoveAll(this);
	});
}

void UEditorSysConfigAssistantSubsystem::RefreshFaultNotification()
{
	// Wait until every feature has finished checking so the notification reflects a settled state.
	if (IsAnyFeaturePending())
	{
		return;
	}

	const TArray<IEditorSysConfigFeature*> Faulted = GatherFaultedFeatures();

	if (Faulted.IsEmpty())
	{
		// Nothing is faulted, so clear the tracked state and let the next fault notify from scratch.
		DismissSystemConfigNotification();
		NotifiedFaults.Reset();
		bFaultNotificationDismissed = false;
		return;
	}

	TMap<FGuid, EEditorSysConfigStatus> CurrentFaults;
	CurrentFaults.Reserve(Faulted.Num());
	for (IEditorSysConfigFeature* Feature : Faulted)
	{
		CurrentFaults.Add(Feature->GetVersion(), Feature->GetStatus());
	}

	if (bFaultNotificationDismissed)
	{
		// Stay silent unless a feature the user has not already acknowledged needs attention: a newly faulted one,
		// or one whose status changed while still faulted. A feature that only recovered is absorbed quietly.
		bool bHasUnacknowledgedFault = false;
		for (const TPair<FGuid, EEditorSysConfigStatus>& Fault : CurrentFaults)
		{
			const EEditorSysConfigStatus* AcknowledgedStatus = NotifiedFaults.Find(Fault.Key);
			if (AcknowledgedStatus == nullptr || *AcknowledgedStatus != Fault.Value)
			{
				bHasUnacknowledgedFault = true;
				break;
			}
		}

		if (!bHasUnacknowledgedFault)
		{
			NotifiedFaults = MoveTemp(CurrentFaults);
			return;
		}

		bFaultNotificationDismissed = false;
	}
	else if (CurrentFaults.OrderIndependentCompareEqual(NotifiedFaults))
	{
		// The visible notification already represents this exact set of faults, so leave it in place.
		return;
	}

	ShowFaultNotification(Faulted);
	NotifiedFaults = MoveTemp(CurrentFaults);
}

void UEditorSysConfigAssistantSubsystem::ShowFaultNotification(const TArray<IEditorSysConfigFeature*>& Faulted)
{
	if (Faulted.Num() >= 2)
	{
		ShowMultipleFaultsNotification();
	}
	else if (Faulted.Num() == 1)
	{
		ShowSingleFaultNotification(Faulted[0]);
	}
	else
	{
		DismissSystemConfigNotification();
	}
}

void UEditorSysConfigAssistantSubsystem::ShowMultipleFaultsNotification()
{
	check(IsInGameThread());

	// Only one system config notification shows at a time, so replace any current one.
	DismissSystemConfigNotification();

	FNotificationInfo Info(LOCTEXT("SystemConfigurationIssuesExist", "System configuration is impacting editor experience"));
	Info.bUseSuccessFailIcons = true;
	Info.Image = FAppStyle::GetBrush(TEXT("MessageLog.Warning"));
	Info.bFireAndForget = false;
	Info.FadeOutDuration = 0.0f;
	Info.ExpireDuration = 0.0f;

	if (IEditorSysConfigAssistantModule::Get().CanShowSystemConfigAssistant())
	{
		Info.ButtonDetails.Add(FNotificationButtonInfo(
			LOCTEXT("OpenSysConfig", "System Config"),
			FText(),
			FSimpleDelegate::CreateWeakLambda(this, [this]()
			{
				IEditorSysConfigAssistantModule::Get().ShowSystemConfigAssistant();
				bFaultNotificationDismissed = true;
				DismissSystemConfigNotification();
			}),
			SNotificationItem::CS_Fail));
	}
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("DismissSysConfig", "Dismiss"),
		FText(),
		FSimpleDelegate::CreateWeakLambda(this, [this]()
		{
			bFaultNotificationDismissed = true;
			DismissSystemConfigNotification();
		}),
		SNotificationItem::CS_Fail));

	FaultNotificationItem = FSlateNotificationManager::Get().AddNotification(Info);
	if (FaultNotificationItem.IsValid())
	{
		FaultNotificationItem->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

void UEditorSysConfigAssistantSubsystem::ShowSingleFaultNotification(IEditorSysConfigFeature* Feature)
{
	check(IsInGameThread());

	if (!Feature)
	{
		return;
	}

	// Only one system config notification shows at a time, so replace any current one.
	DismissSystemConfigNotification();

	const FGuid Version = Feature->GetVersion();

	FNotificationInfo Info(Feature->GetDisplayName());
	Info.SubText = Feature->GetStatusDescription();
	Info.bUseSuccessFailIcons = true;
	Info.Image = FAppStyle::GetBrush(TEXT("MessageLog.Warning"));
	Info.bFireAndForget = false;
	Info.FadeOutDuration = 0.0f;
	Info.ExpireDuration = 0.0f;

	if (IEditorSysConfigAssistantModule::Get().CanShowSystemConfigAssistant())
	{
		Info.ButtonDetails.Add(FNotificationButtonInfo(
			LOCTEXT("OpenSysConfig", "System Config"),
			FText(),
			FSimpleDelegate::CreateWeakLambda(this, [this]()
			{
				IEditorSysConfigAssistantModule::Get().ShowSystemConfigAssistant();
				bFaultNotificationDismissed = true;
				DismissSystemConfigNotification();
			}),
			SNotificationItem::CS_Fail));
	}
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("IgnoreSysConfig", "Ignore"),
		FText(),
		FSimpleDelegate::CreateWeakLambda(this, [this, Version]()
		{
			IgnoreFeature(Version);
			DismissSystemConfigNotification();
		}),
		SNotificationItem::CS_Fail));
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("DismissSysConfig", "Dismiss"),
		FText(),
		FSimpleDelegate::CreateWeakLambda(this, [this]()
		{
			bFaultNotificationDismissed = true;
			DismissSystemConfigNotification();
		}),
		SNotificationItem::CS_Fail));

	FaultNotificationItem = FSlateNotificationManager::Get().AddNotification(Info);
	if (FaultNotificationItem.IsValid())
	{
		FaultNotificationItem->SetCompletionState(SNotificationItem::CS_Fail);
	}
}

void UEditorSysConfigAssistantSubsystem::NotifyRestart(bool bSystemRestart)
{
	TSharedPtr<SNotificationItem> NotificationPin = RestartNotificationItem.Pin();
	if (NotificationPin.IsValid())
	{
		// A system restart restarts the application too, so it supersedes and replaces a weaker application-only notification.
		if (!bSystemRestart || bShownRestartIsSystem)
		{
			return;
		}
		NotificationPin->ExpireAndFadeout();
		RestartNotificationItem.Reset();
	}

	FText RestartText;
	if (bSystemRestart)
	{
		RestartText = LOCTEXT("SystemRestartRequiredTitle", "System restart required to apply new system configuration");
	}
	else
	{
		RestartText = LOCTEXT("ApplicationRestartRequiredTitle", "Application restart required to apply new system configuration");
	}
	FNotificationInfo Info(RestartText);

	// Add the buttons with text, tooltip and callback
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("RestartNow", "Restart Now"),
		LOCTEXT("RestartNowToolTip", "Restart now to finish applying your new system configuration."),
		FSimpleDelegate::CreateUObject(this, bSystemRestart ?
			&UEditorSysConfigAssistantSubsystem::OnSystemRestartClicked :
			&UEditorSysConfigAssistantSubsystem::OnApplicationRestartClicked))
		);
	Info.ButtonDetails.Add(FNotificationButtonInfo(
		LOCTEXT("RestartLater", "Restart Later"), 
		LOCTEXT("RestartLaterToolTip", "Dismiss this notification without restarting. Some new system configuration will not be applied."),
		FSimpleDelegate::CreateUObject(this, &UEditorSysConfigAssistantSubsystem::OnRestartDismissClicked))
		);

	// We will be keeping track of this ourselves
	Info.bFireAndForget = false;

	// Set the width so that the notification doesn't resize as its text changes
	Info.WidthOverride = 300.0f;

	Info.bUseLargeFont = false;
	Info.bUseThrobber = false;
	Info.bUseSuccessFailIcons = false;

	// Present notification
	RestartNotificationItem = FSlateNotificationManager::Get().AddNotification(Info);
	NotificationPin = RestartNotificationItem.Pin();

	if (NotificationPin.IsValid())
	{
		NotificationPin->SetCompletionState(SNotificationItem::CS_Pending);
		bShownRestartIsSystem = bSystemRestart;
	}
}

void UEditorSysConfigAssistantSubsystem::OnApplicationRestartClicked()
{
	TSharedPtr<SNotificationItem> NotificationPin = RestartNotificationItem.Pin();
	if (NotificationPin.IsValid())
	{
		NotificationPin->SetText(LOCTEXT("RestartingNow", "Restarting..."));
		NotificationPin->SetCompletionState(SNotificationItem::CS_Success);
		NotificationPin->ExpireAndFadeout();
		RestartNotificationItem.Reset();
	}

	const bool bWarn = false;
	FUnrealEdMisc::Get().RestartEditor(bWarn);
}

void UEditorSysConfigAssistantSubsystem::OnSystemRestartClicked()
{
	TSharedPtr<SNotificationItem> NotificationPin = RestartNotificationItem.Pin();
	if (NotificationPin.IsValid())
	{
		NotificationPin->SetText(LOCTEXT("RestartingNow", "Restarting..."));
		NotificationPin->SetCompletionState(SNotificationItem::CS_Success);
		NotificationPin->ExpireAndFadeout();
		RestartNotificationItem.Reset();
	}

#if PLATFORM_WINDOWS
	CA_SUPPRESS(28159);
	::InitiateSystemShutdownEx(nullptr, nullptr, 0, false, true, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_MAINTENANCE | SHTDN_REASON_FLAG_PLANNED);
#endif
	RequestEngineExit(TEXT("Restarting system to apply system config changes"));

}

void UEditorSysConfigAssistantSubsystem::OnRestartDismissClicked()
{
	TSharedPtr<SNotificationItem> NotificationPin = RestartNotificationItem.Pin();
	if (NotificationPin.IsValid())
	{
		NotificationPin->SetText(LOCTEXT("RestartDismissed", "Restart Dismissed..."));
		NotificationPin->SetCompletionState(SNotificationItem::CS_None);
		NotificationPin->ExpireAndFadeout();
		RestartNotificationItem.Reset();
	}
}


void UEditorSysConfigAssistantSubsystem::ApplySysConfigChange(IEditorSysConfigFeature* Feature)
{
	if (!Feature || !Feature->IsCurrentStatusFixable())
	{
		return;
	}

	const EEditorSysConfigFeatureRemediationFlags Flags = Feature->GetRemediationFlags();
	if (Flags == EEditorSysConfigFeatureRemediationFlags::NoAutomatedRemediation)
	{
		return;
	}

	TArray<FString> ElevatedCommands;
	Feature->ApplySysConfigChanges(ElevatedCommands);

	if (!ElevatedCommands.IsEmpty())
	{
#if PLATFORM_WINDOWS
		const TCHAR* CommandFileBaseName = TEXT("UESysConfig.bat");
#elif PLATFORM_MAC || PLATFORM_LINUX
		const TCHAR* CommandFileBaseName = TEXT("UESysConfig.sh");
#endif
		const FString CommandFilename = FPaths::Combine(FPlatformProcess::UserTempDir(), CommandFileBaseName);
		FFileHelper::SaveStringArrayToFile(ElevatedCommands, *CommandFilename);

		FString URL;
		FString Params;
#if PLATFORM_WINDOWS
		URL = TEXT("cmd.exe");
		Params = FString::Printf(TEXT("/c \"\"%s\"\""), *CommandFilename);
#elif PLATFORM_MAC || PLATFORM_LINUX
		URL = TEXT("/usr/bin/env");
		Params = FString::Printf(TEXT(" -- \"%s\""), *CommandFilename);
#endif

		int32 ExecutionReturnCode = 0;
		FPlatformProcess::ExecElevatedProcess(*URL, *Params, &ExecutionReturnCode);
	}

	// RequiresManualResolution features own their own dismissal and the editor cannot verify their fix,
	// so the check is not re-run for them.
	if (!EnumHasAnyFlags(Flags, EEditorSysConfigFeatureRemediationFlags::RequiresManualResolution))
	{
#if PLATFORM_WINDOWS
		if (!EnumHasAnyFlags(Flags, EEditorSysConfigFeatureRemediationFlags::RequiresSystemRestart | EEditorSysConfigFeatureRemediationFlags::RequiresApplicationRestart))
#else
		if (!EnumHasAnyFlags(Flags, EEditorSysConfigFeatureRemediationFlags::RequiresApplicationRestart))
#endif
		{
			Feature->StartSystemCheck();
		}
	}

#if PLATFORM_WINDOWS
	if (EnumHasAnyFlags(Flags, EEditorSysConfigFeatureRemediationFlags::RequiresSystemRestart))
	{
		NotifyRestart(/* bSystemRestart */true);
		return;
	}
#endif
	if (EnumHasAnyFlags(Flags, EEditorSysConfigFeatureRemediationFlags::RequiresApplicationRestart))
	{
		NotifyRestart(/* bSystemRestart */false);
	}
}

void UEditorSysConfigAssistantSubsystem::ApplyAllSysConfigChanges()
{
	IModularFeatures::FScopedLockModularFeatureList LockModularFeatureList;
	const TArray<IEditorSysConfigFeature*> SysConfigFeatures = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());
	for (IEditorSysConfigFeature* SysConfigFeature : SysConfigFeatures)
	{
		ApplySysConfigChange(SysConfigFeature);
	}
}


void UEditorSysConfigAssistantSubsystem::IgnoreFeature(IEditorSysConfigFeature* Feature)
{
	if (!Feature)
	{
		return;
	}

	IgnoredFeatureVersions.Add(Feature->GetVersion());

	SaveIgnoredFeatureVersions();

	UpdateFeatureTedsData(Feature);
}

void UEditorSysConfigAssistantSubsystem::RestoreIgnoredFeature(IEditorSysConfigFeature* Feature)
{
	if (!Feature)
	{
		return;
	}

	IgnoredFeatureVersions.Remove(Feature->GetVersion());

	SaveIgnoredFeatureVersions();

	UpdateFeatureTedsData(Feature);
}

bool UEditorSysConfigAssistantSubsystem::IsFeatureIgnored(const IEditorSysConfigFeature* Feature)
{
	return Feature && IsFeatureIgnored(Feature->GetVersion());
}

bool UEditorSysConfigAssistantSubsystem::IsFeatureIgnored(const FGuid& FeatureVersion)
{
	return IgnoredFeatureVersions.Contains(FeatureVersion);
}

void UEditorSysConfigAssistantSubsystem::ApplySysConfigChange(const FGuid& FeatureVersion)
{
	if (bFaultNotificationDismissed)
	{
		// The user chose to fix this feature, so drop it from NotifiedFaults: a dismissed notification will then re-show its next result.
		NotifiedFaults.Remove(FeatureVersion);
	}

	if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(FeatureVersion))
	{
		ApplySysConfigChange(Feature);
	}
}

void UEditorSysConfigAssistantSubsystem::IgnoreFeature(const FGuid& FeatureVersion)
{
	if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(FeatureVersion))
	{
		IgnoreFeature(Feature);
	}
}

void UEditorSysConfigAssistantSubsystem::RestoreIgnoredFeature(const FGuid& FeatureVersion)
{
	if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(FeatureVersion))
	{
		RestoreIgnoredFeature(Feature);
	}
}

void UEditorSysConfigAssistantSubsystem::StartSystemCheck(const FGuid& FeatureVersion)
{
	if (bFaultNotificationDismissed)
	{
		// The user chose to re-check this feature, so drop it from NotifiedFaults: a dismissed notification will then re-show its next result.
		NotifiedFaults.Remove(FeatureVersion);
	}

	if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(FeatureVersion))
	{
		Feature->StartSystemCheck();
	}
}

void UEditorSysConfigAssistantSubsystem::StartSystemCheckForAllFeatures()
{
	IModularFeatures::FScopedLockModularFeatureList LockModularFeatureList;
	const TArray<IEditorSysConfigFeature*> SysConfigFeatures = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());
	for (IEditorSysConfigFeature* SysConfigFeature : SysConfigFeatures)
	{
		SysConfigFeature->StartSystemCheck();
	}
}

void UEditorSysConfigAssistantSubsystem::DismissSystemConfigNotification()
{
	if (FaultNotificationItem.IsValid())
	{
		FaultNotificationItem->ExpireAndFadeout();
		FaultNotificationItem.Reset();
	}
}

namespace UE::EditorSysConfigAssistant::Private
{
	static const TCHAR* IgnoredVersionsSection = TEXT("EditorSysConfigAssistant");
	static const TCHAR* IgnoredVersionsKey = TEXT("IgnoredFeatureVersions");
}

void UEditorSysConfigAssistantSubsystem::LoadIgnoredFeatureVersions()
{
	using namespace UE::EditorSysConfigAssistant::Private;

	TArray<FString> SerializedGuids;
	GConfig->GetArray(IgnoredVersionsSection, IgnoredVersionsKey, SerializedGuids, GEditorSettingsIni);

	IgnoredFeatureVersions.Reset();
	for (const FString& SerializedGuid : SerializedGuids)
	{
		FGuid ParsedGuid;
		if (FGuid::Parse(SerializedGuid, ParsedGuid))
		{
			IgnoredFeatureVersions.Add(ParsedGuid);
		}
	}
}

void UEditorSysConfigAssistantSubsystem::SaveIgnoredFeatureVersions()
{
	using namespace UE::EditorSysConfigAssistant::Private;

	TArray<FString> SerializedGuids;
	SerializedGuids.Reserve(IgnoredFeatureVersions.Num());
	for (const FGuid& IgnoredVersion : IgnoredFeatureVersions)
	{
		SerializedGuids.Add(IgnoredVersion.ToString(EGuidFormats::DigitsWithHyphens));
	}

	GConfig->SetArray(IgnoredVersionsSection, IgnoredVersionsKey, SerializedGuids, GEditorSettingsIni);
	GConfig->Flush(/*bRemoveFromCache*/ false, GEditorSettingsIni);
}

void UEditorSysConfigAssistantSubsystem::HandleFeatureChanged(IEditorSysConfigFeature* Feature)
{
	// A feature can broadcast while unregistered but not yet destroyed. Ignore it in this case
	if (Feature && IEditorSysConfigFeature::FindRegisteredByVersion(Feature->GetVersion()) == Feature)
	{
		UpdateFeatureTedsData(Feature);
	}
}

TArray<IEditorSysConfigFeature*> UEditorSysConfigAssistantSubsystem::GatherFaultedFeatures()
{
	TArray<IEditorSysConfigFeature*> Faulted;
	IModularFeatures::FScopedLockModularFeatureList Lock;
	const TArray<IEditorSysConfigFeature*> Features = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());
	for (IEditorSysConfigFeature* Feature : Features)
	{
		const EEditorSysConfigStatus Status = Feature->GetStatus();
		if ((Status == EEditorSysConfigStatus::Warning || Status == EEditorSysConfigStatus::Fail) && !IsFeatureIgnored(Feature))
		{
			Faulted.Add(Feature);
		}
	}
	return Faulted;
}

bool UEditorSysConfigAssistantSubsystem::IsAnyFeaturePending()
{
	IModularFeatures::FScopedLockModularFeatureList Lock;
	const TArray<IEditorSysConfigFeature*> Features = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());
	for (IEditorSysConfigFeature* Feature : Features)
	{
		if (Feature->GetStatus() == EEditorSysConfigStatus::Pending)
		{
			return true;
		}
	}
	return false;
}

void UEditorSysConfigAssistantSubsystem::UpdateFeatureRow(IEditorSysConfigFeature* Feature)
{
	using namespace UE::Editor::DataStorage;

	if (!Feature)
	{
		return;
	}

	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		const RowHandle Row = UE::EditorSysConfigAssistant::Private::GetOrCreateFeatureRow(Feature);
		if (FEditorSysConfigFeatureDataColumn* Data = DataStorage->GetColumn<FEditorSysConfigFeatureDataColumn>(Row))
		{
			Data->FeatureVersion = Feature->GetVersion();
			Data->DisplayName = Feature->GetDisplayName();
			Data->DisplayDescription = Feature->GetDisplayDescription();
			Data->DisplayValue = Feature->GetDisplayValue();
			Data->StatusDescription = Feature->GetStatusDescription();
			Data->Status = Feature->GetStatus();
			Data->RemediationFlags = Feature->GetRemediationFlags();
			Data->bIsCurrentStatusFixable = Feature->IsCurrentStatusFixable();
			Data->bIsIgnored = IsFeatureIgnored(Feature);
		}
	}
}

void UEditorSysConfigAssistantSubsystem::UpdateFeatureTedsData(IEditorSysConfigFeature* Feature)
{
	UpdateFeatureRow(Feature);
	RefreshFaultNotification();
}

void UEditorSysConfigAssistantSubsystem::UpdateAllFeatureTedsData()
{
	IModularFeatures::FScopedLockModularFeatureList LockModularFeatureList;
	const TArray<IEditorSysConfigFeature*> SysConfigFeatures = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(IEditorSysConfigFeature::GetModularFeatureName());
	for (IEditorSysConfigFeature* SysConfigFeature : SysConfigFeatures)
	{
		UpdateFeatureRow(SysConfigFeature);
	}
	RefreshFaultNotification();
}

TSharedRef<SWidget> UEditorSysConfigAssistantSubsystem::CreateSystemConfigPanel()
{
	return SNew(SBox)
		.Padding(0.f)
		.Content()
		[
			SNew(SEditorSysConfigAssistantFeatureGrid)
			.OnApplySysConfigChange(FOnApplySysConfigChange::CreateWeakLambda(this, [this](FGuid Version)
			{
				ApplySysConfigChange(Version);
			}))
			.OnRefreshSysConfigFeature(FOnRefreshSysConfigFeature::CreateWeakLambda(this, [this](FGuid Version)
			{
				StartSystemCheck(Version);
			}))
			.OnIgnoreSysConfigFeature(FOnIgnoreSysConfigFeature::CreateWeakLambda(this, [this](FGuid Version)
			{
				IgnoreFeature(Version);
			}))
			.OnRestoreSysConfigFeature(FOnRestoreSysConfigFeature::CreateWeakLambda(this, [this](FGuid Version)
			{
				RestoreIgnoredFeature(Version);
			}))
		];
}

#undef LOCTEXT_NAMESPACE

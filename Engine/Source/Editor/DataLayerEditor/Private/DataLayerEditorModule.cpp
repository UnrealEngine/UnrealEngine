// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataLayerEditorModule.h"

#include "DataLayer/DataLayerEditorSubsystem.h"
#include "DataLayer/DataLayerInstanceCustomization.h"
#include "DataLayer/DataLayerNameEditSink.h"
#include "DataLayer/DataLayerPropertyTypeCustomization.h"
#include "DataLayer/DataLayerPropertyTypeCustomizationHelper.h"
#include "DataLayer/SDataLayerBrowser.h"
#include "WorldPartition/WorldPartitionLog.h"
#include "WorldPartition/DataLayer/DataLayerManager.h"
#include "WorldPartition/DataLayer/ExternalDataLayerAsset.h"
#include "WorldPartition/DataLayer/ExternalDataLayerHelper.h"
#include "WorldPartition/DataLayer/ExternalDataLayerManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "AssetRegistry/AssetData.h"
#include "DetailLayoutBuilder.h"
#include "EditorWidgetsModule.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/Platform.h"
#include "Modules/ModuleManager.h"
#include "ObjectNameEditSinkRegistry.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "LevelEditorMenuContext.h"
#include "ToolMenus.h"
#include "ToolMenu.h"
#include "ToolMenuEntry.h"
#include "ToolMenuSection.h"
#include "Selection.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Editor.h"
#include "Editor/IEditorDataLayerStateProvider.h"

class AActor;

IMPLEMENT_MODULE(FDataLayerEditorModule, DataLayerEditor );

#define LOCTEXT_NAMESPACE "DataLayerEditorModule"

static const FName NAME_DataLayerInstance(TEXT("DataLayerInstance"));

/** Forwards runtime data layer state requests (Engine's IEditorDataLayerStateProvider) to the editor subsystem. */
class FEditorDataLayerStateProvider final : public IEditorDataLayerStateProvider
{
public:
	virtual void SetDataLayerVisibility(UDataLayerInstance* DataLayer, bool bIsVisible) override
	{
		if (UDataLayerEditorSubsystem* SubSystem = UDataLayerEditorSubsystem::Get())
		{
			SubSystem->SetDataLayerVisibility(DataLayer, bIsVisible);
		}
	}

	virtual void SetDataLayersVisibility(const TArray<UDataLayerInstance*>& DataLayers, bool bIsVisible) override
	{
		if (UDataLayerEditorSubsystem* SubSystem = UDataLayerEditorSubsystem::Get())
		{
			SubSystem->SetDataLayersVisibility(DataLayers, bIsVisible);
		}
	}

	virtual bool SetDataLayersIsLoadedInEditor(const TArray<UDataLayerInstance*>& DataLayers, bool bIsLoadedInEditor, bool bIsFromUserChange) override
	{
		if (UDataLayerEditorSubsystem* SubSystem = UDataLayerEditorSubsystem::Get())
		{
			return SubSystem->SetDataLayersIsLoadedInEditor(DataLayers, bIsLoadedInEditor, bIsFromUserChange);
		}
		return false;
	}
};

static FEditorDataLayerStateProvider GEditorDataLayerStateProviderImpl;

void FDataLayerEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomClassLayout(NAME_DataLayerInstance, FOnGetDetailCustomizationInstance::CreateStatic(&FDataLayerInstanceDetails::MakeInstance));

	FEditorWidgetsModule& EditorWidgetsModule = FModuleManager::LoadModuleChecked<FEditorWidgetsModule>("EditorWidgets");
	EditorWidgetsModule.GetObjectNameEditSinkRegistry()->RegisterObjectNameEditSink(MakeShared<FDataLayerNameEditSink>());

	UToolMenus::Get()->RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FDataLayerEditorModule::RegisterMenus));

	SetEditorDataLayerStateProvider(&GEditorDataLayerStateProviderImpl);
}

void FDataLayerEditorModule::ShutdownModule()
{
	SetEditorDataLayerStateProvider(nullptr);

	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyModule->UnregisterCustomPropertyTypeLayout(NAME_DataLayerInstance);
	}
}

TSharedRef<SWidget> FDataLayerEditorModule::CreateDataLayerBrowser()
{
	TSharedRef<SWidget> NewDataLayerBrowser = SNew(SDataLayerBrowser);
	DataLayerBrowser = NewDataLayerBrowser;
	return NewDataLayerBrowser;
}

void FDataLayerEditorModule::SyncDataLayerBrowserToDataLayer(const UDataLayerInstance* DataLayerInstance)
{
	if (DataLayerBrowser.IsValid())
	{
		TSharedRef<SDataLayerBrowser> Browser = StaticCastSharedRef<SDataLayerBrowser>(DataLayerBrowser.Pin().ToSharedRef());
		Browser->SyncDataLayerBrowserToDataLayer(DataLayerInstance);
	}
}

bool FDataLayerEditorModule::AddActorToDataLayers(AActor* Actor, const TArray<UDataLayerInstance*>& DataLayers)
{
	return UDataLayerEditorSubsystem::Get()->AddActorToDataLayers(Actor, DataLayers);
}

void FDataLayerEditorModule::SetActorEditorContextCurrentExternalDataLayer(const UExternalDataLayerAsset* InExternalDataLayerAsset)
{
	UDataLayerEditorSubsystem::Get()->SetActorEditorContextCurrentExternalDataLayer(InExternalDataLayerAsset);
}

bool FDataLayerEditorModule::MoveActorsToExternalDataLayer(const TArray<AActor*>& InSelectedActors, const UExternalDataLayerInstance* InExternalDataLayerInstance, FText* OutReason)
{
	if (InSelectedActors.IsEmpty())
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("NoActorToProcess", "No actor to process");
		}
		return false;
	}
	return FExternalDataLayerHelper::MoveActorsToExternalDataLayer(InSelectedActors, InExternalDataLayerInstance, OutReason);
}

namespace UE::Private::DataLayerEditorModule
{
	void LogWarningAndNotify(const FText& InWarningMessage, const FText& InDetailedMessage)
	{
		UE_LOGF(LogWorldPartition, Warning, "%ls : %ls", *InWarningMessage.ToString(), *InDetailedMessage.ToString());
		FNotificationInfo WarningInfo(InWarningMessage);
		WarningInfo.SubText = InDetailedMessage;
		WarningInfo.ExpireDuration = 5.0f;
		WarningInfo.Hyperlink = FSimpleDelegate::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(FName("OutputLog")); });
		WarningInfo.HyperlinkText = LOCTEXT("ShowMessageLogHyperlink", "Show Output Log");
		FSlateNotificationManager::Get().AddNotification(WarningInfo);
	}
}

bool FDataLayerEditorModule::MoveActorsToExternalDataLayerByAsset(const TArray<AActor*>& InActors, const UExternalDataLayerAsset* InExternalDataLayerAsset)
{
	// Filter to the actors the move would actually change.
	TArray<AActor*> AffectedActors = InActors.FilterByPredicate([InExternalDataLayerAsset](const AActor* Actor)
	{
		return Actor && Actor->GetExternalDataLayerAsset() != InExternalDataLayerAsset;
	});
	if (AffectedActors.IsEmpty())
	{
		return true;
	}

	const FText WarningMessage = InExternalDataLayerAsset
		? LOCTEXT("MoveActorsToExternalDataLayerFailed", "Failed to move actor(s) to External Data Layer")
		: LOCTEXT("RemoveActorsFromExternalDataLayerFailed", "Failed to remove actor(s) from External Data Layer");

	FText FailureReason;

	const UExternalDataLayerInstance* ExternalDataLayerInstance = nullptr;
	if (InExternalDataLayerAsset)
	{
		UExternalDataLayerManager* ExternalDataLayerManager = UExternalDataLayerManager::GetExternalDataLayerManager(AffectedActors[0]);
		ExternalDataLayerInstance = ExternalDataLayerManager ? ExternalDataLayerManager->GetExternalDataLayerInstance(InExternalDataLayerAsset) : nullptr;
		if (!ExternalDataLayerInstance)
		{
			UE::Private::DataLayerEditorModule::LogWarningAndNotify(WarningMessage, FailureReason);
			return false;
		}
	}

	FScopedTransaction Transaction(InExternalDataLayerAsset
		? LOCTEXT("MoveActorsToExternalDataLayer", "Move Actor(s) To External Data Layer")
		: LOCTEXT("RemoveActorsFromExternalDataLayer", "Remove Actor(s) From External Data Layer"));
	if (!MoveActorsToExternalDataLayer(AffectedActors, ExternalDataLayerInstance, &FailureReason))
	{
		Transaction.Cancel();
		UE::Private::DataLayerEditorModule::LogWarningAndNotify(WarningMessage, FailureReason);
		return false;
	}

	return true;
}

TSharedPtr<SWidget> FDataLayerEditorModule::CreateExternalDataLayerAssetValueWidget(const TArray<TWeakObjectPtr<AActor>>& InActors)
{
	// Assignment relocates the actor's external package, which only some actors support.
	const bool bAllActorsSupportAssignment = !InActors.IsEmpty() && Algo::AllOf(InActors, [](const TWeakObjectPtr<AActor>& Actor)
	{
		UWorld* World = Actor.IsValid() ? Actor->GetTypedOuter<UWorld>() : nullptr;
		return World && !World->IsGameWorld() && UWorld::IsPartitionedWorld(World) && !Actor->IsTemplate() && Actor->IsUserManaged();
	});
	if (!bAllActorsSupportAssignment)
	{
		return nullptr;
	}

	TArray<TWeakObjectPtr<AActor>> WeakActors = InActors;
	auto GetActors = [WeakActors]()
	{
		TArray<AActor*> Actors;
		Actors.Reserve(WeakActors.Num());
		for (const TWeakObjectPtr<AActor>& WeakActor : WeakActors)
		{
			if (AActor* Actor = WeakActor.Get())
			{
				Actors.Add(Actor);
			}
		}
		return Actors;
	};

	// Unset = mixed values across actors; set-but-null = no EDL on any actor.
	auto GetCommonExternalDataLayer = [WeakActors]() -> TOptional<const UExternalDataLayerAsset*>
	{
		TOptional<const UExternalDataLayerAsset*> CommonAsset;
		for (const TWeakObjectPtr<AActor>& WeakActor : WeakActors)
		{
			const AActor* Actor = WeakActor.Get();
			if (!Actor)
			{
				continue;
			}
			const UExternalDataLayerAsset* Asset = Actor->GetExternalDataLayerAsset();
			if (CommonAsset.IsSet() && CommonAsset.GetValue() != Asset)
			{
				return TOptional<const UExternalDataLayerAsset*>();
			}
			CommonAsset = Asset;
		}
		return CommonAsset;
	};

	// There's no property handle because a VisibleAnywhere property bound through a handle would be read-only, and
	// assignment relocates the actor's external package rather than writing the property.
	return SNew(SWidgetSwitcher)
	.WidgetIndex_Lambda([GetCommonExternalDataLayer]() { return GetCommonExternalDataLayer().IsSet() ? 0 : 1; })
	+ SWidgetSwitcher::Slot()
	[
		SNew(SObjectPropertyEntryBox)
		.AllowedClass(UExternalDataLayerAsset::StaticClass())
		.ThumbnailPool(UThumbnailManager::Get().GetSharedThumbnailPool())
		.AllowClear(true)
		.DisplayUseSelected(false)
		.ObjectPath_Lambda([GetCommonExternalDataLayer]() -> FString
		{
			const TOptional<const UExternalDataLayerAsset*> CommonAsset = GetCommonExternalDataLayer();
			return CommonAsset.IsSet() && CommonAsset.GetValue() ? CommonAsset.GetValue()->GetPathName() : FString();
		})
		.OnShouldFilterAsset_Lambda([GetActors](const FAssetData& AssetData)
		{
			const UExternalDataLayerAsset* Asset = FindObject<UExternalDataLayerAsset>(nullptr, *AssetData.GetObjectPathString());
			if (!Asset)
			{
				return true;
			}
			const TArray<AActor*> Actors = GetActors();
			if (Actors.IsEmpty())
			{
				return true;
			}
			for (const AActor* Actor : Actors)
			{
				const UDataLayerManager* DataLayerManager = UDataLayerManager::GetDataLayerManager(Actor);
				const UDataLayerInstance* DataLayerInstance = DataLayerManager ? DataLayerManager->GetDataLayerInstanceFromAsset(Asset) : nullptr;
				if (!DataLayerInstance || DataLayerInstance->IsReadOnly())
				{
					return true;
				}
			}
			return false;
		})
		.OnObjectChanged_Lambda([this, GetActors](const FAssetData& AssetData)
		{
			const UExternalDataLayerAsset* Asset = AssetData.IsValid() ? Cast<UExternalDataLayerAsset>(AssetData.GetAsset()) : nullptr;
			if (AssetData.IsValid() && !Asset)
			{
				return;
			}
			MoveActorsToExternalDataLayerByAsset(GetActors(), Asset);
		})
	]
	+ SWidgetSwitcher::Slot()
	.VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("ExternalDataLayerMultipleValues", "Multiple Values"))
		.ToolTipText(LOCTEXT("ExternalDataLayerMultipleValues_ToolTip", "Selected actors are assigned to different External Data Layers. Use the actor context menu (Data Layer > External Data Layer > Move Actor(s) To) to assign them to one."))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	];
}

void FDataLayerEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	FToolUIAction RemoveExternalDataLayerAction;
	RemoveExternalDataLayerAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
	{
		FText FailureReason;
		FScopedTransaction Transaction(LOCTEXT("RemoveActorsFromExternalDataLayer", "Remove Actor(s) From External Data Layer"));
		TArray<AActor*> ActorsWithExternalDataLayer;
		Algo::TransformIf(GetSelectedActors(), ActorsWithExternalDataLayer, [](const AActor* Actor) { return Actor && Actor->GetExternalDataLayerAsset(); }, [](AActor* Actor) { return Actor; });
		if (!MoveActorsToExternalDataLayer(ActorsWithExternalDataLayer, nullptr, &FailureReason))
		{
			Transaction.Cancel();
			const FText WarningMessage = LOCTEXT("RemoveActorsFromExternalDataLayerFailed", "Failed to remove actor(s) from External Data Layer");
			UE::Private::DataLayerEditorModule::LogWarningAndNotify(WarningMessage, FailureReason);
		}
	});
	RemoveExternalDataLayerAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
	{
		return Algo::AnyOf(GetSelectedActors(), [](AActor* Actor) { return Actor && Actor->GetExternalDataLayerAsset(); });
	});

	auto MoveToExternalDataLayerMenu = [this](UToolMenu* Menu)
	{
		TSet<const UExternalDataLayerAsset*> ExternalDataLayerAssets;
		Algo::TransformIf(GetSelectedActors(), ExternalDataLayerAssets, [](AActor* Actor) { return Actor && Actor->GetExternalDataLayerAsset(); }, [](AActor* Actor) { return Actor->GetExternalDataLayerAsset(); });

		FToolMenuSection& Section = Menu->AddSection("External Data Layer Picker");
		TSharedRef< SWidget > MenuWidget =
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.MaxHeight(400.0f)
			[
				FDataLayerPropertyTypeCustomizationHelper::CreateDataLayerMenu(
					// OnDataLayerSelectedFunction
					[this](const UDataLayerInstance* DataLayerInstance)
					{
						const UExternalDataLayerInstance* ExternalDataLayerInstance = Cast<UExternalDataLayerInstance>(DataLayerInstance);
						if (ExternalDataLayerInstance && ExternalDataLayerInstance->GetExternalDataLayerAsset())
						{
							FText FailureReason;
							FScopedTransaction Transaction(LOCTEXT("MoveActorsToExternalDataLayer", "Move Actor(s) To External Data Layer"));
							if (!MoveActorsToExternalDataLayer(GetSelectedActors(), ExternalDataLayerInstance, &FailureReason))
							{
								Transaction.Cancel();
								const FText WarningMessage = LOCTEXT("MoveActorsToExternalDataLayerFailed", "Failed to move actor(s) to External Data Layer");
								UE::Private::DataLayerEditorModule::LogWarningAndNotify(WarningMessage, FailureReason);
							}
						}
					},
					// OnShouldFilterDataLayerInstanceFunction
					[ExternalDataLayerAssets](const UDataLayerInstance* DataLayerInstance)
					{
						const UExternalDataLayerInstance* ExternalDataLayerInstance = Cast<UExternalDataLayerInstance>(DataLayerInstance);
						const UExternalDataLayerAsset* ExternalDataLayerAsset = ExternalDataLayerInstance ? ExternalDataLayerInstance->GetExternalDataLayerAsset() : nullptr;
						return (!ExternalDataLayerAsset || ExternalDataLayerAssets.Contains(ExternalDataLayerAsset));
					})
			];

		Section.AddEntry(FToolMenuEntry::InitWidget("PickExternalDataLayer", MenuWidget, FText::GetEmpty(), false));
	};

	auto FillExternalDataLayerMenu = [this, RemoveExternalDataLayerAction, MoveToExternalDataLayerMenu](UToolMenu* SubMenu)
	{
		FToolMenuSection& ExternalDataLayerSection = SubMenu->AddSection("External Data Layer");
		ExternalDataLayerSection.AddMenuEntry(
			"ActorRemoveFromExternalDataLayerMenu",
			LOCTEXT("RemoveActorsFromTheirExternalDataLayerMenuEntry", "Remove Actors(s)"),
			LOCTEXT("RemoveActorsFromTheirExternalDataLayerMenu_ToolTip", "Remove Actor(s) from their External Data Layer"),
			FSlateIcon(),
			RemoveExternalDataLayerAction);

		ExternalDataLayerSection.AddSubMenu(
			"MoveToExternalDataLayerSubMenu",
			LOCTEXT("MoveActorsToPickedExternalDataLayerSubMenu", "Move Actor(s) To"),
			LOCTEXT("MoveActorsToPickedExternalDataLayerSubMenu_ToolTip", "Move Actor(s) to picked External Data Layer"),
			FNewToolMenuDelegate::CreateLambda(MoveToExternalDataLayerMenu));
	};

	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.ActorContextMenu");
	FToolMenuSection& ActorSection = Menu->FindOrAddSection("ActorOptions");

	FToolUIAction FillExternalDataLayerMenuAction;
	FillExternalDataLayerMenuAction.IsActionVisibleDelegate = FToolMenuCanExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
	{
		UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		return EditorWorld && EditorWorld->IsPartitionedWorld();
	});
	FillExternalDataLayerMenuAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
	{
		TArray<AActor*> SelectedActors = GetSelectedActors();
		if (Algo::AnyOf(GetSelectedActors(), [](AActor* Actor) { return Actor && !Actor->IsUserManaged(); }))
		{
			return false;
		}
		UExternalDataLayerManager* ExternalDataLayerManager = SelectedActors.Num() ? UExternalDataLayerManager::GetExternalDataLayerManager(SelectedActors[0]) : nullptr;
		return ExternalDataLayerManager && ExternalDataLayerManager->HasInjectedExternalDataLayerAssets();
	});

	FToolUIAction ApplyActorEditorContextDataLayersToActorAction;
	ApplyActorEditorContextDataLayersToActorAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
	{
		FScopedTransaction Transaction(LOCTEXT("ApplyActorEditorContextDataLayersToActors", "Apply Actor Editor Context Data Layers To Actor(s)"));
		if (!UDataLayerEditorSubsystem::Get()->ApplyActorEditorContextDataLayersToActors(GetSelectedActors()))
		{
			const FText WarningMessage = LOCTEXT("ApplyActorEditorContextDataLayersToActorFailed", "Failed apply actor editor context data layers to actor(s)");
			const FText DetailedMessage = LOCTEXT("ApplyActorEditorContextDataLayersToActorFailedDetailed", "See log for details.");
			UE::Private::DataLayerEditorModule::LogWarningAndNotify(WarningMessage, DetailedMessage);
		}
	});

	auto FillDataLayerMenu = [this, ApplyActorEditorContextDataLayersToActorAction, FillExternalDataLayerMenu, FillExternalDataLayerMenuAction](UToolMenu* SubMenu)
	{
		FToolMenuSection& DataLayerSection = SubMenu->AddSection("Data Layer");
		DataLayerSection.AddMenuEntry(
			"ApplyActorEditorContextDataLayersToActorsMenu",
			LOCTEXT("ApplyActorEditorContextDataLayersToActorMenuEntry", "Apply Actor Editor Context"),
			LOCTEXT("ApplyActorEditorContextDataLayersToActorMenu_ToolTip", "Applies the Actor Editor Context's Current Data Layers to the actor(s)"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "DataLayer.Editor"),
			ApplyActorEditorContextDataLayersToActorAction);

		DataLayerSection.AddSubMenu(
			"ExternalDataLayerSubMenu",
			LOCTEXT("ExternalDataLayerSubMenu", "External Data Layer"),
			LOCTEXT("ExternalDataLayerSubMenu_ToolTip", "External Data Layer Utils"),
			FNewToolMenuDelegate::CreateLambda(FillExternalDataLayerMenu),
			FillExternalDataLayerMenuAction,
			EUserInterfaceActionType::Button,
			false,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "DataLayer.External"));
	};

	FToolUIAction FillDataLayerMenuAction;
	FillExternalDataLayerMenuAction.IsActionVisibleDelegate = FToolMenuCanExecuteAction::CreateLambda([this](const FToolMenuContext& InContext)
	{
		UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		return EditorWorld && EditorWorld->IsPartitionedWorld();
	});

	ActorSection.AddSubMenu(
		"ExternalDataLayerSubMenu",
		LOCTEXT("DataLayerSubMenu", "Data Layer"),
		LOCTEXT("DataLayerSubMenu_ToolTip", "Data Layer Utils"),
		FNewToolMenuDelegate::CreateLambda(FillDataLayerMenu),
		FillDataLayerMenuAction,
		EUserInterfaceActionType::Button,
		false,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "DataLayer.Editor"));
}

TArray<AActor*> FDataLayerEditorModule::GetSelectedActors() const
{
	TArray<UObject*> SelectedObjects;
	GEditor->GetSelectedActors()->GetSelectedObjects(AActor::StaticClass(), /*out*/ SelectedObjects);
	TArray<AActor*> SelectedActors;
	Algo::TransformIf(SelectedObjects, SelectedActors, [](UObject* Object) { return Object && Object->IsA<AActor>(); }, [](UObject* Object) { return Cast<AActor>(Object); });
	return SelectedActors;
}

#undef LOCTEXT_NAMESPACE
// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "CineAssembly.h"
#include "CineAssemblyCustomization.h"
#include "CineAssemblyMetadataCustomization.h"
#include "CineAssemblySchema.h"
#include "CineAssemblySchemaCustomization.h"
#include "CineAssemblyToolsStyle.h"
#include "ContentBrowserMenuContexts.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/ConfigCacheIni.h"
#include "MoviePipelineQueue.h"
#include "NamingTokensEngineSubsystem.h"
#include "ProductionSettings.h"
#include "ProductionSettingsCustomization.h"
#include "PropertyEditorModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenus.h"
#include "UI/SProductionWizard.h"
#include "UI/CineAssembly/SCineAssemblyConfigWindow.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "TakeRecorder/CineAssemblyTakeRecorderIntegration.h"

#define LOCTEXT_NAMESPACE "CineAssemblyToolsEditorModule"

DEFINE_LOG_CATEGORY_STATIC(LogCineAssemblyToolsEditorModule, Log, All)

static const FName ProductionWizardTabName("ProductionWizard");

class FCineAssemblyToolsEditorModule : public IModuleInterface
{
public:

	//~ Begin IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface interface

private:
	void OnPostEngineInit();

	/** Spawns a nomad tab for the Production Wizard tool */
	TSharedRef<SDockTab> SpawnProductionWizard(const FSpawnTabArgs& SpawnTabArgs);

	/** Spawns a nomad tab for an Assembly asset to edit its properties */
	TSharedRef<SDockTab> SpawnAssemblyTab(const FSpawnTabArgs& SpawnTabArgs, UCineAssembly* Assembly);
	TSharedRef<SDockTab> SpawnAssemblyTab(const FSpawnTabArgs& SpawnTabArgs, FGuid AssemblyGuid);
	TSharedRef<SDockTab> SpawnAssemblyTab(const FSpawnTabArgs& SpawnTabArgs, TSharedPtr<SCineAssemblyEditWidget> Widget);

	/** Add context menu actions */
	void RegisterMenus();

	/** Called whenever a job has its sequence set. */
	void OnSequenceSet(UMoviePipelineExecutorJob* Job, ULevelSequence* Sequence);

	/** Opens a window to edit the properties of the input assembly */
	void OpenAssemblyForEdit(UCineAssembly* Assembly);

	/** Returns the next available tab name in the map of managed tabs. If there are no available tabs, returns false */
	bool TryGetNextAssemblyTab(FTabId& OutTabId);

	/** Callback when an asset is deleted which allows us to check if it was a Cine Assembly and then close the tab for that Assembly (if one was open) */
	void OnAssetDeleted(UObject* Object);

private:
	/** Manages all integration of Cinematic Assembly Tools with Take Recorder. */
	TUniquePtr<FCineAssemblyTakeRecorderIntegration> TakeRecorderIntegration;

	/** Map of TabIds to AssemblyIDs to track which assets are open in which tabs */
	TMap<FTabId, FGuid> ManagedTabs;
	const int32 MaxAssemblyTabs = 16;

	static const FString OpenAssemblySection;

	FDelegateHandle OnSequenceSetHandle;
};

const FString FCineAssemblyToolsEditorModule::OpenAssemblySection = TEXT("OpenAssemblyTabs");

void FCineAssemblyToolsEditorModule::StartupModule()
{
	FCineAssemblyToolsStyle::Get();

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyEditorModule.RegisterCustomClassLayout(
		UProductionSettings::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FProductionSettingsCustomization::MakeInstance)
	);

	PropertyEditorModule.RegisterCustomClassLayout(
		UCineAssembly::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FCineAssemblyCustomization::MakeInstance)
	);

	PropertyEditorModule.RegisterCustomClassLayout(
		UCineAssemblySchema::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FCineAssemblySchemaCustomization::MakeInstance)
	);

	PropertyEditorModule.RegisterCustomPropertyTypeLayout(
		FAssemblyMetadataDesc::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCineAssemblyMetadataCustomization::MakeInstance)
	);

	// Add a new entry to the Tools->Cinematics menu to spawn the Production Wizard
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(ProductionWizardTabName, FOnSpawnTab::CreateRaw(this, &FCineAssemblyToolsEditorModule::SpawnProductionWizard))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCinematicsCategory())
		.SetTooltipText(LOCTEXT("ProductionWizardTabTooltip", "Open the Production Wizard"))
		.SetDisplayName(LOCTEXT("ProductionWizardTabTitle", "Production Wizard"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ProjectSettings.TabIcon"));

	RegisterMenus();

	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FCineAssemblyToolsEditorModule::OnPostEngineInit);

	OnSequenceSetHandle = UMoviePipelineExecutorJob::OnSequenceSetEvent().AddRaw(this, &FCineAssemblyToolsEditorModule::OnSequenceSet);

	// Initialize the map of managed tabs
	for (int32 TabIndex = 0; TabIndex < MaxAssemblyTabs; ++TabIndex)
	{
		const FString AssemblyTabName = FString::Printf(TEXT("CineAssemblyTab%d"), TabIndex);
		ManagedTabs.Add(FTabId(*AssemblyTabName), FGuid());
	}
}

void FCineAssemblyToolsEditorModule::OnPostEngineInit()
{
	TakeRecorderIntegration = MakeUnique<FCineAssemblyTakeRecorderIntegration>();

	// Register with the asset tools module so that default asset names can be evaluated for tokens before being used to create new assets
	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
	AssetTools.RegisterSanitizeNameDelegate("CineAssemblyToolsEditorModule", FSanitizeName::CreateLambda([](FString& NameToSanitize)
		{
			if (UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>())
			{
				FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(NameToSanitize);
				NameToSanitize = Result.EvaluatedText.ToString();
			}
		}));

	// Load any previously opened assembly tabs and register new nomad tab spawners for them so they can be properly restored in the layout.
	for (TPair<FTabId, FGuid>& TabPair : ManagedTabs)
	{
		const FName TabName = TabPair.Key.TabType;

		FString GuidString;
		if (GConfig->GetString(*OpenAssemblySection, *TabName.ToString(), GuidString, GEditorPerProjectIni))
		{
			const FGuid AssemblyID = FGuid(GuidString);
			TabPair.Value = AssemblyID;

			FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateRaw(this, &FCineAssemblyToolsEditorModule::SpawnAssemblyTab, AssemblyID))
				.SetMenuType(ETabSpawnerMenuType::Hidden);
		}
	}

	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
	AssetRegistryModule.Get().OnInMemoryAssetDeleted().AddRaw(this, &FCineAssemblyToolsEditorModule::OnAssetDeleted);
}

void FCineAssemblyToolsEditorModule::ShutdownModule()
{
	FCoreDelegates::OnPostEngineInit.RemoveAll(this);
	TakeRecorderIntegration.Reset();

	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.UnregisterCustomClassLayout(UProductionSettings::StaticClass()->GetFName());
	PropertyModule.UnregisterCustomClassLayout(UCineAssembly::StaticClass()->GetFName());
	PropertyModule.UnregisterCustomClassLayout(UCineAssemblySchema::StaticClass()->GetFName());
	PropertyModule.UnregisterCustomPropertyTypeLayout(FAssemblyMetadataDesc::StaticStruct()->GetFName());

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(ProductionWizardTabName);

	UMoviePipelineExecutorJob::OnSequenceSetEvent().Remove(OnSequenceSetHandle);

	if (FAssetToolsModule* AssetToolsModule = FModuleManager::GetModulePtr<FAssetToolsModule>("AssetTools"))
	{
		AssetToolsModule->Get().UnregisterSanitizeNameDelegate("CineAssemblyToolsEditorModule");
	}

	if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>("AssetRegistry"))
	{
		AssetRegistryModule->Get().OnInMemoryAssetDeleted().RemoveAll(this);
	}

	// Write out each managed tab that is associated with a valid Assembly to a config file so that we can restore them the next time the editor launches
	GConfig->EmptySection(*OpenAssemblySection, GEditorPerProjectIni);
	for (const TPair<FTabId, FGuid>& TabPair : ManagedTabs)
	{
		const FGuid AssemblyID = TabPair.Value;
		if (AssemblyID.IsValid())
		{
			GConfig->AddToSection(*OpenAssemblySection, TabPair.Key.TabType, AssemblyID.ToString(), GEditorPerProjectIni);

			if (TSharedPtr<FGlobalTabmanager> GlobalTabManager = FGlobalTabmanager::Get())
			{
				GlobalTabManager->UnregisterNomadTabSpawner(TabPair.Key.TabType);
			}
		}
	}
	GConfig->Flush(false, GEditorPerProjectIni);
}

TSharedRef<SDockTab> FCineAssemblyToolsEditorModule::SpawnProductionWizard(const FSpawnTabArgs& SpawnTabArgs)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SProductionWizard)
		];
}

TSharedRef<SDockTab> FCineAssemblyToolsEditorModule::SpawnAssemblyTab(const FSpawnTabArgs& SpawnTabArgs, FGuid AssemblyGuid)
{
	TSharedPtr<SCineAssemblyEditWidget> Widget = SNew(SCineAssemblyEditWidget, AssemblyGuid);
	return SpawnAssemblyTab(SpawnTabArgs, Widget);
}

TSharedRef<SDockTab> FCineAssemblyToolsEditorModule::SpawnAssemblyTab(const FSpawnTabArgs& SpawnTabArgs, UCineAssembly* Assembly)
{
	TSharedPtr<SCineAssemblyEditWidget> Widget = SNew(SCineAssemblyEditWidget, Assembly);
	return SpawnAssemblyTab(SpawnTabArgs, Widget);
}

TSharedRef<SDockTab> FCineAssemblyToolsEditorModule::SpawnAssemblyTab(const FSpawnTabArgs& SpawnTabArgs, TSharedPtr<SCineAssemblyEditWidget> Widget)
{
	TSharedRef<SDockTab> AssemblyTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.Label_Lambda([Widget]() -> FText
			{
				return FText::FromString(Widget->GetAssemblyName());
			})
		[
			Widget.ToSharedRef()
		];

	// Unregister the spawner and reset the map entry when the tab closes
	const FTabId TabId = SpawnTabArgs.GetTabId();
	AssemblyTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([this, TabId](TSharedRef<SDockTab> Tab)
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(*TabId.ToString());
			ManagedTabs[TabId].Invalidate();
		}));

	return AssemblyTab;
}

void FCineAssemblyToolsEditorModule::RegisterMenus()
{
	UToolMenus* ToolMenus = UToolMenus::Get();

	// Add a Content Browser context menu action to Cine Assembly assets that allows the asset to be opened in Sequencer without loading its associated map
	const FName ContextMenuName = TEXT("ContentBrowser.AssetContextMenu.CineAssembly");
	if (UToolMenu* Menu = ToolMenus->ExtendMenu(ContextMenuName))
	{
		const FName AssetActionSectionName = TEXT("GetAssetActions");
		FToolMenuSection& Section = Menu->FindOrAddSection(AssetActionSectionName);

		Section.AddDynamicEntry("CineAssemblyActions", FNewToolMenuSectionDelegate::CreateLambda([this](FToolMenuSection& InSection)
		{
			if (UContentBrowserAssetContextMenuContext* Context = InSection.FindContext<UContentBrowserAssetContextMenuContext>())
			{
				if ((Context->SelectedAssets.Num() == 1) && Context->SelectedAssets[0].IsInstanceOf(UCineAssembly::StaticClass()))
				{
					const FAssetData& CineAssemblyData = Context->SelectedAssets[0];
					UCineAssembly* CineAssembly = Cast<UCineAssembly>(CineAssemblyData.GetAsset());

					InSection.AddMenuEntry(
						"OpenInCurrentMapEntry",
						LOCTEXT("OpenInCurrentMap", "Open in Current Map"),
						LOCTEXT("OpenInCurrentMapTooltip", "Opens the level sequence in Sequencer but does not automatically load the associated map"),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.OpenCinematic"),
						FUIAction(FExecuteAction::CreateLambda([CineAssembly]()
						{
							// Note: Normally, when a cine assembly is opened in the editor, its associated map is loaded during the PrepareToActiveAssets step.
							// By directly opening the asset editor (Sequencer) for this asset, we can skip that map loading step. 
							GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAssets({ CineAssembly });
						})),
						EUserInterfaceActionType::None
					);

					InSection.AddMenuEntry(
						"OpenInAssetEditor",
						LOCTEXT("OpenInAssetEditor", "Edit Properties"),
						LOCTEXT("OpenInAssetEditorTooltip", "Edit Properties"),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
						FUIAction(FExecuteAction::CreateRaw(this, &FCineAssemblyToolsEditorModule::OpenAssemblyForEdit, CineAssembly)),
						EUserInterfaceActionType::None
					);
				}
			}
		}));
	}
}

void FCineAssemblyToolsEditorModule::OpenAssemblyForEdit(UCineAssembly* Assembly)
{
	// Check if the assembly is already open in one of the managed tabs, and if so, bring focus to the existing tab
	const FGuid AssemblyID = Assembly->GetAssemblyGuid();
	const FTabId* ExistingTab = ManagedTabs.FindKey(AssemblyID);

	if (ExistingTab)
	{
		FGlobalTabmanager::Get()->TryInvokeTab(*ExistingTab);
		return;
	}

	// Try to get the TabID for the next available tab in the map.
	FTabId NewTabId;
	if (!TryGetNextAssemblyTab(NewTabId))
	{
		return;
	}

	// Register a new spawner and invoke a new tab to edit the properties of the assembly asset
	FTabSpawnerEntry& Tmp = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(NewTabId.TabType, FOnSpawnTab::CreateRaw(this, &FCineAssemblyToolsEditorModule::SpawnAssemblyTab, Assembly))
		.SetMenuType(ETabSpawnerMenuType::Hidden);

	FGlobalTabmanager::Get()->TryInvokeTab(NewTabId);

	ManagedTabs[NewTabId] = AssemblyID;
}

bool FCineAssemblyToolsEditorModule::TryGetNextAssemblyTab(FTabId& OutTabId)
{
	// Find the first tab in the map that is not currently mapped to a valid assembly
	for (const TPair<FTabId, FGuid>& TabPair : ManagedTabs)
	{
		if (!TabPair.Value.IsValid())
		{
			OutTabId = TabPair.Key;
			return true;
		}
	}

	// If all tabs are currently mapped, we return false so that no new tab is opened
	UE_LOG(LogCineAssemblyToolsEditorModule, Warning, TEXT("The Cine Assembly tab could not be opened because the maximum number of Assembly tabs are already open."));
	return false;
}

void FCineAssemblyToolsEditorModule::OnAssetDeleted(UObject* Object)
{
	if (const UCineAssembly* Assembly = Cast<UCineAssembly>(Object))
	{
		// Find the entry in the tab map matching the ID of the Assembly being deleted (if there is one)
		if (const FTabId* OpenTabId = ManagedTabs.FindKey(Assembly->GetAssemblyGuid()))
		{
			// Get the open tab that is already open for this assembly and then close it. 
			constexpr bool bInvokeAsInactive = true;
			if (TSharedPtr<SDockTab> AssemblyTab = FGlobalTabmanager::Get()->TryInvokeTab(*OpenTabId, bInvokeAsInactive))
			{
				AssemblyTab->RequestCloseTab();
			}

			return;
		}
	}
}

void FCineAssemblyToolsEditorModule::OnSequenceSet(UMoviePipelineExecutorJob* Job, ULevelSequence* Sequence)
{
	if (Job)
	{
		if (const UCineAssembly* CineAssembly = Cast<UCineAssembly>(Sequence))
		{
			// For our cine assemblies, we want to always use the map associated with the sequence.
			if (CineAssembly->Level.IsValid())
			{
				Job->Map = CineAssembly->Level;
			}
		}
	}
}

IMPLEMENT_MODULE(FCineAssemblyToolsEditorModule, CineAssemblyToolsEditor);

#undef LOCTEXT_NAMESPACE

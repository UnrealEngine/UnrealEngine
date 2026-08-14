// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceDataObjectFixupToolModule.h"

#include "InstanceDataObjectFixupDataStorageFactory.h"
#include "InstanceDataObjectFixupToolStyle.h"
#include "SLoosePropertyFixupTool.h"
#include "SPlaceholderFixupTool.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "UObject/PropertyBagRepository.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupToolModule"

namespace InstanceDataObjectFixupToolModuleLocals
{
	const FName LoosePropertyFixupTabName("LoosePropertyFixupTool");
	const FName PlaceholderFixupTabName("PlaceholderFixupTool");

	bool bEnableLoosePropertyFixupTool = false;

	FAutoConsoleVariableRef CVarEnableLoosePropertyFixupTool(
		TEXT("IDO.LoosePropertyFixupTool.Enable"),
		bEnableLoosePropertyFixupTool,
		TEXT("Enable the loose property fixup tool, for reassigning or discarding saved data that no longer matches a type's properties."),
		ECVF_ReadOnly);

	bool bEnablePlaceholderFixupTool = true;

	FAutoConsoleVariableRef CVarEnablePlaceholderFixupTool(
		TEXT("IDO.PlaceholderFixupTool.Enable"),
		bEnablePlaceholderFixupTool,
		TEXT("Enable the placeholder fixup tool, for recovering data whose type could not be resolved on load."),
		ECVF_ReadOnly);
}

void FInstanceDataObjectFixupToolModule::StartupModule()
{
	FInstanceDataObjectFixupToolStyle::Initialize();

	if (IsLoosePropertyFixupToolEnabled())
	{
		RegisterLoosePropertyTabSpawner();
	}

	if (IsPlaceholderFixupToolEnabled())
	{
		RegisterPlaceholderTabSpawner();
	}

	FEditorDelegates::OnMapOpened.AddRaw(this, &FInstanceDataObjectFixupToolModule::OnMapOpened);

	{
		using namespace UE::Editor::DataStorage;

		if (AreEditorDataStorageFeaturesEnabled())
		{
			OnDataStorageFeaturesEnabled();
		}
		else
		{
			OnEditorDataStorageFeaturesEnabled().AddRaw(this, &FInstanceDataObjectFixupToolModule::OnDataStorageFeaturesEnabled);
		}
	}
}

void FInstanceDataObjectFixupToolModule::ShutdownModule()
{
	{
		using namespace UE::Editor::DataStorage;

		OnEditorDataStorageFeaturesEnabled().RemoveAll(this);
		
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			Storage->OnUpdateCompleted().RemoveAll(this);
		}
	}

	FEditorDelegates::OnMapOpened.RemoveAll(this);

	UnregisterTabSpawners();

	FInstanceDataObjectFixupToolStyle::Shutdown();
}

void FInstanceDataObjectFixupToolModule::RegisterLoosePropertyTabSpawner()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName,
		FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs& Args)
			{
				return CreateLoosePropertyFixupToolTab();
			}))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetDisplayName(LOCTEXT("LoosePropertyFixupTabTitle", "Property Fixup"))
		.SetTooltipText(LOCTEXT("LoosePropertyFixupTabTooltip", "Opens the Property Fixup tool"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Convert"));
}

void FInstanceDataObjectFixupToolModule::RegisterPlaceholderTabSpawner()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName,
		FOnSpawnTab::CreateLambda([](const FSpawnTabArgs& Args) -> TSharedRef<SDockTab>
			{
				TSharedRef<SDockTab> NewTab = SNew(SDockTab)
					.TabRole(ETabRole::NomadTab)
					.Label(LOCTEXT("PlaceholderFixupTabTitle", "Data Recovery"));

				NewTab->SetContent(SNew(SPlaceholderFixupTool, NewTab, Args.GetOwnerWindow()));
				return NewTab;
			}))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetDisplayName(LOCTEXT("PlaceholderFixupTabTitle", "Data Recovery"))
		.SetTooltipText(LOCTEXT("PlaceholderFixupTabTooltip", "Opens the Data Recovery tool"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Swap"));
}

void FInstanceDataObjectFixupToolModule::UnregisterTabSpawners() const
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName);
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName);
	}
}

TSharedRef<SDockTab> FInstanceDataObjectFixupToolModule::CreateLoosePropertyFixupToolTab() const
{
	const TSharedRef<SLoosePropertyFixupTool> FixupTool = SNew(SLoosePropertyFixupTool)
		.SelectedClassPath(PendingClassPath);

	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			FixupTool
		];

	FixupTool->SetDockTab(DockTab);

	return DockTab;
}

bool FInstanceDataObjectFixupToolModule::IsLoosePropertyFixupToolEnabled()
{
	return InstanceDataObjectFixupToolModuleLocals::bEnableLoosePropertyFixupTool;
}

bool FInstanceDataObjectFixupToolModule::IsPlaceholderFixupToolEnabled()
{
	return InstanceDataObjectFixupToolModuleLocals::bEnablePlaceholderFixupTool
		&& UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectSupportEnabled();
}

void FInstanceDataObjectFixupToolModule::OpenLoosePropertyFixupTool(const TOptional<FTopLevelAssetPath>& ClassPath)
{
	if (!IsLoosePropertyFixupToolEnabled())
	{
		return;
	}

	PendingClassPath = ClassPath;

	if (const TSharedPtr<SDockTab> DockTab = FGlobalTabmanager::Get()->TryInvokeTab(InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName))
	{
		DockTab->DrawAttention();
	}
}

void FInstanceDataObjectFixupToolModule::OpenPlaceholderFixupTool()
{
	if (!IsPlaceholderFixupToolEnabled())
	{
		return;
	}

	if (const TSharedPtr<SDockTab> DockTab = FGlobalTabmanager::Get()->TryInvokeTab(InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName))
	{
		DockTab->DrawAttention();
	}
}

void FInstanceDataObjectFixupToolModule::NotifyPlaceholderRemoved()
{
	// Closes the placeholder fixup tab when the last placeholder is removed. The count is deferred to
	// OnDataStorageUpdateCompleted because remove-observers fire before rows are deleted (a count taken now would
	// still include them); deferring also skips transient dips when rows are removed and re-added in one update.
	bCloseTabIfNoPlaceholdersOnNextUpdate = IsPlaceholderFixupToolEnabled();
}

void FInstanceDataObjectFixupToolModule::OnMapOpened(const FString& /*Filename*/, bool /*bAsTemplate*/)
{
	// Opens the placeholder fixup tab after a map containing placeholders finishes loading. The count is deferred
	// to OnDataStorageUpdateCompleted because placeholder rows aren't queryable until the next data-storage update.
	bOpenTabIfAnyPlaceholdersOnNextUpdate = IsPlaceholderFixupToolEnabled();
}

void FInstanceDataObjectFixupToolModule::OnDataStorageFeaturesEnabled()
{
	using namespace UE::Editor::DataStorage;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		Storage->OnUpdateCompleted().AddRaw(this, &FInstanceDataObjectFixupToolModule::OnDataStorageUpdateCompleted);
	}
}

void FInstanceDataObjectFixupToolModule::OnDataStorageUpdateCompleted()
{
	using namespace UE::Editor::DataStorage;

	if (bOpenTabIfAnyPlaceholdersOnNextUpdate || bCloseTabIfNoPlaceholdersOnNextUpdate)
	{
		const bool bOpenTabIfAnyPlaceholders = bOpenTabIfAnyPlaceholdersOnNextUpdate;
		const bool bCloseTabIfNoPlaceholders = bCloseTabIfNoPlaceholdersOnNextUpdate;
		bOpenTabIfAnyPlaceholdersOnNextUpdate = false;
		bCloseTabIfNoPlaceholdersOnNextUpdate = false;

		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (const UInstanceDataObjectFixupDataStorageFactory* Factory = Storage->FindFactory<UInstanceDataObjectFixupDataStorageFactory>())
			{
				const uint32 PlaceholderCount = Storage->RunQuery(Factory->GetPlaceholderCountQueryHandle()).Count;

				if (bOpenTabIfAnyPlaceholders && PlaceholderCount > 0)
				{
					FGlobalTabmanager::Get()->TryInvokeTab(FTabId(InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName));
				}
				else if (bCloseTabIfNoPlaceholders && PlaceholderCount == 0)
				{
					if (const TSharedPtr<SDockTab> PlaceholderFixupTab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName)))
					{
						PlaceholderFixupTab->RequestCloseTab();
					}
				}
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FInstanceDataObjectFixupToolModule, InstanceDataObjectFixupTool)

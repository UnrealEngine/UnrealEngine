// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceDataObjectFixupToolModule.h"

#include "InstanceDataObjectFixupDataStorageFactory.h"
#include "InstanceDataObjectFixupToolStyle.h"
#include "PlaceholderObjectRegistration.h"
#include "SLoosePropertyFixupTool.h"
#include "SPlaceholderFixupTool.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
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
		TEXT("Enable the loose property fixup tool, for reassigning or discarding saved data that no longer matches a type's properties."));

	bool bEnablePlaceholderFixupTool = true;

	FAutoConsoleVariableRef CVarEnablePlaceholderFixupTool(
		TEXT("IDO.PlaceholderFixupTool.Enable"),
		bEnablePlaceholderFixupTool,
		TEXT("Enable the placeholder fixup tool, for recovering data whose type could not be resolved on load."));

	// Changes to these cvars are observed to recompute the enabled state and update tool registration at runtime.
	static const TCHAR* const ToolEnableCVarNames[] =
	{
		TEXT("IDO.Enable"),
		TEXT("IDO.Placeholder.Enable"),
		TEXT("IDO.LoosePropertyFixupTool.Enable"),
		TEXT("IDO.PlaceholderFixupTool.Enable")
	};
}

void FInstanceDataObjectFixupToolModule::StartupModule()
{
	FInstanceDataObjectFixupToolStyle::Initialize();

	PlaceholderRegistration = MakeUnique<FPlaceholderObjectRegistration>();

	RefreshRegistration();

	for (const TCHAR* CVarName : InstanceDataObjectFixupToolModuleLocals::ToolEnableCVarNames)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName))
		{
			CVar->OnChangedDelegate().AddRaw(this, &FInstanceDataObjectFixupToolModule::OnCVarChanged);
		}
	}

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

		PlaceholderRegistration->Unregister();
		PlaceholderRegistration.Reset();
	}

	for (const TCHAR* CVarName : InstanceDataObjectFixupToolModuleLocals::ToolEnableCVarNames)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CVarName))
		{
			CVar->OnChangedDelegate().RemoveAll(this);
		}
	}

	UnregisterLoosePropertyTabSpawner();
	UnregisterPlaceholderTabSpawner();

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
			}),
		FCanSpawnTab::CreateLambda([this](const FSpawnTabArgs& Args)
			{
				return CachedPlaceholderCount > 0;
			}))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetDisplayName(LOCTEXT("PlaceholderFixupTabTitle", "Data Recovery"))
		.SetTooltipText(LOCTEXT("PlaceholderFixupTabTooltip", "Opens the Data Recovery tool"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Swap"));
}

void FInstanceDataObjectFixupToolModule::UnregisterLoosePropertyTabSpawner() const
{
	if (FSlateApplication::IsInitialized())
	{
		if (const TSharedPtr<SDockTab> LiveTab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName)))
		{
			LiveTab->RequestCloseTab();
		}

		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(InstanceDataObjectFixupToolModuleLocals::LoosePropertyFixupTabName);
	}
}

void FInstanceDataObjectFixupToolModule::UnregisterPlaceholderTabSpawner() const
{
	if (FSlateApplication::IsInitialized())
	{
		if (const TSharedPtr<SDockTab> LiveTab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName)))
		{
			LiveTab->RequestCloseTab();
		}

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

void FInstanceDataObjectFixupToolModule::OpenPlaceholderFixupTool(UE::Editor::DataStorage::RowHandle RowToSelect)
{
	if (IsPlaceholderFixupToolEnabled())
	{
		RowToSelectOnNextUpdate = RowToSelect;
		RequestOpenTabIfAnyPlaceholders();
	}
}

void FInstanceDataObjectFixupToolModule::RequestCloseTabIfNoPlaceholders()
{
	// The count is deferred to include all placeholders added or removed during the current update.
	bCloseTabIfNoPlaceholdersOnNextUpdate = IsPlaceholderFixupToolEnabled();
}

void FInstanceDataObjectFixupToolModule::RequestOpenTabIfAnyPlaceholders()
{
	// The count is deferred to include all placeholders added or removed during the current update.
	bOpenTabIfAnyPlaceholdersOnNextUpdate = IsPlaceholderFixupToolEnabled();
}

void FInstanceDataObjectFixupToolModule::OnCVarChanged(IConsoleVariable* /*Variable*/)
{
	RefreshRegistration();
}

void FInstanceDataObjectFixupToolModule::RefreshRegistration()
{
	using namespace UE::Editor::DataStorage;

	// If data storage is not yet initialized we only register the tab spawners. When data storage 
	// initializes the factory will have its RegisterQueries method called and query registration will converge. 
	ICoreProvider* Storage = AreEditorDataStorageFeaturesEnabled() ? GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName) : nullptr;
	UInstanceDataObjectFixupDataStorageFactory* Factory = Storage ? Storage->FindFactory<UInstanceDataObjectFixupDataStorageFactory>() : nullptr;

	const bool bIsPlaceholderSupportEnabled = UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectSupportEnabled();
	if (Storage && !bIsPlaceholderSupportEnabled && PlaceholderRegistration->IsRegistered())
	{
		PlaceholderRegistration->Unregister();
	}

	const bool bLoosePropertyToolEnabled = IsLoosePropertyFixupToolEnabled();

	if (bLoosePropertyToolEnabled != bLoosePropertyToolRegistered)
	{
		if (bLoosePropertyToolEnabled)
		{
			RegisterLoosePropertyTabSpawner();

			if (Storage && Factory)
			{
				Factory->RegisterLoosePropertyToolQueries(*Storage);
			}
		}
		else
		{
			UnregisterLoosePropertyTabSpawner();

			if (Storage && Factory)
			{
				Factory->UnregisterLoosePropertyToolQueries(*Storage);
			}
		}

		bLoosePropertyToolRegistered = bLoosePropertyToolEnabled;
	}

	const bool bPlaceholderToolEnabled = IsPlaceholderFixupToolEnabled();

	if (bPlaceholderToolEnabled != bPlaceholderToolRegistered)
	{
		if (bPlaceholderToolEnabled)
		{
			RegisterPlaceholderTabSpawner();

			if (Storage && Factory)
			{
				Factory->RegisterPlaceholderToolQueries(*Storage);

				RequestOpenTabIfAnyPlaceholders();
			}
		}
		else
		{
			UnregisterPlaceholderTabSpawner();

			if (Storage && Factory)
			{
				Factory->UnregisterPlaceholderToolQueries(*Storage);
			}

			bOpenTabIfAnyPlaceholdersOnNextUpdate = false;
			bCloseTabIfNoPlaceholdersOnNextUpdate = false;
			RowToSelectOnNextUpdate = InvalidRowHandle;
		}

		bPlaceholderToolRegistered = bPlaceholderToolEnabled;
	}

	if (Storage && bIsPlaceholderSupportEnabled && !PlaceholderRegistration->IsRegistered())
	{
		if (ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
		{
			PlaceholderRegistration->Register(*Storage, *Compatibility);
		}
	}
}

void FInstanceDataObjectFixupToolModule::OnDataStorageFeaturesEnabled()
{
	using namespace UE::Editor::DataStorage;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		Storage->OnUpdateCompleted().AddRaw(this, &FInstanceDataObjectFixupToolModule::OnDataStorageUpdateCompleted);
	}

	RefreshRegistration();
}

void FInstanceDataObjectFixupToolModule::OnDataStorageUpdateCompleted()
{
	using namespace UE::Editor::DataStorage;

	if (bOpenTabIfAnyPlaceholdersOnNextUpdate || bCloseTabIfNoPlaceholdersOnNextUpdate)
	{
		const bool bOpenTabIfAnyPlaceholders = bOpenTabIfAnyPlaceholdersOnNextUpdate;
		const bool bCloseTabIfNoPlaceholders = bCloseTabIfNoPlaceholdersOnNextUpdate;
		const RowHandle RowToSelect = RowToSelectOnNextUpdate;
		bOpenTabIfAnyPlaceholdersOnNextUpdate = false;
		bCloseTabIfNoPlaceholdersOnNextUpdate = false;
		RowToSelectOnNextUpdate = InvalidRowHandle;

		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (const UInstanceDataObjectFixupDataStorageFactory* Factory = Storage->FindFactory<UInstanceDataObjectFixupDataStorageFactory>())
			{
				CachedPlaceholderCount = Storage->RunQuery(Factory->GetPlaceholderCountQueryHandle()).Count;

				if (bOpenTabIfAnyPlaceholders && CachedPlaceholderCount > 0)
				{
					const TSharedPtr<SDockTab> PlaceholderFixupTab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(InstanceDataObjectFixupToolModuleLocals::PlaceholderFixupTabName));
					if (PlaceholderFixupTab.IsValid() && Storage->IsRowAvailable(RowToSelect))
					{
						StaticCastSharedRef<SPlaceholderFixupTool>(PlaceholderFixupTab->GetContent())->SelectRow(RowToSelect);
					}
				}
				else if (bCloseTabIfNoPlaceholders && CachedPlaceholderCount == 0)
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

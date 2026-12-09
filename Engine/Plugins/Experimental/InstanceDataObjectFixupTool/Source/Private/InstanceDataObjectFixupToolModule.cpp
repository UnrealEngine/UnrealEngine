// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstanceDataObjectFixupToolModule.h"

#include "InstanceDataObjectFixupDataStorageFactory.h"
#include "InstanceDataObjectFixupToolStyle.h"
#include "PlaceholderObjectRegistration.h"
#include "SLoosePropertyFixupTool.h"
#include "SPlaceholderFixupTool.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Algo/AnyOf.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "HAL/IConsoleManager.h"
#include "IDetailsView.h"
#include "IDetailTreeNode.h"
#include "Misc/App.h"
#include "Misc/NamePermissionList.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "UnsavedAssetsTrackerModule.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UnrealType.h"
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

	bool bPromptToSaveOnPlaceholderFixupToolClose = true;

	FAutoConsoleVariableRef CVarPromptToSaveOnPlaceholderFixupToolClose(
		TEXT("IDO.PlaceholderFixupTool.PromptToSaveOnClose"),
		bPromptToSaveOnPlaceholderFixupToolClose,
		TEXT("Prompt to save unsaved assets when the placeholder fixup tool auto-closes after placeholders were replaced or deleted with it."));

	// Changes to these cvars are observed to recompute the enabled state and update tool registration at runtime.
	static const TCHAR* const ToolEnableCVarNames[] =
	{
		TEXT("IDO.Enable"),
		TEXT("IDO.Placeholder.Enable"),
		TEXT("IDO.LoosePropertyFixupTool.Enable"),
		TEXT("IDO.PlaceholderFixupTool.Enable")
	};

	// The placeholder the property currently holds, or nullptr (including when the selection has multiple values).
	const UObject* GetPlaceholderPropertyValue(const TSharedPtr<IPropertyHandle>& PropertyHandle)
	{
		const UObject* Value = nullptr;

		if (PropertyHandle.IsValid()
			&& PropertyHandle->IsValidHandle()
			&& PropertyHandle->GetValue(Value) == FPropertyAccess::Success
			&& UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Value))
		{
			return Value;
		}

		return nullptr;
	}

	UE::Editor::DataStorage::RowHandle FindPlaceholderRow(const UObject* Placeholder)
	{
		using namespace UE::Editor::DataStorage;

		if (Placeholder != nullptr)
		{
			if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
			{
				return Compatibility->FindRowWithCompatibleObject(Placeholder);
			}
		}

		return InvalidRowHandle;
	}

	void OpenPlaceholderFixupToolForProperty(TSharedPtr<IPropertyHandle> PropertyHandle)
	{
		if (FInstanceDataObjectFixupToolModule* Module = FInstanceDataObjectFixupToolModule::GetPtr())
		{
			Module->OpenPlaceholderFixupTool(FindPlaceholderRow(GetPlaceholderPropertyValue(PropertyHandle)));
		}
	}

	bool CanOpenPlaceholderFixupToolForProperty(TSharedPtr<IPropertyHandle> PropertyHandle)
	{
		using namespace UE::Editor::DataStorage;

		return FInstanceDataObjectFixupToolModule::IsPlaceholderFixupToolEnabled()
			&& FGlobalTabmanager::Get()->GetTabPermissionList()->PassesFilter(PlaceholderFixupTabName)
			&& FindPlaceholderRow(GetPlaceholderPropertyValue(PropertyHandle)) != InvalidRowHandle;
	}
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
	UnregisterPlaceholderPropertyRowExtension();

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

void FInstanceDataObjectFixupToolModule::RequestSavePromptOnCloseTabIfNoPlaceholders()
{
	bIsSavePromptRequested = IsPlaceholderFixupToolEnabled();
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
			bIsSavePromptRequested = false;
		}

		bPlaceholderToolRegistered = bPlaceholderToolEnabled;
	}

	if (bIsPlaceholderSupportEnabled != bIsPlaceholderPropertyRowExtensionRegistered)
	{
		if (bIsPlaceholderSupportEnabled)
		{
			RegisterPlaceholderPropertyRowExtension();
		}
		else
		{
			UnregisterPlaceholderPropertyRowExtension();
		}

		bIsPlaceholderPropertyRowExtensionRegistered = bIsPlaceholderSupportEnabled;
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

						if (bIsSavePromptRequested)
						{
							// Saving collects garbage and runs a modal loop, neither of which may happen inside the data storage tick.
							ExecuteOnGameThread(TEXT("PlaceholderFixupToolSavePrompt"), []()
								{
									if (InstanceDataObjectFixupToolModuleLocals::bPromptToSaveOnPlaceholderFixupToolClose
										&& !FApp::IsUnattended()
										&& !UE::IsRunningUnattendedScript())
									{
										FUnsavedAssetsTrackerModule::Get().PromptToSavePackages();
									}
								});
						}
					}

					bIsSavePromptRequested = false;
				}
			}
		}
	}
}

void FInstanceDataObjectFixupToolModule::RegisterPlaceholderPropertyRowExtension()
{
	FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").GetGlobalRowExtensionDelegate()
		.AddRaw(this, &FInstanceDataObjectFixupToolModule::HandlePlaceholderPropertyRowExtension);
}

void FInstanceDataObjectFixupToolModule::UnregisterPlaceholderPropertyRowExtension() const
{
	if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyEditorModule->GetGlobalRowExtensionDelegate().RemoveAll(this);
	}
}

void FInstanceDataObjectFixupToolModule::HandlePlaceholderPropertyRowExtension(const FOnGenerateGlobalRowExtensionArgs& Args, TArray<FPropertyRowExtensionButton>& OutExtensions)
{
	const TSharedPtr<IPropertyHandle> PropertyHandle = Args.PropertyHandle;
	if (!PropertyHandle.IsValid() 
		|| CastField<FObjectProperty>(PropertyHandle->GetProperty()) == nullptr)
	{
		return;
	}

	if (InstanceDataObjectFixupToolModuleLocals::GetPlaceholderPropertyValue(PropertyHandle) == nullptr)
	{
		return;
	}

	// Owners under overridable serialization (Scene Graph) show their own placeholder alert.
	TArray<UObject*> OwnerObjects;
	PropertyHandle->GetOuterObjects(OwnerObjects);
	const bool bOwnerHasOverridableSerializationEnabled = Algo::AnyOf(OwnerObjects, [](const UObject* Owner)
		{
			return Owner && FOverridableManager::Get().IsEnabled(Owner);
		});
	if (bOwnerHasOverridableSerializationEnabled)
	{
		return;
	}

	FPropertyRowExtensionButton& Alert = OutExtensions.AddDefaulted_GetRef();
	Alert.Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Error.Solid");
	Alert.Label = LOCTEXT("PlaceholderRowAlertLabel", "Placeholder");
	Alert.ToolTip = LOCTEXT("PlaceholderRowAlertToolTip",
		"An error was encountered while loading this object and a placeholder was provided instead.\n"
		"This is likely due to a Verse compilation error or a renamed Verse class.\n"
		"To fix this, you can fix your Verse code and/or rename the Verse class back to the original name.");
	Alert.UIAction = FUIAction(
		FExecuteAction::CreateStatic(&InstanceDataObjectFixupToolModuleLocals::OpenPlaceholderFixupToolForProperty, PropertyHandle),
		FCanExecuteAction::CreateStatic(&InstanceDataObjectFixupToolModuleLocals::CanOpenPlaceholderFixupToolForProperty, PropertyHandle),
		FGetActionCheckState(),
		FIsActionButtonVisible::CreateLambda([PropertyHandle]()
		{
			return InstanceDataObjectFixupToolModuleLocals::GetPlaceholderPropertyValue(PropertyHandle) != nullptr;
		}));

	// The right column of a details view defaults to 22 units: room for one button (Reset-to-Default).
	// A second button needs twice that amount in order to not get clipped.
	constexpr float RightColumnMinWidthWithAlert = 44.f;
	if (const TSharedPtr<IDetailTreeNode> OwnerTreeNode = Args.OwnerTreeNode.Pin())
	{
		const TSharedPtr<IDetailsView> DetailsView = OwnerTreeNode->GetNodeDetailsViewSharedPtr();
		if (DetailsView.IsValid() 
			&& DetailsView->GetRightColumnMinWidth() < RightColumnMinWidthWithAlert)
		{
			DetailsView->SetRightColumnMinWidth(RightColumnMinWidthWithAlert);
			DetailsView->RequestForceRefresh();
		}
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FInstanceDataObjectFixupToolModule, InstanceDataObjectFixupTool)

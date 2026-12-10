// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ClassViewerModule.h"

#include "ClassViewerFilter.h"
#include "ClassViewerProjectSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ISettingsModule.h"
#include "Internationalization/Internationalization.h"
#include "Modules/ModuleManager.h"
#include "SClassViewer.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "ClassViewer"

IMPLEMENT_MODULE( FClassViewerModule, ClassViewer );

DEFINE_LOG_CATEGORY(LogEditorClassViewer);

namespace UE::ClassViewer::Private
{
	/** The registered global filter and the owned ones: a class must pass all of them. */
	class FCombinedGlobalClassViewerFilter : public IClassViewerFilter
	{
	public:
		FCombinedGlobalClassViewerFilter(const TSharedPtr<IClassViewerFilter>& InRegisteredFilter, const TMap<FName, TSharedRef<IClassViewerFilter>>& InOwnedFilters)
			: RegisteredFilter(InRegisteredFilter)
		{
			InOwnedFilters.GenerateValueArray(OwnedFilters);
		}

		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			if (RegisteredFilter.IsValid() && !RegisteredFilter->IsClassAllowed(InInitOptions, InClass, InFilterFuncs))
			{
				return false;
			}
			for (const TSharedRef<IClassViewerFilter>& OwnedFilter : OwnedFilters)
			{
				if (!OwnedFilter->IsClassAllowed(InInitOptions, InClass, InFilterFuncs))
				{
					return false;
				}
			}
			return true;
		}

		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			if (RegisteredFilter.IsValid() && !RegisteredFilter->IsUnloadedClassAllowed(InInitOptions, InUnloadedClassData, InFilterFuncs))
			{
				return false;
			}
			for (const TSharedRef<IClassViewerFilter>& OwnedFilter : OwnedFilters)
			{
				if (!OwnedFilter->IsUnloadedClassAllowed(InInitOptions, InUnloadedClassData, InFilterFuncs))
				{
					return false;
				}
			}
			return true;
		}

		const TSharedPtr<IClassViewerFilter> RegisteredFilter;

	private:
		TArray<TSharedRef<IClassViewerFilter>> OwnedFilters;
	};
}

namespace ClassViewerModule
{
	static const FName ClassViewerApp = FName("ClassViewerApp");
}

TSharedRef<SDockTab> CreateClassPickerTab( const FSpawnTabArgs& Args )
{
	FClassViewerInitializationOptions InitOptions;
	InitOptions.Mode = EClassViewerMode::ClassBrowsing;
	InitOptions.DisplayMode = EClassViewerDisplayMode::TreeView;
	// Default the tab to "Placeable Only", which implies "Actors Only"
	InitOptions.bIsPlaceableOnly = true;
	InitOptions.bIsActorsOnly = true;

	return SNew(SDockTab)
		.TabRole( ETabRole::NomadTab )
		[
			SNew( SClassViewer, InitOptions )
			.OnClassPickedDelegate(FOnClassPicked())
		];
}


void FClassViewerModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner( ClassViewerModule::ClassViewerApp, FOnSpawnTab::CreateStatic( &CreateClassPickerTab ) )
		.SetDisplayName( NSLOCTEXT("ClassViewerApp", "TabTitle", "Class Viewer") )
		.SetTooltipText( NSLOCTEXT("ClassViewerApp", "TooltipText", "Displays all classes that exist within this project.") )
		.SetGroup( WorkspaceMenu::GetMenuStructure().GetToolsCategory() )
		.SetIcon( FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassViewer.TabIcon") );

	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (SettingsModule != nullptr)
	{
		// ClassViewer Editor Settings
		SettingsModule->RegisterSettings("Project", "Editor", "ClassViewer",
			LOCTEXT("ClassViewerSettingsName", "Class Viewer"),
			LOCTEXT("ClassViewerSettingsDescription", "Configure options for the Class Viewer."),
			GetMutableDefault<UClassViewerProjectSettings>()
			);
	}

}

void FClassViewerModule::ShutdownModule()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner( ClassViewerModule::ClassViewerApp );
	}

	// Unregister the setting
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");

	if (SettingsModule != nullptr)
	{
		SettingsModule->UnregisterSettings("Project", "Editor", "ClassViewer");
	}

	SClassViewer::DestroyClassHierarchy();
}


/**
 * Creates a class viewer widget
 *
 * @param	InitOptions						Programmer-driven configuration for this widget instance
 * @param	OnClassPickedDelegate			Optional callback when a class is selected in 'class picking' mode
 *
 * @return	New class viewer widget
 */
TSharedRef<SWidget> FClassViewerModule::CreateClassViewer(const FClassViewerInitializationOptions& InitOptions, const FOnClassPicked& OnClassPickedDelegate )
{
	return SNew( SClassViewer, InitOptions )
			.OnClassPickedDelegate(OnClassPickedDelegate);
}

TSharedRef<IClassViewerFilter> FClassViewerModule::CreateClassFilter(const FClassViewerInitializationOptions& InitOptions)
{
	return TSharedRef<IClassViewerFilter>(new FClassViewerFilter(InitOptions));
}

TSharedRef<FClassViewerFilterFuncs> FClassViewerModule::CreateFilterFuncs()
{
	return TSharedRef<FClassViewerFilterFuncs>(new FClassViewerFilterFuncs());
}

void FClassViewerModule::RegisterGlobalClassViewerFilter(const TSharedRef<IClassViewerFilter>& Filter)
{
	GlobalClassViewerFilter = Filter;

	// Callers that save GetGlobalClassViewerFilter and register it back later hand in a combined filter:
	// keep only the filter that was registered when they read it, or the owned filters would apply twice and never go away.
	for (const TWeakPtr<IClassViewerFilter>& IssuedFilter : IssuedCombinedGlobalClassViewerFilters)
	{
		if (IssuedFilter.Pin() == Filter)
		{
			GlobalClassViewerFilter = StaticCastSharedRef<UE::ClassViewer::Private::FCombinedGlobalClassViewerFilter>(Filter)->RegisteredFilter;
			break;
		}
	}

	UpdateCombinedGlobalClassViewerFilter();
	OnGlobalClassViewerFilterModified.Broadcast();
}

const TSharedPtr<IClassViewerFilter>& FClassViewerModule::GetGlobalClassViewerFilter()
{
	return CombinedGlobalClassViewerFilter.IsValid() ? CombinedGlobalClassViewerFilter : GlobalClassViewerFilter;
}

void FClassViewerModule::AddOwnedGlobalClassViewerFilter(FName Owner, const TSharedRef<IClassViewerFilter>& Filter)
{
	OwnedGlobalClassViewerFilters.Add(Owner, Filter);
	UpdateCombinedGlobalClassViewerFilter();
	OnGlobalClassViewerFilterModified.Broadcast();
}

void FClassViewerModule::RemoveOwnedGlobalClassViewerFilter(FName Owner)
{
	if (OwnedGlobalClassViewerFilters.Remove(Owner) > 0)
	{
		UpdateCombinedGlobalClassViewerFilter();
		OnGlobalClassViewerFilterModified.Broadcast();
	}
}

void FClassViewerModule::UpdateCombinedGlobalClassViewerFilter()
{
	IssuedCombinedGlobalClassViewerFilters.RemoveAll([](const TWeakPtr<IClassViewerFilter>& IssuedFilter) { return !IssuedFilter.IsValid(); });

	if (OwnedGlobalClassViewerFilters.IsEmpty())
	{
		CombinedGlobalClassViewerFilter.Reset();
		return;
	}

	CombinedGlobalClassViewerFilter = MakeShared<UE::ClassViewer::Private::FCombinedGlobalClassViewerFilter>(GlobalClassViewerFilter, OwnedGlobalClassViewerFilters);
	IssuedCombinedGlobalClassViewerFilters.Add(CombinedGlobalClassViewerFilter);
}

#undef LOCTEXT_NAMESPACE

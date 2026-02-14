// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/GizmoPerStateValueCustomization.h"
#include "Customizations/TransformGizmoEditorSettingsCustomization.h"
#include "DetailsViewArgs.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorTRSSettings.h"
#include "Framework/Docking/TabManager.h"
#include "IPropertyChangeListener.h"
#include "IStructureDetailsView.h"
#include "Misc/NotifyHook.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Settings/EditorStyleSettings.h"
#include "Styling/AppStyle.h"
#include "TransformGizmoEditorSettings.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SGizmoSettings.h"
#include "Widgets/SGizmoTree.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "FEditorTRSGizmoSettingsModule"

class FEditorTRSGizmoSettingsModule
	: public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override
	{
		if (!IsRunningCommandlet())
		{
			RegisterConsoleCommands();
			RegisterCustomizations();
			RegisterTabs();
		}
	}

	virtual void ShutdownModule() override
	{
		if (!IsRunningCommandlet())
		{
			UnregisterTabs();
			UnregisterCustomizations();

			// Cleanup commands
			UnregisterConsoleCommands();
		}
	}

	//~ End IModuleInterface

private:
	void RegisterTabs()
	{
		TSharedRef<FGlobalTabmanager> GlobalTabManager = FGlobalTabmanager::Get();

		GlobalTabManager->RegisterNomadTabSpawner(
				GizmoSettingsTabId,
				FOnSpawnTab::CreateLambda(
					[this](const FSpawnTabArgs&)
					{
						TSharedRef<SDockTab> DockTab =
							SNew(SDockTab)
							.TabRole(ETabRole::NomadTab)
							.Content()
							[
								SNew(SGizmoSettings)
							];

						return DockTab;
					}
				)
			)
			.SetDisplayName(LOCTEXT("GizmoSettingsTabName", "Gizmo Settings"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCategory())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"))
			.SetAutoGenerateMenuEntry(false); // Only show via console command

		GlobalTabManager->RegisterNomadTabSpawner(
			GizmoTreeTabId,
			FOnSpawnTab::CreateLambda(
				[this](const FSpawnTabArgs&)
				{
					TSharedRef<SDockTab> DockTab =
						SNew(SDockTab)
						.TabRole(ETabRole::NomadTab)
						.Content()
						[
							SNew(SGizmoTree)
						];

					return DockTab;
				}
			)
		)
		.SetDisplayName(LOCTEXT("GizmoTreeTabName", "Gizmo Tree"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"))
		.SetAutoGenerateMenuEntry(false); // Only show via console command
	}

	void UnregisterTabs()
	{
		const TSharedRef<FGlobalTabmanager> GlobalTabManager = FGlobalTabmanager::Get();

		GlobalTabManager->UnregisterNomadTabSpawner(GizmoSettingsTabId);
		GlobalTabManager->UnregisterNomadTabSpawner(GizmoTreeTabId);

		WeakGizmoSettingsTab.Reset();
		WeakGizmoTreeTab.Reset();
	}

	void RegisterCustomizations()
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		if (!EditorStyleSettingChangedHandle.IsValid())
		{
			UEditorStyleSettings* EditorStyleSettings = GetMutableDefault<UEditorStyleSettings>();
			EditorStyleSettingChangedHandle = EditorStyleSettings->OnSettingChanged()
			.AddLambda([](const FName InPropertyName)
			{
				if (InPropertyName == GET_MEMBER_NAME_CHECKED(UEditorStyleSettings, XAxisColor)
					|| InPropertyName == GET_MEMBER_NAME_CHECKED(UEditorStyleSettings, YAxisColor)
					|| InPropertyName == GET_MEMBER_NAME_CHECKED(UEditorStyleSettings, ZAxisColor))
				{
					// Notify the GizmoManager that a dependent property has changed
					const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
					UEditorInteractiveGizmoManager::OnGizmosParametersChangedDelegate().Broadcast(Settings->GizmosParameters);
				}
			});
		}

		PropertyEditorModule.RegisterCustomClassLayout(
			UTransformGizmoEditorSettings::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FTransformGizmoEditorSettingsCustomization::MakeInstance));

		// PropertyEditorModule.RegisterCustomPropertyTypeLayout(
		// 	"GizmoPerStateValueDouble",
		// 	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&TGizmoPerStateValueCustomization<FGizmoPerStateValueDouble>::MakeInstance));
		//
		// PropertyEditorModule.RegisterCustomPropertyTypeLayout(
		// 	"GizmoPerStateValueLinearColor",
		// 	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&TGizmoPerStateValueCustomization<FGizmoPerStateValueLinearColor>::MakeInstance));
		//
		// PropertyEditorModule.RegisterCustomPropertyTypeLayout(
		// 	"GizmoPerStateValueMaterialVariant",
		// 	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&TGizmoPerStateValueCustomization<FGizmoPerStateValueMaterialVariant>::MakeInstance));

		// Sections
		{
			// Shared
			{
				TSharedRef<FPropertySection> SharedSection = PropertyEditorModule.FindOrCreateSection(
				UEditorTRSSettings::StaticClass()->GetFName(),
				TEXT("Shared"),
				FText::FromString(TEXT("Shared")),
				-5);

				SharedSection->AddCategory("Shared");
			}

			// Translate
			{
				TSharedRef<FPropertySection> TranslateSection = PropertyEditorModule.FindOrCreateSection(
				UEditorTRSSettings::StaticClass()->GetFName(),
					TEXT("Translate"),
					FText::FromString(TEXT("Translate")),
					-1);

				TranslateSection->AddCategory("Translate");
			}

			// Rotate
			{
				TSharedRef<FPropertySection> RotateSection = PropertyEditorModule.FindOrCreateSection(
				UEditorTRSSettings::StaticClass()->GetFName(),
					TEXT("Rotate"),
					FText::FromString(TEXT("Rotate")));

				RotateSection->AddCategory("Rotate");
			}

			// Scale
			{
				TSharedRef<FPropertySection> ScaleSection = PropertyEditorModule.FindOrCreateSection(
					UEditorTRSSettings::StaticClass()->GetFName(),
					TEXT("Scale"),
					FText::FromString(TEXT("Scale")),
					1);

				ScaleSection->AddCategory("Scale");
			}
		}
	}

	void UnregisterCustomizations()
	{
		const FName PropertyEditorModuleName("PropertyEditor");
		if (FModuleManager::Get().IsModuleLoaded(PropertyEditorModuleName))
		{
			if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::Get().GetModulePtr<FPropertyEditorModule>(PropertyEditorModuleName))
			{
				const FName TransformGizmoEditorSettingsClassName = UTransformGizmoEditorSettings::StaticClass()->GetFName();
				PropertyEditorModule->UnregisterCustomClassLayout(TransformGizmoEditorSettingsClassName);
			}
		}

		if (EditorStyleSettingChangedHandle.IsValid())
		{
			const FName UnrealEdModuleName("UnrealEd");
			if (FModuleManager::Get().IsModuleLoaded(UnrealEdModuleName))
			{
				if (UEditorStyleSettings* EditorStyleSettings = GetMutableDefault<UEditorStyleSettings>())
				{
					EditorStyleSettings->OnSettingChanged().Remove(EditorStyleSettingChangedHandle);
				
				}	
			}

			EditorStyleSettingChangedHandle.Reset();
		}
	}

	/** Called from StartupModule and sets up console commands for the plugin via IConsoleManager */
	void RegisterConsoleCommands()
	{
		ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("Gizmos.ShowSettings"),
			TEXT("Displays a window listing hidden settings for Gizmos"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FEditorTRSGizmoSettingsModule::ExecuteShowSettings),
			ECVF_Default
		));

		ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("Gizmos.ShowTree"),
			TEXT("Displays a window with various debug options for Gizmos"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FEditorTRSGizmoSettingsModule::ExecuteShowGizmoTree),
			ECVF_Default
		));
	}
	
	/** Called from ShutdownModule and clears out previously registered console commands */
	void UnregisterConsoleCommands()
	{
		for (IConsoleObject* Cmd : ConsoleCommands)
		{
			IConsoleManager::Get().UnregisterConsoleObject(Cmd);
		}

		ConsoleCommands.Empty();
	}
	
	void ExecuteShowSettings(const TArray<FString>& InArgs)
	{
		if (!WeakGizmoSettingsTab.IsValid())
		{
			WeakGizmoSettingsTab = FGlobalTabmanager::Get()->TryInvokeTab(GizmoSettingsTabId.Resolve());
		}
	}

	void ExecuteShowGizmoTree(const TArray<FString>& InArgs)
	{
		if (!WeakGizmoTreeTab.IsValid())
		{
			WeakGizmoTreeTab = FGlobalTabmanager::Get()->TryInvokeTab(GizmoTreeTabId.Resolve()); 
		}
	}

private:
	static const FLazyName GizmoSettingsTabId;
	static const FLazyName GizmoTreeTabId;

	TArray<IConsoleObject*> ConsoleCommands;

	TWeakPtr<SDockTab> WeakGizmoSettingsTab;
	TWeakPtr<SDockTab> WeakGizmoTreeTab;

	// For UEditorStyleSettings
	FDelegateHandle EditorStyleSettingChangedHandle;
};

const FLazyName FEditorTRSGizmoSettingsModule::GizmoSettingsTabId = TEXT("GizmoSettings");
const FLazyName FEditorTRSGizmoSettingsModule::GizmoTreeTabId = TEXT("GizmoTree");

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEditorTRSGizmoSettingsModule, EditorTRSGizmoSettings);

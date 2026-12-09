// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AgentPluginToolset/AgentPluginToolsetSettings.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IDetailCustomization.h"
#include "Internationalization/Internationalization.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SAgentPluginDirectorySettings.h"

namespace UE::AgentPluginToolsetEditor::Private
{
	// Applies changed directories and refreshes open panels through the property change notification.
	void NotifyAgentPluginDirectoriesChanged(UAgentPluginToolsetSettings& Settings)
	{
		FPropertyChangedEvent ChangedEvent(FindFProperty<FProperty>(UAgentPluginToolsetSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UAgentPluginToolsetSettings, AgentPluginDirectories)));
		Settings.PostEditChangeProperty(ChangedEvent);
	}

	// Shows the directory panel in the settings details view in place of the array editor for AgentPluginDirectories.
	class FSettingsCustomization : public IDetailCustomization
	{
	public:
		// Hides the row for AgentPluginDirectories and adds a row that contains the directory panel.
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			const TSharedRef<IPropertyHandle> DirectoriesProperty = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UAgentPluginToolsetSettings, AgentPluginDirectories));
			DetailBuilder.HideProperty(DirectoriesProperty);

			UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
			const TSharedRef<UE::AgentPluginToolset::SAgentPluginDirectorySettings> DirectoryPanel = SNew(UE::AgentPluginToolset::SAgentPluginDirectorySettings)
				.AgentPluginDirectories(Settings->GetAgentPluginDirectoryPaths())
				.BrowseStartDirectory(FPaths::RootDir())
				// Saves and applies the directories the user edited in the panel.
				.OnAgentPluginDirectoriesChanged_Lambda([](const TArray<FString>& Directories)
				{
					GetMutableDefault<UAgentPluginToolsetSettings>()->SetAgentPluginDirectoryPaths(Directories);
				});

			// Reloads the panel after a change from outside the panel. The binding expires with the panel, so the lambda
			// captures the panel by raw pointer.
			UE::AgentPluginToolset::SAgentPluginDirectorySettings* DirectoryPanelPtr = &DirectoryPanel.Get();
			Settings->OnSettingChanged().AddSPLambda(DirectoryPanelPtr, [DirectoryPanelPtr](UObject*, FPropertyChangedEvent&)
			{
				DirectoryPanelPtr->SetAgentPluginDirectories(GetDefault<UAgentPluginToolsetSettings>()->GetAgentPluginDirectoryPaths());
			});

			// A fixed height keeps the panel's own scroll boxes scrolling, because a details row grows to fit its content.
			DetailBuilder.EditCategory(DirectoriesProperty->GetDefaultCategoryName()).AddCustomRow(DirectoriesProperty->GetPropertyDisplayName()).WholeRowContent()[SNew(SBox).HeightOverride(480.0f)[DirectoryPanel]];
		}
	};

	class FModule : public IModuleInterface
	{
	public:
		// Applies the saved directories, then registers the details customization and the settings section.
		virtual void StartupModule() override
		{
			UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
			Settings->ApplySettings();

			SettingsContainerName = Settings->GetContainerName();
			SettingsCategoryName = Settings->GetCategoryName();
			SettingsSectionName = Settings->GetSectionName();
			SettingsClassName = Settings->GetClass()->GetFName();
			FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).RegisterCustomClassLayout(SettingsClassName, FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization> { return MakeShared<FSettingsCustomization>(); }));

			// ConfigSettingsToolset reads and edits a section through its settings object.
			const TSharedPtr<ISettingsSection> Section = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings")).RegisterSettings(SettingsContainerName, SettingsCategoryName, SettingsSectionName, Settings->GetSectionText(), Settings->GetSectionDescription(), Settings);
			if (!Section.IsValid())
			{
				return;
			}
			// Restores default directories from the config section selected by OverrideConfigSection.
			// FSettingsSection::ResetDefaults clears the section named after the class.
			// Each callback looks up the default object because class reinstancing replaces that object.
			Section->OnResetDefaults().BindLambda([]()
			{
				UAgentPluginToolsetSettings* CurrentSettings = GetMutableDefault<UAgentPluginToolsetSettings>();
				FString ConfigSectionName;
				CurrentSettings->OverrideConfigSection(ConfigSectionName);
				const FString ConfigFilename = CurrentSettings->GetClass()->GetConfigName();
				GConfig->EmptySection(*ConfigSectionName, ConfigFilename);
				// EmptySection writes the file only when it removes a section, and the reload discards changes that are not on disk.
				GConfig->Flush(false, ConfigFilename);
				FConfigContext::ForceReloadIntoGConfig().Load(*FPaths::GetBaseFilename(ConfigFilename));
				CurrentSettings->AgentPluginDirectories.Reset();
				CurrentSettings->ReloadConfig();
				NotifyAgentPluginDirectoriesChanged(*CurrentSettings);
				return true;
			});
			// Loads, saves, and applies the imported directories. FSettingsSection::Import only loads the properties.
			// Import All in SSettingsEditor calls the section's Import without calling Save.
			Section->OnImport().BindLambda([](const FString& Filename)
			{
				UAgentPluginToolsetSettings* CurrentSettings = GetMutableDefault<UAgentPluginToolsetSettings>();
				CurrentSettings->LoadConfig(CurrentSettings->GetClass(), *Filename, UE::LCPF_PropagateToInstances);
				CurrentSettings->SaveConfig();
				NotifyAgentPluginDirectoriesChanged(*CurrentSettings);
				return true;
			});
			// Set as Default writes nothing for this section. The directories are paths on one user's machine, and the
			// project's default config file would give them to every user of the project as trusted instruction sources.
			Section->OnSaveDefaults().BindLambda([]()
			{
				FNotificationInfo Info(NSLOCTEXT("AgentPluginToolsetEditor", "SetAsDefaultRefused", "Agent plugin directories were not saved as project defaults. They are paths on this machine, and project defaults apply to every user."));
				Info.ExpireDuration = 10.0f;
				// AddNotification returns null in an editor without Slate.
				if (const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
				{
					Notification->SetCompletionState(SNotificationItem::CS_Fail);
				}
				return false;
			});
		}

		// Unregisters the settings section and the details customization.
		virtual void ShutdownModule() override
		{
			if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
			{
				SettingsModule->UnregisterSettings(SettingsContainerName, SettingsCategoryName, SettingsSectionName);
			}
			if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
			{
				PropertyEditorModule->UnregisterCustomClassLayout(SettingsClassName);
			}
		}

	private:
		FName SettingsContainerName;
		FName SettingsCategoryName;
		FName SettingsSectionName;
		FName SettingsClassName;
	};
}

IMPLEMENT_MODULE(UE::AgentPluginToolsetEditor::Private::FModule, AgentPluginToolsetEditor)

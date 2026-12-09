// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR

#include "AgentPluginToolset.h"
#include "AgentPluginToolset/AgentPluginToolsetSettings.h"
#include "Async/Future.h"
#include "Async/TaskGraphInterfaces.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IDetailsView.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Layout/Geometry.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ITransaction.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "Templates/ValueOrError.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/SAgentPluginDirectorySettings.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/ISlateEditableTextWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AgentPluginToolset::Tests
{
	const auto AgentPluginToolsetSettingsTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority;

	// Returns the section the editor module registered for the settings, or null when the section is missing.
	TSharedPtr<ISettingsSection> FindAgentPluginToolsetSettingsSection()
	{
		const UAgentPluginToolsetSettings* Settings = GetDefault<UAgentPluginToolsetSettings>();
		const TSharedPtr<ISettingsContainer> Container = FModuleManager::LoadModuleChecked<ISettingsModule>(TEXT("Settings")).GetContainer(Settings->GetContainerName());
		const TSharedPtr<ISettingsCategory> Category = Container.IsValid() ? Container->GetCategory(Settings->GetCategoryName()) : nullptr;
		return Category.IsValid() ? Category->GetSection(Settings->GetSectionName()) : nullptr;
	}

	// Returns a normalized directory path under the automation transient directory.
	FString MakeAgentPluginSettingsTestDirectory(const TCHAR* Name)
	{
		FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), Name));
		FPaths::NormalizeDirectoryName(Directory);
		return Directory;
	}

	// Returns whether the config file on disk, which a restart loads, contains an AgentPluginDirectories entry for the directory.
	bool IsAgentPluginDirectorySaved(const FString& Directory)
	{
		UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
		FString ConfigSection;
		Settings->OverrideConfigSection(ConfigSection);
		FConfigFile SavedFile;
		SavedFile.Read(Settings->GetClass()->GetConfigName());
		TArray<FString> SavedDirectories;
		SavedFile.GetArray(*ConfigSection, GET_MEMBER_NAME_STRING_CHECKED(UAgentPluginToolsetSettings, AgentPluginDirectories), SavedDirectories);
		return SavedDirectories.Contains(FString::Printf(TEXT("(Path=\"%s\")"), *Directory));
	}

	// Sets and saves the directories, then sends the change notification that an edit through the settings section sends.
	void SetAgentPluginDirectoriesWithNotification(const TArray<FDirectoryPath>& Directories)
	{
		UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
		Settings->AgentPluginDirectories = Directories;
		Settings->SaveConfig();
		FPropertyChangedEvent ChangedEvent(FindFProperty<FProperty>(UAgentPluginToolsetSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UAgentPluginToolsetSettings, AgentPluginDirectories)));
		Settings->PostEditChangeProperty(ChangedEvent);
	}

	// Runs a tool through the process-wide registry, as an agent's call does, and waits up to ten seconds for the tool's
	// JSON result or error.
	TValueOrError<FString, FString> RunRegisteredTool(const TCHAR* ToolName, const FString& JsonInput)
	{
		TFuture<TValueOrError<FString, FString>> Result = UE::ToolsetRegistry::FToolsetRegistry::Get()->ExecuteTool(ToolName, JsonInput);
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (!Result.IsReady() && FPlatformTime::Seconds() < Deadline)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		if (!Result.IsReady())
		{
			return MakeError(FString::Printf(TEXT("'%s' did not finish in ten seconds."), ToolName));
		}
		return Result.Get();
	}

	// Sets AgentPluginDirectories to a JSON array through SetSectionProperties of ConfigSettingsToolset. The array uses
	// the key "path", which the tool compares with its own JSON of the current directories.
	TValueOrError<FString, FString> SetAgentPluginDirectoriesThroughTool(const FString& DirectoriesJson)
	{
		const UAgentPluginToolsetSettings* Settings = GetDefault<UAgentPluginToolsetSettings>();
		const FString PropertiesJson = FString::Printf(TEXT("{\"agentPluginDirectories\":%s}"), *DirectoriesJson);
		return RunRegisteredTool(TEXT("ConfigSettingsToolset.ConfigSettingsToolset.SetSectionProperties"), FString::Printf(
			TEXT("{\"ContainerName\":\"%s\",\"CategoryName\":\"%s\",\"SectionName\":\"%s\",\"PropertiesJson\":\"%s\"}"),
			*Settings->GetContainerName().ToString(), *Settings->GetCategoryName().ToString(), *Settings->GetSectionName().ToString(),
			*PropertiesJson.Replace(TEXT("\""), TEXT("\\\""))));
	}

	// Searches the widget and its descendants for the first type name with the given suffix, or returns null.
	TSharedPtr<SWidget> FindWidgetByTypeName(const TSharedRef<SWidget>& Widget, const TCHAR* TypeName)
	{
		if (Widget->GetTypeAsString().EndsWith(TypeName))
		{
			return Widget;
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindWidgetByTypeName(Children->GetChildAt(Index), TypeName))
			{
				return Found;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsLocationTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.Location", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsLocationTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UAgentPluginToolsetSettings> Settings(NewObject<UAgentPluginToolsetSettings>());
	TestEqual(TEXT("Container"), Settings->GetContainerName(), FName(TEXT("Editor")));
	TestEqual(TEXT("Category"), Settings->GetCategoryName(), FName(TEXT("Plugins")));
	TestEqual(TEXT("Section"), Settings->GetSectionName(), FName(TEXT("Agent Plugin Toolset")));
	FString ConfigSection;
	Settings->OverrideConfigSection(ConfigSection);
	TestEqual(TEXT("Config section"), ConfigSection, FString(TEXT("/Script/AgentPluginToolset.AgentPluginToolsetSettings")));
	return true;
}

// The editor module registers the section with the settings object, which ConfigSettingsToolset reads and edits.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsRegistrationTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.Registration", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsRegistrationTest::RunTest(const FString& Parameters)
{
	const UAgentPluginToolsetSettings* Settings = GetDefault<UAgentPluginToolsetSettings>();
	TestFalse(TEXT("Module owns settings registration"), Settings->SupportsAutoRegistration());
	const TSharedPtr<ISettingsSection> Section = UE::AgentPluginToolset::Tests::FindAgentPluginToolsetSettingsSection();
	if (!TestTrue(TEXT("Settings section is registered"), Section.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("Section exposes the settings object"), Section->GetSettingsObject().Get() == Settings);
	return true;
}

// Reset removes a user directory from the settings object, the applied directories, and the saved config file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsResetTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.ResetDefaults", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsResetTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<ISettingsSection> Section = UE::AgentPluginToolset::Tests::FindAgentPluginToolsetSettingsSection();
	if (!TestTrue(TEXT("Settings section is registered"), Section.IsValid()))
	{
		return false;
	}
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	ON_SCOPE_EXIT { UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories); };
	const FString ResetDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsReset"));
	Settings->SetAgentPluginDirectoryPaths({ ResetDirectory });

	TestTrue(TEXT("Reset succeeds"), Section->ResetDefaults());
	TestFalse(TEXT("Directory remains in the settings"), Settings->GetAgentPluginDirectoryPaths().Contains(ResetDirectory));
	TestFalse(TEXT("Directory remains applied"), UAgentPluginToolset::GetApplicationAgentPluginDirectories().Contains(ResetDirectory));
	TestFalse(TEXT("Directory remains saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(ResetDirectory));

	// The second reset finds no saved section. A change to another section of the same config file that is not yet
	// written to disk has to remain.
	const FString ConfigFilename = Settings->GetClass()->GetConfigName();
	const TCHAR* PendingSection = TEXT("AgentPluginToolsetSettingsTests");
	ON_SCOPE_EXIT { GConfig->EmptySection(PendingSection, ConfigFilename); };
	GConfig->SetString(PendingSection, TEXT("Pending"), TEXT("Value"), ConfigFilename);
	TestTrue(TEXT("Second reset succeeds"), Section->ResetDefaults());
	FString PendingValue;
	GConfig->GetString(PendingSection, TEXT("Pending"), PendingValue, ConfigFilename);
	TestEqual(TEXT("Pending value of the other section after the second reset"), PendingValue, FString(TEXT("Value")));
	return true;
}

// An import through the section loads, applies, and saves the directories of the imported file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsImportTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.Import", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsImportTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<ISettingsSection> Section = UE::AgentPluginToolset::Tests::FindAgentPluginToolsetSettingsSection();
	if (!TestTrue(TEXT("Settings section is registered"), Section.IsValid()))
	{
		return false;
	}
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	const FString ExportFilename = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("AgentPluginSettingsImport.ini"));
	ON_SCOPE_EXIT
	{
		UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories);
		IFileManager::Get().Delete(*ExportFilename);
	};
	const TArray<FString> ImportedDirectories = { UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsImport")) };
	Settings->AgentPluginDirectories = { FDirectoryPath{ ImportedDirectories[0] } };
	TestTrue(TEXT("Export succeeds"), Section->Export(ExportFilename));
	Settings->AgentPluginDirectories.Reset();
	Settings->ApplySettings();

	TestTrue(TEXT("Import succeeds"), Section->Import(ExportFilename));
	TestEqual(TEXT("Imported directories"), Settings->GetAgentPluginDirectoryPaths(), ImportedDirectories);
	TestEqual(TEXT("Applied directories"), UAgentPluginToolset::GetApplicationAgentPluginDirectories(), ImportedDirectories);
	TestTrue(TEXT("Imported directory is saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(ImportedDirectories[0]));
	return true;
}

// The details view updates the directory panel after a property change and saves edits made through the panel.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsDetailsPanelTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.DetailsPanel", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsDetailsPanelTest::RunTest(const FString& Parameters)
{
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	ON_SCOPE_EXIT { UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories); };

	const TSharedRef<IDetailsView> DetailsView = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(FDetailsViewArgs());
	DetailsView->SetObject(Settings);
	// The unattached view receives no Slate ticks. Tick the view to expand its categories, then tick the tree to create
	// the row widgets.
	const FGeometry ViewGeometry = FGeometry::MakeRoot(FVector2f(800.0f, 2000.0f), FSlateLayoutTransform());
	DetailsView->Tick(ViewGeometry, 0.0, 0.0f);
	DetailsView->SlatePrepass(1.0f);
	const TSharedPtr<SWidget> DetailTree = UE::AgentPluginToolset::Tests::FindWidgetByTypeName(DetailsView, TEXT("SDetailTree"));
	if (!TestTrue(TEXT("Details view has a tree"), DetailTree.IsValid()))
	{
		return false;
	}
	DetailTree->Tick(ViewGeometry, 0.0, 0.0f);
	const TSharedPtr<SWidget> PanelWidget = UE::AgentPluginToolset::Tests::FindWidgetByTypeName(DetailsView, TEXT("SAgentPluginDirectorySettings"));
	if (!TestTrue(TEXT("Details view shows the directory panel"), PanelWidget.IsValid()))
	{
		return false;
	}
	const TSharedRef<UE::AgentPluginToolset::SAgentPluginDirectorySettings> Panel = StaticCastSharedRef<UE::AgentPluginToolset::SAgentPluginDirectorySettings>(PanelWidget.ToSharedRef());
	TestFalse(TEXT("Details view shows the array editor"), UE::AgentPluginToolset::Tests::FindWidgetByTypeName(DetailsView, TEXT("SPropertyEditorArray")).IsValid());

	const FString OutsideDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsOutside"));
	UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification({ FDirectoryPath{ OutsideDirectory } });
	TestEqual(TEXT("Panel directories after a change from outside"), Panel->GetAgentPluginDirectories(), TArray<FString>{ OutsideDirectory });

	const TSharedPtr<SWidget> PathEditor = UE::AgentPluginToolset::Tests::FindWidgetByTypeName(Panel, TEXT("SEditableText"));
	if (!TestTrue(TEXT("Panel has a path editor"), PathEditor.IsValid()))
	{
		return false;
	}
	const FString PanelDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsPanel"));
	ISlateEditableTextWidget& PathEditorText = StaticCastSharedRef<SEditableText>(PathEditor.ToSharedRef()).Get();
	PathEditorText.OnTextCommitted(FText::FromString(PanelDirectory), ETextCommit::OnEnter);
	TestEqual(TEXT("Applied directories after an edit in the panel"), UAgentPluginToolset::GetApplicationAgentPluginDirectories(), TArray<FString>{ PanelDirectory });
	TestTrue(TEXT("Directory edited in the panel is saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(PanelDirectory));
	return true;
}

// An undo restores only the property, so the settings save and apply the restored directories.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsUndoTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.Undo", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsUndoTest::RunTest(const FString& Parameters)
{
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	ON_SCOPE_EXIT { UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories); };
	// The transaction also records this second settings object, and its undo must leave the saved directories unchanged.
	const TStrongObjectPtr<UAgentPluginToolsetSettings> OtherSettings(NewObject<UAgentPluginToolsetSettings>());
	const FString KeptDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsKept"));
	const FString UndoneDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsUndone"));
	Settings->SetAgentPluginDirectoryPaths({ KeptDirectory });
	{
		const FScopedTransaction Transaction(FText::FromString(TEXT("Agent plugin directories undo test")));
		FProperty* DirectoriesProperty = FindFProperty<FProperty>(UAgentPluginToolsetSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UAgentPluginToolsetSettings, AgentPluginDirectories));
		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(DirectoriesProperty);
		PropertyChain.SetActivePropertyNode(DirectoriesProperty);
		Settings->PreEditChange(PropertyChain);
		UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification({ FDirectoryPath{ UndoneDirectory } });
	}
	TestEqual(TEXT("Applied directories after the edit"), UAgentPluginToolset::GetApplicationAgentPluginDirectories(), TArray<FString>{ UndoneDirectory });

	// The undo leaves no redo entry, so a later redo in the editor cannot apply the test directory.
	if (!TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction(/*bCanRedo=*/false)))
	{
		return false;
	}
	TestEqual(TEXT("Applied directories after the undo"), UAgentPluginToolset::GetApplicationAgentPluginDirectories(), TArray<FString>{ KeptDirectory });
	TestTrue(TEXT("Restored directory is saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(KeptDirectory));
	TestFalse(TEXT("Undone directory remains saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(UndoneDirectory));
	return true;
}

// Set as Default writes nothing for the section, so one user's directories stay out of the project's default config file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsSaveDefaultsTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.SaveDefaults", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsSaveDefaultsTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<ISettingsSection> Section = UE::AgentPluginToolset::Tests::FindAgentPluginToolsetSettingsSection();
	if (!TestTrue(TEXT("Settings section is registered"), Section.IsValid()))
	{
		return false;
	}
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	ON_SCOPE_EXIT { UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories); };
	// A section with no handler writes the directories to the project's default config file, so the test stops here.
	if (!TestTrue(TEXT("Section handles Set as Default"), Section->OnSaveDefaults().IsBound()))
	{
		return false;
	}
	const FString DefaultConfigFilename = Settings->GetDefaultConfigFilename();
	TArray<uint8> PreviousDefaultConfig;
	FFileHelper::LoadFileToArray(PreviousDefaultConfig, *DefaultConfigFilename, FILEREAD_Silent);
	Settings->SetAgentPluginDirectoryPaths({ UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsDefaults")) });
	TArray<TSharedRef<SWindow>> PreviousNotificationWindows;
	FSlateNotificationManager::Get().GetWindows(PreviousNotificationWindows);

	TestFalse(TEXT("Set as Default succeeds"), Section->SaveDefaults());
	TArray<TSharedRef<SWindow>> NotificationWindows;
	FSlateNotificationManager::Get().GetWindows(NotificationWindows);
	TestEqual(TEXT("Notifications shown for the refusal"), NotificationWindows.Num() - PreviousNotificationWindows.Num(), 1);
	TArray<uint8> DefaultConfig;
	FFileHelper::LoadFileToArray(DefaultConfig, *DefaultConfigFilename, FILEREAD_Silent);
	TestTrue(TEXT("Default config file is unchanged"), DefaultConfig == PreviousDefaultConfig);
	return true;
}

// An agent appends a directory through ConfigSettingsToolset, reads the directory's skill, and removes the directory.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsToolEditTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.ToolEdit", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsToolEditTest::RunTest(const FString& Parameters)
{
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	const FString ExistingDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsToolExisting"));
	const FString AddedDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsToolAdded"));
	const FGuid PreviousTransactionId = GEditor->Trans->GetUndoContext(/*bCheckWhetherUndoPossible=*/false).TransactionId;
	ON_SCOPE_EXIT
	{
		// Each successful SetSectionProperties call leaves a transaction, and an undo of it in the editor would save the test directories.
		// The loop removes the transactions newer than the one that preceded the test.
		while (GEditor->Trans->GetUndoContext(/*bCheckWhetherUndoPossible=*/false).TransactionId != PreviousTransactionId && GEditor->UndoTransaction(/*bCanRedo=*/false))
		{
		}
		UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories);
		IFileManager::Get().DeleteDirectory(*AddedDirectory, /*bRequireExists=*/false, /*bTree=*/true);
	};
	// The added directory has the layout of a personal directory such as ~/.claude: skills/<name>/SKILL.md and no manifest.
	const FString SkillFile = FPaths::Combine(AddedDirectory, TEXT("skills"), TEXT("tool-edit"), TEXT("SKILL.md"));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(SkillFile), /*Tree=*/true);
	if (!TestTrue(TEXT("Skill file is written"), FFileHelper::SaveStringToFile(TEXT("---\nname: tool-edit\ndescription: Skill for the settings tool edit test.\n---\n\nTool edit skill body.\n"), *SkillFile)))
	{
		return false;
	}
	const TArray<UE::AgentPluginToolset::FAgentPluginCapabilitySummary> Skills = UAgentPluginToolset::PreviewAgentPluginDirectory(AddedDirectory).Skills;
	if (!TestEqual(TEXT("Skills in the added directory"), Skills.Num(), 1))
	{
		return false;
	}
	const FString SkillId = Skills[0].Id;
	Settings->SetAgentPluginDirectoryPaths({ ExistingDirectory });

	const TValueOrError<FString, FString> AppendResult = UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesThroughTool(
		FString::Printf(TEXT("[{\"path\":\"%s\"},{\"path\":\"%s\"}]"), *ExistingDirectory, *AddedDirectory));
	if (!TestTrue(TEXT("The tool appends the directory"), AppendResult.HasValue()))
	{
		AddError(AppendResult.GetError());
		return false;
	}
	TestEqual(TEXT("Directories after the append"), Settings->GetAgentPluginDirectoryPaths(), TArray<FString>{ ExistingDirectory, AddedDirectory });
	TestTrue(TEXT("Appended directory is saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(AddedDirectory));
	const TValueOrError<FString, FString> Listing = UE::AgentPluginToolset::Tests::RunRegisteredTool(TEXT("AgentPluginToolset.AgentPluginToolset.ListCapabilities"), TEXT("{}"));
	TestTrue(TEXT("Listing contains the skill"), Listing.HasValue() && Listing.GetValue().Contains(SkillId));
	const TValueOrError<FString, FString> Details = UE::AgentPluginToolset::Tests::RunRegisteredTool(TEXT("AgentPluginToolset.AgentPluginToolset.GetCapabilities"), FString::Printf(TEXT("{\"CapabilityIds\":[\"%s\"]}"), *SkillId));
	TestTrue(TEXT("Details contain the skill body"), Details.HasValue() && Details.GetValue().Contains(TEXT("Tool edit skill body.")));

	const TValueOrError<FString, FString> RemoveResult = UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesThroughTool(FString::Printf(TEXT("[{\"path\":\"%s\"}]"), *ExistingDirectory));
	if (!TestTrue(TEXT("The tool removes the directory"), RemoveResult.HasValue()))
	{
		AddError(RemoveResult.GetError());
		return false;
	}
	TestEqual(TEXT("Directories after the removal"), Settings->GetAgentPluginDirectoryPaths(), TArray<FString>{ ExistingDirectory });
	TestFalse(TEXT("Removed directory remains saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(AddedDirectory));
	const TValueOrError<FString, FString> ListingAfterRemoval = UE::AgentPluginToolset::Tests::RunRegisteredTool(TEXT("AgentPluginToolset.AgentPluginToolset.ListCapabilities"), TEXT("{}"));
	TestTrue(TEXT("Listing omits the skill after the removal"), ListingAfterRemoval.HasValue() && !ListingAfterRemoval.GetValue().Contains(SkillId));
	return true;
}

// A rejected SetSectionProperties call leaves the directories unchanged in the settings, the applied list, and the saved file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsRejectedToolEditTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.RejectedToolEdit", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsRejectedToolEditTest::RunTest(const FString& Parameters)
{
	UAgentPluginToolsetSettings* Settings = GetMutableDefault<UAgentPluginToolsetSettings>();
	const TArray<FDirectoryPath> PreviousDirectories = Settings->AgentPluginDirectories;
	ON_SCOPE_EXIT { UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesWithNotification(PreviousDirectories); };
	const FString KeptDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsToolKept"));
	const FString RejectedDirectory = UE::AgentPluginToolset::Tests::MakeAgentPluginSettingsTestDirectory(TEXT("AgentPluginSettingsToolRejected"));
	Settings->SetAgentPluginDirectoryPaths({ KeptDirectory });

	// The tool applies the second element before the third fails to convert, and then rolls the whole edit back.
	const TValueOrError<FString, FString> Result = UE::AgentPluginToolset::Tests::SetAgentPluginDirectoriesThroughTool(
		FString::Printf(TEXT("[{\"path\":\"%s\"},{\"path\":\"%s\"},7]"), *KeptDirectory, *RejectedDirectory));
	TestTrue(TEXT("The tool's error names the rejected element"), Result.HasError() && Result.GetError().Contains(TEXT("agentPluginDirectories[2]")));
	TestEqual(TEXT("Directories in the settings"), Settings->GetAgentPluginDirectoryPaths(), TArray<FString>{ KeptDirectory });
	TestEqual(TEXT("Applied directories"), UAgentPluginToolset::GetApplicationAgentPluginDirectories(), TArray<FString>{ KeptDirectory });
	TestTrue(TEXT("Kept directory is saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(KeptDirectory));
	TestFalse(TEXT("Rejected directory is saved"), UE::AgentPluginToolset::Tests::IsAgentPluginDirectorySaved(RejectedDirectory));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentPluginToolsetSettingsApplicationTest, "AIAssistant.Toolsets.AgentPluginToolset.Settings.ApplicationDirectories", UE::AgentPluginToolset::Tests::AgentPluginToolsetSettingsTestFlags)

bool FAgentPluginToolsetSettingsApplicationTest::RunTest(const FString& Parameters)
{
	const TArray<FString> PreviousDirectories = UAgentPluginToolset::GetApplicationAgentPluginDirectories();
	TStrongObjectPtr<UAgentPluginToolsetSettings> Settings(NewObject<UAgentPluginToolsetSettings>());
	const FString AgentPluginDirectory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("AgentPluginSettings"));
	FDirectoryPath FirstDirectory;
	FirstDirectory.Path = AgentPluginDirectory;
	FDirectoryPath DuplicateDirectory;
	DuplicateDirectory.Path = FString(TEXT("  ")) + AgentPluginDirectory + TEXT("/  ");
	Settings->AgentPluginDirectories = { FirstDirectory, DuplicateDirectory };
	Settings->ApplySettings();

	const TArray<FString> AppliedDirectories = UAgentPluginToolset::GetApplicationAgentPluginDirectories();
	TestEqual(TEXT("Directory count"), AppliedDirectories.Num(), 1);
	if (AppliedDirectories.Num() == 1)
	{
		FString ExpectedDirectory = FPaths::ConvertRelativePathToFull(AgentPluginDirectory);
		FPaths::NormalizeDirectoryName(ExpectedDirectory);
		TestEqual(TEXT("Normalized directory"), AppliedDirectories[0], ExpectedDirectory);
	}

	UAgentPluginToolset::SetApplicationAgentPluginDirectories(PreviousDirectories);
	return true;
}

#endif

#endif

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "HAL/FileManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"
#include "PropertyPermissionList.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#include "ConfigSettingsToolset.h"
#include "Tests/ConfigSettingsToolsetTestObjects.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
const EAutomationTestFlags TestFlags =
	EAutomationTestFlags::EditorContext |
	EAutomationTestFlags::ProductFilter |
	EAutomationTestFlags::CriticalPriority;

// Known-stable test coordinates: always registered by ProjectSettingsViewerModule.
const FString TestContainer = TEXT("Project");
const FString TestCategory  = TEXT("Project");
const FString TestSection   = TEXT("General");
}

BEGIN_DEFINE_SPEC(
	FConfigSettingsToolsetSpec,
	TEXT("AIAssistant.Toolsets.ConfigSettingsToolset"),
	TestFlags)

// Searches all registered sections for one matching Predicate.
// Returns false if none found. Uses ISettingsModule directly to avoid
// going through the toolset exception handler during discovery.
bool FindSectionWhere(
	TFunctionRef<bool(ISettingsSection&)> Predicate,
	FString& OutContainer, FString& OutCategory, FString& OutSection)
{
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (!SettingsModule)
	{
		return false;
	}
	TArray<FName> ContainerNames;
	SettingsModule->GetContainerNames(ContainerNames);
	for (const FName& ContainerName : ContainerNames)
	{
		TSharedPtr<ISettingsContainer> Container = SettingsModule->GetContainer(ContainerName);
		if (!Container.IsValid())
		{
			continue;
		}
		TArray<TSharedPtr<ISettingsCategory>> Categories;
		Container->GetCategories(Categories);
		for (const TSharedPtr<ISettingsCategory>& Category : Categories)
		{
			if (!Category.IsValid())
			{
				continue;
			}
			TArray<TSharedPtr<ISettingsSection>> Sections;
			Category->GetSections(Sections);
			for (const TSharedPtr<ISettingsSection>& Section : Sections)
			{
				if (Section.IsValid() && Predicate(*Section))
				{
					OutContainer = ContainerName.ToString();
					OutCategory  = Category->GetName().ToString();
					OutSection   = Section->GetName().ToString();
					return true;
				}
			}
		}
	}
	return false;
}

void ExpectNoException()
{
	check(ExceptionHandler.IsValid());
	TestEqual(TEXT("Error"), *ExceptionHandler->GetException(), TEXT(""));
	ExceptionHandler.Reset();
}

void ExpectExceptionContains(const FString& ErrorMessage)
{
	check(ExceptionHandler.IsValid());
	TestTrue(*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),
		ExceptionHandler->GetException().Contains(ErrorMessage));
	ExceptionHandler.Reset();
}

// A section showing a UConfigSettingsToolsetTestDefaultSettings, which is saved to a default config file and shows objects inline
// as the Mass settings do. Registered under ConfigSettingsToolsetTest/Test/<SectionName>; UnregisterDefaultConfigSection removes it
// and deletes the config file the test wrote.
const FString DefaultConfigContainer = TEXT("ConfigSettingsToolsetTest");
const FString DefaultConfigCategory = TEXT("Test");
FString DefaultConfigSection;
UConfigSettingsToolsetTestDefaultSettings* DefaultSettings = nullptr;
UConfigSettingsToolsetTestInlineSettings* InlineSettings = nullptr;
UConfigSettingsToolsetTestNestedSettings* NestedSettings = nullptr;
UConfigSettingsToolsetTestNoConfigSettings* NoConfigSettings = nullptr;
UConfigSettingsToolsetTestInlineSettings* ReferencedSettings = nullptr;
UConfigSettingsToolsetTestNestedSettings* HiddenSettings = nullptr;
UConfigSettingsToolsetTestSettings* UserConfigSettings = nullptr;

bool RegisterDefaultConfigSection(const FString& SectionName, bool bDerived = false)
{
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (!SettingsModule)
	{
		AddInfo(TEXT("Settings module not available; skipping."));
		ExceptionHandler.Reset();
		return false;
	}
	if (!CleanUpDefaultConfigFile())
	{
		return false;
	}
	DefaultConfigSection = SectionName;
	DefaultSettings = bDerived ? NewObject<UConfigSettingsToolsetTestDerivedSettings>() : NewObject<UConfigSettingsToolsetTestDefaultSettings>();
	InlineSettings = NewObject<UConfigSettingsToolsetTestInlineSettings>();
	NestedSettings = NewObject<UConfigSettingsToolsetTestNestedSettings>();
	NoConfigSettings = NewObject<UConfigSettingsToolsetTestNoConfigSettings>();
	ReferencedSettings = NewObject<UConfigSettingsToolsetTestInlineSettings>();
	HiddenSettings = NewObject<UConfigSettingsToolsetTestNestedSettings>();
	UserConfigSettings = NewObject<UConfigSettingsToolsetTestSettings>();
	for (UObject* Object : GetDefaultConfigSectionObjects())
	{
		Object->AddToRoot();
	}
	InlineSettings->Nested.Add(NestedSettings);
	DefaultSettings->InlineSettings.Add(TEXT("First"), InlineSettings);
	DefaultSettings->NoConfigSettings = NoConfigSettings;
	DefaultSettings->Referenced = ReferencedSettings;
	DefaultSettings->Holder.Hidden = HiddenSettings;
	DefaultSettings->UserConfigSettings = UserConfigSettings;
	// The class defaults loaded the config file at startup, so values a crashed earlier run left there are reset explicitly.
	FMemory::Memzero(DefaultSettings->FixedArray, sizeof(DefaultSettings->FixedArray));
	InlineSettings->Value = 0;
	InlineSettings->Values.Reset();
	NestedSettings->NestedValue = 0;
	ReferencedSettings->Value = 0;
	ReferencedSettings->Values.Reset();
	HiddenSettings->NestedValue = 0;
	NoConfigSettings->Value = 0;
	SettingsModule->RegisterSettings(
		FName(*DefaultConfigContainer), FName(*DefaultConfigCategory), FName(*DefaultConfigSection),
		INVTEXT("Test Section"), INVTEXT("Automation test settings"),
		DefaultSettings);
	return true;
}

void UnregisterDefaultConfigSection()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings(FName(*DefaultConfigContainer), FName(*DefaultConfigCategory), FName(*DefaultConfigSection));
	}
	CleanUpDefaultConfigFile();
	for (UObject* Object : GetDefaultConfigSectionObjects())
	{
		Object->RemoveFromRoot();
	}
}

TArray<UObject*> GetDefaultConfigSectionObjects() const
{
	return { DefaultSettings, InlineSettings, NestedSettings, NoConfigSettings, ReferencedSettings, HiddenSettings, UserConfigSettings };
}

// Removes the test's default config file, whether this run or a crashed earlier one wrote it. When source control is on, a save that
// created the file opens it for add, which is reverted first so the test leaves nothing in the user's changelist. A file that is
// actually in source control is someone else's and is left alone: the test then fails rather than deleting it.
bool CleanUpDefaultConfigFile()
{
	const FString ConfigFile = GetDefaultConfigFile();
	if (ISourceControlModule::Get().IsEnabled())
	{
		const FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(ConfigFile, EStateCacheUsage::ForceUpdate);
		if (State.IsValid() && State->IsAdded())
		{
			USourceControlHelpers::RevertFile(ConfigFile, /*bSilent=*/true);
		}
		else if (State.IsValid() && State->IsSourceControlled())
		{
			AddError(FString::Printf(TEXT("'%s' is in source control; the tests write and delete this file, so they need it to be local only"), *ConfigFile));
			return false;
		}
	}
	// With source control off, a copy synced from source control is read-only, unlike one a test wrote.
	if (IFileManager::Get().FileExists(*ConfigFile) && IFileManager::Get().IsReadOnly(*ConfigFile))
	{
		AddError(FString::Printf(TEXT("'%s' is read-only, so it is not one the tests wrote; they need it to be theirs to delete"), *ConfigFile));
		return false;
	}
	IFileManager::Get().Delete(*ConfigFile, /*bRequireExists=*/false, /*bEvenReadOnly=*/true);
	if (IFileManager::Get().FileExists(*ConfigFile))
	{
		AddError(FString::Printf(TEXT("'%s' could not be deleted, so the tests would run against what it holds"), *ConfigFile));
		return false;
	}
	return true;
}

static FString GetDefaultConfigFile()
{
	return FPaths::ConvertRelativePathToFull(GetDefault<UConfigSettingsToolsetTestDefaultSettings>()->GetDefaultConfigFilename());
}

static FString ReadDefaultConfigFile()
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *GetDefaultConfigFile());
	return Text;
}

private:
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;
END_DEFINE_SPEC(FConfigSettingsToolsetSpec)

void FConfigSettingsToolsetSpec::Define()
{
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});


	Describe(TEXT("ListContainers"), [this]()
	{
		It(TEXT("returns a sorted list"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UConfigSettingsToolset::ListContainers();
				for (int32 i = 1; i < Names.Num(); ++i)
				{
					TestTrue(TEXT("Sorted"), Names[i - 1] <= Names[i]);
				}
			});
			ExpectNoException();
		});

		It(TEXT("contains 'Project'"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UConfigSettingsToolset::ListContainers();
				TestTrue(TEXT("Contains Project"), Names.Contains(TestContainer));
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("ListCategories"), [this]()
	{
		It(TEXT("returns categories for 'Project'"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UConfigSettingsToolset::ListCategories(TestContainer);
				TestFalse(TEXT("Non-empty"), Names.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("raises error for nonexistent container"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::ListCategories(TEXT("NonexistentContainerXYZ12345"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("ListSections"), [this]()
	{
		It(TEXT("returns sections for 'Project'/'Project'"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UConfigSettingsToolset::ListSections(TestContainer, TestCategory);
				TestFalse(TEXT("Non-empty"), Names.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("raises error for nonexistent category"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::ListSections(TestContainer, TEXT("NonexistentCategoryXYZ12345"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("GetSectionSchema"), [this]()
	{
		It(TEXT("returns schema for 'Project'/'Project'/'General'"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FString Schema =
					UConfigSettingsToolset::GetSectionSchema(TestContainer, TestCategory, TestSection);
				TestFalse(TEXT("Non-empty"), Schema.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("raises error for nonexistent section"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::GetSectionSchema(
					TestContainer, TestCategory, TEXT("NonexistentSectionXYZ12345"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("GetSectionPropertyValues"), [this]()
	{
		It(TEXT("returns values for 'Project'/'Project'/'General'"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FString Values = UConfigSettingsToolset::GetSectionPropertyValues(
					TestContainer, TestCategory, TestSection,
					{TEXT("bShouldWindowPreserveAspectRatio")});
				TestFalse(TEXT("Non-empty"), Values.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("raises error for nonexistent section"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::GetSectionPropertyValues(
					TestContainer, TestCategory, TEXT("NonexistentSectionXYZ12345"),
					{TEXT("bShouldWindowPreserveAspectRatio")});
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("SupportedPlatforms"), [this]()
	{
		// A list that differs from the project's current one by a single available platform. It never drops a
		// listed platform whose data isn't installed here, since that one couldn't be set back afterwards.
		auto MakeDifferentPlatforms = []()
		{
			TArray<FString> Platforms = UConfigSettingsToolset::GetSupportedPlatforms();
			if (Platforms.IsEmpty())
			{
				return TArray<FString>{ TEXT("Windows") };
			}
			const TArray<FString> Available = UConfigSettingsToolset::ListAvailablePlatforms();
			for (const FString& Platform : Available)
			{
				if (!Platforms.Contains(Platform))
				{
					Platforms.Add(Platform);
					return Platforms;
				}
			}
			Platforms.Remove(Available[0]);
			return Platforms;
		};

		It(TEXT("lists available platforms"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Contains Windows"), UConfigSettingsToolset::ListAvailablePlatforms().Contains(TEXT("Windows")));
			});
			ExpectNoException();
		});

		It(TEXT("matches the project descriptor"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TArray<FString> Expected;
				for (const FName& Platform : IProjectManager::Get().GetCurrentProject()->TargetPlatforms)
				{
					Expected.Add(Platform.ToString());
				}
				TestTrue(TEXT("Same list"), UConfigSettingsToolset::GetSupportedPlatforms() == Expected);
			});
			ExpectNoException();
		});

		It(TEXT("raises error for an unknown platform"), [this]()
		{
			const TArray<FString> Before = UConfigSettingsToolset::GetSupportedPlatforms();
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UConfigSettingsToolset::SetSupportedPlatforms({ TEXT("NoSuchPlatformXYZ12345") });
			});
			ExpectExceptionContains(TEXT("Unknown platform"));
			TestTrue(TEXT("List unchanged"), UConfigSettingsToolset::GetSupportedPlatforms() == Before);
		});

		It(TEXT("raises error and writes nothing while project file writes are suppressed"), [this, MakeDifferentPlatforms]()
		{
			const FString ProjectFile = FPaths::GetProjectFilePath();
			const FDateTime TimeStampBefore = IFileManager::Get().GetTimeStamp(*ProjectFile);
			const TArray<FString> Before = UConfigSettingsToolset::GetSupportedPlatforms();
			const TArray<FString> Different = MakeDifferentPlatforms();

			const FName WriteSuppressionName(TEXT("ConfigSettingsToolsetSpec"));
			IProjectManager::Get().AddSuppressProjectFileWrite(WriteSuppressionName);
			ON_SCOPE_EXIT
			{
				IProjectManager::Get().RemoveSuppressProjectFileWrite(WriteSuppressionName);
			};

			ExceptionHandler->CaptureErrorsIn([&Different]()
			{
				UConfigSettingsToolset::SetSupportedPlatforms(Different);
			});
			ExpectExceptionContains(TEXT("suppressed"));
			TestTrue(TEXT("List unchanged"), UConfigSettingsToolset::GetSupportedPlatforms() == Before);
			TestEqual(TEXT("Project file not written"), IFileManager::Get().GetTimeStamp(*ProjectFile), TimeStampBefore);
		});

		It(TEXT("set/restore round-trip"), [this, MakeDifferentPlatforms]()
		{
			const FString ProjectFile = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
			const bool bWasReadOnly = IFileManager::Get().IsReadOnly(*ProjectFile);
			if (bWasReadOnly && !USourceControlHelpers::IsAvailable())
			{
				AddInfo(TEXT("Project file cannot be written here; skipping."));
				ExceptionHandler.Reset();
				return;
			}
			// A writable project file that source control hasn't opened may hold local edits, and the set would
			// check it out and rewrite it.
			ISourceControlModule& SCModule = ISourceControlModule::Get();
			const FSourceControlStatePtr ProjectState = SCModule.IsEnabled()
				? SCModule.GetProvider().GetState(ProjectFile, EStateCacheUsage::ForceUpdate) : nullptr;
			if (!bWasReadOnly && ProjectState.IsValid() && ProjectState->IsSourceControlled()
				&& !ProjectState->IsCheckedOut() && !ProjectState->IsAdded())
			{
				AddInfo(TEXT("Project file is writable without being checked out and may hold local edits; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const TArray<FString> Original = UConfigSettingsToolset::GetSupportedPlatforms();
			const TArray<FString> Different = MakeDifferentPlatforms();
			ON_SCOPE_EXIT
			{
				if (UConfigSettingsToolset::GetSupportedPlatforms() != Original)
				{
					UConfigSettingsToolset::SetSupportedPlatforms(Original);
				}
				if (bWasReadOnly)
				{
					USourceControlHelpers::RevertFiles({ ProjectFile }, /*bSilent=*/true);
				}
			};

			ExceptionHandler->CaptureErrorsIn([this, &Original, &Different]()
			{
				UConfigSettingsToolset::SetSupportedPlatforms(Different);
				TestTrue(TEXT("Changed list applied"), UConfigSettingsToolset::GetSupportedPlatforms() == Different);

				UConfigSettingsToolset::SetSupportedPlatforms(Original);
				TestTrue(TEXT("Original list restored"), UConfigSettingsToolset::GetSupportedPlatforms() == Original);
			});
			ExpectNoException();
		});

		It(TEXT("raises error when the project file cannot be written"), [this, MakeDifferentPlatforms]()
		{
			// Only a read-only project file with no source control to check it out reliably fails, as on CI.
			if (!IFileManager::Get().IsReadOnly(*FPaths::GetProjectFilePath()) || USourceControlHelpers::IsAvailable())
			{
				AddInfo(TEXT("Project file is writable or can be checked out; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const TArray<FString> Before = UConfigSettingsToolset::GetSupportedPlatforms();
			const TArray<FString> Different = MakeDifferentPlatforms();
			ExceptionHandler->CaptureErrorsIn([&Different]()
			{
				UConfigSettingsToolset::SetSupportedPlatforms(Different);
			});
			ExpectExceptionContains(TEXT("could not be saved"));
			TestTrue(TEXT("Failed change is undone in memory"), UConfigSettingsToolset::GetSupportedPlatforms() == Before);
		});
	});

	Describe(TEXT("SearchSettings"), [this]()
	{
		It(TEXT("finds a property from words in its label"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				// "Should Window Preserve Aspect Ratio": two words, out of order, in a different case.
				const TArray<FConfigSettingsSearchResult> Results = UConfigSettingsToolset::SearchSettings(TEXT("ASPECT window"));
				const bool bFound = Results.ContainsByPredicate([](const FConfigSettingsSearchResult& Result)
				{
					return Result.ContainerName == TestContainer && Result.CategoryName == TestCategory
						&& Result.SectionName == TestSection && Result.PropertyName == TEXT("bShouldWindowPreserveAspectRatio");
				});
				TestTrue(TEXT("Found bShouldWindowPreserveAspectRatio in Project/Project/General"), bFound);
			});
			ExpectNoException();
		});

		It(TEXT("finds a property from the console variable it is bound to"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FString ConsoleVariable = TEXT("gc.TimeBetweenPurgingPendingKillObjects");
				const TArray<FConfigSettingsSearchResult> Results = UConfigSettingsToolset::SearchSettings(ConsoleVariable);
				const FConfigSettingsSearchResult* Found = Results.FindByPredicate([](const FConfigSettingsSearchResult& Result)
				{
					return Result.PropertyName == TEXT("TimeBetweenPurgingPendingKillObjects");
				});
				if (TestNotNull(TEXT("Found the Garbage Collection setting"), Found))
				{
					TestEqual(TEXT("Console variable reported"), Found->ConsoleVariableName, ConsoleVariable);
				}
			});
			ExpectNoException();
		});

		It(TEXT("returns sorted results"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FConfigSettingsSearchResult> Results = UConfigSettingsToolset::SearchSettings(TEXT("window"));
				TestFalse(TEXT("Non-empty"), Results.IsEmpty());
				for (int32 i = 1; i < Results.Num(); ++i)
				{
					const FConfigSettingsSearchResult& Previous = Results[i - 1];
					const FConfigSettingsSearchResult& Current = Results[i];
					const TArray<const FString*> PreviousFields = { &Previous.ContainerName, &Previous.CategoryName, &Previous.SectionName, &Previous.PropertyName };
					const TArray<const FString*> CurrentFields = { &Current.ContainerName, &Current.CategoryName, &Current.SectionName, &Current.PropertyName };
					bool bInOrder = true;
					for (int32 Field = 0; Field < PreviousFields.Num(); ++Field)
					{
						if (*PreviousFields[Field] != *CurrentFields[Field])
						{
							bInOrder = *PreviousFields[Field] < *CurrentFields[Field];
							break;
						}
					}
					TestTrue(TEXT("Sorted"), bInOrder);
				}
			});
			ExpectNoException();
		});

		It(TEXT("returns nothing when no setting matches"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Empty"), UConfigSettingsToolset::SearchSettings(TEXT("NoSuchSettingXYZ12345")).IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("raises error for an empty query"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UConfigSettingsToolset::SearchSettings(TEXT("   "));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("SetSectionProperties"), [this]()
	{
		It(TEXT("raises read-only error for 'Project'/'Project'/'General' when default config file is not writable"), [this]()
		{
			// This test verifies the error path when the backing DefaultConfig .ini is
			// physically read-only and source control is not active (e.g. Horde build agents).
			// It skips when the file is writable or SC is active, since those paths are
			// covered by the separate writable-section round-trip test.
			ISettingsModule* SM = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			TSharedPtr<ISettingsContainer> Container = SM ? SM->GetContainer(FName(*TestContainer)) : nullptr;
			TSharedPtr<ISettingsCategory> Category = Container.IsValid() ? Container->GetCategory(FName(*TestCategory)) : nullptr;
			TSharedPtr<ISettingsSection> Section = Category.IsValid() ? Category->GetSection(FName(*TestSection)) : nullptr;
			UObject* SettingsObject = Section.IsValid() ? Section->GetSettingsObject().Get() : nullptr;

			if (!SettingsObject || !SettingsObject->GetClass()->HasAnyClassFlags(CLASS_DefaultConfig))
			{
				AddInfo(TEXT("Expected DefaultConfig settings object not found; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString ConfigPath = FPaths::ConvertRelativePathToFull(SettingsObject->GetDefaultConfigFilename());

			if (ISourceControlModule::Get().IsEnabled() || !IFileManager::Get().IsReadOnly(*ConfigPath))
			{
				AddInfo(TEXT("Default config file is writable or source control is active; read-only error case not exercisable here."));
				ExceptionHandler.Reset();
				return;
			}

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					TestContainer, TestCategory, TestSection,
					TEXT("{\"bShouldWindowPreserveAspectRatio\": true}"));
			});
			ExpectExceptionContains(TEXT("read-only default config file"));
		});

		It(TEXT("checks out the default config file for 'Project'/'Project'/'General' when source control is active"), [this]()
		{
			// SC active and the DefaultConfig .ini not checked out: the set checks it out, then the test reverts it.
			// Skips when SC is inactive (covered by the read-only test) or file is already checked out.
			ISettingsModule* SM = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			TSharedPtr<ISettingsContainer> Container = SM ? SM->GetContainer(FName(*TestContainer)) : nullptr;
			TSharedPtr<ISettingsCategory> Category = Container.IsValid() ? Container->GetCategory(FName(*TestCategory)) : nullptr;
			TSharedPtr<ISettingsSection> Section = Category.IsValid() ? Category->GetSection(FName(*TestSection)) : nullptr;
			UObject* SettingsObject = Section.IsValid() ? Section->GetSettingsObject().Get() : nullptr;

			if (!SettingsObject || !SettingsObject->GetClass()->HasAnyClassFlags(CLASS_DefaultConfig))
			{
				AddInfo(TEXT("Expected DefaultConfig settings object not found; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			ISourceControlModule& SCModule = ISourceControlModule::Get();
			if (!SCModule.IsEnabled())
			{
				AddInfo(TEXT("Source control is not active; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString ConfigPath = FPaths::ConvertRelativePathToFull(SettingsObject->GetDefaultConfigFilename());
			FSourceControlStatePtr State = SCModule.GetProvider().GetState(ConfigPath, EStateCacheUsage::ForceUpdate);
			if (!State.IsValid() || !State->IsSourceControlled())
			{
				AddInfo(TEXT("Default config file is not source controlled; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			if (State->IsCheckedOut() || State->IsAdded())
			{
				AddInfo(TEXT("Default config file is already checked out; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			// The cleanup reverts the file, which would also discard offline edits in a writable, unopened copy.
			if (!IFileManager::Get().IsReadOnly(*ConfigPath))
			{
				AddInfo(TEXT("Default config file is writable without being checked out and may hold local edits; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			ON_SCOPE_EXIT
			{
				USourceControlHelpers::RevertFiles({ ConfigPath }, /*bSilent=*/true);
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				// Writing the current value back leaves the setting unchanged for the rest of the session.
				const FString Current = UConfigSettingsToolset::GetSectionPropertyValues(
					TestContainer, TestCategory, TestSection, {TEXT("bShouldWindowPreserveAspectRatio")});
				UConfigSettingsToolset::SetSectionProperties(TestContainer, TestCategory, TestSection, Current);
			});
			ExpectNoException();

			State = SCModule.GetProvider().GetState(ConfigPath, EStateCacheUsage::ForceUpdate);
			TestTrue(TEXT("Default config file checked out"), State.IsValid() && State->IsCheckedOut());
		});

		It(TEXT("applies nothing when any value is rejected"), [this]()
		{
			ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			if (!SettingsModule)
			{
				AddInfo(TEXT("Settings module not available; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString WritableContainer = TEXT("ConfigSettingsToolsetTest");
			const FString WritableCategory  = TEXT("Test");
			const FString WritableSection   = TEXT("Atomic");

			UConfigSettingsToolsetTestSettings* TestObj = NewObject<UConfigSettingsToolsetTestSettings>();
			TestObj->AddToRoot();
			SettingsModule->RegisterSettings(
				FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection),
				INVTEXT("Test Section"), INVTEXT("Automation test settings"),
				TestObj);
			ON_SCOPE_EXIT
			{
				SettingsModule->UnregisterSettings(
					FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection));
				TestObj->RemoveFromRoot();
			};

			const bool bOriginal = TestObj->bTestBoolProperty;
			bool bResult = true;
			ExceptionHandler->CaptureErrorsIn([&bResult, &WritableContainer, &WritableCategory, &WritableSection, bOriginal]()
			{
				// The bool alone would apply; the unknown property is rejected, so the bool must be rolled back.
				bResult = UConfigSettingsToolset::SetSectionProperties(
					WritableContainer, WritableCategory, WritableSection,
					FString::Printf(TEXT("{\"bTestBoolProperty\": %s, \"NonexistentPropertyXYZ12345\": true}"),
						bOriginal ? TEXT("false") : TEXT("true")));
			});
			ExpectExceptionContains(TEXT("could not be set"));

			TestFalse(TEXT("Call reports failure"), bResult);
			TestEqual(TEXT("Accepted value rolled back"), TestObj->bTestBoolProperty, bOriginal);
		});

		It(TEXT("notifies a partly applied struct after rolling it back"), [this]()
		{
			ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			if (!SettingsModule)
			{
				AddInfo(TEXT("Settings module not available; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString WritableContainer = TEXT("ConfigSettingsToolsetTest");
			const FString WritableCategory  = TEXT("Test");
			const FString WritableSection   = TEXT("PartialStruct");

			UConfigSettingsToolsetTestSettings* TestObj = NewObject<UConfigSettingsToolsetTestSettings>();
			TestObj->AddToRoot();
			SettingsModule->RegisterSettings(
				FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection),
				INVTEXT("Test Section"), INVTEXT("Automation test settings"),
				TestObj);
			ON_SCOPE_EXIT
			{
				SettingsModule->UnregisterSettings(
					FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection));
				TestObj->RemoveFromRoot();
			};

			const int32 OriginalFirst = TestObj->TestStruct.First;
			ExceptionHandler->CaptureErrorsIn([&WritableContainer, &WritableCategory, &WritableSection, OriginalFirst]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					WritableContainer, WritableCategory, WritableSection,
					FString::Printf(TEXT("{\"TestStruct\": {\"First\": %d, \"NonexistentMemberXYZ12345\": 1}}"), OriginalFirst + 1));
			});
			ExpectExceptionContains(TEXT("could not be set"));

			TestEqual(TEXT("Struct value rolled back"), TestObj->TestStruct.First, OriginalFirst);
			// The partial value was applied and notified, then the rollback notified the original value again.
			TestTrue(TEXT("Struct notified with the partial value, then the rolled-back value"),
				TestObj->NotifiedTestStructFirst == TArray<int32>{ OriginalFirst + 1, OriginalFirst });
		});

		It(TEXT("leaves an earlier transaction alone when a rejected call changed nothing"), [this]()
		{
			ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			if (!SettingsModule || !GEditor || !GEditor->Trans)
			{
				AddInfo(TEXT("Settings module or transaction buffer not available; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString WritableContainer = TEXT("ConfigSettingsToolsetTest");
			const FString WritableCategory  = TEXT("Test");
			const FString WritableSection   = TEXT("EarlierTransaction");

			UConfigSettingsToolsetTestSettings* TestObj = NewObject<UConfigSettingsToolsetTestSettings>(
				GetTransientPackage(), NAME_None, RF_Transactional);
			TestObj->AddToRoot();
			SettingsModule->RegisterSettings(
				FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection),
				INVTEXT("Test Section"), INVTEXT("Automation test settings"),
				TestObj);
			ON_SCOPE_EXIT
			{
				SettingsModule->UnregisterSettings(
					FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection));
				TestObj->RemoveFromRoot();
			};

			const bool bEarlierValue = !TestObj->bTestBoolProperty;
			{
				const FScopedTransaction EarlierTransaction(INVTEXT("Earlier edit"));
				TestObj->Modify();
				TestObj->bTestBoolProperty = bEarlierValue;
			}
			const FGuid EarlierTransactionId = GEditor->Trans->GetUndoContext(false).TransactionId;

			ExceptionHandler->CaptureErrorsIn([&WritableContainer, &WritableCategory, &WritableSection]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					WritableContainer, WritableCategory, WritableSection,
					TEXT("{\"NonexistentPropertyXYZ12345\": true}"));
			});
			ExpectExceptionContains(TEXT("could not be set"));

			TestEqual(TEXT("Earlier edit kept"), TestObj->bTestBoolProperty, bEarlierValue);
			if (TestEqual(TEXT("Earlier transaction still newest"),
				GEditor->Trans->GetUndoContext(false).TransactionId, EarlierTransactionId))
			{
				GEditor->UndoTransaction(/*bCanRedo=*/false);
			}
		});

		It(TEXT("round-trips a property on a registered writable section"), [this]()
		{
			// Uses a custom non-DefaultConfig settings object so the write path always
			// succeeds regardless of source control state or file permissions.
			ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			if (!SettingsModule)
			{
				AddInfo(TEXT("Settings module not available; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString WritableContainer = TEXT("ConfigSettingsToolsetTest");
			const FString WritableCategory  = TEXT("Test");
			const FString WritableSection   = TEXT("Properties");

			UConfigSettingsToolsetTestSettings* TestObj = NewObject<UConfigSettingsToolsetTestSettings>();
			TestObj->AddToRoot();

			SettingsModule->RegisterSettings(
				FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection),
				INVTEXT("Test Section"), INVTEXT("Automation test settings"),
				TestObj);

			ON_SCOPE_EXIT
			{
				SettingsModule->UnregisterSettings(
					FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection));
				TestObj->RemoveFromRoot();
			};

			ExceptionHandler->CaptureErrorsIn([this, &WritableContainer, &WritableCategory, &WritableSection]()
			{
				const FString Original = UConfigSettingsToolset::GetSectionPropertyValues(
					WritableContainer, WritableCategory, WritableSection,
					{TEXT("bTestBoolProperty")});

				const bool bSet = UConfigSettingsToolset::SetSectionProperties(
					WritableContainer, WritableCategory, WritableSection, Original);
				TestTrue(TEXT("Set succeeded"), bSet);

				const FString After = UConfigSettingsToolset::GetSectionPropertyValues(
					WritableContainer, WritableCategory, WritableSection,
					{TEXT("bTestBoolProperty")});
				TestEqual(TEXT("Value unchanged after round-trip"), After, Original);
			});
			ExpectNoException();
		});

		It(TEXT("saves every element of a fixed-size array to the default config file"), [this]()
		{
			// UpdateSinglePropertyInConfigFile writes nothing for a fixed-size array; the Settings editor saves the section instead.
			if (!RegisterDefaultConfigSection(TEXT("FixedArray")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetSectionProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, TEXT("{\"FixedArray\": [4, 5, 6]}")));
			});
			ExpectNoException();

			TestTrue(TEXT("The array is set"), DefaultSettings->FixedArray[0] == 4 && DefaultSettings->FixedArray[2] == 6);
			const FString Saved = ReadDefaultConfigFile();
			TestTrue(FString::Printf(TEXT("Every element is saved (file: '%s')"), *Saved),
				Saved.Contains(TEXT("FixedArray[0]=4")) && Saved.Contains(TEXT("FixedArray[1]=5")) && Saved.Contains(TEXT("FixedArray[2]=6")));
		});

		It(TEXT("saves a fixed-size array set one element at a time"), [this]()
		{
			// SetObjectProperties reports an element key as written ("FixedArray[1]"); it still names the array to save.
			if (!RegisterDefaultConfigSection(TEXT("FixedArrayElement")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetSectionProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, TEXT("{\"FixedArray[1]\": 9}")));
			});
			ExpectNoException();

			TestEqual(TEXT("The element is set"), DefaultSettings->FixedArray[1], 9);
			const FString Saved = ReadDefaultConfigFile();
			TestTrue(FString::Printf(TEXT("The element is saved (file: '%s')"), *Saved), Saved.Contains(TEXT("FixedArray[1]=9")));
		});

		It(TEXT("raises error for nonexistent section"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					TestContainer, TestCategory, TEXT("NonexistentSectionXYZ12345"),
					TEXT("{\"bShouldWindowPreserveAspectRatio\": true}"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});

		It(TEXT("raises error for nonexistent property"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					TestContainer, TestCategory, TestSection,
					TEXT("{\"NonexistentPropertyXYZ12345\": true}"));
			});
			ExpectExceptionContains(TEXT("could not be set"));
		});

		It(TEXT("raises error for unparseable value"), [this]()
		{
			// Uses the test settings object so a value that is wrongly accepted can't write the project's
			// DefaultGame.ini. A JSON object can't convert to a bool; a string can be coerced (UE-402853).
			ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			if (!SettingsModule)
			{
				AddInfo(TEXT("Settings module not available; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString WritableContainer = TEXT("ConfigSettingsToolsetTest");
			const FString WritableCategory  = TEXT("Test");
			const FString WritableSection   = TEXT("Unparseable");

			UConfigSettingsToolsetTestSettings* TestObj = NewObject<UConfigSettingsToolsetTestSettings>();
			TestObj->AddToRoot();
			SettingsModule->RegisterSettings(
				FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection),
				INVTEXT("Test Section"), INVTEXT("Automation test settings"),
				TestObj);
			ON_SCOPE_EXIT
			{
				SettingsModule->UnregisterSettings(
					FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection));
				TestObj->RemoveFromRoot();
			};

			ExceptionHandler->CaptureErrorsIn([&WritableContainer, &WritableCategory, &WritableSection]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					WritableContainer, WritableCategory, WritableSection,
					TEXT("{\"bTestBoolProperty\": {\"NotABool\": 1}}"));
			});
			ExpectExceptionContains(TEXT("could not be set"));
		});
	});

	Describe(TEXT("InlineObjects"), [this]()
	{
		It(TEXT("starts from a clean test config file even when an earlier run left one behind"), [this]()
		{
			// Stands in for a crashed earlier run: a written file, and class defaults that loaded its values. Checked first so a copy
			// that is in source control is never overwritten.
			if (!CleanUpDefaultConfigFile())
			{
				ExceptionHandler.Reset();
				return;
			}
			if (!TestTrue(TEXT("The leftover config file is written"), FFileHelper::SaveStringToFile(
				TEXT("[/Script/ConfigSettingsToolset.ConfigSettingsToolsetTestInlineSettings]\r\nValue=99\r\n"), *GetDefaultConfigFile())))
			{
				return;
			}
			UConfigSettingsToolsetTestInlineSettings* InlineDefaults = GetMutableDefault<UConfigSettingsToolsetTestInlineSettings>();
			const int32 OriginalDefaultValue = InlineDefaults->Value;
			InlineDefaults->Value = 99;
			ON_SCOPE_EXIT
			{
				InlineDefaults->Value = OriginalDefaultValue;
			};

			if (!RegisterDefaultConfigSection(TEXT("InlineCleanStart")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};
			TestFalse(TEXT("The leftover config file is removed"), IFileManager::Get().FileExists(*GetDefaultConfigFile()));
			TestEqual(TEXT("A leftover value is not used"), InlineSettings->Value, 0);

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlineSettings->GetPathName(), TEXT("{\"Value\": 99}")));
			});
			ExpectNoException();
			TestTrue(TEXT("Setting the leftover value again is saved"), ReadDefaultConfigFile().Contains(TEXT("Value=99")));
		});

		It(TEXT("reads the schema and values of an object the section shows inline"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineRead")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};
			InlineSettings->Value = 1234;

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FString InlinePath = InlineSettings->GetPathName();
				TestTrue(TEXT("The section gives the object's path"), UConfigSettingsToolset::GetSectionPropertyValues(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, { TEXT("InlineSettings") }).Contains(InlinePath));
				TestTrue(TEXT("Its schema lists its properties"), UConfigSettingsToolset::GetInlineObjectSchema(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlinePath).Contains(TEXT("Values")));
				const FString Values = UConfigSettingsToolset::GetInlineObjectPropertyValues(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlinePath, { TEXT("Value") });
				TestTrue(FString::Printf(TEXT("Its values are read (got '%s')"), *Values), Values.Contains(TEXT("1234")));
			});
			ExpectNoException();
		});

		It(TEXT("sets a property of an object the section shows inline and saves it to the object's default config file"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineSet")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlineSettings->GetPathName(), TEXT("{\"Value\": 7}")));
			});
			ExpectNoException();

			TestEqual(TEXT("The value is set"), InlineSettings->Value, 7);
			const FString Saved = ReadDefaultConfigFile();
			TestTrue(FString::Printf(TEXT("The value is saved in the object's own section (file: '%s')"), *Saved),
				Saved.Contains(TEXT("ConfigSettingsToolsetTestInlineSettings]")) && Saved.Contains(TEXT("Value=7")));
		});

		It(TEXT("saves an inline object's array property"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineArray")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlineSettings->GetPathName(), TEXT("{\"Values\": [11, 12]}")));
			});
			ExpectNoException();

			TestTrue(TEXT("The array is set"), InlineSettings->Values == TArray<int32>{ 11, 12 });
			const FString Saved = ReadDefaultConfigFile();
			TestTrue(FString::Printf(TEXT("The array is saved (file: '%s')"), *Saved), Saved.Contains(TEXT("=11")) && Saved.Contains(TEXT("=12")));
		});

		It(TEXT("reaches an object shown inline by an object the section shows inline"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineNested")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("The inline object gives the nested object's path"), UConfigSettingsToolset::GetInlineObjectPropertyValues(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlineSettings->GetPathName(), { TEXT("Nested") })
					.Contains(NestedSettings->GetPathName()));
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, NestedSettings->GetPathName(), TEXT("{\"NestedValue\": 5}")));
			});
			ExpectNoException();

			TestEqual(TEXT("The nested value is set"), NestedSettings->NestedValue, 5);
			const FString Saved = ReadDefaultConfigFile();
			TestTrue(FString::Printf(TEXT("The nested value is saved (file: '%s')"), *Saved), Saved.Contains(TEXT("NestedValue=5")));
		});

		It(TEXT("notifies each object up to the section's own of a change, as the details panel does"), [this]()
		{
			// Settings that hold others inline rebuild what they derive from them on this (Mass Entity settings rebuild the processor list).
			if (!RegisterDefaultConfigSection(TEXT("InlineOwners")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Set succeeded"), UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, NestedSettings->GetPathName(), TEXT("{\"NestedValue\": 6}")));
			});
			ExpectNoException();

			TestTrue(FString::Printf(TEXT("The object showing it is notified with its own member active (got %s)"), *FString::Join(InlineSettings->NotifiedChains, TEXT(", "))),
				InlineSettings->NotifiedChains == TArray<FString>{ TEXT("Nested/NestedValue") });
			TestTrue(FString::Printf(TEXT("and so is the section's object (got %s)"), *FString::Join(DefaultSettings->NotifiedChains, TEXT(", "))),
				DefaultSettings->NotifiedChains == TArray<FString>{ TEXT("InlineSettings/NestedValue") });

			// A rejected call is rolled back, and the owners are not told of a change that did not stay.
			InlineSettings->NotifiedChains.Reset();
			DefaultSettings->NotifiedChains.Reset();
			ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::SetInlineObjectProperties(DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection,
					NestedSettings->GetPathName(), TEXT("{\"NestedValue\": 8, \"NonexistentPropertyXYZ12345\": true}"));
			});
			ExpectExceptionContains(TEXT("could not be set"));
			TestTrue(TEXT("Owners are not notified of a rejected call"), InlineSettings->NotifiedChains.IsEmpty() && DefaultSettings->NotifiedChains.IsEmpty());
		});

		It(TEXT("applies nothing when any value is rejected"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineAtomic")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			const int32 OriginalValue = InlineSettings->Value;
			ExceptionHandler->CaptureErrorsIn([this, OriginalValue]()
			{
				TestFalse(TEXT("Call reports failure"), UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlineSettings->GetPathName(),
					FString::Printf(TEXT("{\"Value\": %d, \"NonexistentPropertyXYZ12345\": true}"), OriginalValue + 9)));
			});
			ExpectExceptionContains(TEXT("could not be set"));

			TestEqual(TEXT("Accepted value rolled back"), InlineSettings->Value, OriginalValue);
			TestFalse(TEXT("Nothing is saved"), ReadDefaultConfigFile().Contains(FString::Printf(TEXT("Value=%d"), OriginalValue + 9)));
		});

		It(TEXT("refuses an object the section does not show inline"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineRefused")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			const int32 OriginalReferenced = ReferencedSettings->Value;
			ExceptionHandler->CaptureErrorsIn([this, OriginalReferenced]()
			{
				UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, ReferencedSettings->GetPathName(),
					FString::Printf(TEXT("{\"Value\": %d}"), OriginalReferenced + 4));
			});
			ExpectExceptionContains(TEXT("is not an object the section"));
			TestEqual(TEXT("A referenced object that is not shown inline is left alone"), ReferencedSettings->Value, OriginalReferenced);

			// An instanced member the panel hides (not editable, inside an editable struct) is not shown inline either.
			const int32 OriginalHidden = HiddenSettings->NestedValue;
			ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
			ExceptionHandler->CaptureErrorsIn([this, OriginalHidden]()
			{
				UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, HiddenSettings->GetPathName(),
					FString::Printf(TEXT("{\"NestedValue\": %d}"), OriginalHidden + 4));
			});
			ExpectExceptionContains(TEXT("is not an object the section"));
			TestEqual(TEXT("An object the panel hides is left alone"), HiddenSettings->NestedValue, OriginalHidden);

			ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::GetInlineObjectPropertyValues(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, TEXT("/Script/NotAModule.NotAnObject"), { TEXT("Value") });
			});
			ExpectExceptionContains(TEXT("is not an object the section"));
		});

		It(TEXT("refuses an object shown by a property the permission list hides on the section object's own class"), [this]()
		{
			// The entry is on the derived class, while the property is declared on its base: the details panel checks the object's class.
			if (!RegisterDefaultConfigSection(TEXT("InlinePermission"), /*bDerived=*/true))
			{
				return;
			}
			FPropertyEditorPermissionList& List = FPropertyEditorPermissionList::Get();
			const FDelegateEnablePathFilter SavedEnable = List.DelegateEnablePathFilter();
			const FName TestOwner = TEXT("ConfigSettingsToolsetInlinePermissionTest");
			ON_SCOPE_EXIT
			{
				List.UnregisterOwner(TestOwner);
				List.SetEnabled(SavedEnable, false);
				List.ClearCache();
				UnregisterDefaultConfigSection();
			};
			List.AddToDenyList(UConfigSettingsToolsetTestDerivedSettings::StaticClass(),
				GET_MEMBER_NAME_CHECKED(UConfigSettingsToolsetTestDefaultSettings, InlineSettings), TestOwner);
			List.SetEnabled(true, false);
			List.ClearCache();

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::GetInlineObjectPropertyValues(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, InlineSettings->GetPathName(), { TEXT("Value") });
			});
			ExpectExceptionContains(TEXT("is not an object the section"));
		});

		It(TEXT("refuses to set an inline object that is not saved to a default config file"), [this]()
		{
			if (!RegisterDefaultConfigSection(TEXT("InlineNoConfig")))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				UnregisterDefaultConfigSection();
			};

			const int32 OriginalValue = NoConfigSettings->Value;
			ExceptionHandler->CaptureErrorsIn([this, OriginalValue]()
			{
				UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, NoConfigSettings->GetPathName(),
					FString::Printf(TEXT("{\"Value\": %d}"), OriginalValue + 4));
			});
			ExpectExceptionContains(TEXT("is not saved to a default config file"));
			TestEqual(TEXT("An object not saved to config is left alone"), NoConfigSettings->Value, OriginalValue);

			// Saved to a config file, but not a default one: the Settings editor keeps such an inline edit in memory only.
			const bool bOriginalBool = UserConfigSettings->bTestBoolProperty;
			ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
			ExceptionHandler->CaptureErrorsIn([this, bOriginalBool]()
			{
				UConfigSettingsToolset::SetInlineObjectProperties(
					DefaultConfigContainer, DefaultConfigCategory, DefaultConfigSection, UserConfigSettings->GetPathName(),
					FString::Printf(TEXT("{\"bTestBoolProperty\": %s}"), bOriginalBool ? TEXT("false") : TEXT("true")));
			});
			ExpectExceptionContains(TEXT("is not saved to a default config file"));
			TestEqual(TEXT("An object saved to a non-default config file is left alone"), UserConfigSettings->bTestBoolProperty, bOriginalBool);
		});

		It(TEXT("raises error for nonexistent section"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::GetInlineObjectSchema(TestContainer, TestCategory, TEXT("NonexistentSectionXYZ12345"), TEXT("/Script/Engine.Default__Engine"));
			});
			ExpectExceptionContains(TEXT("Section not found"));
		});
	});

	Describe(TEXT("SaveSection"), [this]()
	{
		It(TEXT("saves 'Project'/'Project'/'General' without error"), [this]()
		{
			// Saving writes the whole section into the project's DefaultGame.ini; revert it if this test
			// is what checked it out, so a dev workspace is left as it was.
			ISettingsModule* SM = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			TSharedPtr<ISettingsContainer> Container = SM ? SM->GetContainer(FName(*TestContainer)) : nullptr;
			TSharedPtr<ISettingsCategory> Category = Container.IsValid() ? Container->GetCategory(FName(*TestCategory)) : nullptr;
			TSharedPtr<ISettingsSection> Section = Category.IsValid() ? Category->GetSection(FName(*TestSection)) : nullptr;
			const UObject* SettingsObject = Section.IsValid() ? Section->GetSettingsObject().Get() : nullptr;

			ISourceControlModule& SCModule = ISourceControlModule::Get();
			const FString ConfigPath = SettingsObject ? FPaths::ConvertRelativePathToFull(SettingsObject->GetDefaultConfigFilename()) : FString();

			// Build machines sync the file read-only with source control off, so there the save must be refused.
			if (!SCModule.IsEnabled() && !ConfigPath.IsEmpty() && IFileManager::Get().IsReadOnly(*ConfigPath))
			{
				bool bSaved = true;
				ExceptionHandler->CaptureErrorsIn([&bSaved]()
				{
					bSaved = UConfigSettingsToolset::SaveSection(TestContainer, TestCategory, TestSection);
				});
				ExpectExceptionContains(TEXT("read-only default config file"));
				TestFalse(TEXT("Saved"), bSaved);
				return;
			}

			FSourceControlStatePtr StateBefore = (SCModule.IsEnabled() && !ConfigPath.IsEmpty())
				? SCModule.GetProvider().GetState(ConfigPath, EStateCacheUsage::ForceUpdate) : nullptr;
			const bool bRevertAfter = StateBefore.IsValid() && StateBefore->IsSourceControlled()
				&& !StateBefore->IsCheckedOut() && !StateBefore->IsAdded();
			// The cleanup reverts the file, which would also discard offline edits in a writable, unopened copy.
			if (bRevertAfter && !IFileManager::Get().IsReadOnly(*ConfigPath))
			{
				AddInfo(TEXT("Default config file is writable without being checked out and may hold local edits; skipping."));
				ExceptionHandler.Reset();
				return;
			}
			ON_SCOPE_EXIT
			{
				if (bRevertAfter)
				{
					USourceControlHelpers::RevertFiles({ ConfigPath }, /*bSilent=*/true);
				}
			};

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const bool bSaved = UConfigSettingsToolset::SaveSection(TestContainer, TestCategory, TestSection);
				TestTrue(TEXT("Saved"), bSaved);
			});
			ExpectNoException();
		});

		It(TEXT("saves a registered writable section"), [this]()
		{
			// The test settings object saves to Saved/Config, which is writable on every machine, so the save
			// path runs even where the project's Default*.ini files are read-only.
			ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			if (!SettingsModule)
			{
				AddInfo(TEXT("Settings module not available; skipping."));
				ExceptionHandler.Reset();
				return;
			}

			const FString WritableContainer = TEXT("ConfigSettingsToolsetTest");
			const FString WritableCategory  = TEXT("Test");
			const FString WritableSection   = TEXT("Save");

			UConfigSettingsToolsetTestSettings* TestObj = NewObject<UConfigSettingsToolsetTestSettings>();
			TestObj->AddToRoot();
			SettingsModule->RegisterSettings(
				FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection),
				INVTEXT("Test Section"), INVTEXT("Automation test settings"),
				TestObj);
			ON_SCOPE_EXIT
			{
				SettingsModule->UnregisterSettings(
					FName(*WritableContainer), FName(*WritableCategory), FName(*WritableSection));
				TestObj->RemoveFromRoot();
			};

			bool bSaved = false;
			ExceptionHandler->CaptureErrorsIn([&bSaved, &WritableContainer, &WritableCategory, &WritableSection]()
			{
				bSaved = UConfigSettingsToolset::SaveSection(WritableContainer, WritableCategory, WritableSection);
			});
			ExpectNoException();
			TestTrue(TEXT("Saved"), bSaved);
		});

		It(TEXT("raises error when section does not support saving"), [this]()
		{
			FString Container, Category, Section;
			if (!FindSectionWhere([](const ISettingsSection& S){ return !S.CanSave(); },
				Container, Category, Section))
			{
				AddInfo(TEXT("No section with CanSave=false found; skipping assertion."));
				ExceptionHandler.Reset();
				return;
			}
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				UConfigSettingsToolset::SaveSection(Container, Category, Section);
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});

		It(TEXT("raises error for nonexistent section"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::SaveSection(
					TestContainer, TestCategory, TEXT("NonexistentSectionXYZ12345"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("ResetSectionToDefaults"), [this]()
	{
		It(TEXT("resets a resettable section to defaults without error"), [this]()
		{
			FString Container, Category, Section;
			if (!FindSectionWhere([](ISettingsSection& S) 
			{ 
				// Don't run this test on the sections with OnResetDefaults bound 
				// because it might expect interaction
				return S.CanResetDefaults() && !S.OnResetDefaults().IsBound(); 
			},
				Container, Category, Section))
			{
				AddInfo(TEXT("No section with CanResetDefaults=true found; skipping assertion."));
				ExceptionHandler.Reset();
				return;
			}
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				const bool bReset = UConfigSettingsToolset::ResetSectionToDefaults(Container, Category, Section);
				TestTrue(TEXT("Reset"), bReset);
			});
			ExpectNoException();
		});

		It(TEXT("raises error when section does not support reset"), [this]()
		{
			FString Container, Category, Section;
			if (!FindSectionWhere([](const ISettingsSection& S){ return !S.CanResetDefaults(); },
				Container, Category, Section))
			{
				AddInfo(TEXT("No section with CanResetDefaults=false found; skipping assertion."));
				ExceptionHandler.Reset();
				return;
			}
			ExceptionHandler->CaptureErrorsIn([&]()
			{
				UConfigSettingsToolset::ResetSectionToDefaults(Container, Category, Section);
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});

		It(TEXT("raises error for nonexistent section"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::ResetSectionToDefaults(
					TestContainer, TestCategory, TEXT("NonexistentSectionXYZ12345"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});
}
#endif

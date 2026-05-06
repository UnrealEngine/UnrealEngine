// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/AutomationTest.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#include "ConfigSettingsToolset.h"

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
	TEXT("AI.Toolsets.ConfigSettingsToolset"),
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

	Describe(TEXT("SetSectionProperties"), [this]()
	{
		It(TEXT("round-trips a property on 'Project'/'Project'/'General'"), [this]()
		{
			// The General section backs onto a DefaultConfig file. When SC is active we
			// must check the file out before SetSectionProperties will allow the write,
			// then revert afterwards to leave the workspace clean.
			FString ConfigPathToRevert;

			ISettingsModule* SM = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
			TSharedPtr<ISettingsContainer> Container = SM ? SM->GetContainer(FName(*TestContainer)) : nullptr;
			TSharedPtr<ISettingsCategory> Category = Container.IsValid() ? Container->GetCategory(FName(*TestCategory)) : nullptr;
			TSharedPtr<ISettingsSection> Section = Category.IsValid() ? Category->GetSection(FName(*TestSection)) : nullptr;
			UObject* SettingsObject = Section.IsValid() ? Section->GetSettingsObject().Get() : nullptr;

			if (SettingsObject && SettingsObject->GetClass()->HasAnyClassFlags(CLASS_DefaultConfig))
			{
				const FString ConfigPath = FPaths::ConvertRelativePathToFull(SettingsObject->GetDefaultConfigFilename());
				ISourceControlModule& SCModule = ISourceControlModule::Get();
				if (SCModule.IsEnabled())
				{
					FSourceControlStatePtr State = SCModule.GetProvider().GetState(ConfigPath, EStateCacheUsage::ForceUpdate);
					if (State.IsValid() && State->IsSourceControlled())
					{
						if (State->IsCheckedOut() || State->IsAdded())
						{
							AddWarning(TEXT("Default config file is already checked out; skipping round-trip test."));
							ExceptionHandler.Reset();
							return;
						}
						if (!USourceControlHelpers::CheckOutFile(ConfigPath))
						{
							AddWarning(TEXT("Could not check out default config file; skipping round-trip test."));
							ExceptionHandler.Reset();
							return;
						}
						ConfigPathToRevert = ConfigPath;
					}
				}
			}

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FString Original = UConfigSettingsToolset::GetSectionPropertyValues(
					TestContainer, TestCategory, TestSection,
					{TEXT("bShouldWindowPreserveAspectRatio")});

				const bool bSet = UConfigSettingsToolset::SetSectionProperties(
					TestContainer, TestCategory, TestSection, Original);
				TestTrue(TEXT("Set succeeded"), bSet);

				const FString After = UConfigSettingsToolset::GetSectionPropertyValues(
					TestContainer, TestCategory, TestSection,
					{TEXT("bShouldWindowPreserveAspectRatio")});
				TestEqual(TEXT("Value unchanged after round-trip"), After, Original);
			});

			if (!ConfigPathToRevert.IsEmpty())
			{
				USourceControlHelpers::RevertFile(ConfigPathToRevert);
			}

			ExpectNoException();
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
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});

		It(TEXT("raises error for unparseable value"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UConfigSettingsToolset::SetSectionProperties(
					TestContainer, TestCategory, TestSection,
					TEXT("{\"bShouldWindowPreserveAspectRatio\": \"NOT_A_VALID_BOOL_XYZ\"}"));
			});
			ExpectExceptionContains(TEXT("ConfigSettingsToolset"));
		});
	});

	Describe(TEXT("SaveSection"), [this]()
	{
		It(TEXT("saves 'Project'/'Project'/'General' without error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const bool bSaved = UConfigSettingsToolset::SaveSection(TestContainer, TestCategory, TestSection);
				TestTrue(TEXT("Saved"), bSaved);
			});
			ExpectNoException();
		});

		It(TEXT("raises error when section does not support saving"), [this]()
		{
			FString Container, Category, Section;
			if (!FindSectionWhere([](const ISettingsSection& S){ return !S.CanSave(); },
				Container, Category, Section))
			{
				AddWarning(TEXT("No section with CanSave=false found; skipping assertion."));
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
				AddWarning(TEXT("No section with CanResetDefaults=true found; skipping assertion."));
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
				AddWarning(TEXT("No section with CanResetDefaults=false found; skipping assertion."));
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

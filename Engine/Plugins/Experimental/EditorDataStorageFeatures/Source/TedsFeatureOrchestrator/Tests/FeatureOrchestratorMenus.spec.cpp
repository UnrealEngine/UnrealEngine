// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Framework/Commands/UIAction.h"
#include "Misc/Guid.h"
#include "TedsFeatureOrchestratorMenus.h"
#include "ToolMenu.h"
#include "ToolMenus.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator::Tests
{
	BEGIN_DEFINE_SPEC(FFeatureOrchestratorMenusSpec,
		"Editor.DataStorage.FeatureOrchestrator.Menus",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		/** A toolbar of the test's own, as a host registers one: a native section, and one that ends it. */
		FName MenuName;

		/** A pane's contributions. */
		TSharedPtr<FFeatureMenuModel> Model;

		static FMenuContribution MakeContribution(FName Id, FName Location, FName SectionName, FToolMenuInsert Insert = FToolMenuInsert())
		{
			FToolMenuSection Section;
			Section.InitSection(SectionName, TAttribute<FText>(), Insert);
			Section.AddEntry(FToolMenuEntry::InitToolBarButton(FName(*(SectionName.ToString() + TEXT("Entry"))), FUIAction()));

			FMenuContribution Contribution;
			Contribution.ContributionId = Id;
			Contribution.Location = Location;
			Contribution.Sections.Add(MoveTemp(Section));
			return Contribution;
		}

		/** The menu as ToolMenus generates it for the pane, or for no pane. */
		UToolMenu* Generate(bool bForPane) const
		{
			FToolMenuContext Context;
			if (bForPane)
			{
				UFeatureOrchestratorMenuContext* OrchestratorContext = NewObject<UFeatureOrchestratorMenuContext>();
				OrchestratorContext->Menus = Model;
				Context.AddObject(OrchestratorContext);
			}
			return UToolMenus::Get()->GenerateMenu(MenuName, Context);
		}

		static int32 IndexOfSection(const UToolMenu* Menu, FName SectionName)
		{
			return Menu ? Menu->Sections.IndexOfByPredicate([SectionName](const FToolMenuSection& Section) { return Section.Name == SectionName; }) : INDEX_NONE;
		}

	END_DEFINE_SPEC(FFeatureOrchestratorMenusSpec)

	void FFeatureOrchestratorMenusSpec::Define()
	{
		BeforeEach([this]
		{
			MenuName = FName(*FString::Printf(TEXT("FeatureOrchestrator.Tests.Toolbar.%s"), *FGuid::NewGuid().ToString()));
			UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(MenuName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);
			Menu->AddSection("Native").AddEntry(FToolMenuEntry::InitToolBarButton("NativeEntry", FUIAction()));
			Menu->AddSection("End", TAttribute<FText>(), FToolMenuInsert(NAME_None, EToolMenuInsertType::Last)).AddEntry(FToolMenuEntry::InitToolBarButton("EndEntry", FUIAction()));
			Model = MakeShared<FFeatureMenuModel>();
		});

		AfterEach([this]
		{
			UToolMenus::Get()->RemoveMenu(MenuName);
			Model.Reset();
		});

		It("Adds the sections contributed to the menu generated for the pane", [this]
		{
			Model->Register(MakeContribution("Test.Feature", MenuName, "Feature"));
			ExtendMenuWithContributions(MenuName);

			const UToolMenu* Generated = Generate(true);
			TestTrue(TEXT("The contributed section is in the menu"), IndexOfSection(Generated, "Feature") != INDEX_NONE);
			TestTrue(TEXT("The native sections are still in it"), IndexOfSection(Generated, "Native") != INDEX_NONE && IndexOfSection(Generated, "End") != INDEX_NONE);
		});

		It("Places a contributed section against a section of the menu by name", [this]
		{
			Model->Register(MakeContribution("Test.Before", MenuName, "Before", FToolMenuInsert("Native", EToolMenuInsertType::Before)));
			Model->Register(MakeContribution("Test.Default", MenuName, "Default"));
			ExtendMenuWithContributions(MenuName);

			const UToolMenu* Generated = Generate(true);
			const int32 Before = IndexOfSection(Generated, "Before");
			const int32 Native = IndexOfSection(Generated, "Native");
			const int32 Default = IndexOfSection(Generated, "Default");
			const int32 End = IndexOfSection(Generated, "End");
			TestTrue(TEXT("A section placed before the native one is before it"), Before != INDEX_NONE && Before < Native);
			TestTrue(TEXT("A section placed nowhere goes before the last one"), Default != INDEX_NONE && Native < Default && Default < End);
		});

		It("Adds nothing to a menu generated for no pane", [this]
		{
			Model->Register(MakeContribution("Test.Feature", MenuName, "Feature"));
			ExtendMenuWithContributions(MenuName);

			TestEqual(TEXT("The contributed section isn't in the menu"), IndexOfSection(Generate(false), "Feature"), INDEX_NONE);
		});

		It("Adds nothing contributed to another menu", [this]
		{
			Model->Register(MakeContribution("Test.Elsewhere", "FeatureOrchestrator.Tests.Elsewhere", "Feature"));
			ExtendMenuWithContributions(MenuName);

			TestEqual(TEXT("The section contributed elsewhere isn't in the menu"), IndexOfSection(Generate(true), "Feature"), INDEX_NONE);
		});

		It("Drops a section once its contribution is withdrawn", [this]
		{
			Model->Register(MakeContribution("Test.Feature", MenuName, "Feature"));
			ExtendMenuWithContributions(MenuName);
			Model->Unregister("Test.Feature");

			TestEqual(TEXT("The withdrawn section isn't in the menu"), IndexOfSection(Generate(true), "Feature"), INDEX_NONE);
		});
	}
}

#endif // WITH_AUTOMATION_TESTS

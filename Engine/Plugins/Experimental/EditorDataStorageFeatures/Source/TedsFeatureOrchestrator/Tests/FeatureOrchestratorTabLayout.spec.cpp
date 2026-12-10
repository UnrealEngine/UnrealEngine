// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Framework/Docking/TabManager.h"
#include "TedsFeatureOrchestratorTabs.h"
#include "Widgets/FeatureOrchestratorTabLayout.h"
#include "Widgets/Layout/SBox.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator::Tests
{
	BEGIN_DEFINE_SPEC(FFeatureOrchestratorTabLayoutSpec,
		"Editor.DataStorage.FeatureOrchestrator.TabLayout",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		const FName TabA = TEXT("TabLayoutSpec.TabA");
		const FName TabB = TEXT("TabLayoutSpec.TabB");

		/** What a test tab's CreateContent did: how often it ran, and the widget it made last. */
		struct FContent
		{
			int32 Created = 0;
			TWeakPtr<SWidget> Widget;
		};

		TSharedPtr<FFeatureOrchestratorTabLayout> Layout;
		TSharedPtr<FContent> ContentA;
		TSharedPtr<FContent> ContentB;

		/** Registers a tab whose content is recorded. */
		TSharedRef<FContent> RegisterTab(FName TabId)
		{
			const TSharedRef<FContent> Content = MakeShared<FContent>();

			FTabRegistration Registration;
			Registration.TabId = TabId;
			Registration.DisplayName = FText::FromName(TabId);
			Registration.CreateContent = [Content]() -> TSharedRef<SWidget>
			{
				const TSharedRef<SWidget> Widget = SNew(SBox);
				++Content->Created;
				Content->Widget = Widget;
				return Widget;
			};
			Layout->RegisterTab(MoveTemp(Registration));
			return Content;
		}

		/** A layout of one stack, with the tabs in the states given. */
		static TSharedRef<FTabManager::FLayout> MakeLayout(std::initializer_list<FName> OpenTabs, std::initializer_list<FName> ClosedTabs = {})
		{
			const TSharedRef<FTabManager::FStack> Stack = FTabManager::NewStack();
			for (const FName Tab : OpenTabs)
			{
				Stack->AddTab(Tab, ETabState::OpenedTab);
			}
			for (const FName Tab : ClosedTabs)
			{
				Stack->AddTab(Tab, ETabState::ClosedTab);
			}
			return FTabManager::NewLayout("FeatureOrchestratorTabLayoutSpec")->AddArea(FTabManager::NewPrimaryArea()->Split(Stack));
		}

	END_DEFINE_SPEC(FFeatureOrchestratorTabLayoutSpec)

	void FFeatureOrchestratorTabLayoutSpec::Define()
	{
		BeforeEach([this]
		{
			Layout = MakeShared<FFeatureOrchestratorTabLayout>(nullptr);
			ContentA = RegisterTab(TabA);
			ContentB = RegisterTab(TabB);
		});

		AfterEach([this]
		{
			Layout.Reset();
			ContentA.Reset();
			ContentB.Reset();
		});

		Describe("Restoring a layout", [this]
		{
			It("Creates the content of the tabs it opens, and only those", [this]
			{
				Layout->RestoreLayout(MakeLayout({ TabA }, { TabB }));

				TestTrue(TEXT("TabA is open"), Layout->IsTabOpen(TabA));
				TestFalse(TEXT("TabB isn't open"), Layout->IsTabOpen(TabB));
				TestEqual(TEXT("TabA's content was created once"), ContentA->Created, 1);
				TestEqual(TEXT("TabB's content wasn't created"), ContentB->Created, 0);
			});

			It("Hands the content of a tab that stays open to its replacement", [this]
			{
				Layout->RestoreLayout(MakeLayout({ TabA, TabB }));
				const TSharedPtr<SWidget> First = ContentA->Widget.Pin();

				Layout->RestoreLayout(MakeLayout({ TabA }, { TabB }));

				TestTrue(TEXT("TabA is still open"), Layout->IsTabOpen(TabA));
				TestEqual(TEXT("TabA's content wasn't created again"), ContentA->Created, 1);
				TestTrue(TEXT("TabA's content is the widget it was"), First.IsValid() && ContentA->Widget.Pin() == First);
			});

			It("Drops the content of a tab it doesn't open again", [this]
			{
				Layout->RestoreLayout(MakeLayout({ TabA, TabB }));
				TestTrue(TEXT("TabB's content is alive while it is open"), ContentB->Widget.IsValid());

				Layout->RestoreLayout(MakeLayout({ TabA }, { TabB }));

				TestFalse(TEXT("TabB isn't open"), Layout->IsTabOpen(TabB));
				TestFalse(TEXT("TabB's content was released"), ContentB->Widget.IsValid());
			});

			It("Creates the content anew when the tab is opened again", [this]
			{
				Layout->RestoreLayout(MakeLayout({ TabA, TabB }));
				Layout->RestoreLayout(MakeLayout({ TabA }, { TabB }));

				Layout->RestoreLayout(MakeLayout({ TabA, TabB }));

				TestTrue(TEXT("TabB is open"), Layout->IsTabOpen(TabB));
				TestEqual(TEXT("TabB's content was created a second time"), ContentB->Created, 2);
				TestTrue(TEXT("TabB's new content is alive"), ContentB->Widget.IsValid());
				TestEqual(TEXT("TabA's content was only ever created once"), ContentA->Created, 1);
			});
		});

		Describe("Closing a tab", [this]
		{
			It("Drops its content when a feature closes it", [this]
			{
				Layout->RestoreLayout(MakeLayout({ TabA, TabB }));

				Layout->CloseTab(TabB);

				TestFalse(TEXT("TabB isn't open"), Layout->IsTabOpen(TabB));
				TestFalse(TEXT("TabB's content was released"), ContentB->Widget.IsValid());
				TestTrue(TEXT("TabA's content is still alive"), ContentA->Widget.IsValid());
			});

			It("Drops its content when it is unregistered", [this]
			{
				Layout->RestoreLayout(MakeLayout({ TabA, TabB }));

				Layout->UnregisterTab(TabB);

				TestFalse(TEXT("TabB's content was released"), ContentB->Widget.IsValid());
			});
		});
	}
}

#endif // WITH_AUTOMATION_TESTS

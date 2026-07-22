// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunnerMenu.h"

#if WITH_MODULAR_TEST_RUNNER

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "SourceCodeNavigation.h"
#include "TestItems.h"

#define LOCTEXT_NAMESPACE "ModularTestRunnerWindow"

namespace
{
	FString GetModeFlagsForContext(const EMTFTestContext Context)
	{
		if (EnumHasAnyFlags(Context, EMTFTestContext::Editor) || Context == EMTFTestContext::None)
		{
			return FString();
		}
		if (EnumHasAnyFlags(Context, EMTFTestContext::Commandlet))
		{
			return TEXT("-run=ModularTest");
		}
		if (EnumHasAllFlags(Context, EMTFTestContext::Server))
		{
			return TEXT("-server");
		}
		return TEXT("-game");
	}

	template<class TItem>
	bool CanNavigateToClass(const TSharedRef<TItem> Item)
	{
		return FSourceCodeNavigation::CanNavigateToClass(Item->GetClass());
	}

	template<class TItem>
	void OnNavigateToClass(const TSharedRef<TItem> Item)
	{
		FSourceCodeNavigation::NavigateToClass(Item->GetClass());
	}

	void CopyCliCommandToClipboard(const TSharedRef<FTestCaseItem> Test)
	{
		const FString Command =  FString::Format(
			TEXT("UnrealEditor-Cmd.exe {0} {1} -ModularTest.Run={2} -RenderOffScreen -NoSound -Unattended -log -ModularTest.Filter=\"{3}\""),
			{
				FPaths::GetProjectFilePath(),
				GetModeFlagsForContext(Test->GetContext()),
				Test->GetPluginName(),
				Test->GetDisplayName()
			});
		FPlatformApplicationMisc::ClipboardCopy(*Command);
	}

	void AddCopyNameEntry(FMenuBuilder& MenuBuilder, const TSharedRef<FTestItemBase>& Item)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyName", "Copy Name"),
			LOCTEXT("CopyNameTooltip", "Copy the name to the clipboard."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([Item]()
			{
				FPlatformApplicationMisc::ClipboardCopy(*Item->GetDisplayName());
			})));
	}

	void AddCopyCliCommandEntry(FMenuBuilder& MenuBuilder, const TSharedRef<FTestCaseItem>& Item)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyCommand", "Copy command"),
			LOCTEXT("CopyCommandTooltip", "Copy the command to run this test in a terminal."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateStatic(&CopyCliCommandToClipboard, Item)));
	}

	template<class TItem>
	void AddOpenInIdeEntry(FMenuBuilder& MenuBuilder, const TSharedRef<TItem>& Item)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("OpenInIDE", "Open in IDE"),
			LOCTEXT("OpenInIDETooltip", "Open the source file in the IDE."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateStatic(&OnNavigateToClass, Item),
				FCanExecuteAction::CreateStatic(&CanNavigateToClass, Item)));
	}

	struct FItemMenuBuilder : ITestItemVisitor
	{
		FItemMenuBuilder(const TArray<TSharedPtr<FTestItemBase>>& InMountableSelection, const FModularTestRunnerMenu::FOnMountPlugins& InOnMountPlugins, const TArray<TSharedPtr<FTestItemBase>>& InUnmountableSelection, const FModularTestRunnerMenu::FOnUnmountPlugins& InOnUnmountPlugins)
			: MountableSelection(InMountableSelection)
			, OnMountPlugins(InOnMountPlugins)
			, UnmountableSelection(InUnmountableSelection)
			, OnUnmountPlugins(InOnUnmountPlugins)
			, MenuBuilder(/*bShouldCloseAfterMenuSelection*/ true, nullptr)
		{
			MenuBuilder.BeginSection("ModularTestRunnerContextMenu", LOCTEXT("ContextMenuHeading", "Modular Test Framework"));
		}

		TArray<TSharedPtr<FTestItemBase>> MountableSelection;
		FModularTestRunnerMenu::FOnMountPlugins OnMountPlugins;
		TArray<TSharedPtr<FTestItemBase>> UnmountableSelection;
		FModularTestRunnerMenu::FOnUnmountPlugins OnUnmountPlugins;

		void Finish()
		{
			MenuBuilder.EndSection();
		}

		FMenuBuilder MenuBuilder;

		virtual void Visit(TSharedRef<FPluginItem> Plugin) override
		{
			if (MountableSelection.Num() > 0 && OnMountPlugins.IsBound())
			{
				bool bAllEntryRefsLocal = true;
				for (const TSharedPtr<FTestItemBase>& Selected : MountableSelection)
				{
					bAllEntryRefsLocal &= static_cast<const FPluginItem&>(*Selected).AreAllEntryRefsLocal();
				}

				FText MountLabel;
				if (MountableSelection.Num() == 1)
				{
					MountLabel = bAllEntryRefsLocal ? LOCTEXT("MountPlugin", "Mount") : LOCTEXT("ResolvePlugin", "Resolve (may download)");
				}
				else
				{
					const FText CountLabel = FText::AsNumber(MountableSelection.Num());
					MountLabel = bAllEntryRefsLocal
						? FText::Format(LOCTEXT("MountPlugins", "Mount {0} plugins"), CountLabel)
						: FText::Format(LOCTEXT("ResolvePlugins", "Resolve {0} plugins (may download)"), CountLabel);
				}

				MenuBuilder.AddMenuEntry(
					MountLabel,
					LOCTEXT("MountPluginTooltip", "Mount the selected plugins' test companions and discover their tests."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([OnMount = OnMountPlugins, Selection = MountableSelection]()
					{
						OnMount.ExecuteIfBound(Selection);
					})));
			}

			if (UnmountableSelection.Num() > 0 && OnUnmountPlugins.IsBound())
			{
				const FText UnmountLabel = UnmountableSelection.Num() == 1
					? LOCTEXT("UnmountPlugin", "Unmount")
					: FText::Format(LOCTEXT("UnmountPlugins", "Unmount {0} plugins"), FText::AsNumber(UnmountableSelection.Num()));

				MenuBuilder.AddMenuEntry(
					UnmountLabel,
					LOCTEXT("UnmountPluginTooltip", "Unregister the selected plugins' tests and unmount their test companions."),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([OnUnmount = OnUnmountPlugins, Selection = UnmountableSelection]()
					{
						OnUnmount.ExecuteIfBound(Selection);
					})));
			}

			AddCopyNameEntry(MenuBuilder, Plugin);
		}

		virtual void Visit(TSharedRef<FSuiteItem> Suite) override
		{
			AddCopyNameEntry(MenuBuilder, Suite);
			AddOpenInIdeEntry(MenuBuilder, Suite);
		}

		virtual void Visit(TSharedRef<FTestCaseItem> Test) override
		{
			AddCopyNameEntry(MenuBuilder, Test);
			AddOpenInIdeEntry(MenuBuilder, Test);
			AddCopyCliCommandEntry(MenuBuilder, Test);
		}
	};
}

TSharedPtr<SWidget> FModularTestRunnerMenu::BuildMenuForItem(const TSharedRef<FTestItemBase>& Item, const TArray<TSharedPtr<FTestItemBase>>& MountableSelection, const FOnMountPlugins& OnMountPlugins, const TArray<TSharedPtr<FTestItemBase>>& UnmountableSelection, const FOnUnmountPlugins& OnUnmountPlugins)
{
	::FItemMenuBuilder Visitor(MountableSelection, OnMountPlugins, UnmountableSelection, OnUnmountPlugins);
	Item->Accept(Visitor);
	Visitor.Finish();
	return Visitor.MenuBuilder.MakeWidget();
}

#undef LOCTEXT_NAMESPACE

#endif

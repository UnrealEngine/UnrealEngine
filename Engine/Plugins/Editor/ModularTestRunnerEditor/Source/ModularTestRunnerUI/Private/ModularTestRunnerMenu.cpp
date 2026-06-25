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
			TEXT("UnrealEditor-Cmd.exe {0} {1} -ModularTest.Run={2} -RenderOffScreen -NoSound -Unattended -log -ModularTest.Filter={3}"), 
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
		FItemMenuBuilder()
			: MenuBuilder(/*bShouldCloseAfterMenuSelection*/ true, nullptr)
		{
			MenuBuilder.BeginSection("ModularTestRunnerContextMenu", LOCTEXT("ContextMenuHeading", "Modular Test Framework"));
		}

		void Finish()
		{
			MenuBuilder.EndSection();
		}
	
		FMenuBuilder MenuBuilder;
	
		virtual void Visit(TSharedRef<FPluginItem> Plugin) override
		{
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

TSharedPtr<SWidget> FModularTestRunnerMenu::BuildMenuForItem(const TSharedRef<FTestItemBase>& Item)
{
	::FItemMenuBuilder Visitor;
	Item->Accept(Visitor);
	Visitor.Finish();
	return Visitor.MenuBuilder.MakeWidget();
}

#undef LOCTEXT_NAMESPACE

#endif

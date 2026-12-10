// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsNavigationContextMenus.h"

#include "HAL/PlatformApplicationMisc.h"
#include "TedsNavigationContextController.h"
#include "TedsNavigationContextMenusPrivate.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsNavigationContextMenus)

#define LOCTEXT_NAMESPACE "TedsNavigationContextMenus"

using namespace UE::Editor::DataStorage;
using namespace UE::Editor::DataStorage::NavigationContext;

bool UTedsNavigationBreadcrumbMenuContext::IsValid() const
{
	return DataStorage
		&& DataStorage->IsRowAvailable(NavigationContextRow)
		&& DataStorage->IsRowAvailable(TargetRow);
}

namespace UE::Editor::DataStorage::NavigationContext
{

namespace MenusPrivate
{
	/** Wraps an action so it only runs with a valid breadcrumb context. */
	template <typename FunctorType>
	FToolMenuExecuteAction MakeExecuteAction(FunctorType&& Functor)
	{
		return FToolMenuExecuteAction::CreateLambda([Functor = Forward<FunctorType>(Functor)](const FToolMenuContext& InContext)
		{
			if (const UTedsNavigationBreadcrumbMenuContext* Context = InContext.FindContext<UTedsNavigationBreadcrumbMenuContext>();
				Context && Context->IsValid())
			{
				Functor(*Context);
			}
		});
	}
}

void RegisterBreadcrumbContextMenu()
{
	using namespace MenusPrivate;

	UToolMenus* ToolMenus = UToolMenus::Get();
	const FName MenuName = UTedsNavigationBreadcrumbMenuContext::GetDefaultMenuName();
	if (!ToolMenus || ToolMenus->IsMenuRegistered(MenuName))
	{
		return;
	}

	UToolMenu* Menu = ToolMenus->RegisterMenu(MenuName);
	FToolMenuSection& Section = Menu->AddSection(UTedsNavigationBreadcrumbMenuContext::TargetSectionName, LOCTEXT("TargetSection", "Target"));

	Section.AddMenuEntry(
		TEXT("CopyPath"),
		LOCTEXT("CopyPath", "Copy Path"),
		LOCTEXT("CopyPathTooltip", "Copy this breadcrumb's full path to the clipboard."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("GenericCommands.Copy")),
		FToolUIAction(
			MakeExecuteAction([](const UTedsNavigationBreadcrumbMenuContext& Context)
			{
				FPlatformApplicationMisc::ClipboardCopy(*Context.PathInfo.FullPath);
			}),
			FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext& InContext)
			{
				const UTedsNavigationBreadcrumbMenuContext* Context = InContext.FindContext<UTedsNavigationBreadcrumbMenuContext>();
				return Context && !Context->PathInfo.FullPath.IsEmpty();
			}),
			FToolMenuGetActionCheckState()));

	Section.AddMenuEntry(
		TEXT("Close"),
		LOCTEXT("Close", "Close"),
		LOCTEXT("CloseTooltip", "Remove this target from the navigation context. It remains in the history."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.X")),
		FToolUIAction(MakeExecuteAction([](const UTedsNavigationBreadcrumbMenuContext& Context)
		{
			Context.GetNavigationController().CloseTarget(Context.TargetRow);
		})));
}

}

#undef LOCTEXT_NAMESPACE

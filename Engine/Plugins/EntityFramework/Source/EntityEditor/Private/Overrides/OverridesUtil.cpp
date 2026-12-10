// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Overrides/OverridesUtil.h"

#include "EntityEditorModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Overrides/PropertyStateChangeMonitor.h"
#include "OverridesMenuBuilder.h"
#include "PropertyEditorDelegates.h"
#include "Widgets/DetailsItemStatusWidget.h"

namespace UE::SceneGraphEditorUIUtil
{
bool InitializeDetailPanelOverrideButton(UObject* Object, TSharedRef<FPropertyPath> TrimmedPropertyPath,
	TFunction<void()> ResetToDefaultFunc, FPropertyRowExtensionButton& ButtonToInitialize)
{
	FEntityEditorModule* EntityEditorModule = FModuleManager::GetModulePtr<FEntityEditorModule>("EntityEditor");
	if (!ensure(EntityEditorModule))
	{
		return false;
	}

	TSharedRef<FPropertyStateChangeMonitor::FWatchToken> RefCountedToken = MakeShared<FPropertyStateChangeMonitor::FWatchToken>();
	*RefCountedToken = EntityEditorModule->GetPropertyStateChangeWatcher().RegisterPropertyWatch(
		Object,	TrimmedPropertyPath);

	// TODO Update FOverridesMenuBuilder to handle multiple selection
	const bool bIsCategoryUpdateWidget = false;
	TSharedPtr<FOverridesMenuBuilder> OverrideContextMenuBuilder =
		MakeShared<FOverridesMenuBuilder>(bIsCategoryUpdateWidget, Object).ToSharedPtr();
	{
		OverrideContextMenuBuilder->SetPropertyPath(TrimmedPropertyPath);
		OverrideContextMenuBuilder->Set_ResetToDefault(FExecuteAction::CreateLambda(ResetToDefaultFunc));
	}
			
	ButtonToInitialize.Icon = TAttribute<FSlateIcon>::Create([RefCountedToken]()
		{
			if (const FDetailsItemStatusWidgetStyle* Style = DetailsItemStatusWidget::Private::MatchPropertyState(*RefCountedToken))
			{
				return Style->SlateIcon;
			}
			return FSlateIcon();
		});
	ButtonToInitialize.Label = TAttribute<FText>::Create([RefCountedToken]()
		{
			if (const FDetailsItemStatusWidgetStyle* Style = DetailsItemStatusWidget::Private::MatchPropertyState(*RefCountedToken))
			{
				return DetailsItemStatusWidget::Private::GetTooltip(*Style, *RefCountedToken);
			}
			return FText();
		});
	ButtonToInitialize.ToolTip = TAttribute<FText>::Create([RefCountedToken]()
		{
			if (const FDetailsItemStatusWidgetStyle* Style = DetailsItemStatusWidget::Private::MatchPropertyState(*RefCountedToken))
			{
				return DetailsItemStatusWidget::Private::GetTooltip(*Style, *RefCountedToken);
			}
			return FText();
		});
	ButtonToInitialize.UIAction = FUIAction(
		FExecuteAction::CreateLambda([OverrideContextMenuBuilder]()
		{
			const TSharedPtr<SWidget> Menu = OverrideContextMenuBuilder->GenerateWidget();

			TSharedPtr<SWidget> FocusedSlateWidget = FSlateApplication::Get().GetUserFocusedWidget(0);
			if (!FocusedSlateWidget)
			{
				return;
			}

			FSlateApplication::Get().PushMenu(
				FocusedSlateWidget.ToSharedRef(),
				FWidgetPath(),
				Menu.ToSharedRef(),
				FSlateApplication::Get().GetCursorPos(),
				FPopupTransitionEffect(FPopupTransitionEffect::TypeInPopup));
		}),
		FCanExecuteAction::CreateLambda([]() { return true; }),
		FGetActionCheckState(),
		FIsActionButtonVisible::CreateLambda([]() { return true; })
	);

	return true;
}
}
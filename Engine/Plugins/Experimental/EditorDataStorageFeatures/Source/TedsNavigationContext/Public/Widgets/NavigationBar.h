// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateWidgetStyleAsset.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/NavigationBarStyle.h"
#include "Widgets/SCompoundWidget.h"

class SScrollBox;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::NavigationContext
{

class SBreadcrumb;

/**
 * Shows the history controls and breadcrumbs of a navigation context. Anything placed in the side slots sits inside the
 * bar, around them.
 */
class TEDSNAVIGATIONCONTEXT_API SNavigationBar : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SNavigationBar)
		: _DataStorage(nullptr)
		, _Row(InvalidRowHandle)
		, _Style(nullptr)
	{}
		SLATE_ARGUMENT(ICoreProvider*, DataStorage)
		/** The navigation context. */
		SLATE_ARGUMENT(RowHandle, Row)
		SLATE_STYLE_ARGUMENT(FNavigationBarStyle, Style)
		/** Placed at the start of the bar, before the history controls. */
		SLATE_NAMED_SLOT(FArguments, LeftContent)
		/** Placed at the end of the bar, after the breadcrumbs. */
		SLATE_NAMED_SLOT(FArguments, RightContent)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	bool CanGoBack() const;
	bool CanGoForward() const;
	FReply OnGoBack();
	FReply OnGoForward();

	void OnSelectedBreadcrumbChanged(const TSharedPtr<SBreadcrumb>& InBreadcrumb);

	ICoreProvider* DataStorage = nullptr;
	RowHandle ContextRow = InvalidRowHandle;

	const FNavigationBarStyle* Style = nullptr;

	TSharedPtr<SScrollBox> BreadcrumbScrollBox;
};

}

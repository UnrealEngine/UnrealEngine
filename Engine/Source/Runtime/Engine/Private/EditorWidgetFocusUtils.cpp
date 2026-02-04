// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorWidgetFocusUtils.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"

namespace WidgetFocusRestorationUtils
{
	namespace Private
	{
		int32 FindChild(FChildren* Children, const TSharedRef<SWidget>& ChildToFind)
		{
			if (Children)
			{
				for (int32 ChildIdx = 0; ChildIdx < Children->Num(); ++ChildIdx)
				{
					if (TSharedRef<SWidget> Child = Children->GetChildAt(ChildIdx); ChildToFind == Child)
					{
						return ChildIdx;
					}
				}
			}

			return INDEX_NONE;
		}
	}
}

using namespace WidgetFocusRestorationUtils;

TOptional<FFocusedWidgetData> WidgetFocusRestorationUtils::GetFocusedWidgetData()
{
	if (!FSlateApplication::IsInitialized())
	{
		return TOptional<FFocusedWidgetData>{};
	}

	TSharedPtr<SWidget> FocusedWidget = FSlateApplication::Get().GetKeyboardFocusedWidget();
	// Invalid focused widget, return empty
	if (!FocusedWidget.IsValid())
	{
		return TOptional<FFocusedWidgetData>{};
	}

	FWidgetPath FocusPath;
	const bool bFoundPath = FSlateApplication::Get().FindPathToWidget(FocusedWidget.ToSharedRef(), FocusPath, EVisibility::All);

	// Invalid Path, return empty
	if (!bFoundPath)
	{
		return TOptional<FFocusedWidgetData>{};
	}

	// Build a path of indices to find focus location after SCS rerun
	TArray<FIndexTypePair> IndexPathToWidget;

	// Number of widgets, minus the window widget
	const int32 NumberOfChildren = FocusPath.Widgets.Num() - 1;
	IndexPathToWidget.Reserve(NumberOfChildren);

	TSharedPtr<SWindow> RootWidget = FocusPath.TopLevelWindow;
	FChildren* WidgetChildren = RootWidget->GetChildren();

	// Path of indices starts after the TopLevelWindow widget
	constexpr int IndexPathStart = 1;
	for (int32 WidgetIdx = IndexPathStart; WidgetIdx < FocusPath.Widgets.Num(); ++WidgetIdx)
	{
		TSharedRef<SWidget> Widget = FocusPath.Widgets[WidgetIdx].Widget;

		if (const int32 ChildIdx = WidgetFocusRestorationUtils::Private::FindChild(WidgetChildren, Widget); ChildIdx != INDEX_NONE)
		{
			IndexPathToWidget.Add(FIndexTypePair{ .Index = ChildIdx, .Type = Widget->GetType() });
			WidgetChildren = Widget->GetChildren();
		}
		else
		{
			// Could not build an index path to the focused widget, return empty
			return TOptional<FFocusedWidgetData>{};
		}
	}

	check(NumberOfChildren == IndexPathToWidget.Num());

	return FFocusedWidgetData{
		.WidgetPath = IndexPathToWidget,
		.WeakRootWidget = RootWidget
	};
}

void WidgetFocusRestorationUtils::RestoreFocusedWidget(const TOptional<FFocusedWidgetData>& FocusedWidgetData)
{
	if (!FocusedWidgetData.IsSet())
	{
		return;
	}

	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	// Try restore focus to the replacement widget after widget reconstruction (next Tick)
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([Data = FocusedWidgetData.GetValue()](float DeltaTime)
			{
				// Invalid Root Widget, do not attempt to restore focus
				if (!Data.WeakRootWidget.IsValid())
				{
					return false;
				}

				TSharedPtr<SWidget> CurrentWidget = Data.WeakRootWidget.Pin();
				TSharedPtr<SWidget> LastFocusableWidget = nullptr;

				// Go down the widget path to find the reconstructed focused widget
				for (FIndexTypePair ChildIndexTypePair : Data.WidgetPath)
				{
					FChildren* Children = CurrentWidget->GetChildren();

					// Invalid Child Index, do not attempt to restore focus
					if (!Children || ChildIndexTypePair.Index >= Children->Num())
					{
						return false;
					}

					const TSharedRef<SWidget> ChildWidget = Children->GetChildAt(ChildIndexTypePair.Index);

					// Invalid Child Type, do not attempt to restore focus
					if (ChildWidget->GetType() != ChildIndexTypePair.Type)
					{
						return false;
					}

					CurrentWidget = ChildWidget;

					// Check if the current widget is visible and supports keyboard focus
					if (CurrentWidget->SupportsKeyboardFocus() && CurrentWidget->GetVisibility().IsVisible())
					{
						LastFocusableWidget = CurrentWidget;
					}
				}

				// Invalid Widget, do not attempt to restore focus
				if (!LastFocusableWidget.IsValid())
				{
					return false;
				}

				FSlateApplication::Get().SetKeyboardFocus(LastFocusableWidget, EFocusCause::SetDirectly);

				return false;
			}
		)
	);
}

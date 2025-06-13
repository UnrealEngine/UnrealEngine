// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimDetailsNavigableWidgetRegistry.h"

#include "Framework/Application/SlateApplication.h"

namespace UE::ControlRigEditor
{
	const TSharedPtr<SWidget> FAnimDetailsNavigableWidgetRegistry::GetNext(const TSharedRef<SWidget>& Current) const
	{
		WeakWidgets.Remove(nullptr);

		const int32 CurrentIndex = WeakWidgets.IndexOfByKey(Current);
		if (CurrentIndex == INDEX_NONE)
		{
			return nullptr;
		}

		for (int32 NextIndex = CurrentIndex + 1; NextIndex < WeakWidgets.Num(); NextIndex++)
		{
			if (!WeakWidgets[NextIndex].IsValid())
			{
				continue;
			}

			const TSharedRef<SWidget> NextWidget = WeakWidgets[NextIndex].Pin().ToSharedRef();
			if (NextWidget->IsEnabled()) 
			{
				if (IsWidgetVisible(NextWidget))
				{
					return NextWidget;
				}
			}
		}

		return nullptr;
	}

	bool FAnimDetailsNavigableWidgetRegistry::IsWidgetVisible(const TSharedRef<SWidget>& Widget) const
	{
		if (Widget->GetVisibility() == EVisibility::Collapsed ||
			Widget->GetVisibility() == EVisibility::Hidden)
		{
			return false;
		}

		// In some cases details views just minimize their children, but don't flag them hidden or collapsed
		if (Widget->GetCachedGeometry().GetAbsoluteSize().IsNearlyZero())
		{
			return false;
		}

		// In some cases details views just remove their widgets from the window, but don't flag them hidden or collapsed
		const TSharedPtr<SWidget> ActiveTopLevelWindow = FSlateApplication::Get().GetActiveTopLevelWindow();
		TSharedPtr<SWidget> VisibilityTestWidget = Widget->GetParentWidget();
		while (VisibilityTestWidget.IsValid())
		{
			if (VisibilityTestWidget == ActiveTopLevelWindow)
			{
				return true;
			}

			VisibilityTestWidget = VisibilityTestWidget->GetParentWidget();
		}

		return false;
	}

	void FAnimDetailsNavigableWidgetRegistry::Register(const TSharedRef<SWidget>& InWidget)
	{
		WeakWidgets.Add(InWidget);
	}

	void FAnimDetailsNavigableWidgetRegistry::Unregister(const TSharedRef<SWidget>& InWidget)
	{
		WeakWidgets.Remove(InWidget);
	}
}

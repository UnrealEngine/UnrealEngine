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
		TSharedPtr<SWidget> VisibilityTestWidget = Widget;
		while (VisibilityTestWidget.IsValid())
		{
			if (VisibilityTestWidget->GetVisibility() == EVisibility::Collapsed ||
				VisibilityTestWidget->GetVisibility() == EVisibility::Hidden)
			{
				return false;
			}

			VisibilityTestWidget = VisibilityTestWidget->GetParentWidget();
		}

		return true;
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

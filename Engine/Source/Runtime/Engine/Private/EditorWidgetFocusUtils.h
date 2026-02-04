// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Widgets/SWidget.h"

namespace WidgetFocusRestorationUtils
{
	struct FIndexTypePair
	{
		int32 Index;
		FName Type;
	};

	struct FFocusedWidgetData
	{
		TArray<FIndexTypePair> WidgetPath;
		TWeakPtr<SWidget> WeakRootWidget;
	};

	TOptional<FFocusedWidgetData> GetFocusedWidgetData();

	void RestoreFocusedWidget(const TOptional<FFocusedWidgetData>& FocusedWidgetData);
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FMountInspectorViewModel;
class SWidget;
enum class EMountInspectorStateFilter : uint8;

class FMountInspectorSlateIMRenderer
{
public:
	FMountInspectorSlateIMRenderer();

	/** Draws the panel once and returns its root widget, or null if SlateIM could not create it. Call it once when the panel opens. */
	TSharedPtr<SWidget> CreateRootWidget(const TSharedRef<FMountInspectorViewModel>& ViewModel);

	/** Called every frame while the panel is open, after the view model has ticked. Returns false if SlateIM replaced the root widget, which means the panel can no longer be updated. */
	bool Tick();

	/** Called when the panel closes, after the root widget has been removed from the viewport. */
	void DestroyRootWidget();

private:

	void DrawPanel();
	void DrawTabs();
	void DrawToolbar();
	void DrawContainerTable();
	void DrawBundleTable();
	void DrawOptions();
	void DrawDetails();
	/** The key hints below the details strip. */
	void DrawFooter();

	TSharedPtr<FMountInspectorViewModel> ViewModel;
	TSharedPtr<SWidget> RootWidget;
	FSlateColorBrush BackgroundBrush;
	FSlateRoundedBoxBrush DetailsBrush;
	FSlateColorBrush DetailsHeaderBrush;
	/** The state filters the combo box lists, and their names. Rebuilt when the available filters change. */
	TArray<EMountInspectorStateFilter> StateFilters;
	TArray<FString> StateFilterItems;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO

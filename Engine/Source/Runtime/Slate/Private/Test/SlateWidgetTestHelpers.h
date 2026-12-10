// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Rendering/DrawElements.h"
#include "Styling/WidgetStyle.h"
#include "Types/PaintArgs.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/SWindow.h"

/** Helpers shared by the Slate widget automation tests (SlateInputWidgetsTest.cpp, SlateLayoutWidgetsTest.cpp, ...). */
namespace UE::Slate::Test::WidgetHelpers
{
	constexpr EAutomationTestFlags WidgetTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::LowPriority | EAutomationTestFlags::EngineFilter;

	/** Prepass, arrange and paint a widget at the given size, like a window would. */
	inline void PrepassAndPaint(const TSharedRef<SWidget>& Widget, const FVector2f Size = FVector2f(200.0f, 200.0f))
	{
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(Size);
		Window->SetContent(Widget);

		const FGeometry RootGeometry = FGeometry::MakeRoot(Size, FSlateLayoutTransform());
		FHittestGrid HittestGrid;
		HittestGrid.SetHittestArea(FVector2f::ZeroVector, Size);

		Widget->SlatePrepass(1.0f);

		FSlateWindowElementList ElementList(Window);
		FPaintArgs PaintArgs(nullptr, HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
		Widget->Paint(PaintArgs, RootGeometry, RootGeometry.GetLayoutBoundingRect(), ElementList, 0, FWidgetStyle(), true);
	}

	/**
	 * Paint an invalidation root with the window as its paint parent, like FSlateApplication would.
	 * @param Panel The root to paint. Null to paint the window, which is the root under global invalidation.
	 * @param HittestGrid The grid the panel is painted with. The window paints with its own grid.
	 */
	inline void PaintInvalidationRoot(const TSharedRef<SWindow>& Window, const TSharedPtr<SInvalidationPanel>& Panel, FHittestGrid& HittestGrid, const FGeometry& RootGeometry)
	{
		FSlateWindowElementList ElementList(Window);
		if (Panel)
		{
			// A hit test only returns a path that ends at a window.
			FPaintArgs PaintArgs(&Window.Get(), HittestGrid, FVector2f::ZeroVector, 0.0, 1.0f / 60.0f);
			Panel->Paint(PaintArgs, RootGeometry, RootGeometry.GetLayoutBoundingRect(), ElementList, 0, FWidgetStyle(), true);
		}
		else
		{
			Window->PaintWindow(0.0, 1.0f / 60.0f, ElementList, FWidgetStyle(), true);
		}
	}

	/** Prepass and arrange the children of a widget at the given size. */
	inline void PrepassAndArrange(const TSharedRef<SWidget>& Widget, FArrangedChildren& OutArrangedChildren, const FVector2f Size = FVector2f(200.0f, 200.0f))
	{
		Widget->SlatePrepass(1.0f);
		Widget->ArrangeChildren(FGeometry::MakeRoot(Size, FSlateLayoutTransform()), OutArrangedChildren);
	}

	inline bool IsFiniteVector(const FVector2f& V)
	{
		return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y);
	}

	inline FPointerEvent MakeMouseEvent(const FKey& Button)
	{
		TSet<FKey> PressedButtons;
		PressedButtons.Add(Button);
		return FPointerEvent(0, FVector2f(10.0f, 10.0f), FVector2f(10.0f, 10.0f), PressedButtons, Button, 0.0f, FModifierKeysState());
	}

	inline FKeyEvent MakeKeyEvent(const FKey& Key)
	{
		return FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0);
	}

	/** Builds a widget path [Window, Widget] for a window that was never added to the application (no native window). */
	inline FWidgetPath MakeDetachedPath(const TSharedRef<SWindow>& Window, const TSharedRef<SWidget>& Widget)
	{
		const FGeometry WindowGeometry = FGeometry::MakeRoot(FVector2f(64.f, 64.f), FSlateLayoutTransform());
		FArrangedChildren Arranged(EVisibility::Visible);
		Arranged.AddWidget(FArrangedWidget(Window, WindowGeometry));
		Arranged.AddWidget(FArrangedWidget(Widget, WindowGeometry));
		return FWidgetPath(Window, Arranged);
	}
}

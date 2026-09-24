// Copyright Epic Games, Inc. All Rights Reserved.

#include "Highlight/WFHighlighter.h"
#include "Debugging/SlateDebugging.h"
#include "Widgets/SWidget.h"
#if WITH_SLATE_DEBUGGING
#include "Layout/Geometry.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SWindow.h"
#endif

namespace UE::WidgetFinder::Private
{
	FHighlighter::FHighlighter() = default;

	FHighlighter::~FHighlighter()
	{
		Disable();
	}

	void FHighlighter::Enable()
	{
#if WITH_SLATE_DEBUGGING
		if (!PaintHandle.IsValid())
		{
			PaintHandle = FSlateDebugging::PaintDebugElements.AddRaw(this, &FHighlighter::HandlePaintDebugElements);
		}
#endif
	}

	void FHighlighter::Disable()
	{
#if WITH_SLATE_DEBUGGING
		if (PaintHandle.IsValid())
		{
			FSlateDebugging::PaintDebugElements.Remove(PaintHandle);
			PaintHandle.Reset();
		}
#endif
		SelectedWidgetsWeak.Reset();
	}

	void FHighlighter::SetSelection(const TArray<TWeakPtr<const SWidget>>& InWidgets)
	{
		SelectedWidgetsWeak = InWidgets;
	}

	void FHighlighter::ClearSelection()
	{
		SelectedWidgetsWeak.Reset();
	}

#if WITH_SLATE_DEBUGGING
	void FHighlighter::HandlePaintDebugElements(
		const FPaintArgs& /*Args*/,
		const FGeometry& /*AllottedGeometry*/,
		FSlateWindowElementList& OutDrawElements,
		int32& LayerId)
	{
		if (SelectedWidgetsWeak.IsEmpty())
		{
			return;
		}

		const SWindow* PaintWindow = OutDrawElements.GetPaintWindow();
		if (!PaintWindow)
		{
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(WidgetFinder::FHighlighter::HandlePaintDebugElements);

		static const FLinearColor HighlightColor(0.0f, 1.0f, 0.2f, 1.0f);

		// Hoisted: loop-invariant, and a style-set lookup that ran per widget per frame.
		const FSlateBrush* const BorderBrush = FCoreStyle::Get().GetBrush("Debug.Border");

		for (const TWeakPtr<const SWidget>& WeakWidget : SelectedWidgetsWeak)
		{
			const TSharedPtr<const SWidget> Widget = WeakWidget.Pin();
			if (!Widget.IsValid())
			{
				continue;
			}

			// Only widgets rooted under the painting window, so the transform below resolves into its space.
			const SWidget* Root = Widget.Get();
			while (const SWidget* Parent = Root->GetParentWidget().Get())
			{
				Root = Parent;
			}
			if (Root != PaintWindow)
			{
				continue;
			}

			FPaintGeometry WindowSpaceGeometry = Widget->GetCachedGeometry().ToPaintGeometry();
			WindowSpaceGeometry.AppendTransform(
				TransformCast<FSlateLayoutTransform>(Inverse(PaintWindow->GetPositionInScreen())));

			// A zero-sized widget still occupies a position (a collapsed spacer, an empty box),
			// so draw it as a line rather than nothing, like the Widget Reflector does.
			const FVector2f LocalSize = FVector2f(Widget->GetCachedGeometry().GetLocalSize());
			if (FMath::IsNearlyZero(LocalSize.X) || FMath::IsNearlyZero(LocalSize.Y))
			{
				TArray<FVector2f> LinePoints = { FVector2f::ZeroVector, LocalSize };
				FSlateDrawElement::MakeLines(
					OutDrawElements,
					++LayerId,
					WindowSpaceGeometry,
					MoveTemp(LinePoints),
					ESlateDrawEffect::None,
					HighlightColor,
					/*bAntialias*/ true,
					/*Thickness*/ 2.0f);
				continue;
			}

			FSlateDrawElement::MakeBox(
				OutDrawElements,
				++LayerId,
				WindowSpaceGeometry,
				BorderBrush,
				ESlateDrawEffect::None,
				HighlightColor);
		}
	}
#endif
}

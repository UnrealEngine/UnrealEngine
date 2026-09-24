// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
// Defines WITH_SLATE_DEBUGGING, which gates the paint hook below, so it must be included unconditionally,
// never from inside the guard it defines.
#include "Debugging/SlateDebugging.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"

class SWidget;
class FPaintArgs;
struct FGeometry;
class FSlateWindowElementList;

namespace UE::WidgetFinder::Private
{
	/**
	 * Draws a debug border around the selected widgets in the live UI, as the Widget Reflector visualizes a
	 * picked widget. Every method is a no-op where Slate debugging is compiled out.
	 *
	 * Hooks FSlateDebugging::PaintDebugElements and outlines each selection's cached geometry whenever its
	 * owning window paints. The selection is weak, so a destroyed widget simply stops being drawn.
	 */
	class FHighlighter
	{
	public:
		FHighlighter();
		~FHighlighter();

		FHighlighter(const FHighlighter&) = delete;
		FHighlighter& operator=(const FHighlighter&) = delete;

		/** Begin drawing highlights, subscribing to the paint hook. */
		void Enable();

		/** Stop drawing and unsubscribe. */
		void Disable();

		/** Set the widgets to outline. An empty array clears. */
		void SetSelection(const TArray<TWeakPtr<const SWidget>>& InWidgets);

		/** Clear the current selection. */
		void ClearSelection();

	private:
#if WITH_SLATE_DEBUGGING
		void HandlePaintDebugElements(
			const FPaintArgs& Args,
			const FGeometry& AllottedGeometry,
			FSlateWindowElementList& OutDrawElements,
			int32& LayerId);
		FDelegateHandle PaintHandle;
#endif

		TArray<TWeakPtr<const SWidget>> SelectedWidgetsWeak;
	};
}

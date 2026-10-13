// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Framework/SlateDelegates.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SEditableText;
class SWidget;
struct FGeometry;
struct FPointerEvent;

namespace UE::Subsonic::Editor
{
	/**
	 * A captioned dial over one value, as the v1.9 mock draws its knobs: drag up or down to turn it (Shift for
	 * fine steps), type into the readout under the caption, or reset it with Ctrl+click or from the right-click
	 * menu. It knows only an arc position (0 at the start of the arc, 1 at its end) and the readout text; the
	 * owner maps both to the value it stores and makes the writes.
	 */
	class SSubsonicParameterKnob : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicParameterKnob) { }
			// Read every frame, so the dial follows edits made elsewhere.
			SLATE_ATTRIBUTE(float, ArcPosition)

			SLATE_ARGUMENT(FText, Caption)

			// Draws the dial, caption and readout in the edited colour.
			SLATE_ATTRIBUTE(bool, IsEdited)

			SLATE_ATTRIBUTE(FText, ValueText)

			// Each arc position a drag reaches, between OnDragStarted and OnDragEnded.
			SLATE_EVENT(FOnFloatValueChanged, OnArcPositionChanged)

			// Also fired when the drag loses its mouse capture, so a drag always ends.
			SLATE_EVENT(FSimpleDelegate, OnDragEnded)

			SLATE_EVENT(FSimpleDelegate, OnDragStarted)

			SLATE_EVENT(FSimpleDelegate, OnResetToDefault)

			// The readout as typed, on Enter or when focus leaves it. Escape reverts without firing.
			SLATE_EVENT(FOnTextCommitted, OnValueTextCommitted)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// SWidget
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	private:
		void HandleValueTextCommitted(const FText& Text, ETextCommit::Type CommitType);
		TSharedRef<SWidget> MakeContextMenu();

		FSimpleDelegate OnResetToDefault;
		FOnTextCommitted OnValueTextCommitted;
		TAttribute<FText> ValueText;
		TSharedPtr<SEditableText> ValueTextBox;
	};
} // namespace UE::Subsonic::Editor

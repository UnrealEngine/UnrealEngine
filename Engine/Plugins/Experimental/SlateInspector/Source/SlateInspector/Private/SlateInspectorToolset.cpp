// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorToolset.h"

#include "SlateInspectorRefCache.h"
#include "SlateInspectorSnapshotRenderer.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Logging/StructuredLog.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogSlateInspector, Log, All);

namespace SlateInspectorPrivate
{

/** Escape a string for safe embedding in a JSON string value (RFC 8259). */
FString EscapeJsonString(const FString& Input)
{
	FString Result;
	Result.Reserve(Input.Len() + 16);
	for (TCHAR Character : Input)
	{
		switch (Character)
		{
		case TEXT('"'):  Result += TEXT("\\\""); break;
		case TEXT('\\'): Result += TEXT("\\\\"); break;
		case TEXT('\b'): Result += TEXT("\\b");  break;
		case TEXT('\f'): Result += TEXT("\\f");  break;
		case TEXT('\n'): Result += TEXT("\\n");  break;
		case TEXT('\r'): Result += TEXT("\\r");  break;
		case TEXT('\t'): Result += TEXT("\\t");  break;
		default:
			// Escape remaining ASCII control characters (U+0000..U+001F) per RFC 8259.
			if (Character < 0x20)
			{
				Result += FString::Printf(TEXT("\\u%04x"), static_cast<uint32>(Character));
			}
			else
			{
				Result += Character;
			}
			break;
		}
	}
	return Result;
}

} // namespace SlateInspectorPrivate

// ── Helpers ──────────────────────────────────────────────────────────

TSharedPtr<SWidget> USlateInspectorToolset::ResolveRefOrWarn(const FString& Ref)
{
	TSharedPtr<SWidget> Widget = FSlateInspectorRefCache::Get().ResolveRef(Ref);
	if (!Widget.IsValid())
	{
		UE_LOGFMT(LogSlateInspector, Warning, "SlateInspector: Could not resolve ref '{Ref}'", Ref);
	}
	return Widget;
}

FVector2D USlateInspectorToolset::GetWidgetScreenCenter(TSharedRef<SWidget> Widget)
{
	const FGeometry& Geometry = Widget->GetTickSpaceGeometry();
	return FVector2D(Geometry.GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)));
}

FKey USlateInspectorToolset::ParseMouseButtonKey(const FString& Button)
{
	if (Button.Equals(TEXT("right"), ESearchCase::IgnoreCase))
	{
		return EKeys::RightMouseButton;
	}
	if (Button.Equals(TEXT("middle"), ESearchCase::IgnoreCase))
	{
		return EKeys::MiddleMouseButton;
	}
	return EKeys::LeftMouseButton;
}

bool USlateInspectorToolset::SimulateClick(TSharedRef<SWidget> Widget, FKey MouseButton, bool bDoubleClick)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Widget);
	if (!Window.IsValid())
	{
		UE_LOGFMT(LogSlateInspector, Warning, "SlateInspector: Could not find window for widget");
		return false;
	}

	FVector2D ScreenCenter = GetWidgetScreenCenter(Widget);
	FSlateApplication::Get().SetCursorPos(ScreenCenter);

	FModifierKeysState ModifierKeys;

	// Send a mouse move event first so Slate updates hover tracking.
	// SButton (DownAndUp click method) requires IsHovered() == true on
	// mouse-up to fire OnClicked. Without this, SetCursorPos alone
	// moves the OS cursor but does not update Slate's hover state.
	FPointerEvent MoveEvent(
		0,
		ScreenCenter,
		ScreenCenter,
		TSet<FKey>(),
		EKeys::Invalid,
		0.0f,
		ModifierKeys);
	FSlateApplication::Get().ProcessMouseMoveEvent(MoveEvent);

	TSet<FKey> PressedButtons;
	PressedButtons.Add(MouseButton);

	FPointerEvent MouseEvent(
		0,
		ScreenCenter,
		ScreenCenter,
		PressedButtons,
		MouseButton,
		0.0f,
		ModifierKeys);

	if (bDoubleClick)
	{
		FSlateApplication::Get().ProcessMouseButtonDoubleClickEvent(Window->GetNativeWindow(), MouseEvent);
	}
	else
	{
		FSlateApplication::Get().ProcessMouseButtonDownEvent(Window->GetNativeWindow(), MouseEvent);

		// Release with empty pressed buttons set.
		FPointerEvent MouseUpEvent(
			0,
			ScreenCenter,
			ScreenCenter,
			TSet<FKey>(),
			MouseButton,
			0.0f,
			ModifierKeys);
		FSlateApplication::Get().ProcessMouseButtonUpEvent(MouseUpEvent);
	}

	return true;
}

// ── Snapshot tools ───────────────────────────────────────────────────

FString USlateInspectorToolset::Snapshot(const FString& Ref, int32 MaxDepth, bool bIncludeSourceLocations)
{
	TSharedPtr<SWidget> Root;
	if (!Ref.IsEmpty())
	{
		Root = ResolveRefOrWarn(Ref);
		if (!Root.IsValid())
		{
			return TEXT("Error: Could not resolve ref");
		}
	}

	return FSlateInspectorSnapshotRenderer::Render(Root, MaxDepth, bIncludeSourceLocations);
}

FToolsetImage USlateInspectorToolset::Screenshot(const FString& Ref)
{
	FToolsetImage Result;

	if (!FSlateApplication::IsInitialized())
	{
		return Result;
	}

	TSharedPtr<SWidget> Widget;
	if (!Ref.IsEmpty())
	{
		Widget = ResolveRefOrWarn(Ref);
	}
	else
	{
		// Use the active top-level window.
		TSharedPtr<SWindow> ActiveWindow = FSlateApplication::Get().GetActiveTopLevelWindow();
		Widget = ActiveWindow;
	}

	if (!Widget.IsValid())
	{
		return Result;
	}

	TArray<FColor> ColorData;
	FIntVector Size;
	if (FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), ColorData, Size))
	{
		Result.SetFromBitmap(ColorData, FIntPoint(Size.X, Size.Y));
	}

	return Result;
}

// ── Action tools ─────────────────────────────────────────────────────

bool USlateInspectorToolset::Click(const FString& Ref, const FString& Button, bool DoubleClick)
{
	TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	return SimulateClick(Widget.ToSharedRef(), ParseMouseButtonKey(Button), DoubleClick);
}

bool USlateInspectorToolset::Hover(const FString& Ref)
{
	TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Ref);
	if (!Widget.IsValid() || !FSlateApplication::IsInitialized())
	{
		return false;
	}

	FVector2D ScreenCenter = GetWidgetScreenCenter(Widget.ToSharedRef());
	FSlateApplication::Get().SetCursorPos(ScreenCenter);
	return true;
}

bool USlateInspectorToolset::Type(const FString& Ref, const FString& Text, bool Submit)
{
	TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Ref);
	if (!Widget.IsValid() || !FSlateApplication::IsInitialized())
	{
		return false;
	}

	// Focus the target widget.
	FSlateApplication::Get().SetKeyboardFocus(Widget, EFocusCause::SetDirectly);

	FModifierKeysState ModifierKeys;

	// Send each character as a key char event.
	for (TCHAR Character : Text)
	{
		FCharacterEvent CharEvent(Character, ModifierKeys, 0, false);
		FSlateApplication::Get().ProcessKeyCharEvent(CharEvent);
	}

	if (Submit)
	{
		FKeyEvent KeyDownEvent(EKeys::Enter, ModifierKeys, 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(KeyDownEvent);
		FKeyEvent KeyUpEvent(EKeys::Enter, ModifierKeys, 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyUpEvent(KeyUpEvent);
	}

	return true;
}

bool USlateInspectorToolset::PressKey(const FString& Key)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	FName KeyName(*Key);
	FKey ParsedKey(KeyName);

	if (!ParsedKey.IsValid())
	{
		UE_LOGFMT(LogSlateInspector, Warning, "SlateInspector: Unknown key '{Key}'", Key);
		return false;
	}

	FModifierKeysState ModifierKeys;
	FKeyEvent KeyDownEvent(ParsedKey, ModifierKeys, 0, false, 0, 0);
	FSlateApplication::Get().ProcessKeyDownEvent(KeyDownEvent);
	FKeyEvent KeyUpEvent(ParsedKey, ModifierKeys, 0, false, 0, 0);
	FSlateApplication::Get().ProcessKeyUpEvent(KeyUpEvent);

	return true;
}

bool USlateInspectorToolset::SelectOption(const FString& Ref, const FString& Value)
{
	TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	// Click to open the combobox dropdown.
	if (!SimulateClick(Widget.ToSharedRef(), EKeys::LeftMouseButton, false))
	{
		return false;
	}

	// Search all visible windows for a text block matching the value.
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> MatchingTextBlock;
	TArray<TSharedRef<SWindow>> VisibleWindows;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(VisibleWindows);
	for (const TSharedRef<SWindow>& Window : VisibleWindows)
	{
		TArray<TSharedRef<SWidget>> Queue;
		FChildren* WindowChildren = Window->GetChildren();
		for (int32 ChildIndex = 0; ChildIndex < WindowChildren->Num(); ++ChildIndex)
		{
			Queue.Add(WindowChildren->GetChildAt(ChildIndex));
		}

		static const FName TextBlockType(TEXT("STextBlock"));
		while (Queue.Num() > 0)
		{
			TSharedRef<SWidget> Current = Queue[0];
			Queue.RemoveAt(0);

			if (Current->GetType() == TextBlockType)
			{
				FText WidgetText = StaticCastSharedRef<STextBlock>(Current)->GetText();
				if (WidgetText.ToString() == Value)
				{
					MatchingTextBlock = Current;
					break;
				}
			}

			FChildren* CurrentChildren = Current->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < CurrentChildren->Num(); ++ChildIndex)
			{
				Queue.Add(CurrentChildren->GetChildAt(ChildIndex));
			}
		}

		if (MatchingTextBlock.IsValid())
		{
			break;
		}
	}

	if (!MatchingTextBlock.IsValid())
	{
		UE_LOGFMT(LogSlateInspector, Warning, "SlateInspector: Could not find option '{Value}'", Value);
		return false;
	}

	return SimulateClick(MatchingTextBlock.ToSharedRef(), EKeys::LeftMouseButton, false);
}

bool USlateInspectorToolset::Drag(const FString& StartRef, const FString& EndRef)
{
	TSharedPtr<SWidget> StartWidget = ResolveRefOrWarn(StartRef);
	TSharedPtr<SWidget> EndWidget = ResolveRefOrWarn(EndRef);
	if (!StartWidget.IsValid() || !EndWidget.IsValid() || !FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWindow> StartWindow = FSlateApplication::Get().FindWidgetWindow(StartWidget.ToSharedRef());
	if (!StartWindow.IsValid())
	{
		UE_LOGFMT(LogSlateInspector, Warning, "SlateInspector: Could not find window for drag source");
		return false;
	}

	FVector2D StartPosition = GetWidgetScreenCenter(StartWidget.ToSharedRef());
	FVector2D EndPosition = GetWidgetScreenCenter(EndWidget.ToSharedRef());

	FModifierKeysState ModifierKeys;
	TSet<FKey> PressedButtons;
	PressedButtons.Add(EKeys::LeftMouseButton);

	// Move cursor to start and press.
	FSlateApplication::Get().SetCursorPos(StartPosition);
	FPointerEvent MouseDownEvent(
		0, StartPosition, StartPosition,
		PressedButtons, EKeys::LeftMouseButton, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseButtonDownEvent(StartWindow->GetNativeWindow(), MouseDownEvent);

	// Move cursor to end.
	FPointerEvent MouseMoveEvent(
		0, EndPosition, StartPosition,
		PressedButtons, EKeys::Invalid, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseMoveEvent(MouseMoveEvent);
	FSlateApplication::Get().SetCursorPos(EndPosition);

	// Release at end position.
	FPointerEvent MouseUpEvent(
		0, EndPosition, EndPosition,
		TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseButtonUpEvent(MouseUpEvent);

	return true;
}

// ── Window tools ─────────────────────────────────────────────────────

FString USlateInspectorToolset::Windows(const FString& Action, int32 Index)
{
	if (!FSlateApplication::IsInitialized())
	{
		return TEXT("Error: Slate not initialized");
	}

	TArray<TSharedRef<SWindow>> VisibleWindows;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(VisibleWindows);

	if (Action.Equals(TEXT("list"), ESearchCase::IgnoreCase))
	{
		FString Result = TEXT("[");
		for (int32 WindowIndex = 0; WindowIndex < VisibleWindows.Num(); ++WindowIndex)
		{
			const TSharedRef<SWindow>& Window = VisibleWindows[WindowIndex];
			if (WindowIndex > 0)
			{
				Result += TEXT(", ");
			}
			FString Title = SlateInspectorPrivate::EscapeJsonString(Window->GetTitle().ToString());
			Result += FString::Printf(TEXT("{\"index\": %d, \"title\": \"%s\"}"),
				WindowIndex,
				*Title);
		}
		Result += TEXT("]");
		return Result;
	}

	if (Action.Equals(TEXT("select"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < VisibleWindows.Num())
		{
			VisibleWindows[Index]->BringToFront();
			FSlateApplication::Get().SetAllUserFocus(VisibleWindows[Index], EFocusCause::SetDirectly);
			return TEXT("OK");
		}
		return TEXT("Error: Invalid window index");
	}

	if (Action.Equals(TEXT("close"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < VisibleWindows.Num())
		{
			VisibleWindows[Index]->RequestDestroyWindow();
			return TEXT("OK");
		}
		return TEXT("Error: Invalid window index");
	}

	return TEXT("Error: Unknown action. Use 'list', 'select', or 'close'.");
}

// ── Wait tool ────────────────────────────────────────────────────────

bool USlateInspectorToolset::WaitFor(const FString& Text, const FString& TextGone)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	const bool bWaitForAppear = !Text.IsEmpty();
	const bool bWaitForDisappear = !TextGone.IsEmpty();

	if (!bWaitForAppear && !bWaitForDisappear)
	{
		return true;
	}

	// Walk the widget tree looking for text WITHOUT rendering a snapshot,
	// because Render() resets the ref cache and would silently invalidate
	// refs obtained from a prior Snapshot() call.
	bool bFoundText = false;
	bool bFoundTextGone = false;

	TArray<TSharedRef<SWindow>> Windows;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);

	TFunction<void(TSharedRef<SWidget>)> Walk = [&](TSharedRef<SWidget> Widget)
	{
		// Early out if both conditions already determined.
		if ((!bWaitForAppear || bFoundText) && (!bWaitForDisappear || bFoundTextGone))
		{
			return;
		}

		FString WidgetText;
		if (Widget->GetType() == FName(TEXT("STextBlock")))
		{
			WidgetText = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
		}
#if WITH_ACCESSIBILITY
		if (WidgetText.IsEmpty())
		{
			WidgetText = Widget->GetAccessibleText(EAccessibleType::Main).ToString();
		}
#endif

		if (!WidgetText.IsEmpty())
		{
			if (bWaitForAppear && WidgetText.Contains(Text))
			{
				bFoundText = true;
			}
			if (bWaitForDisappear && WidgetText.Contains(TextGone))
			{
				bFoundTextGone = true;
			}
		}

		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			Walk(Children->GetChildAt(Index));
		}
	};

	for (const TSharedRef<SWindow>& Window : Windows)
	{
		Walk(Window);
	}

	bool bAppearConditionMet = !bWaitForAppear || bFoundText;
	bool bDisappearConditionMet = !bWaitForDisappear || !bFoundTextGone;

	return bAppearConditionMet && bDisappearConditionMet;
}

// ── Form tool ────────────────────────────────────────────────────────

bool USlateInspectorToolset::FillForm(const TArray<FSlateInspectorFormField>& Fields)
{
	bool bAllSuccess = true;

	for (const FSlateInspectorFormField& Field : Fields)
	{
		bool bFieldSuccess = false;

		if (Field.FieldType.Equals(TEXT("textbox"), ESearchCase::IgnoreCase))
		{
			bFieldSuccess = Type(Field.Ref, Field.Value, false);
		}
		else if (Field.FieldType.Equals(TEXT("checkbox"), ESearchCase::IgnoreCase))
		{
			// Click the checkbox if the desired state differs from the current state.
			TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Field.Ref);
			if (Widget.IsValid() && Widget->GetType() == FName(TEXT("SCheckBox")))
			{
				TSharedRef<SCheckBox> CheckBox = StaticCastSharedRef<SCheckBox>(Widget.ToSharedRef());
				bool bDesiredChecked = Field.Value.Equals(TEXT("true"), ESearchCase::IgnoreCase);
				bool bCurrentlyChecked = CheckBox->IsChecked();
				if (bDesiredChecked != bCurrentlyChecked)
				{
					bFieldSuccess = Click(Field.Ref);
				}
				else
				{
					bFieldSuccess = true; // Already in desired state.
				}
			}
		}
		else if (Field.FieldType.Equals(TEXT("combobox"), ESearchCase::IgnoreCase))
		{
			bFieldSuccess = SelectOption(Field.Ref, Field.Value);
		}
		else if (Field.FieldType.Equals(TEXT("slider"), ESearchCase::IgnoreCase))
		{
			bFieldSuccess = Type(Field.Ref, Field.Value, true);
		}
		else
		{
			UE_LOGFMT(LogSlateInspector, Warning, "SlateInspector: Unknown field type '{FieldType}'", Field.FieldType);
		}

		if (!bFieldSuccess)
		{
			bAllSuccess = false;
		}
	}

	return bAllSuccess;
}

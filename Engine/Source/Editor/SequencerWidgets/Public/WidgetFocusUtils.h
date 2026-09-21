// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/Function.h"
#include "Delegates/IDelegateInstance.h"

#define UE_API SEQUENCERWIDGETS_API

class SWidget;
class SWindow;
struct FKeyEvent;
struct FPointerEvent;
struct FFocusEvent;
class FWidgetPath;
class FWeakWidgetPath;

/**
 * FPendingWidgetFocus is a utility class that stores a pending focus function when a SWidget is hovered over.
 * It aims to provide a way to focus on a widget without having to actually click on it. 
 * The focus function is stored on the mouse enter event and will only be executed if a key down event is sent while the widget is hovered.
 * If the mouse leave event is called without any key down event having been called, the function is reset and the focus is not modified at all.
 *
 * The pending focus is limited to the active window. Since Slate can hover widgets in background windows, the focus is only applied if
 * the hovered widget still belongs to the active window when the key is pressed. This prevents hovering over a background window from
 * stealing focus on the next key press.
 */

class FPendingWidgetFocus : public TSharedFromThis<FPendingWidgetFocus>
{
public:

	FPendingWidgetFocus() = default;
	UE_API FPendingWidgetFocus(const TArray<FName>& InTypesKeepingFocus);

	static UE_API FPendingWidgetFocus MakeNoTextEdit();
	
	UE_API ~FPendingWidgetFocus();

	UE_API void Enable(const bool InEnabled);
	UE_API bool IsEnabled() const;

	UE_API void SetPendingFocusIfNeeded(const TWeakPtr<SWidget>& InWidget);
	UE_API void ResetPendingFocus();

private:
	
	UE_API void OnPreInputKeyDown(const FKeyEvent&);
	UE_API void OnPreInputButtonDown(const FPointerEvent&);
	void OnFocusChanging(const FFocusEvent& InFocusEvent,
		const FWeakWidgetPath& InOldFocusedWidgetPath, const TSharedPtr<SWidget>& InOldFocusedWidget,
		const FWidgetPath& InNewFocusedWidgetPath, const TSharedPtr<SWidget>& InNewFocusedWidget);
	UE_API bool CanFocusBeStolen() const;

	TFunction<void()> PendingFocusFunction;
	FDelegateHandle PreInputKeyDownHandle;
	FDelegateHandle PreInputButtonDownHandle;
	FDelegateHandle OnFocusChangingHandle;
	TWeakPtr<SWindow> PendingFocusWindow;

	TArray<FName> KeepingFocus;
};

#undef UE_API

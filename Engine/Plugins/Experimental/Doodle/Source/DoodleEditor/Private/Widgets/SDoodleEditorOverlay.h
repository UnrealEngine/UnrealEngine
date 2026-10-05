// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "Modes/DoodleEditorMode.h"
#include "Widgets/SCompoundWidget.h"

class FUICommandList;
class SBox;
class UClass;
class UObject;

namespace UE::Doodle
{

class FEditorToolbox;
class IEditorContext;

/** Overlay widget hosting the toolbox over the content of the active mode */
class SEditorOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEditorOverlay)
	{
	}
		/** Host of the overlay. Defaults to a context with no scope, no context objects and the Fit size mode. */
		SLATE_ARGUMENT(TSharedPtr<IEditorContext>, Context)
		SLATE_EVENT(TDelegate<void(TSharedRef<SEditorOverlay>)>, OnRequestExit)
	SLATE_END_ARGS()

	SEditorOverlay();
	virtual ~SEditorOverlay() override;

	void Construct(const FArguments& InArgs);

	/** Returns the host of the overlay */
	TSharedRef<IEditorContext> GetOverlayContext() const;

	/** Find the first context object for the overlay of the given class */
	UObject* FindContextObject(UClass* InContextObjectClass) const;

	/** Returns the mode currently hosted by the overlay */
	TSharedPtr<FMode> GetActiveMode() const;

	/** Activates the mode with the given mode name, creating it if needed. Null if the mode is not supported. */
	TSharedPtr<FMode> ActivateMode(FName InModeName);

	/** Returns the active mode if it is of the given type */
	template<CMode T>
	TSharedPtr<T> CastActiveMode() const
	{
		return CastMode<T>(this->ActiveMode);
	}

	/** Returns the active mode if it has the given mode name */
	TSharedPtr<FMode> CastActiveMode(FName InModeName) const;

	/** Returns the mode of the given type if the overlay has created it */
	template<CMode T>
	TSharedPtr<T> FindMode() const
	{
		return ::StaticCastSharedPtr<T>(this->FindMode(TModeTraits<T>::GetModeName()));
	}

	/** Returns the mode with the given mode name if the overlay has created it */
	TSharedPtr<FMode> FindMode(FName InModeName) const;

	/** Returns the mode of the given type, creating it without activating it if needed. Null if the mode is not supported. */
	template<CMode T>
	TSharedPtr<T> FindOrCreateMode()
	{
		return ::StaticCastSharedPtr<T>(this->FindOrCreateMode(TModeTraits<T>::GetModeName()));
	}

	/** Returns the mode with the given mode name, creating it without activating it if needed. Null if the mode is not supported. */
	TSharedPtr<FMode> FindOrCreateMode(FName InModeName);

	/** Gives the overlay keyboard focus on the next tick, unless another widget has it by then */
	void RequestKeyboardFocus();

	//~ Begin SWidget
	virtual bool SupportsKeyboardFocus() const override;
	virtual FReply OnKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent) override;
	virtual FReply OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnAnalogValueChanged(const FGeometry& InGeometry, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnTouchGesture(const FGeometry& MyGeometry, const FPointerEvent& GestureEvent) override;
	virtual FReply OnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchForceChanged(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnTouchFirstMove(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply OnMotionDetected(const FGeometry& InGeometry, const FMotionEvent& InMotionEvent) override;
	//~ End SWidget

private:
	/** Returns the reply of the active mode for unhandled inputs */
	FReply GetDefaultReply() const;

	/** Exits the active mode, then shows the content, commands and toolbox of the given mode and enters it */
	void SetActiveMode(TSharedRef<FMode> InMode);

	/** Exits the active mode, if any, and leaves the overlay with no content and only its own commands */
	void ClearActiveMode();

	/** Makes a new command list with the overlay commands and the active mode's commands */
	void RebuildCommandList();

	/** Rebuilds the toolbox */
	void RebuildToolboxWidget();

	/** Switches away from a mode whose type got unregistered and drops its instance, while the mode's code is still loaded */
	void HandleModeUnregistered(FName InModeName);

	/** Gives keyboard focus to the overlay if no widget has it */
	EActiveTimerReturnType RestoreKeyboardFocus(double InCurrentTime, float InDeltaTime);

	/** Commands for the overlay and the active mode, rebuilt per mode */
	TSharedRef<FUICommandList> CommandList;

	/** Toolbox toolbar generator */
	TSharedRef<FEditorToolbox> Toolbox;

	/** Host of the overlay, handed to every mode */
	TSharedPtr<IEditorContext> OverlayContext;

	/** Mode providing the content and tools of the overlay */
	TSharedPtr<FMode> ActiveMode;

	/** Every mode created so far, by mode name */
	TMap<FName, TSharedRef<FMode>> Modes;

	/** Called to request exit of this tool */
	TDelegate<void(TSharedRef<SEditorOverlay>)> OnRequestExitDelegate;

	/** Holds the content widget of the active mode */
	TSharedPtr<SBox> ContentBox;

	/** Holds the toolbox widget, regenerated per mode */
	TSharedPtr<SBox> ToolboxBox;

	/** Subscription to the mode registry, to drop instances of unregistered modes */
	FDelegateHandle OnModeUnregisteredHandle;
};

} // UE::Doodle

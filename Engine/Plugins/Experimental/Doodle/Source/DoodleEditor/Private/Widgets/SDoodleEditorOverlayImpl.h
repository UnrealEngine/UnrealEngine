// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "Widgets/SDoodleEditorOverlay.h"

class FUICommandList;
class SBox;

namespace UE::Doodle
{

class FEditorToolbox;

/** Implementation of the SEditorOverlay */
class SEditorOverlayImpl : public SEditorOverlay
{
public:
	using Super = SEditorOverlay;

	using Super::CastActiveMode;
	using Super::FindMode;
	using Super::FindOrCreateMode;

	SEditorOverlayImpl();
	virtual ~SEditorOverlayImpl() override;

	//~ Begin SEditorOverlay
	virtual void Construct(const FArguments& InArgs) override;
	virtual TSharedRef<IEditorContext> GetOverlayContext() const override;
	virtual UObject* FindContextObject(UClass* InContextObjectClass) const override;
	virtual TSharedPtr<FMode> GetActiveMode() const override;
	virtual TSharedPtr<FMode> ActivateMode(FName InModeName) override;
	virtual TSharedPtr<FMode> CastActiveMode(FName InModeName) const override;
	virtual TSharedPtr<FMode> FindMode(FName InModeName) const override;
	virtual TSharedPtr<FMode> FindOrCreateMode(FName InModeName) override;
	virtual void RequestKeyboardFocus() override;
	//~ End SEditorOverlay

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

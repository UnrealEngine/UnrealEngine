// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"
#include "Components/SlateWrapperTypes.h"
#include "Containers/UnrealString.h"
#include "Engine/TimerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "Math/Color.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "ShooterUITestsSettingsPanel.generated.h"

class UCheckBox;
class UComboBoxString;
class UEditableTextBox;
class UHorizontalBox;
class UPanelWidget;
class UTextBlock;
class UVerticalBox;
class UWidget;

/**
 * Test bed settings panel: StateStream on/off, game thread tick rate, render loop on/off and frames per tick, vsync and the
 * render loop frame info overlay, each with a readout of the live CVar values. Builds its own widget tree, so it can
 * be dropped into a layout as is. While it is on screen it also keeps the mouse cursor visible, including in gamepad
 * mode, by holding CommonUI.AlwaysShowCursor on.
 */
UCLASS()
class UShooterUITestsSettingsPanel : public UUserWidget
{
	GENERATED_BODY()

protected:

	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:

	void BuildWidgetTree();
	void RefreshReadouts();

	UTextBlock* AddText(UPanelWidget* Parent, const FString& Text, int32 FontSize, const FLinearColor& Color);
	UVerticalBox* AddSection(UVerticalBox* Parent, const FString& Title);
	UHorizontalBox* AddRow(UVerticalBox* Section);
	UCheckBox* AddCheckBox(UHorizontalBox* Row, const FString& Label);

	UFUNCTION()
	void HandleStateStreamChanged(bool bIsChecked);

	UFUNCTION()
	void HandleGameThreadRateCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	UFUNCTION()
	void HandleRenderLoopEnabledChanged(bool bIsChecked);

	UFUNCTION()
	void HandleRenderLoopModeChanged(FString SelectedItem, ESelectInfo::Type SelectionType);

	/** The default combo box style draws dark text on a dark list, so every entry brings its own dark box and light text. */
	UFUNCTION()
	UWidget* MakeRenderLoopModeEntry(FString Item);

	UFUNCTION()
	void HandleVSyncChanged(bool bIsChecked);

	UFUNCTION()
	void HandleFrameInfoChanged(bool bIsChecked);

	UPROPERTY(Transient)
	TObjectPtr<UCheckBox> StateStreamCheckBox;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> StateStreamReadout;

	UPROPERTY(Transient)
	TObjectPtr<UEditableTextBox> GameThreadRateTextBox;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> GameThreadReadout;

	UPROPERTY(Transient)
	TObjectPtr<UCheckBox> RenderLoopEnabledCheckBox;

	UPROPERTY(Transient)
	TObjectPtr<UComboBoxString> RenderLoopComboBox;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> RenderLoopReadout;

	/** Entries made for the combo box. Nothing else references them, and Slate keeps drawing their brushes after GC. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> RenderLoopModeEntries;

	UPROPERTY(Transient)
	TObjectPtr<UCheckBox> VSyncCheckBox;

	UPROPERTY(Transient)
	TObjectPtr<UCheckBox> FrameInfoCheckBox;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> DisplayReadout;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> FrameRatesReadout;

	FTimerHandle RefreshTimerHandle;

	/** Exponential moving average of the game thread delta, for a readable measured tick rate. */
	double SmoothedDeltaSeconds = 0.0;

	/** Counts presents of this panel's window on the render thread, so render loop sub-frames are measured, not inferred. */
	TSharedPtr<struct FShooterUITestsPresentCounter> PresentCounter;

	FDelegateHandle PresentCounterHandle;

	uint64 LastPresentCount = 0;

	double LastPresentSampleSeconds = 0.0;

	double SmoothedPresentRate = 0.0;

	/** CommonUI.AlwaysShowCursor before this panel turned it on, restored on destruct. */
	bool bPreviousAlwaysShowCursor = false;
};

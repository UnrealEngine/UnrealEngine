// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonActivatableWidget.h"
#include "Widgets/IGameSettingActionInterface.h"

#include "LyraHDRCalibrationEditor.generated.h"

enum class ECommonInputType : uint8;

class UAnalogSlider;
class UCommonButtonBase;
class UCommonRichTextBlock;
class UGameSettingValueDiscreteDynamic_Bool;
class UGameSettingValueScalar;
class UImage;
class UWidget;
class UWidgetSwitcher;

UCLASS(Abstract)
class ULyraHDRCalibrationEditor : public UCommonActivatableWidget, public IGameSettingActionInterface
{
	GENERATED_BODY()
	
public:
	ULyraHDRCalibrationEditor(const FObjectInitializer& Initializer);

	// Begin IGameSettingActionInterface
	virtual bool ExecuteActionForSetting_Implementation(FGameplayTag ActionTag, UGameSetting* InSetting) override;
	// End IGameSettingActionInterface

	/** Receives the test level as a PQ code; the screen draws straight to the PQ back buffer, so author its colors as PQ codes. */
	UFUNCTION(BlueprintImplementableEvent)
	void OnMaxLuminanceChange(float InMaxLuminance);

protected:

	UPROPERTY(EditAnywhere, Category = "Restrictions")
	bool bCanCancel = true;

	virtual void NativeOnActivated() override;
	virtual void NativeOnDeactivated() override;
	virtual UWidget* NativeGetDesiredFocusTarget() const override;

private:
	UFUNCTION()
	void HandleBackClicked();

	UFUNCTION()
	void HandleDoneClicked();

	UFUNCTION()
	void HandleSliderValueChanged(float Value);

	void SetMaxLuminancePQ(float PQ);

	int32 StartingUICompositeMode;
	float MaxLuminancePQ;

	TWeakObjectPtr<UGameSettingValueScalar> ValueSetting;
	TWeakObjectPtr<UGameSettingValueDiscreteDynamic_Bool> CalibrationUsedSetting;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UImage> Checkerboard;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UAnalogSlider> Slider_MaxLuminance;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UCommonButtonBase> Button_Back;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UCommonButtonBase> Button_Done;
};

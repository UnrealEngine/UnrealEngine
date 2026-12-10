// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CommonActivatableWidget.h"
#include "Widgets/IGameSettingActionInterface.h"

#include "LyraHDRCalibrationEditor.generated.h"

enum class ECommonInputType : uint8;

class UAnalogSlider;
class UCommonButtonBase;
class UCommonRichTextBlock;
class UCommonTextBlock;
class UGameSettingValueDiscreteDynamic_Bool;
class UGameSettingValueScalar;
class UImage;
class ULyraButtonBase;
class URetainerBox;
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

	/** Slider position [0, 1]. */
	UPROPERTY(EditDefaultsOnly, Category = "HDR Calibration")
	FName ProgressParameterName = "Progress";

	/** Display peak in slider coordinates [0, 1]. */
	UPROPERTY(EditDefaultsOnly, Category = "HDR Calibration")
	FName DisplayMarkerParameterName = "DefaultValue";

	/** UI white in nits for the retainer effect. */
	UPROPERTY(EditDefaultsOnly, Category = "HDR Calibration")
	FName UILuminanceParameterName = "UILuminanceNits";

	virtual void NativeOnActivated() override;
	virtual void NativeOnDeactivated() override;
	virtual UWidget* NativeGetDesiredFocusTarget() const override;
	virtual FNavigationReply NativeOnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent, const FNavigationReply& InDefaultReply) override;

private:
	UFUNCTION()
	void HandleBackClicked();

	UFUNCTION()
	void HandleDoneClicked();

	UFUNCTION()
	void HandleResetClicked();

	UFUNCTION()
	void HandleSliderValueChanged(float Value);

	void SetMaxLuminancePQ(float PQ);

	int32 StartingUICompositeMode;
	float MaxLuminancePQ;
	float DisplayMaxLuminancePQ;

	TWeakObjectPtr<UGameSettingValueScalar> ValueSetting;
	TWeakObjectPtr<UGameSettingValueDiscreteDynamic_Bool> CalibrationUsedSetting;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UImage> Checkerboard;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UAnalogSlider> Slider_MaxLuminance;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UCommonTextBlock> Text_MaxLuminance;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UImage> Image_ProgressBar;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<URetainerBox> Retainer_Controls;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<ULyraButtonBase> Button_Reset;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UCommonButtonBase> Button_Back;

	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, AllowPrivateAccess = true))
	TObjectPtr<UCommonButtonBase> Button_Done;
};

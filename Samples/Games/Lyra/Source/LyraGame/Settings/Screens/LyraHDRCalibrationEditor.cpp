// Copyright Epic Games, Inc. All Rights Reserved.

#include "LyraHDRCalibrationEditor.h"

#include "AnalogSlider.h"
#include "ColorManagement/TransferFunctions.h"
#include "CommonButtonBase.h"
#include "CommonRichTextBlock.h"
#include "Components/Image.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameSettingValueDiscreteDynamic.h"
#include "GameSettingValueScalar.h"
#include "HAL/IConsoleManager.h"
#include "HDRHelper.h"
#include "Settings/CustomSettings/LyraSettingAction_HDRCalibrationEditor.h"
#include "Settings/LyraSettingsLocal.h"
#include "Widgets/SWindow.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LyraHDRCalibrationEditor)

struct FGeometry;

#define LOCTEXT_NAMESPACE "Lyra"

namespace HDRCalibrationEditor
{
	const float HDRCalibrationStepPQ = .01f;
	const float HDRCalibrationMinimumPQ = .51f; // About 102 nits: the first hundredth above SDR white.

	float SliderToPQ(float SliderValue)
	{
		return FMath::Lerp(HDRCalibrationMinimumPQ, 1.f, SliderValue);
	}

	float PQToSlider(float PQ)
	{
		return (PQ - HDRCalibrationMinimumPQ) / (1.f - HDRCalibrationMinimumPQ);
	}

	/** Returns the game display's reported peak, ignoring saved calibration. */
	float GetDisplayMaxLuminanceNits()
	{
		const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
		if (Window && Window->GetNativeWindow())
		{
			FHDRMetaData MetaData;
			const FVector2D TopLeft = Window->GetPositionInScreen();
			HDRGetMetaDataForWindow(MetaData, TopLeft, TopLeft + Window->GetSizeInScreen(), Window->GetNativeWindow()->GetOSWindowHandle());
			if (MetaData.bHDRSupported)
			{
				return MetaData.MaximumLuminanceInNits;
			}
		}
		return UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;
	}
}

ULyraHDRCalibrationEditor::ULyraHDRCalibrationEditor(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
	SetVisibility(ESlateVisibility::Visible);
	SetIsFocusable(true);
}

void ULyraHDRCalibrationEditor::NativeOnActivated()
{
	Super::NativeOnActivated();

	ULyraSettingsLocal* const Settings = ULyraSettingsLocal::Get();

	const float StartingNits = Settings->IsHDRCalibrationUsed() ? float(Settings->GetMaximumHDRDisplayNits()) : HDRCalibrationEditor::GetDisplayMaxLuminanceNits();

	// Bypass the 8-bit UI target to preserve calibration precision.
	IConsoleVariable* const CVarUICompositeMode = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.CompositeMode"));
	StartingUICompositeMode = CVarUICompositeMode->GetInt();
	CVarUICompositeMode->SetWithCurrentPriority(0);

	Slider_MaxLuminance->SetMinValue(0.f);
	Slider_MaxLuminance->SetMaxValue(1.f);
	Slider_MaxLuminance->SetStepSize(HDRCalibrationEditor::HDRCalibrationStepPQ / (1.f - HDRCalibrationEditor::HDRCalibrationMinimumPQ));
	SetMaxLuminancePQ(UE::Color::EncodeST2084(StartingNits));
	Slider_MaxLuminance->SetValue(HDRCalibrationEditor::PQToSlider(MaxLuminancePQ));
	Slider_MaxLuminance->OnValueChanged.AddUniqueDynamic(this, &ULyraHDRCalibrationEditor::HandleSliderValueChanged);

	Button_Done->OnClicked().AddUObject(this, &ULyraHDRCalibrationEditor::HandleDoneClicked);

	Button_Back->SetVisibility((bCanCancel)? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (bCanCancel)
	{
		Button_Back->OnClicked().AddUObject(this, &ULyraHDRCalibrationEditor::HandleBackClicked);
	}
}

void ULyraHDRCalibrationEditor::NativeOnDeactivated()
{
	Slider_MaxLuminance->OnValueChanged.RemoveAll(this);
	Button_Done->OnClicked().RemoveAll(this);
	Button_Back->OnClicked().RemoveAll(this);

	IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.UI.CompositeMode"))->SetWithCurrentPriority(StartingUICompositeMode);

	Super::NativeOnDeactivated();
}

bool ULyraHDRCalibrationEditor::ExecuteActionForSetting_Implementation(FGameplayTag ActionTag, UGameSetting* InSetting)
{
	if (InSetting)
	{
		TArray<UGameSetting*> ChildSettings = InSetting->GetChildSettings();
		if (!ChildSettings.IsEmpty())
		{
			ValueSetting = Cast<UGameSettingValueScalar>(ChildSettings[0]);
		}
		if (const ULyraSettingAction_HDRCalibrationEditor* CalibrationAction = Cast<ULyraSettingAction_HDRCalibrationEditor>(InSetting))
		{
			CalibrationUsedSetting = CalibrationAction->GetCalibrationUsedSetting();
		}
	}

	return true;
}

UWidget* ULyraHDRCalibrationEditor::NativeGetDesiredFocusTarget() const
{
	return Slider_MaxLuminance;
}

void ULyraHDRCalibrationEditor::HandleSliderValueChanged(float Value)
{
	SetMaxLuminancePQ(HDRCalibrationEditor::SliderToPQ(Value));
}

void ULyraHDRCalibrationEditor::SetMaxLuminancePQ(float PQ)
{
	MaxLuminancePQ = FMath::Clamp(PQ, HDRCalibrationEditor::HDRCalibrationMinimumPQ, 1.f);
	OnMaxLuminanceChange(MaxLuminancePQ);
}

void ULyraHDRCalibrationEditor::HandleBackClicked()
{
	DeactivateWidget();
}

void ULyraHDRCalibrationEditor::HandleDoneClicked()
{
	const float MaxLuminance = UE::Color::DecodeST2084(MaxLuminancePQ);
	DeactivateWidget();

	ULyraSettingsLocal* const Settings = ULyraSettingsLocal::Get();
	if (ValueSetting.IsValid())
	{
		ValueSetting.Get()->SetValue(MaxLuminance);
	}
	else
	{
		Settings->SetMaximumHDRDisplayNits(MaxLuminance);
	}
	if (CalibrationUsedSetting.IsValid())
	{
		CalibrationUsedSetting.Get()->SetValueFromString(LexToString(true));
	}
	else
	{
		Settings->SetHDRCalibrationUsed(true);
	}
	ULyraSettingsLocal::RefreshHDRCVars();
}

#undef LOCTEXT_NAMESPACE

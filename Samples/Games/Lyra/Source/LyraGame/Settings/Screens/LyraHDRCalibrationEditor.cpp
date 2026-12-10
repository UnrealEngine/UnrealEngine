// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LyraHDRCalibrationEditor.h"

#include "AnalogSlider.h"
#include "ColorManagement/TransferFunctions.h"
#include "CommonButtonBase.h"
#include "CommonRichTextBlock.h"
#include "CommonTextBlock.h"
#include "Components/Image.h"
#include "Components/RetainerBox.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameSettingValueDiscreteDynamic.h"
#include "GameSettingValueScalar.h"
#include "HAL/IConsoleManager.h"
#include "HDRHelper.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Settings/CustomSettings/LyraSettingAction_HDRCalibrationEditor.h"
#include "Settings/LyraSettingsLocal.h"
#include "UI/Foundation/LyraButtonBase.h"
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

	bool GetGameWindowHDRMetaData(FHDRMetaData& OutMetaData)
	{
		const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
		if (!Window || !Window->GetNativeWindow())
		{
			return false;
		}
		const FVector2D TopLeft(Window->GetPositionInScreen());
		HDRGetMetaDataForWindow(OutMetaData, TopLeft, TopLeft + FVector2D(Window->GetSizeInScreen()), Window->GetNativeWindow()->GetOSWindowHandle());
		return true;
	}

	/** Returns the game display's reported peak, ignoring saved calibration. */
	float GetDisplayMaxLuminanceNits()
	{
		FHDRMetaData MetaData;
		if (GetGameWindowHDRMetaData(MetaData) && MetaData.bHDRSupported)
		{
			return MetaData.MaximumLuminanceInNits;
		}
		return UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;
	}

	/** UI white in nits, matching the HDR composite. */
	float GetCompositeUILuminanceNits()
	{
		FHDRMetaData MetaData;
		if (!GetGameWindowHDRMetaData(MetaData))
		{
			return UE_HDR_REFERENCE_WHITE_NITS;
		}
		static const IConsoleVariable* const CVarOverrideOSMaxLuminance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HDR.Display.OverrideOSMaxLuminance"));
		const float MaxLuminance = CVarOverrideOSMaxLuminance && CVarOverrideOSMaxLuminance->GetBool() ? HDRGetDisplayMaximumLuminance() : MetaData.MaximumLuminanceInNits;
		return HDRGetUILuminance(MetaData.HDRPaperWhiteInNits, MaxLuminance);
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

	const float DisplayNits = HDRCalibrationEditor::GetDisplayMaxLuminanceNits();
	DisplayMaxLuminancePQ = FMath::Clamp(UE::Color::EncodeST2084(DisplayNits), HDRCalibrationEditor::HDRCalibrationMinimumPQ, 1.f);
	const float StartingNits = Settings->IsHDRCalibrationUsed() ? float(Settings->GetMaximumHDRDisplayNits()) : DisplayNits;

	// Match normal UI brightness while bypassing the HDR composite.
	if (UMaterialInstanceDynamic* ControlsMaterial = Retainer_Controls->GetEffectMaterial())
	{
		ControlsMaterial->SetScalarParameterValue(UILuminanceParameterName, HDRCalibrationEditor::GetCompositeUILuminanceNits());
	}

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

	if (UMaterialInstanceDynamic* ProgressMaterial = Image_ProgressBar->GetDynamicMaterial())
	{
		ProgressMaterial->SetScalarParameterValue(DisplayMarkerParameterName, HDRCalibrationEditor::PQToSlider(DisplayMaxLuminancePQ));
	}

	const float ResetNits = UE::Color::DecodeST2084(DisplayMaxLuminancePQ);
	Button_Reset->SetButtonText(FText::Format(LOCTEXT("HDRCalibrationResetFormat", "Reset to Display: {0}"), FText::AsNumber(FMath::RoundToInt32(ResetNits))));
	Button_Reset->OnClicked().AddUObject(this, &ULyraHDRCalibrationEditor::HandleResetClicked);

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
	Button_Reset->OnClicked().RemoveAll(this);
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

FNavigationReply ULyraHDRCalibrationEditor::NativeOnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent, const FNavigationReply& InDefaultReply)
{
	// Keep slider focus; buttons use input actions.
	return FNavigationReply::Stop();
}

void ULyraHDRCalibrationEditor::HandleSliderValueChanged(float Value)
{
	SetMaxLuminancePQ(HDRCalibrationEditor::SliderToPQ(Value));
}

void ULyraHDRCalibrationEditor::SetMaxLuminancePQ(float PQ)
{
	MaxLuminancePQ = FMath::Clamp(PQ, HDRCalibrationEditor::HDRCalibrationMinimumPQ, 1.f);
	Text_MaxLuminance->SetText(FText::Format(LOCTEXT("HDRCalibrationNitsFormat", "{0} nits"), FText::AsNumber(FMath::RoundToInt32(UE::Color::DecodeST2084(MaxLuminancePQ)))));
	if (UMaterialInstanceDynamic* ProgressMaterial = Image_ProgressBar->GetDynamicMaterial())
	{
		ProgressMaterial->SetScalarParameterValue(ProgressParameterName, HDRCalibrationEditor::PQToSlider(MaxLuminancePQ));
	}
	OnMaxLuminanceChange(MaxLuminancePQ);
}

void ULyraHDRCalibrationEditor::HandleResetClicked()
{
	SetMaxLuminancePQ(DisplayMaxLuminancePQ);
	Slider_MaxLuminance->SetValue(HDRCalibrationEditor::PQToSlider(MaxLuminancePQ));
}

void ULyraHDRCalibrationEditor::HandleBackClicked()
{
	DeactivateWidget();
}

void ULyraHDRCalibrationEditor::HandleDoneClicked()
{
	const int32 MaxLuminance = FMath::RoundToInt32(UE::Color::DecodeST2084(MaxLuminancePQ));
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

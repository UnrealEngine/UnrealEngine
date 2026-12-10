// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicMixFader.h"

#include "AudioDefines.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitSliderWidgetSettings.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "Utils/AudioToolkitValueMapper.h"
#include "Widgets/SAudioToolkitSliderWidget.h"

// The toolkit's UE::Audio would otherwise hide ::Audio from UE::Subsonic code that follows this file in a unity build.
namespace UE::Subsonic
{
	namespace Audio = ::Audio;
}

namespace UE::Subsonic::Editor
{
	namespace MixFaderPrivate
	{
		constexpr float Width = 64.0f;
		constexpr float Height = 150.0f;

		using FToolkitSlider = UE::Audio::WidgetToolkit::SAudioToolkitSliderWidget;

		EAudioToolkitValueMapping GetMapping(ControlBusMixCardModel::EFaderScale Scale)
		{
			if (Scale == ControlBusMixCardModel::EFaderScale::Volume)
			{
				return EAudioToolkitValueMapping::Decibels;
			}

			if (Scale == ControlBusMixCardModel::EFaderScale::Frequency)
			{
				return EAudioToolkitValueMapping::Frequency;
			}

			return EAudioToolkitValueMapping::Linear;
		}

		FLinearColor GetAccentColor()
		{
			const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			return Style ? Style->GetSlateColor("SubsonicEditor.Color.Accent").GetSpecifiedColor() : FLinearColor::White;
		}
	} // namespace MixFaderPrivate

	void SSubsonicMixFader::Construct(const FArguments& InArgs)
	{
		using namespace MixFaderPrivate;

		OnValueChanged = InArgs._OnValueChanged;
		OnValueCommitted = InArgs._OnValueCommitted;

		const ControlBusMixCardModel::FFaderSpec& Spec = InArgs._Spec;
		const EAudioToolkitValueMapping Mapping = GetMapping(Spec.Scale);

		FAudioToolkitSliderWidgetSettings Settings;
		Settings.DesiredSize = FVector2D(Width, Height);
		Settings.BackplateSize = FVector2D(16.0f, Height);
		Settings.BackplateCornerRadius = 8.0f;
		Settings.TrackSize = FVector2D(6.0f, Height - 10.0f);
		Settings.TrackCornerRadius = 3.0f;
		Settings.HandleSize = FVector2D(14.0f, 14.0f);
		Settings.HandleCornerRadius = 7.0f;
		Settings.Fill = FAudioToolkitFillPainterSettings(GetAccentColor());
		Settings.Behavior.Mapping = Mapping;
		Settings.Behavior.RangeStart = Spec.UnitMin;
		Settings.Behavior.RangeEnd = Spec.SliderMax;

		// The strip shows its own value box, which can go past the fader's range.
		Settings.Behavior.bShowLabel = false;

		// The wheel scrolls the card instead, as on the Play Source knobs.
		Settings.Interaction.bWheelEnabled = false;

		Slider = SNew(FToolkitSlider)
			.Settings(Settings)
			.OnMouseCaptureBegin(InArgs._OnMouseCaptureBegin)
			.OnMouseCaptureEnd(InArgs._OnMouseCaptureEnd)
			.OnValueChanged(this, &SSubsonicMixFader::HandleValueChanged)
			.OnValueCommitted(this, &SSubsonicMixFader::HandleValueCommitted);

		ChildSlot
		[
			Slider.ToSharedRef()
		];
	}

	void SSubsonicMixFader::SetValue(float InUnitValue)
	{
		StaticCastSharedPtr<MixFaderPrivate::FToolkitSlider>(Slider)->SetOutputValue(InUnitValue);
	}

	float SSubsonicMixFader::GetValue() const
	{
		return StaticCastSharedPtr<MixFaderPrivate::FToolkitSlider>(Slider)->GetOutputValue();
	}

	void SSubsonicMixFader::HandleValueChanged(float InNormalizedValue)
	{
		OnValueChanged.ExecuteIfBound(GetValue());
	}

	void SSubsonicMixFader::HandleValueCommitted(float InNormalizedValue)
	{
		OnValueCommitted.ExecuteIfBound(GetValue());
	}
} // namespace UE::Subsonic::Editor

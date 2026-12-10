// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/SlateDelegates.h"
#include "SubsonicControlBusMixActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Subsonic::Editor
{
	// Vertical Audio Widget Toolkit fader in the bus parameter's units, up to the spec's SliderMax.
	class SSubsonicMixFader : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicMixFader) { }
			SLATE_ARGUMENT(ControlBusMixCardModel::FFaderSpec, Spec)
			SLATE_EVENT(FSimpleDelegate, OnMouseCaptureBegin)
			SLATE_EVENT(FSimpleDelegate, OnMouseCaptureEnd)

			// Fired with the value in units while the user drags or wheels.
			SLATE_EVENT(FOnFloatValueChanged, OnValueChanged)

			// Fired with the value in units when a drag releases or a wheel notch lands.
			SLATE_EVENT(FOnFloatValueChanged, OnValueCommitted)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Moves the fader without firing either event.
		void SetValue(float InUnitValue);

		float GetValue() const;

	private:
		void HandleValueChanged(float InNormalizedValue);
		void HandleValueCommitted(float InNormalizedValue);

		FOnFloatValueChanged OnValueChanged;
		FOnFloatValueChanged OnValueCommitted;

		// The toolkit slider, held as a plain widget so this header needs none of the toolkit's.
		TSharedPtr<SWidget> Slider;
	};
} // namespace UE::Subsonic::Editor

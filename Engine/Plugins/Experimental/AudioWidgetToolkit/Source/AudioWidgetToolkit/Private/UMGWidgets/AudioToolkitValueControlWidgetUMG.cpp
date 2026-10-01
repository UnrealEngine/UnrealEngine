// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGWidgets/AudioToolkitValueControlWidgetUMG.h"

#include "Curves/CurveFloat.h"
#include "DataProviders/AudioToolkitDataProviderHandle.h"
#include "UObject/WeakObjectPtr.h"
#include "Utils/AudioToolkitValueMapper.h"
#include "WidgetDataProviders/AudioToolkitValueControlProvider.h"
#include "Widgets/SAudioToolkitValueControlWidget.h"

using namespace UE::Audio::WidgetToolkit;

#define LOCTEXT_NAMESPACE "AudioToolkitValueControlWidget"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitValueControlWidgetUMGPrivate
	{
		// Builds a mapper configured the way the slate widget would be, for queries before construction.
		// The custom mapping function is unavailable at that point; the mapper falls back to the identity
		// mapping and stays continuous, since the step grid lives on the curve's output range.
		FAudioToolkitValueMapper MakeFallbackMapper(const FAudioToolkitValueControlBehaviorSettings& InBehavior)
		{
			FAudioToolkitValueRange Range;
			Range.Start = InBehavior.RangeStart;
			Range.End = InBehavior.RangeEnd;

			const float StepSize = InBehavior.Mapping == EAudioToolkitValueMapping::Custom ? 0.0f : InBehavior.ValueStepSize;

			FAudioToolkitValueMapper Mapper;
			Mapper.Configure(InBehavior.Mapping, Range, StepSize, InBehavior.CurveExponent);

			return Mapper;
		}
	}
}

#if WITH_EDITOR
const FText UAudioToolkitValueControlWidget::GetPaletteCategory()
{
	return LOCTEXT("PaletteCategory", "AudioWidgetToolkit");
}
#endif

void UAudioToolkitValueControlWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	if (ValueControlWidget.IsValid())
	{
		UpdateWidgetAppearance();

		ValueControlWidget->SetValue(Value);

		// Read back so the property reflects the clamped/snapped value.
		Value = ValueControlWidget->GetValue();
	}
}

void UAudioToolkitValueControlWidget::UpdateWidgetAppearance()
{
	const FAudioToolkitValueControlBehaviorSettings& Behavior = GetBehaviorSettings();

	// Re-adapted every sync so live edits to the curve asset take effect immediately. The load itself
	// runs only when the path changes; a failed load falls back to find-only probes so a broken path
	// does not trigger a synchronous load attempt on every sync.
	if (Behavior.Mapping == EAudioToolkitValueMapping::Custom && !Behavior.CustomMappingCurve.IsNull())
	{
		if (Behavior.CustomMappingCurve != AttemptedMappingCurvePath)
		{
			AttemptedMappingCurvePath = Behavior.CustomMappingCurve;
			LoadedMappingCurve = Cast<UCurveFloat>(Behavior.CustomMappingCurve.TryLoad());
		}
		else if (LoadedMappingCurve == nullptr)
		{
			LoadedMappingCurve = Cast<UCurveFloat>(Behavior.CustomMappingCurve.ResolveObject());
		}
	}
	else
	{
		AttemptedMappingCurvePath.Reset();
		LoadedMappingCurve = nullptr;
	}

	if (LoadedMappingCurve)
	{
		ValueControlWidget->SetCustomMapping([WeakCurve = TWeakObjectPtr<const UCurveFloat>(LoadedMappingCurve)](float InTravelFraction)
		{
			const UCurveFloat* const Curve = WeakCurve.Get();

			return Curve ? Curve->GetFloatValue(InTravelFraction) : InTravelFraction;
		});
	}
	else
	{
		ValueControlWidget->SetCustomMapping(nullptr);
	}
}

void UAudioToolkitValueControlWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	ValueControlWidget.Reset();

	// Nothing consumes the pinned curve without a slate widget; a rebuilt widget re-resolves it.
	LoadedMappingCurve = nullptr;
	AttemptedMappingCurvePath.Reset();
}

void UAudioToolkitValueControlWidget::SetValue(float InValue)
{
	using namespace UE::Audio::WidgetToolkit::AudioToolkitValueControlWidgetUMGPrivate;

	if (ValueControlWidget.IsValid())
	{
		ValueControlWidget->SetValue(InValue);

		// Read back so the property reflects the clamped/snapped value.
		Value = ValueControlWidget->GetValue();
	}
	else
	{
		const FAudioToolkitValueMapper Mapper = MakeFallbackMapper(GetBehaviorSettings());

		Value = Mapper.ToNormalized(Mapper.ToValue(InValue));
	}
}

float UAudioToolkitValueControlWidget::GetOutputValue() const
{
	using namespace UE::Audio::WidgetToolkit::AudioToolkitValueControlWidgetUMGPrivate;

	if (ValueControlWidget.IsValid())
	{
		return ValueControlWidget->GetOutputValue();
	}

	return MakeFallbackMapper(GetBehaviorSettings()).ToValue(Value);
}

void UAudioToolkitValueControlWidget::SetOutputValue(float InOutputValue)
{
	using namespace UE::Audio::WidgetToolkit::AudioToolkitValueControlWidgetUMGPrivate;

	if (ValueControlWidget.IsValid())
	{
		ValueControlWidget->SetOutputValue(InOutputValue);
		Value = ValueControlWidget->GetValue();
	}
	else
	{
		// ToNormalized clamps to the range and snaps to the step grid itself.
		Value = MakeFallbackMapper(GetBehaviorSettings()).ToNormalized(InOutputValue);
	}
}

int32 UAudioToolkitValueControlWidget::GetStepIndex() const
{
	using namespace UE::Audio::WidgetToolkit::AudioToolkitValueControlWidgetUMGPrivate;

	if (ValueControlWidget.IsValid())
	{
		return ValueControlWidget->GetStepIndex();
	}

	const FAudioToolkitValueMapper Mapper = MakeFallbackMapper(GetBehaviorSettings());

	return Mapper.GetStepIndex(Mapper.ToValue(Value));
}

void UAudioToolkitValueControlWidget::SetStepIndex(int32 InStepIndex)
{
	using namespace UE::Audio::WidgetToolkit::AudioToolkitValueControlWidgetUMGPrivate;

	if (ValueControlWidget.IsValid())
	{
		ValueControlWidget->SetStepIndex(InStepIndex);
		Value = ValueControlWidget->GetValue();
	}
	else
	{
		const FAudioToolkitValueMapper Mapper = MakeFallbackMapper(GetBehaviorSettings());

		Value = Mapper.ToNormalized(Mapper.GetValueForStepIndex(InStepIndex));
	}
}

int32 UAudioToolkitValueControlWidget::GetNumSteps() const
{
	using namespace UE::Audio::WidgetToolkit::AudioToolkitValueControlWidgetUMGPrivate;

	if (ValueControlWidget.IsValid())
	{
		return ValueControlWidget->GetNumSteps();
	}

	return MakeFallbackMapper(GetBehaviorSettings()).GetNumSteps();
}

UAudioToolkitDataProviderHandle* UAudioToolkitValueControlWidget::GetDataProviderHandle()
{
	if (DataProviderHandle == nullptr)
	{
		DataProviderHandle = NewObject<UAudioToolkitDataProviderHandle>(this);
		DataProviderHandle->SetProvider(GetOrCreateValueProvider());
	}

	return DataProviderHandle;
}

TSharedRef<FAudioToolkitValueControlProvider> UAudioToolkitValueControlWidget::GetOrCreateValueProvider()
{
	if (!ValueProvider.IsValid())
	{
		ValueProvider = MakeShared<FAudioToolkitValueControlProvider>();
	}

	return ValueProvider.ToSharedRef();
}

void UAudioToolkitValueControlWidget::HandleValueChanged(float InValue)
{
	// The slate widget reports the normalized value, the same space this Value property lives in.
	Value = InValue;

	OnValueChanged.Broadcast(InValue);
}

void UAudioToolkitValueControlWidget::HandleValueCommitted(float InValue)
{
	Value = InValue;

	OnValueCommitted.Broadcast(InValue);
}

void UAudioToolkitValueControlWidget::HandleMouseCaptureBegin()
{
	OnMouseCaptureBegin.Broadcast();
}

void UAudioToolkitValueControlWidget::HandleMouseCaptureEnd()
{
	OnMouseCaptureEnd.Broadcast();
}

#undef LOCTEXT_NAMESPACE

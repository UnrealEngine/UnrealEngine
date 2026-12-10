// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitUMGBehaviorHelpers.h"

#include "Curves/CurveFloat.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::Audio::WidgetToolkit::UMGBehaviorHelpers
{
	const UCurveFloat* ResolveMappingCurve(const FAudioToolkitValueControlBehaviorSettings& InBehavior, const UCurveFloat* InLoadedCurve, FSoftObjectPath& InOutAttemptedPath)
	{
		if (InBehavior.Mapping == EAudioToolkitValueMapping::Custom && !InBehavior.CustomMappingCurve.IsNull())
		{
			if (InBehavior.CustomMappingCurve != InOutAttemptedPath)
			{
				InOutAttemptedPath = InBehavior.CustomMappingCurve;

				return Cast<UCurveFloat>(InBehavior.CustomMappingCurve.TryLoad());
			}
			else if (InLoadedCurve == nullptr)
			{
				return Cast<UCurveFloat>(InBehavior.CustomMappingCurve.ResolveObject());
			}

			return InLoadedCurve;
		}

		InOutAttemptedPath.Reset();

		return nullptr;
	}

	TFunction<float(float)> MakeMappingFunction(const UCurveFloat* InCurve)
	{
		if (InCurve == nullptr)
		{
			return TFunction<float(float)>();
		}

		return [WeakCurve = TWeakObjectPtr<const UCurveFloat>(InCurve)](float InTravelFraction)
			{
				const UCurveFloat* const Curve = WeakCurve.Get();

				return Curve ? Curve->GetFloatValue(InTravelFraction) : InTravelFraction;
			};
	}

#if WITH_EDITOR
	void ApplyMappingUnitsOnEdit(const FPropertyChangedEvent& InPropertyChangedEvent, FAudioToolkitValueControlBehaviorSettings& InOutBehavior)
	{
		const FName PropertyName = InPropertyChangedEvent.GetPropertyName();

		// A reset Units Text would take the class default, which belongs to the default mapping; it follows the current mapping.
		const bool bUnitsTextReset = PropertyName == GET_MEMBER_NAME_CHECKED(FAudioToolkitValueControlBehaviorSettings, UnitsText) && (InPropertyChangedEvent.ChangeType & EPropertyChangeType::ResetToDefault) != 0;

		if (PropertyName == GET_MEMBER_NAME_CHECKED(FAudioToolkitValueControlBehaviorSettings, Mapping) || bUnitsTextReset)
		{
			InOutBehavior.UnitsText = ValueControlSettingsDefaults::GetUnitsTextForMapping(InOutBehavior.Mapping);
		}
	}
#endif
}

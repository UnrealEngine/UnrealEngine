// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "AudioDrivenAnimationCustomizations.h"
#include "AudioDrivenAnimationConfig.h"
#include "SEnumGroupsWidget.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"

namespace UE::MetaHuman::Private
{
TSharedRef<IPropertyTypeCustomization> FAudioSolveOverridesPropertyTypeCustomization::MakeInstance()
{
	return MakeShared<FAudioSolveOverridesPropertyTypeCustomization>();
}

void FAudioSolveOverridesPropertyTypeCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	HeaderRow
		.NameContent()[StructPropertyHandle->CreatePropertyNameWidget()]
		.ValueContent()[StructPropertyHandle->CreatePropertyValueWidget()];
}

void FAudioSolveOverridesPropertyTypeCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	TSharedRef<IPropertyHandle> MoodPropertyHandle = StructPropertyHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FAudioDrivenAnimationSolveOverrides, Mood)
	).ToSharedRef();

	using MoodGroup = SEnumGroupsWidget<EAudioDrivenAnimationMood>::EnumGroup;

	MoodGroup AutoDetect {FText::FromString("Auto Detect"), {
		EAudioDrivenAnimationMood::AutoDetect
	}};
	MoodGroup Neutral {FText::FromString("Neutral"), {
		EAudioDrivenAnimationMood::Neutral
	}};
	MoodGroup Happiness {FText::FromString("Happy"), {
		EAudioDrivenAnimationMood::Happiness,
		EAudioDrivenAnimationMood::Calm,
		EAudioDrivenAnimationMood::Confidence,
		EAudioDrivenAnimationMood::Excitement,
		EAudioDrivenAnimationMood::Playfulness,
		EAudioDrivenAnimationMood::Love
	}};
	MoodGroup Sadness {FText::FromString("Sad"), {
		EAudioDrivenAnimationMood::Sadness,
		EAudioDrivenAnimationMood::Boredom,
		EAudioDrivenAnimationMood::Embarrassment,
		EAudioDrivenAnimationMood::Empathy,
		EAudioDrivenAnimationMood::Regret,
		EAudioDrivenAnimationMood::Sulking		
	}};
	MoodGroup Disgust {FText::FromString("Disgust"), {
		EAudioDrivenAnimationMood::Disgust,
		EAudioDrivenAnimationMood::Contempt
	}};
	MoodGroup Anger {FText::FromString("Anger"), {
		EAudioDrivenAnimationMood::Anger},
		true
	};
	MoodGroup Surprise {FText::FromString("Surprise"), {
		EAudioDrivenAnimationMood::Surprise,
		EAudioDrivenAnimationMood::Envy,
	}};
	MoodGroup Fear {FText::FromString("Fear"), {
		EAudioDrivenAnimationMood::Fear,
		EAudioDrivenAnimationMood::Concern,
		EAudioDrivenAnimationMood::Confusion
	}};
	
	TArray<MoodGroup> EnumGroups = {AutoDetect, Neutral, Happiness, Sadness, Disgust, Anger, Surprise, Fear};

	EAudioDrivenAnimationMood InitialMood = EAudioDrivenAnimationMood::AutoDetect;
	uint8 MoodPropertyValue;
	if (const FPropertyAccess::Result Result = MoodPropertyHandle->GetValue(MoodPropertyValue); Result == FPropertyAccess::Success)
	{
		InitialMood = static_cast<EAudioDrivenAnimationMood>(MoodPropertyValue);
	}
	
	StructBuilder.AddProperty(MoodPropertyHandle)
	.CustomWidget()
	.NameContent()[MoodPropertyHandle->CreatePropertyNameWidget()]
	.ValueContent()
	[
		SNew(SEnumGroupsWidget<EAudioDrivenAnimationMood>)
		.InitiallySelectedItem(InitialMood)
		.EnumGroups(EnumGroups)
		.OnSelectionChanged_Lambda([MoodPropertyHandle](EAudioDrivenAnimationMood SelectedMood)
		{
			MoodPropertyHandle->SetValue(static_cast<uint8>(SelectedMood));
		})
	];

	TSharedRef<IPropertyHandle> MoodIntensityPropertyHandle = StructPropertyHandle->GetChildHandle(
		GET_MEMBER_NAME_CHECKED(FAudioDrivenAnimationSolveOverrides, MoodIntensity)
	).ToSharedRef();

	StructBuilder
		.AddProperty(MoodIntensityPropertyHandle)
		.IsEnabled(
			MakeAttributeLambda(
				[MoodPropertyHandle]()
				{
					uint8 MoodPropertyValue;
					const FPropertyAccess::Result Result = MoodPropertyHandle->GetValue(MoodPropertyValue);

					if (Result == FPropertyAccess::Success)
					{
						EAudioDrivenAnimationMood Mood = static_cast<EAudioDrivenAnimationMood>(MoodPropertyValue);
						// We disable the mood intensity property for the neutral mood, it has no meaning there.
						return Mood != EAudioDrivenAnimationMood::Neutral;
					}

					return false;
				}
			)
		);
}
} // namespace UE::MetaHuman::Private

#endif // WITH_EDITOR

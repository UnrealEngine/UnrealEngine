// Copyright Epic Games, Inc. All Rights Reserved.

#include "DocumentConfigurationViewModels/RandomizerConfigurationViewModel.h"

#include "DocumentConfigurations/MetasoundRandomizerDocumentConfiguration.h"


bool UMetaSoundRandomizerViewModel::IsSupportedConfiguration(const UScriptStruct& InStruct) const
{
	return InStruct.IsChildOf(FMetaSoundRandomizerDocumentConfiguration::StaticStruct());
}

bool UMetaSoundRandomizerViewModel::GetIsOneShot() const
{
	return bIsOneShot;
}

const TArray<TObjectPtr<USoundWave>>& UMetaSoundRandomizerViewModel::GetSounds() const
{
	return Sounds;
}

void UMetaSoundRandomizerViewModel::Reload()
{
	Super::Reload();

	if (const FMetaSoundRandomizerDocumentConfiguration* Config = GetConstConfiguration<FMetaSoundRandomizerDocumentConfiguration>())
	{
		UE_MVVM_SET_PROPERTY_VALUE(bIsOneShot, Config->bIsOneShot);
		UE_MVVM_SET_PROPERTY_VALUE(Pitch, Config->Pitch);
		UE_MVVM_SET_PROPERTY_VALUE(Sounds, Config->Sounds);

		Config->GetPropertyChangedDelegate().Remove(PropertyChangedHandle);
		PropertyChangedHandle = Config->GetPropertyChangedDelegate().AddUObject(this, &UMetaSoundRandomizerViewModel::OnPropertyChanged);
	}
}

void UMetaSoundRandomizerViewModel::OnPropertyChanged(const FPropertyChangedEvent& InEvent)
{
	if (const FMetaSoundRandomizerDocumentConfiguration* Config = GetConstConfiguration<FMetaSoundRandomizerDocumentConfiguration>())
	{
		if (InEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMetaSoundRandomizerDocumentConfiguration, bIsOneShot))
		{
			UE_MVVM_SET_PROPERTY_VALUE(bIsOneShot, Config->bIsOneShot);
		}
		else if (InEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMetaSoundRandomizerDocumentConfiguration, Pitch))
		{
			UE_MVVM_SET_PROPERTY_VALUE(Pitch, Config->Pitch);
		}
		else if (InEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FVector2f, X))
		{
			UE_MVVM_SET_PROPERTY_VALUE(Pitch, Config->Pitch);
			BroadcastFieldValueChanged(FFieldNotificationClassDescriptor::GetPitchMin);
		}
		else if (InEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FVector2f, Y))
		{
			UE_MVVM_SET_PROPERTY_VALUE(Pitch, Config->Pitch);
			BroadcastFieldValueChanged(FFieldNotificationClassDescriptor::GetPitchMax);
		}
		else if (InEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMetaSoundRandomizerDocumentConfiguration, Sounds))
		{
			UE_MVVM_SET_PROPERTY_VALUE(Sounds, Config->Sounds);
		}
	}
}

FVector2f UMetaSoundRandomizerViewModel::GetPitch() const
{
	return Pitch;
}

float UMetaSoundRandomizerViewModel::GetPitchMin() const
{
	return Pitch.X;
}

float UMetaSoundRandomizerViewModel::GetPitchMax() const
{
	return Pitch.Y;
}

void UMetaSoundRandomizerViewModel::SetIsOneShot(bool bInIsOneShot)
{
	if (Builder && UE_MVVM_SET_PROPERTY_VALUE(bIsOneShot, bInIsOneShot))
	{
		Builder->SetConfigurationProperties<FMetaSoundRandomizerDocumentConfiguration>([this](FMetaSoundRandomizerDocumentConfiguration& RandomConfig)
		{
			RandomConfig.bIsOneShot = bIsOneShot;
		});
	}
}

void UMetaSoundRandomizerViewModel::SetPitch(const FVector2f& InPitch)
{
	if (Builder && UE_MVVM_SET_PROPERTY_VALUE(Pitch, InPitch))
	{
		Builder->SetConfigurationProperties<FMetaSoundRandomizerDocumentConfiguration>([this](FMetaSoundRandomizerDocumentConfiguration& RandomConfig)
		{
			RandomConfig.Pitch = Pitch;
			BroadcastFieldValueChanged(FFieldNotificationClassDescriptor::GetPitchMin);
			BroadcastFieldValueChanged(FFieldNotificationClassDescriptor::GetPitchMax);
		});
	}
}

void UMetaSoundRandomizerViewModel::SetPitchMax(float PitchMax)
{
	FVector2f NewPitch = Pitch;
	NewPitch.Y = PitchMax;
	if (Builder && UE_MVVM_SET_PROPERTY_VALUE(Pitch, NewPitch))
	{
		Builder->SetConfigurationProperties<FMetaSoundRandomizerDocumentConfiguration>([this](FMetaSoundRandomizerDocumentConfiguration& RandomConfig)
		{
			RandomConfig.Pitch = Pitch;
			BroadcastFieldValueChanged(FFieldNotificationClassDescriptor::GetPitchMax);
		});
	}
}

void UMetaSoundRandomizerViewModel::SetPitchMin(float PitchMin)
{
	FVector2f NewPitch = Pitch;
	NewPitch.X = PitchMin;
	if (Builder && UE_MVVM_SET_PROPERTY_VALUE(Pitch, NewPitch))
	{
		Builder->SetConfigurationProperties<FMetaSoundRandomizerDocumentConfiguration>([this](FMetaSoundRandomizerDocumentConfiguration& RandomConfig)
		{
			RandomConfig.Pitch = Pitch;
			BroadcastFieldValueChanged(FFieldNotificationClassDescriptor::GetPitchMin);
		});
	}
}

void UMetaSoundRandomizerViewModel::SetNumSounds(int32 NumSounds)
{
	if (NumSounds < 0)
	{
		return;
	}

	TArray<TObjectPtr<USoundWave>> NewSounds = Sounds;
	NewSounds.SetNumZeroed(NumSounds);
	SetSounds(MoveTemp(NewSounds));
}

void UMetaSoundRandomizerViewModel::SetSounds(TArray<TObjectPtr<USoundWave>> InSounds)
{
	if (Builder)
	{
		FMetaSoundRandomizerDocumentConfiguration::RemoveInvalidSounds(Builder->GetConstBuilder(), true /* bRemoveNullEntries */, InSounds);
		if (UE_MVVM_SET_PROPERTY_VALUE(Sounds, InSounds))
		{
			Builder->SetConfigurationProperties<FMetaSoundRandomizerDocumentConfiguration>([this](FMetaSoundRandomizerDocumentConfiguration& RandomConfig)
			{
				RandomConfig.Sounds = Sounds;
			});
		}
	}
}

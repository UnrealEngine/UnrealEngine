// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioEditorSettings.h"
#include "AudioDeviceManager.h"
#include "AudioDevice.h"
#include "AudioMixerDevice.h"
#include "DetailsNameWidgetOverrideCustomization.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SSimpleComboButton.h"
#include "Widgets/Input/SCheckBox.h"

#define LOCTEXT_NAMESPACE "FAudioOutputDevicePropertyCustomization"

struct FPropertyChangedEvent;
using namespace Audio;

void UAudioEditorSettings::PostInitProperties()
{
	Super::PostInitProperties();

	ApplyAttenuationForAllAudioDevices();
	FAudioDeviceManagerDelegates::OnAudioDeviceCreated.AddUObject(this, &UAudioEditorSettings::ApplyAttenuationForAudioDevice);
}

void UAudioEditorSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property && PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UAudioEditorSettings, bUseAudioAttenuation))
	{
		ApplyAttenuationForAllAudioDevices();
	}
}

void UAudioEditorSettings::SetUseAudioAttenuation(bool bInUseAudioAttenuation) 
{
	bUseAudioAttenuation = bInUseAudioAttenuation;
	SaveConfig();
	ApplyAttenuationForAllAudioDevices();
}

void UAudioEditorSettings::ApplyAttenuationForAllAudioDevices()
{
	if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
	{
		TArray<FAudioDevice*> AudioDevices = AudioDeviceManager->GetAudioDevices();
		for (FAudioDevice* Device : AudioDevices)
		{
			if (Device)
			{
				Device->SetUseAttenuationForNonGameWorlds(bUseAudioAttenuation);
			}
		}
	}
}

void UAudioEditorSettings::ApplyAttenuationForAudioDevice(Audio::FDeviceId InDeviceID)
{
	if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
	{
		FAudioDeviceHandle Device = AudioDeviceManager->GetAudioDevice(InDeviceID);
		if (Device.IsValid())
		{
			Device->SetUseAttenuationForNonGameWorlds(bUseAudioAttenuation);
		}
	}	
}

TSharedRef<IDetailCustomization> FAudioOutputDeviceCustomization::MakeInstance()
{
	return MakeShareable(new FAudioOutputDeviceCustomization);
}

FAudioOutputDeviceCustomization::FAudioOutputDeviceCustomization()
{
	TickDelegate = FTickerDelegate::CreateRaw(this, &FAudioOutputDeviceCustomization::Tick);
}

FAudioOutputDeviceCustomization::~FAudioOutputDeviceCustomization()
{
	if (TickDelegateHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickDelegateHandle);
	}
}

bool FAudioOutputDeviceCustomization::Tick(float DeltaTime)
{
	bool bUseSystemDefault = false;
	if (UseSystemDevicePropertyHandle->GetValue(bUseSystemDefault) == FPropertyAccess::Result::Success)
	{
		// The system default device can change when the user selects a new
		// device via the OS settings. If the details are open, periodically check
		// if the device name needs to be updated.
		if (bUseSystemDefault)
		{
			FString NewDeviceName = GetCurrentAudioMixerDeviceName();
			if (NewDeviceName != CurrentDeviceName)
			{
				CurrentDeviceName = NewDeviceName;
				if (DeviceListComboButton.IsValid())
				{
					DeviceListComboButton->Invalidate(EInvalidateWidgetReason::Paint);
				}
			}
		}
	}
	
	return true;
}

void FAudioOutputDeviceCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("AudioOutputDevice"));
	IDetailLayoutBuilder& DetailLayout = Category.GetParentLayout();

	UseSystemDevicePropertyHandle = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UAudioEditorSettings, bUseSystemDevice));
	IDetailPropertyRow& UseSystemPropertyRow = Category.AddProperty(UseSystemDevicePropertyHandle);

	// Create check box which indicates system default audio device should be used (disables device combo button)
	if (UseSystemDevicePropertyHandle.IsValid())
	{
		UseSystemPropertyRow.CustomWidget()
		.NameContent()
		[
			UseSystemDevicePropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SCheckBox)
			.IsEnabled(IsUIEnabled())
			.IsChecked_Lambda([this]() -> ECheckBoxState
			{
				bool bUseSystemDefault;
				UseSystemDevicePropertyHandle->GetValue(bUseSystemDefault);

				return bUseSystemDefault ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState) -> void
			{
				bool bUseSystemDefault = (NewState == ECheckBoxState::Checked);
				UseSystemDevicePropertyHandle->SetValue(bUseSystemDefault);
				SetIsListeningForDeviceEvents(bUseSystemDefault);

				TOptional<FAudioPlatformDeviceInfo> DefaultDeviceInfo = FindDefaultOutputDevice();
				if (DefaultDeviceInfo.IsSet())
				{
					if (bUseSystemDefault)
					{
						// This avoids a UI thrash due to the asynchronous nature of device swaps. It will
						// take some time for the swap to complete so we set the UI name to that of the current
						// active device here (which is not the same for aggregate devices).
						CurrentDeviceName = GetCurrentAudioMixerDeviceName();
						
						// Swap to current system default device
						RequestDeviceSwap(DefaultDeviceInfo->DeviceId);
					}
					else
					{
						// If we were using the system default device, and now we're not, lookup the current
						// system default device and set that as the current device.
						AudioDeviceIdPropertyHandle->SetValue(DefaultDeviceInfo->DeviceId);
						CurrentDeviceName = DefaultDeviceInfo->Name;
					}
				}
			})
		];
	}
	
	AudioDeviceIdPropertyHandle = DetailLayout.GetProperty(TEXT("AudioOutputDeviceId"));
	IDetailPropertyRow& AudioDevicePropertyRow = Category.AddProperty(AudioDeviceIdPropertyHandle);

	bool bUseSystemDefault;
	UseSystemDevicePropertyHandle->GetValue(bUseSystemDefault);

	// Populate initial value of CurrentDeviceName based depending on the current settings
	if (bUseSystemDefault)
	{
		CurrentDeviceName = GetCurrentAudioMixerDeviceName();
	}
	else
	{
		FString CurrentDeviceId;
		AudioDeviceIdPropertyHandle->GetValue(CurrentDeviceId);
		CurrentDeviceName = GetDeviceNameForDeviceId(CurrentDeviceId);
	}

	AudioDevicePropertyRow.CustomWidget()
	.NameContent()
	[
		SNew(STextBlock)
		.Text(FText::FromString("Available Audio Output Devices"))
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	[
		SNew(SSimpleComboButton)
		.OnGetMenuContent(this, &FAudioOutputDeviceCustomization::OnGenerateDeviceMenu)
		.ToolTipText(LOCTEXT("AudioOutputDeviceMenuToolTip", "Available Audio Output Devices"))
		.HasDownArrow(true)
		.UsesSmallText(true)
		.IsEnabled_Lambda([this]()
		{
			bool bUseSystemDefault;
			UseSystemDevicePropertyHandle->GetValue(bUseSystemDefault);
			return IsUIEnabled() && !bUseSystemDefault;
		})
		.Text_Lambda([this]()
		{
			return FText::AsCultureInvariant(CurrentDeviceName);
		})
	];

	TSharedPtr<SWidget> NameWidget;
	AudioDevicePropertyRow.GetDefaultWidgets(NameWidget, DeviceListComboButton);
    			
	constexpr float TickDelay = 0.1f; // 100ms delay between ticks
	if (!TickDelegateHandle.IsValid())
	{
		TickDelegateHandle = FTSTicker::GetCoreTicker().AddTicker(TickDelegate, TickDelay);
	}
}

bool FAudioOutputDeviceCustomization::IsUIEnabled()
{
	// Only enable UI on Windows platform
#if PLATFORM_WINDOWS
	return true;
#else
	return false;
#endif
}

TArray<FAudioPlatformDeviceInfo> FAudioOutputDeviceCustomization::GetAvailableAudioOutputDevices()
{
	TArray<FAudioPlatformDeviceInfo> OutputDevices;

	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* MixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				if (IAudioPlatformDeviceInfoCache* DeviceInfoCache = MixerPlatform->GetDeviceInfoCache())
				{
					OutputDevices = DeviceInfoCache->GetAllActiveOutputDevices();
				}
				else 
				{
					uint32 NumOutputDevices = 0;
					MixerPlatform->GetNumOutputDevices(NumOutputDevices);
					OutputDevices.Reserve(NumOutputDevices);
					FAudioPlatformDeviceInfo CurrentOutputDevice = MixerPlatform->GetPlatformDeviceInfo();

					for (uint32 i = 0; i < NumOutputDevices; ++i)
					{
						FAudioPlatformDeviceInfo DeviceInfo;
						MixerPlatform->GetOutputDeviceInfo(i, DeviceInfo);
						
						OutputDevices.Emplace(MoveTemp(DeviceInfo));
					}
				}
			}
		}
	}

	return OutputDevices;
}

TOptional<FAudioPlatformDeviceInfo> FAudioOutputDeviceCustomization::FindDefaultOutputDevice()
{
	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* MixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				if (IAudioPlatformDeviceInfoCache* DeviceInfoCache = MixerPlatform->GetDeviceInfoCache())
				{
					return DeviceInfoCache->FindDefaultOutputDevice();
				}
			}
		}
	}

	return{};
}

FAudioPlatformDeviceInfo FAudioOutputDeviceCustomization::GetDeviceInfo(const FString& InDeviceId)
{
	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* AudioMixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				uint32 NumOutputDevices = 0;
				AudioMixerPlatform->GetNumOutputDevices(NumOutputDevices);

				for (uint32 i = 0; i < NumOutputDevices; ++i)
				{
					FAudioPlatformDeviceInfo DeviceInfo;
					AudioMixerPlatform->GetOutputDeviceInfo(i, DeviceInfo);

					if (DeviceInfo.DeviceId == InDeviceId)
					{
						return DeviceInfo;
					}
				}
			}
		}
	}

	return {};
}

FString FAudioOutputDeviceCustomization::GetDeviceNameForDeviceId(const FString& InDeviceId)
{
	FAudioPlatformDeviceInfo DeviceInfo = GetDeviceInfo(InDeviceId);
	return DeviceInfo.Name;
}

FString FAudioOutputDeviceCustomization::GetCurrentAudioMixerDeviceName()
{
	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* AudioMixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				return AudioMixerPlatform->GetCurrentDeviceName();
			}
		}
	}

	return {};
}

void FAudioOutputDeviceCustomization::SetIsListeningForDeviceEvents(bool bInListeningForDeviceEvents)
{
	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* AudioMixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				AudioMixerPlatform->SetIsListeningForDeviceEvents(bInListeningForDeviceEvents);
			}
		}
	}
}

void FAudioOutputDeviceCustomization::RequestDeviceSwap(const FString& InDeviceId)
{
	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* AudioMixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				AudioMixerPlatform->RequestDeviceSwap(InDeviceId, /* force */true, TEXT("FAudioOutputDeviceCustomization::RequestDeviceSwap"));
			}
		}
	}
}

bool FAudioOutputDeviceCustomization::IsAggregateHardwareDeviceId(const FString& InDeviceId)
{
	if (GEditor)
	{
		if (FMixerDevice* AudioMixerDevice = FAudioDeviceManager::GetAudioMixerDeviceFromWorldContext(GEditor->GetEditorWorldContext().World()))
		{
			if (Audio::IAudioMixerPlatformInterface* AudioMixerPlatform = AudioMixerDevice->GetAudioMixerPlatform())
			{
				if (IAudioPlatformDeviceInfoCache* DeviceInfoCache = AudioMixerPlatform->GetDeviceInfoCache())
				{
					return DeviceInfoCache->IsAggregateHardwareDeviceId(*InDeviceId);
				}
			}
		}
	}

	return false;
}

TSharedRef<SWidget> FAudioOutputDeviceCustomization::OnGenerateDeviceMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr, nullptr);

	TArray<FAudioPlatformDeviceInfo> OutputDevices = GetAvailableAudioOutputDevices();
	TArray<FAudioPlatformDeviceInfo> AggregateDevices;
	TArray<FAudioPlatformDeviceInfo> NonAggregateDevices;

	for (const FAudioPlatformDeviceInfo& DeviceInfo : OutputDevices)
	{
		if (IsAggregateHardwareDeviceId(DeviceInfo.DeviceId))
		{
			AggregateDevices.Add(DeviceInfo);
		}
		else
		{
			NonAggregateDevices.Add(DeviceInfo);
		}
	}

	if (AggregateDevices.Num() > 0)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("AggregateDeviceMenuSection", "Aggregate Audio Output Devices"));
		{
			for (const FAudioPlatformDeviceInfo& DeviceInfo : AggregateDevices)
			{
				if (!DeviceInfo.Name.IsEmpty())
				{
					MenuBuilder.AddMenuEntry(
						FText::FromString(DeviceInfo.Name),
						FText(),
						FSlateIcon(),
						FUIAction(
							FExecuteAction::CreateSP(this, &FAudioOutputDeviceCustomization::MenuItemDeviceSelected, DeviceInfo)
						)
					);
				}
			}
		}
		MenuBuilder.EndSection();
	}
	
	MenuBuilder.BeginSection(NAME_None, LOCTEXT("AudioOutputDeviceMenuSection", "Audio Output Devices"));
	{
		for (const FAudioPlatformDeviceInfo& DeviceInfo : NonAggregateDevices)
		{
			if (!DeviceInfo.Name.IsEmpty())
			{
				MenuBuilder.AddMenuEntry(
					FText::FromString(DeviceInfo.Name),
					FText(),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSP(this, &FAudioOutputDeviceCustomization::MenuItemDeviceSelected, DeviceInfo)
					)
				);
			}
		}
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void FAudioOutputDeviceCustomization::MenuItemDeviceSelected(FAudioPlatformDeviceInfo InDeviceInfo)
{
	CurrentDeviceName = InDeviceInfo.Name;
	AudioDeviceIdPropertyHandle->SetValue(InDeviceInfo.DeviceId);

	// User has changed device to be used by the editor, request a device swap
	RequestDeviceSwap(InDeviceInfo.DeviceId);
}

#undef LOCTEXT_NAMESPACE
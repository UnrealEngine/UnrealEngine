// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sound/SoundModulationDestination.h"

#include "Algo/AnyOf.h"
#include "AudioDevice.h"
#include "AudioMixerTrace.h"
#include "AudioPluginUtilities.h"
#include "DSP/FloatArrayMath.h"

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(SoundModulationDestination)

#if UE_AUDIO_PROFILERTRACE_ENABLED

// Mirrors FModulationDestinationMessageBase: Engine/Plugins/AudioModulationInsights/Source/AudioModulationInsights/Private/Messages/AudioModulationDestinationTraceMessages.h
#define MODULATION_DESTINATION_TRACE_MESSAGE_BASE \
	UE_TRACE_EVENT_FIELD(uint32, DeviceId) \
	UE_TRACE_EVENT_FIELD(uint64, Timestamp) \
	UE_TRACE_EVENT_FIELD(uint32, DestinationId)

// Mirrors FModulationDestinationIsAlivePingMessage: Engine/Plugins/AudioModulationInsights/Source/AudioModulationInsights/Private/Messages/AudioModulationDestinationTraceMessages.h
UE_TRACE_EVENT_BEGIN(Audio, ModulationDestinationIsAlivePing)
	MODULATION_DESTINATION_TRACE_MESSAGE_BASE
	UE_TRACE_EVENT_FIELD(uint8, OwnerType)
	UE_TRACE_EVENT_FIELD(uint32, OwnerId)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, OwnerName)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, DestinationName)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, UnitDisplayName)
	UE_TRACE_EVENT_FIELD(bool, IsValueNormalized)
UE_TRACE_EVENT_END()

// Mirrors FUpdateModulationDestinationMessage: Engine/Plugins/AudioModulationInsights/Source/AudioModulationInsights/Private/Messages/AudioModulationDestinationTraceMessages.h
// Note: This data can change during the lifetime of the destination
UE_TRACE_EVENT_BEGIN(Audio, UpdateModulationDestination)
	MODULATION_DESTINATION_TRACE_MESSAGE_BASE
	UE_TRACE_EVENT_FIELD(uint32[], ModulatorIds)
	UE_TRACE_EVENT_FIELD(float, Value)
UE_TRACE_EVENT_END()

// Mirrors FDeactivateModulationDestinationMessage: Engine/Plugins/AudioModulationInsights/Source/AudioModulationInsights/Private/Messages/AudioModulationDestinationTraceMessages.h
UE_TRACE_EVENT_BEGIN(Audio, DeactivateModulationDestination)
	MODULATION_DESTINATION_TRACE_MESSAGE_BASE
UE_TRACE_EVENT_END()

#undef MODULATION_DESTINATION_TRACE_MESSAGE_BASE

namespace SoundModulationDestinationTracePrivate
{
	static constexpr double ActivatePingIntervalSec = 1.0;
	static std::atomic<uint32> NextDestinationId { 0u };
}

#endif // UE_AUDIO_PROFILERTRACE_ENABLED


FSoundModulationDefaultSettings::FSoundModulationDefaultSettings()
{
	VolumeModulationDestination.Value = 0.0f;
	PitchModulationDestination.Value = 0.0f;
	HighpassModulationDestination.Value = MIN_FILTER_FREQUENCY;
	LowpassModulationDestination.Value = MAX_FILTER_FREQUENCY;
}

#if WITH_EDITORONLY_DATA
void FSoundModulationDefaultSettings::VersionModulators()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	VolumeModulationDestination.VersionModulators();
	PitchModulationDestination.VersionModulators();
	HighpassModulationDestination.VersionModulators();
	LowpassModulationDestination.VersionModulators();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void FSoundModulationDestinationSettings::VersionModulators()
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (Modulator)
	{
		Modulators.Add(Modulator);
		Modulator = nullptr;
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
#endif // WITH_EDITORONLY_DATA

namespace SoundModulationDestinationPrivate
{
	static bool IsPluginEnabled()
	{
		static bool bEnabled = AudioPluginUtilities::GetDesiredModulationPlugin() != nullptr;
		return bEnabled;
	}
}


FSoundModulationDefaultRoutingSettings::FSoundModulationDefaultRoutingSettings()
	: FSoundModulationDefaultSettings()
{
}

FSoundModulationDestinationSettings FSoundModulationDefaultSettings::GetSettingsForDestination(EModulationDestination Destination) const
{
	switch (Destination)
	{
	case EModulationDestination::Volume:
		return VolumeModulationDestination;
	case EModulationDestination::Pitch:
		return PitchModulationDestination;
	case EModulationDestination::Lowpass:
		return LowpassModulationDestination;
	case EModulationDestination::Highpass:
		return HighpassModulationDestination;
	default:
		break;
	}

	return FSoundModulationDestinationSettings();
}

EModulationRouting FSoundModulationDefaultRoutingSettings::GetRoutingForDestination(EModulationDestination Destination) const
{
	switch (Destination)
	{
		case EModulationDestination::Volume:
			return VolumeRouting;
		case EModulationDestination::Pitch:
			return PitchRouting;
		case EModulationDestination::Lowpass:
			return LowpassRouting;
		case EModulationDestination::Highpass:
			return HighpassRouting;
		default:
			break;
	}
	return EModulationRouting::Disable;
}


namespace Audio
{
	FModulationDestination::FModulationDestination() = default;

	FModulationDestination::FModulationDestination(const FModulationDestination& InModulationDestination)
	{
		FScopeLock OtherLock(&InModulationDestination.DestinationData->HandleCritSection);
		*DestinationData = *InModulationDestination.DestinationData;
	}

	FModulationDestination::FModulationDestination(FModulationDestination&& InModulationDestination)
	{
		FScopeLock OtherLock(&InModulationDestination.DestinationData->HandleCritSection);
		*DestinationData = MoveTemp(*InModulationDestination.DestinationData);
	}

	FModulationDestination& FModulationDestination::operator=(const FModulationDestination& InModulationDestination)
	{
		*DestinationData = *(InModulationDestination.DestinationData);
		return *this;
	}

	FModulationDestination& FModulationDestination::operator=(FModulationDestination&& InModulationDestination)
	{
		*DestinationData = MoveTemp(*InModulationDestination.DestinationData);
		return *this;
	}

	void FModulationDestination::FModulationDestinationData::ResetHandles()
	{
		Audio::FModulationParameter ParameterCopy = Parameter;

		FScopeLock Lock(&HandleCritSection);
		Handles.Reset();
		Handles.Add(FModulatorHandle { MoveTemp(ParameterCopy) });
	}

#if UE_AUDIO_PROFILERTRACE_ENABLED
	void FModulationDestinationTraceEmitter::SetOwnerInfo(const EModulationDestinationOwnerType InOwnerType, const uint32 InOwnerId, FString InOwnerName, FString InDestinationLabel)
	{
		TraceDeactivateIfNeeded();

		DestinationId = ++SoundModulationDestinationTracePrivate::NextDestinationId;
		OwnerType = InOwnerType;
		OwnerId = InOwnerId;
		OwnerName = MoveTemp(InOwnerName);
		DestinationLabel = MoveTemp(InDestinationLabel);

		// Force an activate trace message on the next update
		LastActivateTimeSeconds = -1.0;
	}

	void FModulationDestinationTraceEmitter::TraceActivateAndUpdate(TArrayView<const uint32> InModulatorIds, const float InValue)
	{
		const bool bTraceEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AudioMixerChannel) && DestinationId != 0u;
		if (!bTraceEnabled)
		{
			return;
		}

		if (InModulatorIds.IsEmpty())
		{
			// A row with no live modulators carries no information, so close it until a modulator returns
			TraceDeactivateIfNeeded();

			return;
		}

		const double CurrentTimeSec = FPlatformTime::Seconds();
		if (CurrentTimeSec - LastActivateTimeSeconds >= SoundModulationDestinationTracePrivate::ActivatePingIntervalSec)
		{
			UE_TRACE_LOG(Audio, ModulationDestinationIsAlivePing, AudioMixerChannel)
				<< ModulationDestinationIsAlivePing.DeviceId(DeviceId)
				<< ModulationDestinationIsAlivePing.Timestamp(FPlatformTime::Cycles64())
				<< ModulationDestinationIsAlivePing.DestinationId(DestinationId)
				<< ModulationDestinationIsAlivePing.OwnerType(static_cast<uint8>(OwnerType))
				<< ModulationDestinationIsAlivePing.OwnerId(OwnerId)
				<< ModulationDestinationIsAlivePing.OwnerName(*OwnerName)
				<< ModulationDestinationIsAlivePing.DestinationName(*DestinationLabel)
				<< ModulationDestinationIsAlivePing.UnitDisplayName(*UnitDisplayName)
				<< ModulationDestinationIsAlivePing.IsValueNormalized(bIsValueNormalized);

			LastActivateTimeSeconds = CurrentTimeSec;
			bHasTracedActivate = true;
		}

		UE_TRACE_LOG(Audio, UpdateModulationDestination, AudioMixerChannel)
			<< UpdateModulationDestination.DeviceId(DeviceId)
			<< UpdateModulationDestination.Timestamp(FPlatformTime::Cycles64())
			<< UpdateModulationDestination.DestinationId(DestinationId)
			<< UpdateModulationDestination.ModulatorIds(InModulatorIds.GetData(), InModulatorIds.Num())
			<< UpdateModulationDestination.Value(InValue);
	}

	void FModulationDestinationTraceEmitter::TraceDeactivateIfNeeded()
	{
		// Note: Forces the next activation to re-send its is-alive ping before any update trace messages
		LastActivateTimeSeconds = -1.0;

		if (!bHasTracedActivate)
		{
			return;
		}

		const bool bChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AudioMixerChannel);
		if (bChannelEnabled)
		{
			UE_TRACE_LOG(Audio, DeactivateModulationDestination, AudioMixerChannel)
				<< DeactivateModulationDestination.DeviceId(DeviceId)
				<< DeactivateModulationDestination.Timestamp(FPlatformTime::Cycles64())
				<< DeactivateModulationDestination.DestinationId(DestinationId);
		}

		bHasTracedActivate = false;
	}
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

	FModulationDestination::FModulationDestinationData::~FModulationDestinationData()
	{
#if UE_AUDIO_PROFILERTRACE_ENABLED
		TraceEmitter.TraceDeactivateIfNeeded();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED
	}

	void FModulationDestination::Init(FDeviceId InDeviceId, bool bInIsBuffered, bool bInValueNormalized)
	{
		Init(InDeviceId, FName(), bInIsBuffered, bInValueNormalized);
	}

	void FModulationDestination::Init(FDeviceId InDeviceId, FName InParameterName, bool bInIsBuffered, bool bInValueNormalized)
	{
#if UE_AUDIO_PROFILERTRACE_ENABLED
		DestinationData->TraceEmitter.TraceDeactivateIfNeeded();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		DestinationData->DeviceId = InDeviceId;
		DestinationData->bIsBuffered = bInIsBuffered;
		DestinationData->bValueNormalized = bInValueNormalized;

		DestinationData->OutputBuffer.Reset();
		if (const FModulationParameter* Param = GetModulationParameterPtr(InParameterName))
		{
			DestinationData->Parameter = *Param;
		}
		else
		{
			UE_CLOGF(SoundModulationDestinationPrivate::IsPluginEnabled(),LogAudio, Warning, "Modulation Parameter %ls not found while Initializing Modulation Destination. Using default parameter instead.", *InParameterName.ToString());
			DestinationData->Parameter = Audio::GetDefaultModulationParameter();
		}

#if UE_AUDIO_PROFILERTRACE_ENABLED
		DestinationData->TraceEmitter.DeviceId = InDeviceId;
		DestinationData->TraceEmitter.bIsValueNormalized = bInValueNormalized;
#if WITH_EDITORONLY_DATA
		DestinationData->TraceEmitter.UnitDisplayName = DestinationData->Parameter.UnitDisplayName.ToString();
#endif // WITH_EDITORONLY_DATA
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		DestinationData->ResetHandles();
	}

	bool FModulationDestination::IsActive() const
	{
		FScopeLock Lock(&DestinationData->HandleCritSection);
		return Algo::AnyOf(DestinationData->Handles, [](const FModulatorHandle& Handle) { return Handle.IsValid(); });
	}

	bool FModulationDestination::ProcessControl(float InValueUnitBase, int32 InNumSamples)
	{
		FModulationParameter& Parameter = DestinationData->Parameter;
		float& ValueTarget = DestinationData->ValueTarget;
		FAlignedFloatBuffer& OutputBuffer = DestinationData->OutputBuffer;
		
		DestinationData->bHasProcessed = true;
		float LastTarget = ValueTarget;


		float NewTargetNormalized = Parameter.DefaultValue;
		if (Parameter.bRequiresConversion)
		{
			Parameter.NormalizedFunction(NewTargetNormalized);
		}

#if UE_AUDIO_PROFILERTRACE_ENABLED
		const bool bTraceEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(AudioMixerChannel) && DestinationData->TraceEmitter.DestinationId != 0u;
		TArray<uint32, TInlineAllocator<8>> TraceModulatorIds;
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		FScopeLock Lock(&DestinationData->HandleCritSection);
		{
			for (const FModulatorHandle& Handle : DestinationData->Handles)
			{
				if (Handle.IsValid())
				{
					float NewHandleValue = 1.0f;
					Handle.GetValue(NewHandleValue);
					Parameter.MixFunction(NewTargetNormalized, NewHandleValue);

#if UE_AUDIO_PROFILERTRACE_ENABLED
					if (bTraceEnabled)
					{
						TraceModulatorIds.Add(Handle.GetModulatorId());
					}
#endif // UE_AUDIO_PROFILERTRACE_ENABLED
				}
			}
		}

		// Convert base to linear space
		float InValueBaseNormalized = InValueUnitBase;
		if (Parameter.bRequiresConversion)
		{
			Parameter.NormalizedFunction(InValueBaseNormalized);
		}

		// Mix in base value
		Parameter.MixFunction(NewTargetNormalized, InValueBaseNormalized);
		ValueTarget = NewTargetNormalized;

		// Convert target to unit space if required
		if (Parameter.bRequiresConversion && !DestinationData->bValueNormalized)
		{
			Parameter.UnitFunction(ValueTarget);
		}

#if UE_AUDIO_PROFILERTRACE_ENABLED
		if (bTraceEnabled)
		{
			DestinationData->TraceEmitter.TraceActivateAndUpdate(TraceModulatorIds, ValueTarget);
		}
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		if (DestinationData->bIsBuffered)
		{
			if (OutputBuffer.Num() != InNumSamples)
			{
				OutputBuffer.Reset();
				OutputBuffer.AddZeroed(InNumSamples);
			}
		}

		// Fade from last target to new if output buffer is active
		if (!OutputBuffer.IsEmpty())
		{
			if (OutputBuffer.Num() % AUDIO_NUM_FLOATS_PER_VECTOR_REGISTER == 0)
			{
				if (FMath::IsNearlyEqual(LastTarget, ValueTarget))
				{
					ArraySetToConstantInplace(OutputBuffer, ValueTarget);
				}
				else
				{
					ArraySetToConstantInplace(OutputBuffer, 1.0f);
					ArrayFade(OutputBuffer, LastTarget, ValueTarget);
				}
			}
			else
			{
				if (FMath::IsNearlyEqual(LastTarget, ValueTarget))
				{
					OutputBuffer.Init(ValueTarget, InNumSamples);
				}
				else
				{
					float SampleValue = LastTarget;
					const float DeltaValue = (ValueTarget - LastTarget) / OutputBuffer.Num();
					for (int32 i = 0; i < OutputBuffer.Num(); ++i)
					{
						OutputBuffer[i] = SampleValue;
						SampleValue += DeltaValue;
					}
				}
			}
		}

		return !FMath::IsNearlyEqual(LastTarget, ValueTarget);
	}

	void FModulationDestination::UpdateModulators(const TSet<TObjectPtr<USoundModulatorBase>>& InModulators)
	{
		SetModulators(InModulators);
	}

	void FModulationDestination::UpdateModulators(const TSet<USoundModulatorBase*>& InModulators)
	{
		SetModulators(InModulators);
	}

	void FModulationDestination::UpdateModulators(const TSet<const USoundModulatorBase*>& InModulators)
	{
		SetModulators(InModulators);
	}

	void FModulationDestination::SetModulators(const TSet<TObjectPtr<USoundModulatorBase>>& InModulators)
	{
		TArray<TUniquePtr<Audio::IModulatorSettings>> ProxySettings;
		Algo::TransformIf(
			InModulators,
			ProxySettings,
			[](const USoundModulatorBase* Mod) { return Mod != nullptr; },
			[](const USoundModulatorBase* Mod) { return Mod->CreateProxySettings(); }
		);

		UpdateModulatorsInternal(MoveTemp(ProxySettings));
	}

	void FModulationDestination::SetModulators(const TSet<USoundModulatorBase*>& InModulators)
	{
		TArray<TUniquePtr<Audio::IModulatorSettings>> ProxySettings;
		Algo::TransformIf(
			InModulators,
			ProxySettings,
			[](const USoundModulatorBase* Mod) { return Mod != nullptr; },
			[](const USoundModulatorBase* Mod) { return Mod->CreateProxySettings(); }
		);

		UpdateModulatorsInternal(MoveTemp(ProxySettings));
	}

	void FModulationDestination::SetModulators(const TSet<const USoundModulatorBase*>& InModulators)
	{
		TArray<TUniquePtr<Audio::IModulatorSettings>> ProxySettings;
		Algo::TransformIf(
			InModulators,
			ProxySettings,
			[](const USoundModulatorBase* Mod) { return Mod != nullptr; },
			[](const USoundModulatorBase* Mod) { return Mod->CreateProxySettings(); }
		);

		UpdateModulatorsInternal(MoveTemp(ProxySettings));
	}

	void FModulationDestination::ClearModulators()
	{
#if UE_AUDIO_PROFILERTRACE_ENABLED
		DestinationData->TraceEmitter.TraceDeactivateIfNeeded();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		DestinationData->ResetHandles();
	}

#if UE_AUDIO_PROFILERTRACE_ENABLED
	void FModulationDestination::SetTraceOwnerInfo(const EModulationDestinationOwnerType InOwnerType, const uint32 InOwnerId, FString InOwnerName, FString InDestinationLabel)
	{
		DestinationData->TraceEmitter.SetOwnerInfo(InOwnerType, InOwnerId, MoveTemp(InOwnerName), MoveTemp(InDestinationLabel));
	}

	void FModulationDestination::SetTraceValueNormalized(const bool bInValueNormalized)
	{
		DestinationData->TraceEmitter.bIsValueNormalized = bInValueNormalized;
	}

	void FModulationDestination::TraceActivateAndUpdate(TArrayView<const uint32> InModulatorIds, const float InValue) const
	{
		DestinationData->TraceEmitter.TraceActivateAndUpdate(InModulatorIds, InValue);
	}

	void FModulationDestination::TraceDeactivate() const
	{
		DestinationData->TraceEmitter.TraceDeactivateIfNeeded();
	}
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

	void FModulationDestination::FModulationDestinationData::SetHandles(TSet<FModulatorHandle>&& NewHandles)
	{
		FScopeLock Lock(&HandleCritSection);
		Handles = MoveTemp(NewHandles);
	}

	FModulationDestination::FModulationDestinationData& FModulationDestination::FModulationDestinationData::operator=(const FModulationDestinationData& InDestinationInfo)
	{
#if UE_AUDIO_PROFILERTRACE_ENABLED
		TraceEmitter.TraceDeactivateIfNeeded();
		TraceEmitter = FModulationDestinationTraceEmitter();

		// Keep the display state in sync with the copied destination state (the identity stays unset until the next SetOwnerInfo)
		TraceEmitter.DeviceId = InDestinationInfo.DeviceId;
		TraceEmitter.bIsValueNormalized = InDestinationInfo.bValueNormalized;
		TraceEmitter.UnitDisplayName = InDestinationInfo.TraceEmitter.UnitDisplayName;
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		DeviceId = InDestinationInfo.DeviceId;
		ValueTarget = InDestinationInfo.ValueTarget;
		bIsBuffered = InDestinationInfo.bIsBuffered;
		bValueNormalized = InDestinationInfo.bValueNormalized;
		OutputBuffer = InDestinationInfo.OutputBuffer;

		TSet<FModulatorHandle> NewHandles;
		{
			FScopeLock OtherLock(&(InDestinationInfo.HandleCritSection));
			NewHandles = InDestinationInfo.Handles;
		}

		{
			FScopeLock Lock(&HandleCritSection);
			Handles = MoveTemp(NewHandles);
		}

		Parameter = InDestinationInfo.Parameter;

		return *this;
	}

	FModulationDestination::FModulationDestinationData& FModulationDestination::FModulationDestinationData::operator=(FModulationDestinationData&& InDestinationInfo)
	{
#if UE_AUDIO_PROFILERTRACE_ENABLED
		TraceEmitter.TraceDeactivateIfNeeded();
		TraceEmitter = MoveTemp(InDestinationInfo.TraceEmitter);

		// The moved-from destination relinquishes its trace identity so it is destroyed or reused silently
		InDestinationInfo.TraceEmitter = FModulationDestinationTraceEmitter();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

		DeviceId = MoveTemp(InDestinationInfo.DeviceId);
		ValueTarget = MoveTemp(InDestinationInfo.ValueTarget);
		bIsBuffered = MoveTemp(InDestinationInfo.bIsBuffered);
		bValueNormalized = MoveTemp(InDestinationInfo.bValueNormalized);
		bHasProcessed = MoveTemp(InDestinationInfo.bHasProcessed);
		OutputBuffer = MoveTemp(InDestinationInfo.OutputBuffer);

		TSet<FModulatorHandle> NewHandles;
		{
			FScopeLock OtherLock(&InDestinationInfo.HandleCritSection);
			NewHandles = MoveTemp(InDestinationInfo.Handles);
		}
		{
			FScopeLock Lock(&HandleCritSection);
			Handles = MoveTemp(NewHandles);
		}

		Parameter = MoveTemp(InDestinationInfo.Parameter);

		return *this;
	}

	const FDeviceId& FModulationDestination::FModulationDestinationData::GetDeviceId() const
	{
		return DeviceId;
	}

	const FModulationParameter& FModulationDestination::FModulationDestinationData::GetParameter() const
	{
		return Parameter;
	}

	void FModulationDestination::UpdateModulatorsInternal(TArray<TUniquePtr<Audio::IModulatorSettings>>&& ProxySettings)
	{
		FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get();
		if (!AudioDeviceManager)
		{
			return;
		}

		const FDeviceId DeviceId = DestinationData->GetDeviceId();
		FAudioDevice* AudioDevice = AudioDeviceManager->GetAudioDeviceRaw(DeviceId);
		if (!AudioDevice || !AudioDevice->IsModulationPluginEnabled() || !AudioDevice->ModulationInterface.IsValid())
		{
			return;
		}

		FAudioThread::RunCommandOnAudioThread(
		[
			DestinationDataPtr = TWeakPtr<FModulationDestinationData>(DestinationData),
			ModInterfacePtr = TWeakPtr<IAudioModulationManager>(AudioDevice->ModulationInterface),
			ModSettings = MoveTemp(ProxySettings)
		]() mutable
		{
			TSharedPtr<FModulationDestinationData> DestDataPtr = DestinationDataPtr.Pin();
			if (DestDataPtr.IsValid())
			{
				TAudioModulationPtr ModPtr = ModInterfacePtr.Pin();
				if (ModPtr.IsValid())
				{
					TSet<FModulatorHandle> NewHandles;
					for (TUniquePtr<Audio::IModulatorSettings>& ModSetting : ModSettings)
					{
						Audio::FModulationParameter HandleParam = DestDataPtr->GetParameter();
						NewHandles.Add(FModulatorHandle { *ModPtr.Get(), *ModSetting.Get(), MoveTemp(HandleParam) });
					}
					DestDataPtr->SetHandles(MoveTemp(NewHandles));
					return;
				}
				DestDataPtr->ResetHandles();
			}
		});
	}
} // namespace Audio


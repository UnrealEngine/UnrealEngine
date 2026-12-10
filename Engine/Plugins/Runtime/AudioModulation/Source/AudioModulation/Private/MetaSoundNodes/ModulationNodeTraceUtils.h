// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMixerTraceConfig.h"

#if WITH_AUDIOMODULATION_METASOUND_SUPPORT && UE_AUDIO_PROFILERTRACE_ENABLED
#include "IAudioModulation.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "MetasoundEnvironment.h"
#include "Sound/SoundModulationDestination.h"

namespace AudioModulation
{
	// Owner id for MetaSound node trace messages, identifying the playing MetaSound instance
	inline uint32 GetNodeTraceOwnerId(const Metasound::FMetasoundEnvironment& InEnvironment)
	{
		if (InEnvironment.Contains<uint64>(Metasound::Frontend::SourceInterface::Environment::TransmitterID))
		{
			return static_cast<uint32>(InEnvironment.GetValue<uint64>(Metasound::Frontend::SourceInterface::Environment::TransmitterID));
		}

		return 0u;
	}

	// Owner name for MetaSound node trace messages, favoring the owning graph's path name
	inline FString GetNodeTraceOwnerName(const Metasound::FMetasoundEnvironment& InEnvironment, const FString& InFallbackName)
	{
#if WITH_METASOUND_DEBUG_ENVIRONMENT
		if (InEnvironment.Contains<FString>(Metasound::Frontend::SourceInterface::Environment::GraphName))
		{
			FString GraphName = InEnvironment.GetValue<FString>(Metasound::Frontend::SourceInterface::Environment::GraphName);

			// GraphName is the source's GetFullName; trim the class prefix so the traced name is a resolvable object path
			int32 SpaceIndex = INDEX_NONE;
			if (GraphName.FindChar(TEXT(' '), SpaceIndex))
			{
				GraphName.RightChopInline(SpaceIndex + 1);
			}

			return GraphName;
		}
#endif // WITH_METASOUND_DEBUG_ENVIRONMENT

		return InFallbackName;
	}

	// Trace emitter owned by a MetaSound node operator, emitting the modulation destination trace messages
	class FMetaSoundNodeModulationTraceEmitter final
	{
	public:
		~FMetaSoundNodeModulationTraceEmitter()
		{
			Emitter.TraceDeactivateIfNeeded();
		}

		// (Re)mints the trace identity for the current playing instance; call from the operator constructor and Reset
		void InitTraceIdentity(const Audio::FDeviceId InDeviceId, const Metasound::FMetasoundEnvironment& InEnvironment, const FString& InOwnerFallbackName, const FString& InNodeLabel)
		{
			Emitter.TraceDeactivateIfNeeded();
			Emitter.DeviceId = InDeviceId;

			Emitter.SetOwnerInfo(Audio::EModulationDestinationOwnerType::MetaSoundNode, GetNodeTraceOwnerId(InEnvironment), GetNodeTraceOwnerName(InEnvironment, InOwnerFallbackName), InNodeLabel);
			bSuppressNextActivate = true;
		}

		// Note: A parameter or value space change deactivates the traced row so the next update re-mints it with the new display state
		void UpdateTracedParameter(const FName InParameterName, const bool bInNormalized)
		{
			if (InParameterName != TracedParameterName || bInNormalized != bTracedNormalized)
			{
				Emitter.TraceDeactivateIfNeeded();
				SetTracedParameter(InParameterName, bInNormalized);
			}
		}

		void TraceActivateAndUpdate(TArrayView<const uint32> InModulatorIds, const float InValue)
		{
			// The operator constructor and Reset tail-call Execute before the instance is playing.
			// Reset also runs when a pooled operator is released to the cache, so activating from that Execute would leave a ghost row for the stopped instance.
			if (bSuppressNextActivate)
			{
				bSuppressNextActivate = false;

				return;
			}

			if (InModulatorIds.IsEmpty())
			{
				// A row with no live modulators carries no information, so close it until a modulator returns
				Emitter.TraceDeactivateIfNeeded();
			}
			else
			{
				Emitter.TraceActivateAndUpdate(InModulatorIds, InValue);
			}
		}

	private:
		void SetTracedParameter(const FName InParameterName, const bool bInNormalized)
		{
			TracedParameterName = InParameterName;
			bTracedNormalized = bInNormalized;
			Emitter.bIsValueNormalized = bInNormalized;

#if WITH_EDITORONLY_DATA
			const Audio::FModulationParameter* const Parameter = Audio::GetModulationParameterPtr(InParameterName);
			Emitter.UnitDisplayName = Parameter ? Parameter->UnitDisplayName.ToString() : Audio::GetDefaultModulationParameter().UnitDisplayName.ToString();
#endif // WITH_EDITORONLY_DATA
		}

		Audio::FModulationDestinationTraceEmitter Emitter;
		FName TracedParameterName;
		bool bTracedNormalized = false;
		bool bSuppressNextActivate = false;
	};

} // namespace AudioModulation
#endif // WITH_AUDIOMODULATION_METASOUND_SUPPORT && UE_AUDIO_PROFILERTRACE_ENABLED

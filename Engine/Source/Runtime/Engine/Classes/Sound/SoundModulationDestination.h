// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioMixerTraceConfig.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "DSP/BufferVectorOperations.h"
#include "HAL/CriticalSection.h"
#include "IAudioModulation.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "SoundModulationDestination.generated.h"


// Forward Declarations
class USoundModulatorBase;

namespace Audio
{
	struct FModulationParameter;
}


UENUM(BlueprintType)
enum class EModulationRouting : uint8
{
	/* Disables modulation routing */
	Disable,

	/* Inherits modulation routing (AudioComponent inherits from Sound, Sound inherits from SoundClass) */
	Inherit,

	/* Ignores inherited settings and uses modulation settings on this object */
	Override,

	/* Performs set union on local modulation sources with those inherited (AudioComponent inherits from Sound, Sound inherits from SoundClass) */
	Union
};

UENUM(BlueprintType)
enum class EModulationDestination : uint8
{
	/* Volume modulation */
	Volume,

	/* Pitch modulation */
	Pitch,

	/* Cutoff Frequency of a lowpass filter */
	Lowpass,

	/* Cutoff Frequency of a highpass filter */
	Highpass,

	Count UMETA(Hidden)
};

/** Parameter destination settings allowing modulation control override for parameter destinations opting in to the Modulation System. */
USTRUCT(BlueprintType)
struct FSoundModulationDestinationSettings
{
	GENERATED_USTRUCT_BODY()

	/** Base value of parameter */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Modulation)
	float Value = 1.0f;

#if WITH_EDITORONLY_DATA
	/** Whether or not to enable modulation */
	UPROPERTY(EditAnywhere, Category = Modulation, meta = (DisplayName = "Modulate"))
	bool bEnableModulation = false;

	UE_DEPRECATED(5.3, "Use the Modulators set property instead.")
	UPROPERTY(meta = (DeprecatedProperty))
	TObjectPtr<USoundModulatorBase> Modulator = nullptr;
#endif // WITH_EDITORONLY_DATA

	/** Set of modulation sources, which provides values to mix with base value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Modulation)
	TSet<TObjectPtr<USoundModulatorBase>> Modulators;

#if WITH_EDITORONLY_DATA
	/** Versioning utility function to upgrade single modulator field to set of modulators */
	ENGINE_API void VersionModulators();
#endif // WITH_EDITORONLY_DATA

	// We need to explicitly disable warnings on these constructors/operators for clang to be happy with deprecated variables
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FSoundModulationDestinationSettings() = default;
	~FSoundModulationDestinationSettings() = default;
	FSoundModulationDestinationSettings(const FSoundModulationDestinationSettings&) = default;
	FSoundModulationDestinationSettings(FSoundModulationDestinationSettings&&) = default;
	FSoundModulationDestinationSettings& operator=(const FSoundModulationDestinationSettings&) = default;
	FSoundModulationDestinationSettings& operator=(FSoundModulationDestinationSettings&&) = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

};

/** Default parameter destination settings for source audio object. */
USTRUCT(BlueprintType)
struct FSoundModulationDefaultSettings
{
	GENERATED_USTRUCT_BODY()

	ENGINE_API FSoundModulationDefaultSettings();

	/** Volume modulation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta = (DisplayName = "Volume", AudioParam = "Volume", AudioParamClass = "SoundModulationParameterVolume"))
	FSoundModulationDestinationSettings VolumeModulationDestination;

	/** Pitch modulation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta = (DisplayName = "Pitch", AudioParam = "Pitch", AudioParamClass = "SoundModulationParameterBipolar"))
	FSoundModulationDestinationSettings PitchModulationDestination;

	/** Highpass modulation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta = (DisplayName = "Highpass", AudioParam = "HPFCutoffFrequency", AudioParamClass = "SoundModulationParameterHPFFrequency"))
	FSoundModulationDestinationSettings HighpassModulationDestination;

	/** Lowpass modulation */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta = (DisplayName = "Lowpass", AudioParam = "LPFCutoffFrequency", AudioParamClass = "SoundModulationParameterLPFFrequency"))
	FSoundModulationDestinationSettings LowpassModulationDestination;

	FSoundModulationDestinationSettings GetSettingsForDestination(EModulationDestination Destination) const;
	
#if WITH_EDITORONLY_DATA
	ENGINE_API void VersionModulators();
#endif // WITH_EDITORONLY_DATA
};

/** Default parameter destination settings for source audio object. */
USTRUCT(BlueprintType)
struct FSoundModulationDefaultRoutingSettings : public FSoundModulationDefaultSettings
{
	GENERATED_USTRUCT_BODY()

	ENGINE_API FSoundModulationDefaultRoutingSettings();

	/** What volume modulation settings to use */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta=(DisplayPriority=100))
	EModulationRouting VolumeRouting = EModulationRouting::Inherit;

	/** What pitch modulation settings to use */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta=(DisplayPriority=100))
	EModulationRouting PitchRouting = EModulationRouting::Inherit;

	/** What high-pass modulation settings to use */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta=(DisplayPriority=100))
	EModulationRouting HighpassRouting = EModulationRouting::Inherit;

	/** What low-pass modulation settings to use */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modulation", meta=(DisplayPriority=100))
	EModulationRouting LowpassRouting = EModulationRouting::Inherit;
	
	EModulationRouting GetRoutingForDestination(EModulationDestination Destination) const;
};

namespace Audio
{
#if UE_AUDIO_PROFILERTRACE_ENABLED
	// Type of owner a modulation destination applies its modulators to
	// Mirrors EModulationDestinationTraceType: Engine/Plugins/AudioModulationInsights/Source/AudioModulationInsights/Private/AudioModulationDataTypes.h
	enum class EModulationDestinationOwnerType : uint8
	{
		MixerSource,
		Submix,
		VirtualLoop,
		SourceEffect,
		MetaSoundNode,
		BlueprintDestination,

		COUNT
	};

	// Identity, bookkeeping, and emission of AudioInsights modulation destination trace messages
	struct FModulationDestinationTraceEmitter
	{
		// Process-unique id keying the trace messages (0 = identity unset, emitter stays silent)
		uint32 DestinationId = 0u;

		// Static owner identity carried by the activate trace message
		EModulationDestinationOwnerType OwnerType = EModulationDestinationOwnerType::COUNT;
		uint32 OwnerId = 0u;
		FString OwnerName;
		FString DestinationLabel;

		// Display state carried by the activate trace message
		FDeviceId DeviceId = FDeviceId(INDEX_NONE);
		FString UnitDisplayName;
		bool bIsValueNormalized = false;

		// Last absolute time an activate trace message was emitted
		double LastActivateTimeSeconds = -1.0;

		// Whether an activate trace message was emitted (gates the deactivate trace message)
		bool bHasTracedActivate = false;

		/** Assigns a process-unique trace id and static owner identity used by AudioInsights trace events.
		 * InDestinationLabel distinguishes destinations sharing a parameter (e.g. submix Volume/WetLevel/DryLevel).
		 */
		ENGINE_API void SetOwnerInfo(const EModulationDestinationOwnerType InOwnerType, const uint32 InOwnerId, FString InOwnerName, FString InDestinationLabel);

		// Emits the activate/update trace messages when tracing is enabled and the identity is set
		// Empty modulator ids instead close the traced row until a modulator returns
		ENGINE_API void TraceActivateAndUpdate(TArrayView<const uint32> InModulatorIds, const float InValue);

		// Emits the deactivate trace message when an activate trace message was emitted
		ENGINE_API void TraceDeactivateIfNeeded();
	};
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

	struct FModulationDestination
	{
		public:
			ENGINE_API FModulationDestination();

			ENGINE_API FModulationDestination(const FModulationDestination& InModulationDestination);
			ENGINE_API FModulationDestination(FModulationDestination&& InModulationDestination);

			ENGINE_API FModulationDestination& operator=(const FModulationDestination& InModulationDestination);
			ENGINE_API FModulationDestination& operator=(FModulationDestination&& InModulationDestination);

			/** Initializes the modulation destination
			 * InDeviceId - DeviceId associated with modulation plugin instance
			 * bInIsBuffered - Whether or not to run destination in "buffered mode," which manages an internal buffer to smooth modulation value between process calls
			 * bInValueNormalized - Whether or not to keep the output value in normalized, unitless [0.0f, 1.0f] space
			 */
			ENGINE_API void Init(FDeviceId InDeviceId, bool bInIsBuffered = false, bool bInValueNormalized = false);

			/** Initializes the modulation destination
			 * InDeviceId - DeviceId associated with modulation plugin instance
			 * InParameterName - Name of parameter used to mix/convert destination value to/from unit space
			 * bInIsBuffered - Whether or not to run destination in "buffered mode," which manages an internal buffer to smooth modulation value between process calls
			 * bInValueNormalized - Whether or not to keep the output value in normalized, unitless [0.0f, 1.0f] space
			 */
			ENGINE_API void Init(FDeviceId InDeviceId, FName InParameterName, bool bInIsBuffered = false, bool bInValueNormalized = false);

#if UE_AUDIO_PROFILERTRACE_ENABLED
			/** Assigns a process-unique trace id and static owner identity used by AudioInsights trace events.
			 * InDestinationLabel distinguishes destinations sharing a parameter (e.g. submix Volume/WetLevel/DryLevel).
			 */
			ENGINE_API void SetTraceOwnerInfo(const EModulationDestinationOwnerType InOwnerType, const uint32 InOwnerId, FString InOwnerName, FString InDestinationLabel);

			// Sets whether trace messages report the traced value as normalized [0.0f, 1.0f] for display
			ENGINE_API void SetTraceValueNormalized(const bool bInValueNormalized);

			/** Emits the activate/update trace messages for owners that never run ProcessControl.
			 * Const as the only mutation is trace bookkeeping in the shared destination data.
			 */
			ENGINE_API void TraceActivateAndUpdate(TArrayView<const uint32> InModulatorIds, const float InValue) const;

			// Emits the deactivate trace message for owners that release their modulators without re-init
			ENGINE_API void TraceDeactivate() const;
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

			/** returns whether or not destination references an active modulator */
			ENGINE_API bool IsActive() const;

			/* Updates internal value (or buffer if set to bIsBuffered) to current modulated result using the provided value as the base carrier value to modulate.
			 * Returns true if value was updated.
			 */
			ENGINE_API bool ProcessControl(float InValueUnitBase, int32 InNumSamples = 0);


			UE_DEPRECATED(5.8, "This function has been renamed SetModulators.")
			ENGINE_API void UpdateModulators(const TSet<TObjectPtr<USoundModulatorBase>>& InModulators);

			UE_DEPRECATED(5.8, "This function has been renamed SetModulators.")
			ENGINE_API void UpdateModulators(const TSet<USoundModulatorBase*>& InModulators);

			UE_DEPRECATED(5.8, "This function has been renamed SetModulators.")
			ENGINE_API void UpdateModulators(const TSet<const USoundModulatorBase*>& InModulators);

			/**	Updates the set of Modulators on this Destination. */
			ENGINE_API void SetModulators(const TSet<TObjectPtr<USoundModulatorBase>>& InModulators);
			ENGINE_API void SetModulators(const TSet<USoundModulatorBase*>& InModulators);
			ENGINE_API void SetModulators(const TSet<const USoundModulatorBase*>& InModulators);
		
			ENGINE_API void ClearModulators();

	private:
			ENGINE_API void UpdateModulatorsInternal(TArray<TUniquePtr<Audio::IModulatorSettings>>&& ProxySettings);

			struct FModulationDestinationData
			{
				FDeviceId DeviceId = FDeviceId(INDEX_NONE);

				float ValueTarget = 1.0f;

				bool bIsBuffered = false;
				bool bValueNormalized = false;
				bool bHasProcessed = false;

				FAlignedFloatBuffer OutputBuffer;

				TSet<FModulatorHandle> Handles;

				FModulationParameter Parameter;

#if UE_AUDIO_PROFILERTRACE_ENABLED
				FModulationDestinationTraceEmitter TraceEmitter;
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

				mutable FCriticalSection HandleCritSection;

				ENGINE_API ~FModulationDestinationData();

				FModulationDestinationData& operator=(const FModulationDestinationData& InDestInfo);
				FModulationDestinationData& operator=(FModulationDestinationData&& InDestInfo);
				const FDeviceId& GetDeviceId() const;
				const FModulationParameter& GetParameter() const;
				void SetHandles(TSet<FModulatorHandle>&& Handles);
				void ResetHandles();
			};

			TSharedRef<FModulationDestinationData> DestinationData{ MakeShared<FModulationDestinationData>() };

		public:
			/** Returns buffer of interpolated modulation values. If not set to "IsBuffered" when initialized, returns an empty array. */
			inline const FAlignedFloatBuffer& GetBuffer() const
			{
				return DestinationData->OutputBuffer;
			}

			/** Returns whether or not the destination has requested to 
			  * process the control or not. */
			inline bool GetHasProcessed() const
			{
				return DestinationData->bHasProcessed;
			}

			/** Returns sample value last reported by modulator. Returns value in unit space, unless
			 * 'ValueNormalized' option is set on initialization.
			 */
			inline float GetValue() const
			{
				return DestinationData->ValueTarget;
			}
	};
} // namespace Audio

// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Misc/CoreMiscDefines.h"
#include "Sound/SoundWave.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"

#include "SubsonicAction_GeneratorSource.generated.h"

struct FSlateBrush;

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	// How Play Source plays a plain wave on a name that may still be playing earlier sounds. A MetaSound ignores it (see
	// FGeneratorSourceTrigger).
	USTRUCT(MinimalAPI)
	struct FGeneratorSourceTriggerMode
	{
		GENERATED_BODY()
	};

	// Loops the wave from StartTime to StopTime, or to its end, until a Stop Source. Playing the name again releases the
	// loop over its ReleaseTime and starts another. A wave that cannot seek plays once instead, with a warning.
	USTRUCT(MinimalAPI, DisplayName = "Loop")
	struct FGeneratorSourceTriggerMode_Loop : public FGeneratorSourceTriggerMode
	{
		GENERATED_BODY()
	};

	// Plays the wave once. Playing the name again leaves the earlier waves to play out.
	USTRUCT(MinimalAPI, DisplayName = "One Shot")
	struct FGeneratorSourceTriggerMode_OneShot : public FGeneratorSourceTriggerMode
	{
		GENERATED_BODY()

		// The most sounds the name may have playing, addressable or released. A play that would exceed it is ignored, with
		// a warning. Zero is no limit.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ClampMin = "0"))
		int32 MaxCount = 4;
	};

	// What a play does to the name it plays on, resolved from the sound and the action's trigger mode.
	struct FGeneratorSourceTrigger
	{
		// A USoundWave follows TriggerMode, a UMetaSoundSource ignores it; a MetaSound continue playing procedurally
		// unless it declares the OneShot interface.
		UE_INTERNAL UE_API static FGeneratorSourceTrigger Make(const USoundWave& Sound, const TInstancedStruct<FGeneratorSourceTriggerMode>& TriggerMode);

		// What TriggerMode makes of any plain wave, the one class it applies to, known before the wave loads.
		UE_INTERNAL UE_API static FGeneratorSourceTrigger MakeForPlainWave(const TInstancedStruct<FGeneratorSourceTriggerMode>& TriggerMode);

		// Whether the play may start while the name has NumPlaying sounds playing, addressable or released.
		UE_INTERNAL UE_API bool CanPlay(int32 NumPlaying) const;

		// The sound never ends by itself, so a later play on the name releases it rather than leaving it to play out.
		bool bLoop = false;

		// Zero is no limit.
		int32 MaxCount = 0;
	};

	// What Play Source plays: one sound container, which holds how a play picks a sound and the values it plays it with
	// (see FSoundContainer), and the parameters set on a MetaSound.
	USTRUCT()
	struct FGeneratorSourcePlayContext
	{
		GENERATED_BODY()

		// Starts conformed: Sound mode with its one entry, empty, and the playback values GetSoundRules names.
		FGeneratorSourcePlayContext()
		{
			ConformSoundsToMode();
		}

		// What Play Source plays from a container: a plain wave or a MetaSound alone, and only a plain wave in a selector.
		// It reads FSoundContainerPlaybackMetadata from the container and FSoundContainerEntryPlaybackMetadata from each
		// entry.
		UE_INTERNAL UE_API static const FSoundContainerRules& GetSoundRules();

		// Conforms Sounds to its mode under GetSoundRules (see FSoundContainer::Conform).
		UE_INTERNAL UE_API void ConformSoundsToMode();

		// The sound Sound mode plays: its first entry's wave, loaded if it is not yet. Null in any other mode, as only Sound
		// mode plays a MetaSound, the one sound the store sets parameters on.
		UE_INTERNAL UE_API USoundWave* GetSound() const;

		// Whether Sounds' mode is a ModeType or one of its subtypes, so FSoundContainerMode_Selector matches every rule.
		template <typename ModeType>
		UE_INTERNAL bool IsSoundMode() const
		{
			return Sounds.IsMode<ModeType>();
		}

		// The index into Sounds' entries of the one a play uses, as its mode picks it; INDEX_NONE plays nothing.
		UE_INTERNAL UE_API int32 PickSoundIndex(TFunctionRef<FSoundContainerShuffle&()> GetShuffleState) const;

		// Sets Sounds' mode, then conforms Sounds to it.
		UE_INTERNAL UE_API void SetSoundMode(TInstancedStruct<FSoundContainerMode> NewMode);

#if WITH_EDITOR
		// As on FGeneratorSourceContext, against the sound GetSound returns.
		UE_INTERNAL UE_API TMap<FName, TArray<FAvailableSourceParameter>> GetAvailableParameters() const;
		UE_INTERNAL UE_API bool RemoveStaleParameters();
		UE_INTERNAL UE_API void RepopulateInterfaceParameterMetadata();
		UE_INTERNAL UE_API bool ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const;
#endif // WITH_EDITOR

		// Sound mode: one entry, an exact SoundWave or a MetaSound, as no other subclass plays, with its window, fades and
		// release. Selector mode: plain SoundWaves, each with its own window, fades and release, and level, pitch and filter
		// values that stack on the container's.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FSoundContainer Sounds;

		// Parameters set on a MetaSound, seeded from the parameter selector menu (the Default group always, Graph Inputs
		// and interface groups when the MetaSound exposes them). A plain wave ignores the store.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;
	};

	// Plays a sound on a named GeneratorSource: in Sound mode, a plain wave played with Context's playback values, or a
	// MetaSound with the parameters Context's store sets on it; in Selector mode, one of several plain waves, picked each
	// play and played with the container's playback values and the wave's own, stacked on them. A selector plays nothing,
	// and loads no pick, while its name has as many sounds playing as its One Shot Max Count allows.
	USTRUCT(MinimalAPI, DisplayName = "Play Source", meta = (Category = "Generator Source"))
	struct FSubsonicEventAction_GeneratorSourcePlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourcePlay() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

		// Action-relative binding path (see BindingUtils::MakePathName) of Context's sound container, "Context.Sounds".
		UE_INTERNAL UE_API static FName MakeSoundsPropertyPath();

		// Action-relative binding path of the entry at Index in Context's sound container, "Context.Sounds.SoundData[Index]".
		UE_INTERNAL UE_API static FName MakeSoundEntryPropertyPath(int32 Index);

		// Action-relative binding path of the wave of the entry at Index, "Context.Sounds.SoundData[Index].SoundWave".
		UE_INTERNAL UE_API static FName MakeSoundPropertyPath(int32 Index);

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		// Shows TriggerMode unless Sound mode's sound is set and is not a plain wave.
		virtual bool IsPropertyVisible(FName PropertyName) const override;

		virtual void OnPostLoad() override;

		// Drops the bindings that name an entry past the end of Context's container, as after a mode switch kept fewer
		// entries or a clear emptied them: a binding names its entry by index, so it would come to drive whichever entry
		// next takes that index. Returns true after dropping any.
		virtual bool OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter) override;
#endif // WITH_EDITOR

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, SubsonicNameType = "GeneratorSource"))
		FName Name;

		// What plays. SourceParametersSoundClass hides the MetaSound store while the sound is a plain wave.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (SourceParametersSoundClass = "/Script/MetasoundEngine.MetaSoundSource"))
		FGeneratorSourcePlayContext Context;

		// How a plain wave plays, in either mode, while the name may still be playing earlier sounds. A MetaSound ignores it.
		UPROPERTY(EditAnywhere, NoClear, Category = "Subsonic", meta = (NoBinding, ExcludeBaseStruct))
		TInstancedStruct<FGeneratorSourceTriggerMode> TriggerMode = TInstancedStruct<FGeneratorSourceTriggerMode>::Make<FGeneratorSourceTriggerMode_OneShot>();
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Parameters", meta = (Category = "Generator Source"))
	struct FSubsonicEventAction_GeneratorSourceSetParameters : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceSetParameters() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual FText GetHeaderFormat() const override;

		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, SubsonicNameType = "GeneratorSource"))
		FName Name;

		// Parameters to apply. No Sound is authored here; the parameters resolve against
		// whichever sound is live on the addressed source.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;
	};

	USTRUCT(MinimalAPI, DisplayName = "Stop Source", meta = (Category = "Generator Source"))
	struct FSubsonicEventAction_GeneratorSourceStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, SubsonicNameType = "GeneratorSource"))
		FName Name;

		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (InlineEditConditionToggle, NoBinding))
		bool bOverrideReleaseTime = false;

		// Fade this stop takes in place of the ReleaseTime the source was played with. Zero stops at once.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (EditCondition = "bOverrideReleaseTime", Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;
	};
} // namespace UE::Subsonic

#undef UE_API

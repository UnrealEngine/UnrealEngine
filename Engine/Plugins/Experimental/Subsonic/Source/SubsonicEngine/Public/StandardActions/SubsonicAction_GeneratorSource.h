// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Misc/CoreMiscDefines.h"
#include "Sound/SoundWave.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicParameterStore.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"

#include "SubsonicAction_GeneratorSource.generated.h"

struct FSlateBrush;

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	// Values for the built-in DSP chain a GeneratorSource applies around its sound (see SubsonicGenerator.h).
	USTRUCT()
	struct FGeneratorSourceBaseParameters
	{
		GENERATED_BODY()

		// Returns a store holding every field under its BuiltInParameters name.
		UE_API FGeneratorSourceParameterStore MakeParameterStore() const;

		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Decibels", UIMin = "-60", UIMax = "6"))
		float Volume = 0.0f;

		// In semitones. Changes the playback rate along with the pitch, so the window and the Attack and Decay
		// fades, which are measured along the wave, pass faster or slower with it.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (UIMin = "-24", UIMax = "24"))
		float PitchShift = 0.0f;

		// Zero bypasses the filter.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float LowpassCutoff = 0.0f;

		// Zero bypasses the filter.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Hertz", ClampMin = "0", UIMax = "20000"))
		float HighpassCutoff = 0.0f;

		// Where in the wave playback begins. Read at the onset, so a later write through Set Parameters has
		// no effect.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float StartTime = 0.0f;

		// Where in the wave playback ends. Zero plays to the end.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float StopTime = 0.0f;

		// Fade in from StartTime. Shapes only the onset, so a later write through Set Parameters has no
		// effect.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float AttackTime = 0.0f;

		// Fade out up to StopTime, or the end of the wave, reached whether or not the source is stopped. Zero
		// plays the tail at full level.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float DecayTime = 0.0f;

		// Fade taken when the source is stopped, unless the stop sets its own. Zero stops at once.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;
	};

	// Where Shuffle stands: the order of the current pass, and how far plays have got through it.
	struct FGeneratorSourceWaveShuffle
	{
		// The index, below NumWaves, the next play takes. A pass takes each index once in random order, and the next
		// pass never starts with the index that ended the last unless NumWaves is 1. A change in NumWaves starts a new
		// pass.
		UE_API int32 Next(int32 NumWaves);

	private:
		TArray<int32> Order;
		int32 NextPosition = 0;
		int32 LastIndex = INDEX_NONE;
	};

	// Where Play Source takes the sound each play uses from Context's Sounds.
	USTRUCT(MinimalAPI)
	struct FGeneratorSourceSoundMode
	{
		GENERATED_BODY()

		virtual ~FGeneratorSourceSoundMode() = default;

		// Removes or empties in Sounds what the mode never plays. An entry the mode keeps stays at its index, as a binding
		// on an entry names its index (see FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath).
		UE_API virtual void ConformSounds(TArray<TObjectPtr<USoundWave>>& Sounds) const;

		// The index into Sounds of the entry a play uses; INDEX_NONE plays nothing. GetShuffleState returns the action's
		// shuffle, which the subscriber keeps, for a mode that needs one.
		UE_API virtual int32 PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const;

#if WITH_EDITOR
		// Warns about entries in Sounds the mode will not play.
		UE_API virtual void IsDataValid(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const;
#endif // WITH_EDITOR
	};

	// Play a single USoundWave or UMetaSoundSource as a source.
	USTRUCT(MinimalAPI, DisplayName = "Sound")
	struct FGeneratorSourceSoundMode_Sound : public FGeneratorSourceSoundMode
	{
		GENERATED_BODY()

		// Keeps only the first entry.
		UE_API virtual void ConformSounds(TArray<TObjectPtr<USoundWave>>& Sounds) const override;

		// The first entry, whatever its class: Execute plays it only if it is a plain wave or a MetaSound.
		UE_API virtual int32 PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const override;

#if WITH_EDITOR
		UE_API virtual void IsDataValid(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR
	};

	// Use a wave selection algorithm for USoundWave selection. Each subtype is one selection rule, picking among the plain
	// waves in PickSoundIndex; this base picks nothing, and the type picker lists only its subtypes.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden), DisplayName = "Selector")
	struct FGeneratorSourceSoundMode_Selector : public FGeneratorSourceSoundMode
	{
		GENERATED_BODY()

		// Empties entries that are not plain waves, a MetaSound among them, in place. Empty entries stay, for the selector
		// to fill.
		UE_API virtual void ConformSounds(TArray<TObjectPtr<USoundWave>>& Sounds) const override;

#if WITH_EDITOR
		UE_API virtual void IsDataValid(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR

	protected:
		// The indices into Sounds of its plain waves, the only entries a selector picks.
		UE_API static TArray<int32, TInlineAllocator<16>> GetPlainWaveIndices(TConstArrayView<TObjectPtr<USoundWave>> Sounds);
	};

	// Any of the plain waves, each as likely as the others.
	USTRUCT(MinimalAPI, DisplayName = "Random")
	struct FGeneratorSourceSoundMode_Random : public FGeneratorSourceSoundMode_Selector
	{
		GENERATED_BODY()

		UE_API virtual int32 PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const override;
	};

	// Every plain wave once, in random order, before shuffling them again, and never the same wave twice in a row
	// while the number of plain waves holds: a change in that number starts a new pass, whose first pick can repeat
	// the wave that just played.
	USTRUCT(MinimalAPI, DisplayName = "Shuffle")
	struct FGeneratorSourceSoundMode_Shuffle : public FGeneratorSourceSoundMode_Selector
	{
		GENERATED_BODY()

		UE_API virtual int32 PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const override;
	};

	// What Play Source plays: its mode, its sounds and the parameters set on a MetaSound. Every mode keeps its sounds in
	// the one Sounds array, so a change of mode keeps no reference the new mode does not play.
	USTRUCT()
	struct FGeneratorSourcePlayContext
	{
		GENERATED_BODY()

		// Removes or empties what SoundMode does not play (see FGeneratorSourceSoundMode::ConformSounds).
		UE_API void ConformSoundsToMode();

		// The sound Sound mode plays: its first entry. Null in any other mode, as only Sound mode plays a MetaSound, the
		// one sound the store sets parameters on.
		UE_API USoundWave* GetSound() const;

		// Whether SoundMode is a ModeType or one of its subtypes, so FGeneratorSourceSoundMode_Selector matches every rule.
		template <typename ModeType>
		bool IsSoundMode() const
		{
			return SoundMode.GetPtr<ModeType>() != nullptr;
		}

		// The index into Sounds of the entry a play uses, as SoundMode picks it; INDEX_NONE plays nothing.
		UE_API int32 PickSoundIndex(TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const;

		// Sets SoundMode, then conforms Sounds to it.
		UE_API void SetSoundMode(TInstancedStruct<FGeneratorSourceSoundMode> NewMode);

#if WITH_EDITOR
		// As on FGeneratorSourceContext, against the sound GetSound returns.
		UE_API TMap<FName, TArray<FAvailableSourceParameter>> GetAvailableParameters() const;
		UE_INTERNAL UE_API bool RemoveStaleParameters();
		UE_INTERNAL UE_API void RepopulateInterfaceParameterMetadata();
		UE_INTERNAL UE_API bool ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const;
#endif // WITH_EDITOR

		// Set it through SetSoundMode, which conforms Sounds.
		UPROPERTY(EditAnywhere, NoClear, Category = "Subsonic", meta = (NoBinding, ExcludeBaseStruct))
		TInstancedStruct<FGeneratorSourceSoundMode> SoundMode = TInstancedStruct<FGeneratorSourceSoundMode>::Make<FGeneratorSourceSoundMode_Sound>();

		// Sound mode: one entry, an exact SoundWave or a MetaSound, as no other subclass plays; the editors empty it rather
		// than remove it, so a binding on it keeps an entry to drive. Selector mode: plain SoundWaves, as a play never picks
		// an empty entry or a subclass.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TArray<TObjectPtr<USoundWave>> Sounds;

		// Parameters set on a MetaSound, seeded from the parameter selector menu (the Default group always, Graph Inputs
		// and interface groups when the MetaSound exposes them). A plain wave ignores the store.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;
	};

	// Plays a sound on a named GeneratorSource: in Sound mode, a plain wave shaped by the built-in DSP chain in Parameters,
	// or a MetaSound with the parameters Context's store sets on it; in Selector mode, one of several plain waves, picked
	// each play and shaped by Parameters.
	USTRUCT(MinimalAPI, DisplayName = "Play Source", meta = (Category = "Generator Source"))
	struct FSubsonicEventAction_GeneratorSourcePlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourcePlay() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

		// Action-relative binding path (see BindingUtils::MakePathName) of the entry at Index in Context's Sounds.
		UE_API static FName MakeSoundPropertyPath(int32 Index);

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual void IsDataValid(const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		// Shows Parameters unless Sound mode's sound is set and is not a plain wave.
		virtual bool IsPropertyVisible(FName PropertyName) const override;

		virtual void OnPostLoad() override;
#endif // WITH_EDITOR

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool. Shuffle keeps its place per executor or globally to match.
		// Not editable ahead of its deprecation; an action keeps the scope it was authored with.
		UPROPERTY(meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		// What plays. SourceParametersSoundClass hides the MetaSound store while the sound is a plain wave.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (SourceParametersSoundClass = "/Script/MetasoundEngine.MetaSoundSource"))
		FGeneratorSourcePlayContext Context;

		// The built-in DSP chain a plain wave plays with, in either mode. A MetaSound ignores it.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceBaseParameters Parameters;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Parameters", meta = (Category = "Generator Source"))
	struct FSubsonicEventAction_GeneratorSourceSetParameters : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceSetParameters() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual void IsDataValid(const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of Generator source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool.
		// Not editable ahead of its deprecation; an action keeps the scope it was authored with.
		UPROPERTY(meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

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
		virtual FText GetDisplayInfo() const override;

		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool.
		// Not editable ahead of its deprecation; an action keeps the scope it was authored with.
		UPROPERTY(meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (InlineEditConditionToggle, NoBinding))
		bool bOverrideReleaseTime = false;

		// Fade this stop takes in place of the ReleaseTime the source was played with. Zero stops at once.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (EditCondition = "bOverrideReleaseTime", Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;
	};
} // namespace UE::Subsonic

#undef UE_API

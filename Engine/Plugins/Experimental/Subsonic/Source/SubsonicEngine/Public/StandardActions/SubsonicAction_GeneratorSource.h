// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/CoreMiscDefines.h"
#include "Sound/SoundWave.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicParameterStore.h"

#include "SubsonicAction_GeneratorSource.generated.h"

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

	// Plays a sound on a named GeneratorSource: a plain wave shaped by the built-in DSP chain in Parameters, or a
	// MetaSound with the parameters Context's store sets on it.
	USTRUCT(MinimalAPI, DisplayName = "Play Source")
	struct FSubsonicEventAction_GeneratorSourcePlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourcePlay() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual void IsDataValid(const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		// Shows Parameters while the Sound is a plain wave or unset.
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
		// in the global pool.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		// The Sound: an exact SoundWave or a MetaSound, as any other subclass does not play. For a MetaSound,
		// also the parameters set on it, seeded from the parameter selector menu (the Default group always,
		// Graph Inputs and interface groups when the MetaSound exposes them). A plain wave ignores the store,
		// and SourceParametersSoundClass hides it then.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (SourceParametersSoundClass = "/Script/MetasoundEngine.MetaSoundSource"))
		FGeneratorSourceContext Context;

		// The built-in DSP chain a plain wave plays with. A MetaSound ignores it.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceBaseParameters Parameters;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Parameters (GeneratorSource)")
	struct FSubsonicEventAction_GeneratorSourceSetParameters : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceSetParameters() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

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
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		// Parameters to apply. No Sound is authored here; the parameters resolve against
		// whichever sound is live on the addressed source.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;
	};

	USTRUCT(MinimalAPI, DisplayName = "Stop Source")
	struct FSubsonicEventAction_GeneratorSourceStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_GeneratorSourceStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
#endif // WITH_EDITOR

	public:
		// Addressable name of source instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of source accessor.  If set to executor, named source is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named source
		// in the global pool.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (InlineEditConditionToggle, NoBinding))
		bool bOverrideReleaseTime = false;

		// Fade this stop takes in place of the ReleaseTime the source was played with. Zero stops at once.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (EditCondition = "bOverrideReleaseTime", Units = "Seconds", ClampMin = "0"))
		float ReleaseTime = 0.0f;
	};
} // namespace UE::Subsonic

#undef UE_API

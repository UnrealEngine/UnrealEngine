// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_GeneratorSource.h"

#include "Algo/AnyOf.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "IAudioMixerGeneratorSource.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundSource.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"
#include "Templates/Tuple.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

namespace UE::Subsonic
{
	namespace GeneratorSourceActionPrivate
	{
		// The class Play Source shapes with its base parameters. A subclass is a MetaSound, which plays with its own
		// parameters, or a class a wave player cannot decode.
		bool IsPlainWave(const USoundWave* Sound)
		{
			return Sound && Sound->GetClass() == USoundWave::StaticClass();
		}
	} // namespace GeneratorSourceActionPrivate

	FGeneratorSourceParameterStore FGeneratorSourceBaseParameters::MakeParameterStore() const
	{
		const TPair<FName, float> Values[] =
		{
			{ BuiltInParameters::Volume, Volume },
			{ BuiltInParameters::PitchShift, PitchShift },
			{ BuiltInParameters::LowpassCutoff, LowpassCutoff },
			{ BuiltInParameters::HighpassCutoff, HighpassCutoff },
			{ BuiltInParameters::StartTime, StartTime },
			{ BuiltInParameters::StopTime, StopTime },
			{ BuiltInParameters::AttackTime, AttackTime },
			{ BuiltInParameters::DecayTime, DecayTime },
			{ BuiltInParameters::ReleaseTime, ReleaseTime }
		};

		TArray<FPropertyBagPropertyDesc> Descs;
		Descs.Reserve(UE_ARRAY_COUNT(Values));
		for (const TPair<FName, float>& Value : Values)
		{
			Descs.Emplace(Value.Key, EPropertyBagPropertyType::Float);
		}

		FGeneratorSourceParameterStore Store;
		Store.Parameters.AddProperties(Descs);
		for (const TPair<FName, float>& Value : Values)
		{
			Store.Parameters.SetValueFloat(Value.Key, Value.Value);
		}

		return Store;
	}

	int32 FGeneratorSourceWaveShuffle::Next(int32 NumWaves)
	{
		if (NumWaves <= 0)
		{
			return INDEX_NONE;
		}

		if (Order.Num() != NumWaves || NextPosition >= Order.Num())
		{
			Order.SetNumUninitialized(NumWaves);
			for (int32 Index = 0; Index < NumWaves; ++Index)
			{
				Order[Index] = Index;
			}

			for (int32 Index = NumWaves - 1; Index > 0; --Index)
			{
				Order.Swap(Index, FMath::RandRange(0, Index));
			}

			// Any later index swapped to the front keeps the pass a permutation and moves the repeat out of first place.
			if (NumWaves > 1 && Order[0] == LastIndex)
			{
				Order.Swap(0, FMath::RandRange(1, NumWaves - 1));
			}

			NextPosition = 0;
		}

		LastIndex = Order[NextPosition++];
		return LastIndex;
	}

	FGeneratorSourceTrigger FGeneratorSourceTrigger::Make(const USoundWave& Sound, const TInstancedStruct<FGeneratorSourceTriggerMode>& TriggerMode)
	{
		if (Sound.IsA<UMetaSoundSource>())
		{
			return FGeneratorSourceTrigger{ .bLoop = !Sound.IsOneShot() };
		}

		if (TriggerMode.GetPtr<FGeneratorSourceTriggerMode_Loop>())
		{
			return FGeneratorSourceTrigger{ .bLoop = true };
		}

		if (const FGeneratorSourceTriggerMode_OneShot* OneShot = TriggerMode.GetPtr<FGeneratorSourceTriggerMode_OneShot>())
		{
			return FGeneratorSourceTrigger{ .MaxCount = OneShot->MaxCount };
		}

		return FGeneratorSourceTrigger{ };
	}

	bool FGeneratorSourceTrigger::CanPlay(int32 NumPlaying) const
	{
		return MaxCount <= 0 || NumPlaying < MaxCount;
	}

	void FGeneratorSourceSoundMode::ConformSounds(TArray<TObjectPtr<USoundWave>>& Sounds) const
	{
	}

	int32 FGeneratorSourceSoundMode::PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const
	{
		return INDEX_NONE;
	}

	void FGeneratorSourceSoundMode_Sound::ConformSounds(TArray<TObjectPtr<USoundWave>>& Sounds) const
	{
		if (Sounds.Num() > 1)
		{
			Sounds.SetNum(1);
		}
	}

	int32 FGeneratorSourceSoundMode_Sound::PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const
	{
		return Sounds.IsEmpty() ? INDEX_NONE : 0;
	}

	void FGeneratorSourceSoundMode_Selector::ConformSounds(TArray<TObjectPtr<USoundWave>>& Sounds) const
	{
		for (TObjectPtr<USoundWave>& Sound : Sounds)
		{
			if (Sound && !GeneratorSourceActionPrivate::IsPlainWave(Sound))
			{
				Sound = nullptr;
			}
		}
	}

	TArray<int32, TInlineAllocator<16>> FGeneratorSourceSoundMode_Selector::GetPlainWaveIndices(TConstArrayView<TObjectPtr<USoundWave>> Sounds)
	{
		TArray<int32, TInlineAllocator<16>> Indices;
		for (int32 Index = 0; Index < Sounds.Num(); ++Index)
		{
			if (GeneratorSourceActionPrivate::IsPlainWave(Sounds[Index]))
			{
				Indices.Add(Index);
			}
		}
		return Indices;
	}

	int32 FGeneratorSourceSoundMode_Random::PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const
	{
		const TArray<int32, TInlineAllocator<16>> Candidates = GetPlainWaveIndices(Sounds);
		return Candidates.IsEmpty() ? INDEX_NONE : Candidates[FMath::RandRange(0, Candidates.Num() - 1)];
	}

	int32 FGeneratorSourceSoundMode_Shuffle::PickSoundIndex(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const
	{
		const TArray<int32, TInlineAllocator<16>> Candidates = GetPlainWaveIndices(Sounds);
		return Candidates.IsEmpty() ? INDEX_NONE : Candidates[GetShuffleState().Next(Candidates.Num())];
	}

#if WITH_EDITOR
	void FGeneratorSourceSoundMode::IsDataValid(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
	}

	void FGeneratorSourceSoundMode_Sound::IsDataValid(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace Subsonic::Core::Validation;
		using namespace GeneratorSourceActionPrivate;

		if (const USoundWave* Sound = Sounds.IsEmpty() ? nullptr : Sounds[0].Get())
		{
			if (!IsPlainWave(Sound) && !Sound->IsA<UMetaSoundSource>())
			{
				OutValidationContext.Add(FSubsonicDataValidationContext
				{
					.Severity = ESeverity::Warning,
					.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_InvalidClass",
						"Play Source only supports type 'SoundWave' or 'MetaSoundSource'; it will not produce audio."),
					.ProducerId = "ActionConfig"
				});
			}
		}
		else
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_NoSound",
					"Play Source action has no 'Sound' assigned; it will not produce audio."),
				.ProducerId = "ActionConfig"
			});
		}

		if (Sounds.Num() > 1)
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_ExtraSounds",
					"Play Source in Sound mode plays only its first sound; switch it to Selector to pick among several."),
				.ProducerId = "ActionConfig"
			});
		}
	}

	void FGeneratorSourceSoundMode_Selector::IsDataValid(TConstArrayView<TObjectPtr<USoundWave>> Sounds, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace Subsonic::Core::Validation;

		const int32 NumPlainWaves = GetPlainWaveIndices(Sounds).Num();
		if (NumPlainWaves == 0)
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_NoWaves",
					"Play Source's Selector has no 'SoundWave' to pick; it will not produce audio."),
				.ProducerId = "ActionConfig"
			});
		}
		else if (NumPlainWaves < Sounds.Num())
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_SkippedWaves",
					"Play Source's Selector has entries that are empty or not of type 'SoundWave'; no play picks them."),
				.ProducerId = "ActionConfig"
			});
		}
	}
#endif // WITH_EDITOR

	void FGeneratorSourcePlayContext::ConformSoundsToMode()
	{
		if (const FGeneratorSourceSoundMode* Mode = SoundMode.GetPtr())
		{
			Mode->ConformSounds(Sounds);
		}
	}

	USoundWave* FGeneratorSourcePlayContext::GetSound() const
	{
		return IsSoundMode<FGeneratorSourceSoundMode_Sound>() && !Sounds.IsEmpty() ? Sounds[0].Get() : nullptr;
	}

	int32 FGeneratorSourcePlayContext::PickSoundIndex(TFunctionRef<FGeneratorSourceWaveShuffle&()> GetShuffleState) const
	{
		const FGeneratorSourceSoundMode* Mode = SoundMode.GetPtr();
		return Mode ? Mode->PickSoundIndex(Sounds, GetShuffleState) : INDEX_NONE;
	}

	void FGeneratorSourcePlayContext::SetSoundMode(TInstancedStruct<FGeneratorSourceSoundMode> NewMode)
	{
		SoundMode = MoveTemp(NewMode);
		ConformSoundsToMode();
	}

#if WITH_EDITOR
	TMap<FName, TArray<FAvailableSourceParameter>> FGeneratorSourcePlayContext::GetAvailableParameters() const
	{
		return SourceParameters.GetAvailableParameters(GetSound());
	}

	bool FGeneratorSourcePlayContext::RemoveStaleParameters()
	{
		return SourceParameters.RemoveStaleParameters(GetSound());
	}

	void FGeneratorSourcePlayContext::RepopulateInterfaceParameterMetadata()
	{
		SourceParameters.RepopulateInterfaceParameterMetadata(GetSound());
	}

	bool FGeneratorSourcePlayContext::ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const
	{
		return FGeneratorSourceParameterStore::ResolveDefaultValue(GetSound(), ParamName, OutValue);
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_GeneratorSourcePlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;
		using namespace GeneratorSourceActionPrivate;

		const FExecutorScopeKey ScopeKey(InExecutor);
		USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey);
		if (!GeneratorSourceSubscriber)
		{
			return;
		}

		// A globally scoped source is shared by every executor, and so is its shuffle.
		const FExecutorScopeKey ShuffleScopeKey = Scope == ESubsonicExecutionScope::Executor ? ScopeKey : FExecutorScopeKey();
		const int32 SoundIndex = Context.PickSoundIndex([GeneratorSourceSubscriber, &ShuffleScopeKey, &InHandle]() -> FGeneratorSourceWaveShuffle&
		{
			return GeneratorSourceSubscriber->FindOrAddWaveShuffle(ShuffleScopeKey, InHandle);
		});
		if (SoundIndex == INDEX_NONE)
		{
			return;
		}

		const TObjectPtr<USoundWave>* ResolvedSound = GetParameter<TObjectPtr<USoundWave>>(InContext, MakeSoundPropertyPath(SoundIndex));
		USoundWave* Sound = ResolvedSound ? ResolvedSound->Get() : nullptr;
		if (!Sound)
		{
			return;
		}

		// ResolveParameter (vs GetParameter) overlays any bindings inside either parameter set with their
		// values, so individually-bound parameters reach PlaySound, and converts a double-typed bound value
		// where a direct float read would drop it.
		FGeneratorSourceParameterStore SourceParameters;
		if (IsPlainWave(Sound))
		{
			static const FName ParametersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters);
			SourceParameters = ResolveParameter<FGeneratorSourceBaseParameters>(InContext, ParametersName).MakeParameterStore();
		}
		else if (Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && Cast<UMetaSoundSource>(Sound))
		{
			static const FName SourceParamsName = BindingUtils::MakePathName(
			{
				GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context),
				GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, SourceParameters)
			});
			SourceParameters = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);
		}
		else
		{
			// Only Sound mode plays a MetaSound, and any other subclass would reach a wave player that cannot decode it.
			return;
		}

		const FGeneratorSourceTrigger Trigger = FGeneratorSourceTrigger::Make(*Sound, TriggerMode);
		switch (Scope)
		{
		case ESubsonicExecutionScope::Global:
			GeneratorSourceSubscriber->PlaySound(Name, *Sound, SourceParameters, Trigger);
			break;

		case ESubsonicExecutionScope::Executor:
			GeneratorSourceSubscriber->PlaySound(ScopeKey, Name, *Sound, SourceParameters, Trigger);
			break;

		default:
			checkNoEntry();
		}
	}

	FName FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(int32 Index)
	{
		TStringBuilder<64> Path;
		Path << GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context) << TEXT('.')
			<< GET_MEMBER_NAME_CHECKED(FGeneratorSourcePlayContext, Sounds) << TEXT('[') << Index << TEXT(']');
		return FName(Path);
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_GeneratorSourcePlay::GetDisplayInfo() const
	{
		if (!Name.IsNone())
		{
			return FText::FromName(Name);
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_GeneratorSourcePlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Speaker");
		}

		return Super::GetEditorIcon();
	}

	void FSubsonicEventAction_GeneratorSourcePlay::IsDataValid(const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		if (const FGeneratorSourceSoundMode* Mode = Context.SoundMode.GetPtr())
		{
			Mode->IsDataValid(Context.Sounds, OutValidationContext);
		}

		// The wave player loops only a wave it can seek back to the loop's start; any other plays once.
		const bool bLoopsUnseekableWave = TriggerMode.GetPtr<FGeneratorSourceTriggerMode_Loop>() && Algo::AnyOf(Context.Sounds, [](const TObjectPtr<USoundWave>& Sound)
		{
			return GeneratorSourceActionPrivate::IsPlainWave(Sound) && !Sound->IsSeekable();
		});
		if (bLoopsUnseekableWave)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourcePlay_LoopNotSeekable",
					"Play Source's Trigger Mode is Loop, but a SoundWave it plays cannot seek; that wave plays once instead."),
				.ProducerId = "ActionConfig"
			});
		}
	}

	bool FSubsonicEventAction_GeneratorSourcePlay::IsPropertyVisible(FName PropertyName) const
	{
		if (PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, TriggerMode)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters))
		{
			const USoundWave* Sound = Context.GetSound();
			return !Sound || GeneratorSourceActionPrivate::IsPlainWave(Sound);
		}

		return Super::IsPropertyVisible(PropertyName);
	}

	void FSubsonicEventAction_GeneratorSourcePlay::OnPostLoad()
	{
		// Have to initialize parameters to ensure subsequent call to rebuild is acting with up-to-date sound instance.
		if (USoundWave* Sound = Context.GetSound())
		{
			Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		Context.RemoveStaleParameters();
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_GeneratorSourceSetParameters::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName SourceParamsName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourceSetParameters, SourceParameters);

		// ResolveParameter (vs GetParameter) overlays any per-bag-entry bindings inside
		// SourceParameters with their store values.
		FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey))
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->SetParameters(Name, MoveTemp(Store));
				break;

			case ESubsonicExecutionScope::Executor:
				GeneratorSourceSubscriber->SetParameters(ScopeKey, Name, MoveTemp(Store));
				break;

			default:
				checkNoEntry();
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_GeneratorSourceSetParameters::GetDisplayInfo() const
	{
		if (!Name.IsNone())
		{
			return FText::FromName(Name);
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_GeneratorSourceSetParameters::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
		}

		return Super::GetEditorIcon();
	}

	void FSubsonicEventAction_GeneratorSourceSetParameters::IsDataValid(const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		// The owning event name and action index are stamped onto the finding by Validation::ValidateDefinition.
		if (Name.IsNone())
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourceSetParameters_NoName", "Set Parameters (GeneratorSource) action has no source Name; it will not address a live source."),
				.ProducerId = "ActionConfig"
			});
		}

		if (SourceParameters.IsEmpty())
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEngine", "GeneratorSourceSetParameters_NoParams", "Set Parameters (GeneratorSource) action has no parameters; it will do nothing."),
				.ProducerId = "ActionConfig"
			});
		}
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_GeneratorSourceStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName ReleaseTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourceStop, ReleaseTime);

		TOptional<float> StopReleaseTime;
		if (bOverrideReleaseTime)
		{
			StopReleaseTime = FMath::Max(0.0f, ResolveParameter<float>(InContext, ReleaseTimePropName));
		}

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey))
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->StopSound(Name, StopReleaseTime);
				break;

			case ESubsonicExecutionScope::Executor:
				GeneratorSourceSubscriber->StopSound(ScopeKey, Name, StopReleaseTime);
				break;

			default:
				checkNoEntry();
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_GeneratorSourceStop::GetDisplayInfo() const
	{
		if (!Name.IsNone())
		{
			return FText::FromName(Name);
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_GeneratorSourceStop::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Stop.Action");
		}

		return Super::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic

// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_GeneratorSource.h"

#include "IAudioMixerGeneratorSource.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundSource.h"
#include "Misc/Optional.h"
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

namespace UE::Subsonic
{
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

	void FSubsonicEventAction_GeneratorSourcePlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName SoundPropName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, Sound)
		});

		const TObjectPtr<USoundWave>* Sound = GetParameter<TObjectPtr<USoundWave>>(InContext, SoundPropName);
		if (!Sound || !*Sound)
		{
			return;
		}

		// ResolveParameter (vs GetParameter) overlays any bindings inside either parameter set with their
		// values, so individually-bound parameters reach PlaySound, and converts a double-typed bound value
		// where a direct float read would drop it.
		FGeneratorSourceParameterStore SourceParameters;
		if ((*Sound)->GetClass() == USoundWave::StaticClass())
		{
			static const FName ParametersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters);
			SourceParameters = ResolveParameter<FGeneratorSourceBaseParameters>(InContext, ParametersName).MakeParameterStore();
		}
		else if (Cast<UMetaSoundSource>(*Sound))
		{
			static const FName SourceParamsName = BindingUtils::MakePathName(
			{
				GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context),
				GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters)
			});
			SourceParameters = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);
		}
		else
		{
			// Any other subclass would reach a wave player that cannot decode it.
			return;
		}

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey))
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->PlaySound(Name, **Sound, SourceParameters);
				break;

			case ESubsonicExecutionScope::Executor:
				GeneratorSourceSubscriber->PlaySound(ScopeKey, Name, **Sound, SourceParameters);
				break;

			default:
				checkNoEntry();
			}
		}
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

	void FSubsonicEventAction_GeneratorSourcePlay::IsDataValid(const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		using namespace Subsonic::Core::Validation;

		if (const USoundWave* Sound = Context.Sound)
		{
			if (Sound->GetClass() != USoundWave::StaticClass() && !Sound->IsA<UMetaSoundSource>())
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
	}

	bool FSubsonicEventAction_GeneratorSourcePlay::IsPropertyVisible(FName PropertyName) const
	{
		if (PropertyName == GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Parameters))
		{
			return !Context.Sound || Context.Sound->GetClass() == USoundWave::StaticClass();
		}

		return Super::IsPropertyVisible(PropertyName);
	}

	void FSubsonicEventAction_GeneratorSourcePlay::OnPostLoad()
	{
		// Have to initialize parameters to ensure subsequent call to rebuild is acting with up-to-date sound instance.
		if (Context.Sound)
		{
			Context.Sound->InitResources();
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
#endif // WITH_EDITOR
} // namespace UE::Subsonic

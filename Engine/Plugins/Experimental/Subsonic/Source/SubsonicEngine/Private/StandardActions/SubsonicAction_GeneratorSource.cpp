// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_GeneratorSource.h"

#include "IAudioMixerGeneratorSource.h"
#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"

namespace UE::Subsonic
{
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

		static const FName SourceParamsName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters)
		});

		// ResolveParameter (vs GetParameter) overlays any per-bag-entry bindings inside
		// SourceParameters with their store values, so individually-bound parameters
		// inside the bag reach PlaySound correctly.
		const FGeneratorSourceParameterStore SourceParameters = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);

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
		// A Play action with no Sound assigned produces no audio, so flag it as a Warning. The owning
		// event name and action index are stamped onto the finding by Validation::ValidateDefinition.
		if (Context.Sound == nullptr)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
			{
				.Severity = Core::Validation::ESeverity::Warning,
				.Message = NSLOCTEXT("SubsonicEditor", "GeneratorSourceNoSound", "Play Sound (GeneratorSource) action has no Sound assigned; it will not produce audio."),
				.ProducerId = "ActionConfig"
			});
		}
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

	void FSubsonicEventAction_GeneratorSourceStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		const FExecutorScopeKey ScopeKey(InExecutor);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey))
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->StopSound(Name);
				break;

			case ESubsonicExecutionScope::Executor:
				GeneratorSourceSubscriber->StopSound(ScopeKey, Name);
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

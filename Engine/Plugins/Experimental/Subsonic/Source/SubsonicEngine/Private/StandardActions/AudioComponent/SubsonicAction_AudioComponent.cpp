// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAction_AudioComponent.h"

#include "Components/AudioComponent.h"
#include "Internationalization/Internationalization.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentParameterUtils.h"
#include "SubsonicAudioComponentModifierBase.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicValidation.h"

#if WITH_EDITOR
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "SubsonicActions"

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModify::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		// With no handle the action addresses nothing: NAME_None would key one component that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModify, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InExecutor, Access, HandleName))
		{
			static const FString ModifiersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModify, Modifiers).ToString();
			for (int32 Index = 0; Index < Modifiers.Num(); ++Index)
			{
				if (const FSubsonicEventAction_AudioComponentModifierBase* ModPtr = Modifiers[Index].GetPtr())
				{
					const FName IndexedPrefix(*FString::Printf(TEXT("%s[%d]"), *ModifiersName, Index));
					const FAudioComponentModifierContext ModifierContext(*this, IndexedPrefix, InContext);
					ModPtr->Execute(InExecutor, *AudioComponent, ModifierContext);
				}
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_AudioComponentModify::GetDisplayInfo() const
	{
		if (Modifiers.IsEmpty())
		{
			return Super::GetDisplayInfo();
		}

		if (const UScriptStruct* ModifierStruct = Modifiers[0].GetScriptStruct())
		{
			if (Modifiers.Num() > 1)
			{
				return FText::Format(LOCTEXT("AudioComponentModifierListDisplaySinglePlusInfo_Format", "'{0}' and {1} more"),
					ModifierStruct->GetDisplayNameText(),
					FText::AsNumber(Modifiers.Num() - 1));
			}

			return ModifierStruct->GetDisplayNameText();
		}

		return FText::Format(LOCTEXT("AudioComponentModifierListDisplayInfoNum_Format", "{0} modifiers"), FText::AsNumber(Modifiers.Num()));
	}

	const FSlateBrush* FSubsonicEventAction_AudioComponentModify::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	const FSlateBrush* FSubsonicEventAction_AudioComponentPlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Speaker");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	FText FSubsonicEventAction_AudioComponentPlay::GetHeaderFormat() const
	{
		return LOCTEXT("AudioComponentPlayHeader", "{Type} {Handle} with {Context.Sound}");
	}

	void FSubsonicEventAction_AudioComponentPlay::IsDataValid(const Core::FSubsonicEventCollectionDefinition& /*Definition*/, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		if (Context.Sound == nullptr)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
				{
					.Severity = Core::Validation::ESeverity::Warning,
					.Message = NSLOCTEXT("SubsonicEngine", "AudioComponentPlay_NoSound", "Play Sound action has no 'Sound' assigned; it will not produce audio."),
					.ProducerId = "ActionConfig"
				});
		}
	}

	void FSubsonicEventAction_AudioComponentPlay::OnPostLoad()
	{
		if (Context.Sound)
		{
			Context.Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		Context.RemoveStaleParameters();
	}

	bool FSubsonicEventAction_AudioComponentPlay::OnPostEditChange(const Core::FActionHandle& /*InHandle*/, bool bInIsInteractive, UObject* /*InOuter*/)
	{
		// A drag step changes no Sound.
		if (bInIsInteractive)
		{
			return false;
		}

		// As OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and pruning against a partial
		// set would drop entries it still exposes.
		if (Context.Sound)
		{
			Context.Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		return Context.RemoveStaleParameters();
	}

#endif // WITH_EDITOR

	void FSubsonicEventAction_AudioComponentPlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName SoundPropName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentPlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, Sound)
		});
		static const FName SourceParamsName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentPlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters)
		});
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentPlay, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InExecutor, Access, HandleName))
		{
			const TObjectPtr<USoundWave>* ResolvedSound = GetParameter<TObjectPtr<USoundWave>>(InContext, SoundPropName);
			if (ResolvedSound && *ResolvedSound)
			{
				const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);

				AudioComponent->SetSound(*ResolvedSound);
				AudioComponentPrivate::ResetBuiltInDefaults(*AudioComponent);
				AudioComponentPrivate::ApplyParametersToComponent(*AudioComponent, Store, bResetParameters);
				AudioComponent->Play();
			}
		}
	}

	void FSubsonicEventAction_AudioComponentStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentStop, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::FindComponent(ScopeKey, HandleName))
		{
			AudioComponent->Stop();
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_AudioComponentStop::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Stop.Action");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
#undef LOCTEXT_NAMESPACE // SubsonicActions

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
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InExecutor, Access, Scope, Name))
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
		FText NameText = FText::FromName(Name);
		if (NameText.IsEmptyOrWhitespace())
		{
			NameText = Super::GetDisplayInfo();
		}

		if (!Modifiers.IsEmpty())
		{
			if (const UScriptStruct* ModifierStruct = Modifiers[0].GetScriptStruct())
			{
				if (ModifierStruct&& Modifiers.Num() > 1)
				{
					return FText::Format(LOCTEXT("AudioComponentModifierListDisplaySinglePlusInfo_Format", "{0} ('{1}' and {2} more)"),
						NameText,
						ModifierStruct->GetDisplayNameText(),
						FText::AsNumber(Modifiers.Num() - 1));
				}

				return FText::Format(LOCTEXT("AudioComponentModifierListDisplayInfoSingle_Format", "{0} ({1})"),
					NameText,
					ModifierStruct->GetDisplayNameText());
			}

			return FText::Format(LOCTEXT("AudioComponentModifierListDisplayInfoNum_Format", "{0} ({1} modifiers)"),
				NameText,
				FText::AsNumber(Modifiers.Num()));
		}

		return NameText;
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

	FText FSubsonicEventAction_AudioComponentPlay::GetDisplayInfo() const
	{
		if (!Name.IsNone())
		{
			if (Context.Sound != nullptr)
			{
				return FText::Format(LOCTEXT("AudioComponentPlay_DisplayInfoFormat", "{0} ({1})"), FText::FromName(Name), FText::FromName(Context.Sound->GetFName()));
			}

			return FText::FromName(Name);
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_AudioComponentPlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Play.Small");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	void FSubsonicEventAction_AudioComponentPlay::IsDataValid(const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		if (Context.Sound == nullptr)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
				{
					.Severity = Core::Validation::ESeverity::Warning,
					.Message = NSLOCTEXT("SubsonicEditor", "GeneratorSourceNoSound", "Play Sound (GeneratorSource) action has no 'Sound' assigned; it will not produce audio."),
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

		if (UAudioComponent* AudioComponent = AudioComponentPrivate::AccessComponent(InExecutor, Access, Scope, Name))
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
		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (UAudioComponent* AudioComponent = AudioComponentPrivate::FindScopedComponent(ScopeKey, Scope, Name))
		{
			AudioComponent->Stop();
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_AudioComponentStop::GetDisplayInfo() const
	{
		if (!Name.IsNone())
		{
			return FText::FromName(Name);
		}

		return Super::GetDisplayInfo();
	}

	const FSlateBrush* FSubsonicEventAction_AudioComponentStop::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Stop.Thumbnail");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
#undef LOCTEXT_NAMESPACE // SubsonicActions

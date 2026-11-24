// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAction_ActiveSound.h"

#include "Internationalization/Internationalization.h"
#include "MetasoundGlobals.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundParameterUtils.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "SubsonicActiveSoundModifierBase.h"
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
	void FSubsonicEventAction_ActiveSoundModify::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		// With no handle the action addresses nothing: NAME_None would key one sound that every such action shares.
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModify, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::AccessActiveSound(InExecutor, Access, HandleName))
		{
			static const FString ModifiersName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModify, Modifiers).ToString();
			for (int32 Index = 0; Index < Modifiers.Num(); ++Index)
			{
				if (const FSubsonicEventAction_ActiveSoundModifierBase* ModPtr = Modifiers[Index].GetPtr())
				{
					const FName IndexedPrefix(*FString::Printf(TEXT("%s[%d]"), *ModifiersName, Index));
					const FActiveSoundModifierContext ModifierContext(*this, IndexedPrefix, InContext);
					ModPtr->Execute(InExecutor, *ActiveSound, ModifierContext);
				}
			}
		}
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundModify::GetDisplayInfo() const
	{
		if (Modifiers.IsEmpty())
		{
			return Super::GetDisplayInfo();
		}

		if (const UScriptStruct* ModifierStruct = Modifiers[0].GetScriptStruct())
		{
			if (Modifiers.Num() > 1)
			{
				return FText::Format(LOCTEXT("ActiveSoundModifierListDisplaySinglePlusInfo_Format", "'{0}' and {1} more"),
					ModifierStruct->GetDisplayNameText(),
					FText::AsNumber(Modifiers.Num() - 1));
			}

			return ModifierStruct->GetDisplayNameText();
		}

		return FText::Format(LOCTEXT("ActiveSoundModifierListDisplayInfoNum_Format", "{0} modifiers"), FText::AsNumber(Modifiers.Num()));
	}

	const FSlateBrush* FSubsonicEventAction_ActiveSoundModify::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Sliders");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	const FSlateBrush* FSubsonicEventAction_ActiveSoundPlay::GetEditorIcon() const
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
		{
			return SubsonicStyle->GetBrush("SubsonicEditor.Speaker");
		}

		return FSubsonicEventActionBase::GetEditorIcon();
	}

	FText FSubsonicEventAction_ActiveSoundPlay::GetHeaderFormat() const
	{
		return LOCTEXT("ActiveSoundPlayHeader", "{Type} {Handle} with {Context.Sound}");
	}

	void FSubsonicEventAction_ActiveSoundPlay::IsDataValid(const Core::FSubsonicEventCollectionDefinition& /*Definition*/, const Core::FSubsonicEvent& /*OwningEvent*/, int32 /*ActionIndex*/, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const
	{
		if (Context.Sound == nullptr)
		{
			OutValidationContext.Add(Core::Validation::FSubsonicDataValidationContext
				{
					.Severity = Core::Validation::ESeverity::Warning,
					.Message = NSLOCTEXT("SubsonicEngine", "ActiveSoundPlay_NoSound", "Play Sound action has no 'Sound' assigned; it will not produce audio."),
					.ProducerId = "ActionConfig"
				});
		}
	}

	void FSubsonicEventAction_ActiveSoundPlay::OnPostLoad()
	{
		// Processes that can never execute MetaSound graphs (the cooker) can't initialize a MetaSound's resources, and
		// without them a preset may not yet list the inputs it inherits, so the parameters stay as saved.
		if (!Metasound::CanEverExecuteGraph())
		{
			return;
		}

		if (Context.Sound)
		{
			Context.Sound->InitResources();
		}

		Context.RepopulateInterfaceParameterMetadata();
		Context.RemoveStaleParameters();
	}

	bool FSubsonicEventAction_ActiveSoundPlay::OnPostEditChange(const Core::FActionHandle& /*InHandle*/, bool bInIsInteractive, UObject* /*InOuter*/)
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

	void FSubsonicEventAction_ActiveSoundPlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		using namespace UE::Subsonic::Core;

		static const FName SoundPropName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, Sound)
		});
		static const FName SourceParamsName = BindingUtils::MakePathName(
		{
			GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Context),
			GET_MEMBER_NAME_CHECKED(FGeneratorSourceContext, SourceParameters)
		});
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundPlay, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::AccessActiveSound(InExecutor, Access, HandleName))
		{
			const TObjectPtr<USoundWave>* ResolvedSound = GetParameter<TObjectPtr<USoundWave>>(InContext, SoundPropName);
			if (ResolvedSound && *ResolvedSound)
			{
				const FGeneratorSourceParameterStore Store = ResolveParameter<FGeneratorSourceParameterStore>(InContext, SourceParamsName);

				ActiveSound->SetSound(*ResolvedSound);
				ActiveSoundPrivate::ResetBuiltInDefaults(*ActiveSound);
				ActiveSoundPrivate::ApplyParametersToActiveSound(*ActiveSound, Store, bResetParameters);
				ActiveSound->Play(0.0f);
			}
		}
	}

	void FSubsonicEventAction_ActiveSoundStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		static const FName HandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundStop, Handle);
		const FName HandleName = GetAudioHandleName(HandlePath);
		if (HandleName.IsNone())
		{
			return;
		}

		const Core::FExecutorScopeKey ScopeKey(InExecutor);
		if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = ActiveSoundPrivate::FindActiveSound(ScopeKey, HandleName))
		{
			ActiveSound->Stop();
		}
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_ActiveSoundStop::GetEditorIcon() const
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

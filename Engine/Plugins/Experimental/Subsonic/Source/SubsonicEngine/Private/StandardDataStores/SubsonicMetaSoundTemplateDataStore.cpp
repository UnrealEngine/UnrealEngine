// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StandardDataStores/SubsonicMetaSoundTemplateDataStore.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundSource.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundParameterUtils.h"
#include "StandardActions/MetaSoundTemplate/SubsonicAction_MetaSoundTemplate.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "SubsonicEventCollection.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "UObject/GarbageCollection.h"


namespace UE::Subsonic
{
	void FMetaSoundTemplateInstance::EndAuditions()
	{
		// Moved out first: ending an audition runs the builder's code, which must not find the list half walked.
		TArray<FPlayingSound> EndingSounds = MoveTemp(PlayingSounds);
		for (FPlayingSound& EndingSound : EndingSounds)
		{
			EndingSound.OnAuditionFinished.ExecuteIfBound();
		}
	}

	void USubsonicMetaSoundTemplateDataStore::Deinitialize()
	{
		for (TPair<Core::FExecutorScopeKey, TMap<Core::FActionHandle, FMetaSoundTemplateInstance>>& ExecutorInstances : Instances)
		{
			for (TPair<Core::FActionHandle, FMetaSoundTemplateInstance>& Pair : ExecutorInstances.Value)
			{
				Pair.Value.EndAuditions();
			}
		}
		Instances.Empty();
		Super::Deinitialize();
	}

	void USubsonicMetaSoundTemplateDataStore::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
		const Core::FSubsonicEventCollectionDefinition* Collection = InExecutor.GetCollection();
		if (!Collection)
		{
			return;
		}

		const Core::FExecutorScopeKey Key(InExecutor);
		const Core::FCollectionHandle CollectionHandle = InExecutor.GetCollectionHandle();

		// Mirrors FSubsonicExecutor::ExecuteEvent: editor builds dispatch inherited events, cooked builds folded them into local storage.
#if WITH_EDITORONLY_DATA
		Collection->ForEachEffectiveEvent([this, &Key, &CollectionHandle](FName InEventName, const Core::FSubsonicEvent& InEvent, bool, const Core::FEventCollectionAncestorMetadata&)
		{
			BuildEventInstances(Key, CollectionHandle, InEventName, InEvent);
		});
#else // !WITH_EDITORONLY_DATA
		for (const TPair<FName, Core::FSubsonicEvent>& Pair : Collection->GetEvents())
		{
			BuildEventInstances(Key, CollectionHandle, Pair.Key, Pair.Value);
		}
#endif // !WITH_EDITORONLY_DATA
	}

	void USubsonicMetaSoundTemplateDataStore::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		const Core::FExecutorScopeKey Key(InExecutor);
		if (TMap<Core::FActionHandle, FMetaSoundTemplateInstance>* ExecutorInstances = Instances.Find(Key))
		{
			// Its sounds are stopped and dropped with the executor, and report nothing back, so their auditions end here.
			for (TPair<Core::FActionHandle, FMetaSoundTemplateInstance>& Pair : *ExecutorInstances)
			{
				Pair.Value.EndAuditions();
			}
		}
		Instances.Remove(Key);
	}

	void USubsonicMetaSoundTemplateDataStore::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		USubsonicMetaSoundTemplateDataStore* This = CastChecked<USubsonicMetaSoundTemplateDataStore>(InThis);
		for (TPair<Core::FExecutorScopeKey, TMap<Core::FActionHandle, FMetaSoundTemplateInstance>>& ExecutorInstances : This->Instances)
		{
			for (TPair<Core::FActionHandle, FMetaSoundTemplateInstance>& Pair : ExecutorInstances.Value)
			{
				Collector.AddReferencedObject(Pair.Value.Builder, This);
				Pair.Value.Template.AddReferencedObjects(Collector);
			}
		}

		Super::AddReferencedObjects(InThis, Collector);
	}

	void USubsonicMetaSoundTemplateDataStore::Play(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction, const FGeneratorSourceParameterStore& InParameters)
	{
		using namespace ActiveSoundPrivate;

		// With no handle the action addresses nothing: NAME_None would key one sound that every such action shares.
		// Checked before building the template instance, which the data store keeps.
		const FName HandleName = InAction.GetHandleName();
		if (HandleName.IsNone())
		{
			return;
		}

		const Core::FExecutorScopeKey Key(InExecutor);
		FMetaSoundTemplateInstance* Instance = FindOrBuildInstance(Key, InHandle, InAction);
		if (!Instance)
		{
			return;
		}

		if (!(Instance->Template == InAction.Template))
		{
			Instance->Template = InAction.Template;
			Instance->Builder->SetTemplate(InAction.Template);
		}

		const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = AddActiveSound(InExecutor, HandleName);
		if (!ActiveSound)
		{
			return;
		}

		// The builder prepares its source and hands it to the step below, which starts it under the sound's id with no
		// UAudioComponent behind it, and keeps the OnFinished that ends the audition once the sound does.
		auto PlayAuditionedSource = [this, &Key, &InHandle, &InParameters, ActiveSound](UMetaSoundSource& Source, FSimpleDelegate OnFinished)
		{
			ActiveSound->SetSound(&Source);
			ResetBuiltInDefaults(*ActiveSound);
			ApplyParametersToActiveSound(*ActiveSound, InParameters, true);
			ActiveSound->Play(0.0f);

			// Nothing started, so nothing will report back: the audition ends now.
			if (!ActiveSound->IsPlaying())
			{
				OnFinished.ExecuteIfBound();
				return;
			}

			// Found again rather than through Instance: what the sound ran while starting, its owner's actor sound
			// parameters, can have unregistered the executor or added template instances, either of which leaves Instance
			// dangling.
			TMap<Core::FActionHandle, FMetaSoundTemplateInstance>* ExecutorInstances = Instances.Find(Key);
			FMetaSoundTemplateInstance* PlayingInstance = ExecutorInstances ? ExecutorInstances->Find(InHandle) : nullptr;
			if (!PlayingInstance)
			{
				OnFinished.ExecuteIfBound();
				return;
			}

			PlayingInstance->PlayingSounds.Add({ ActiveSound->AsWeak(), MoveTemp(OnFinished) });

			// Keyed by this data store, so the sound reports here once however often it is played.
			ActiveSound->SetFinishedListener(this, FSubsonicActiveSoundInstance::FOnActiveSoundFinished::FDelegate::CreateWeakLambda(this,
				[this, Key, InHandle](FSubsonicActiveSoundInstance& FinishedSound, bool /*bFailedToStart*/)
				{
					OnSoundFinished(Key, InHandle, FinishedSound);
				}));
		};
		Instance->Builder->Audition(ActiveSound->GetAudioComponentID(), GetAudioDeviceId(), PlayAuditionedSource, GIsEditor);
	}

	void USubsonicMetaSoundTemplateDataStore::OnSoundFinished(const Core::FExecutorScopeKey& InKey, const Core::FActionHandle& InHandle, const FSubsonicActiveSoundInstance& InSound)
	{
		TMap<Core::FActionHandle, FMetaSoundTemplateInstance>* ExecutorInstances = Instances.Find(InKey);
		FMetaSoundTemplateInstance* Instance = ExecutorInstances ? ExecutorInstances->Find(InHandle) : nullptr;
		if (!Instance)
		{
			return;
		}

		const int32 SoundIndex = Instance->PlayingSounds.IndexOfByPredicate([&InSound](const FMetaSoundTemplateInstance::FPlayingSound& PlayingSound)
		{
			return PlayingSound.Sound.Pin().Get() == &InSound;
		});
		if (SoundIndex == INDEX_NONE)
		{
			return;
		}

		// Out of the list before the audition ends, since ending it runs the builder's code.
		FSimpleDelegate OnAuditionFinished = MoveTemp(Instance->PlayingSounds[SoundIndex].OnAuditionFinished);
		Instance->PlayingSounds.RemoveAtSwap(SoundIndex);
		OnAuditionFinished.ExecuteIfBound();
	}

#if WITH_EDITOR
	void USubsonicMetaSoundTemplateDataStore::UpdatePlayingSounds(const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction)
	{
		using namespace ActiveSoundPrivate;

		for (TPair<Core::FExecutorScopeKey, TMap<Core::FActionHandle, FMetaSoundTemplateInstance>>& ExecutorInstances : Instances)
		{
			FMetaSoundTemplateInstance* Instance = ExecutorInstances.Value.Find(InHandle);
			if (!Instance || Instance->SourceAction != &InAction || !Instance->Builder)
			{
				continue;
			}

			if (Instance->PlayingSounds.IsEmpty())
			{
				continue;
			}

			if (InAction.Template.IsValid() && !(Instance->Template == InAction.Template))
			{
				Instance->Template = InAction.Template;
				Instance->Builder->SetTemplate(InAction.Template);
			}

			for (const FMetaSoundTemplateInstance::FPlayingSound& PlayingSound : Instance->PlayingSounds)
			{
				if (const TSharedPtr<FSubsonicActiveSoundInstance> ActiveSound = PlayingSound.Sound.Pin(); ActiveSound && ActiveSound->IsPlaying())
				{
					ResetBuiltInDefaults(*ActiveSound);
					ApplyParametersToActiveSound(*ActiveSound, InAction.SourceParameters, true);
				}
			}
		}
	}
#endif // WITH_EDITOR

	void USubsonicMetaSoundTemplateDataStore::BuildEventInstances(const Core::FExecutorScopeKey& InKey, const Core::FCollectionHandle& InCollection, FName InEventName, const Core::FSubsonicEvent& InEvent)
	{
		const TArray<Core::FSubsonicEventActionDefinition>& Actions = InEvent.GetActionCollection();
		for (int32 Index = 0; Index < Actions.Num(); ++Index)
		{
			const FSubsonicEventAction_MetaSoundTemplatePlay* Action = Actions[Index].GetAction().GetPtr<FSubsonicEventAction_MetaSoundTemplatePlay>();
			if (Action && Actions[Index].IsEnabled())
			{
				const Core::FActionHandle Handle { .Event = { .Collection = InCollection, .EventName = InEventName }, .Index = Index };
				FindOrBuildInstance(InKey, Handle, *Action);
			}
		}
	}

	FMetaSoundTemplateInstance* USubsonicMetaSoundTemplateDataStore::FindOrBuildInstance(const Core::FExecutorScopeKey& InKey, const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction)
	{
		if (!InAction.Template.IsValid())
		{
			return nullptr;
		}

		TMap<Core::FActionHandle, FMetaSoundTemplateInstance>& ExecutorInstances = Instances.FindOrAdd(InKey);
		FMetaSoundTemplateInstance& Instance = ExecutorInstances.FindOrAdd(InHandle);
		Instance.SourceAction = &InAction;

		const FName SoundName = InAction.ResolveSoundName(InHandle.Event.EventName);
		if (Instance.Builder && Instance.SoundName == SoundName)
		{
			return &Instance;
		}

		Instance.EndAuditions();
		Instance.Builder = MetaSoundTemplatePrivate::CreateTemplateBuilder(SoundName, InAction.Template);
		if (!Instance.Builder)
		{
			ExecutorInstances.Remove(InHandle);
			if (ExecutorInstances.IsEmpty())
			{
				Instances.Remove(InKey);
			}
			return nullptr;
		}

		Instance.SoundName = SoundName;
		Instance.Template = InAction.Template;
		return &Instance;
	}
} // namespace UE::Subsonic

// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/SubsonicMetaSoundTemplateSubscriber.h"

#include "Components/AudioComponent.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundSource.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentParameterUtils.h"
#include "StandardActions/MetaSoundTemplate/SubsonicAction_MetaSoundTemplate.h"
#include "SubsonicEventCollection.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "UObject/GarbageCollection.h"


namespace UE::Subsonic
{
	void USubsonicMetaSoundTemplateSubscriber::Deinitialize()
	{
		Instances.Empty();
		Super::Deinitialize();
	}

	void USubsonicMetaSoundTemplateSubscriber::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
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

	void USubsonicMetaSoundTemplateSubscriber::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		Instances.Remove(Core::FExecutorScopeKey(InExecutor));
	}

	void USubsonicMetaSoundTemplateSubscriber::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		USubsonicMetaSoundTemplateSubscriber* This = CastChecked<USubsonicMetaSoundTemplateSubscriber>(InThis);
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

	void USubsonicMetaSoundTemplateSubscriber::Play(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction, const FGeneratorSourceParameterStore& InParameters)
	{
		using namespace AudioComponentPrivate;

		FMetaSoundTemplateInstance* Instance = FindOrBuildInstance(Core::FExecutorScopeKey(InExecutor), InHandle, InAction);
		if (!Instance)
		{
			return;
		}

		if (!(Instance->Template == InAction.Template))
		{
			Instance->Template = InAction.Template;
			Instance->Builder->SetTemplate(InAction.Template);
		}

		UAudioComponent* AudioComponent = AccessComponent(InExecutor, ESubsonicAudioComponentAccess::Add, InAction.Scope, InAction.Name);
		if (!AudioComponent)
		{
			return;
		}

		AudioComponent->SetSound(&Instance->Builder->GetBuilder().CastDocumentObjectChecked<UMetaSoundSource>());
		ResetBuiltInDefaults(*AudioComponent);
		ApplyParametersToComponent(*AudioComponent, InParameters, true);
		Instance->Builder->Audition(InExecutor.GetParent(), AudioComponent, { }, GIsEditor);

		Instance->AudioComponents.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& InComponent)
		{
			return !InComponent.IsValid() || !InComponent->IsPlaying();
		});
		Instance->AudioComponents.Add(AudioComponent);
	}

#if WITH_EDITOR
	void USubsonicMetaSoundTemplateSubscriber::UpdatePlayingSounds(const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction)
	{
		using namespace AudioComponentPrivate;

		for (TPair<Core::FExecutorScopeKey, TMap<Core::FActionHandle, FMetaSoundTemplateInstance>>& ExecutorInstances : Instances)
		{
			FMetaSoundTemplateInstance* Instance = ExecutorInstances.Value.Find(InHandle);
			if (!Instance || Instance->SourceAction != &InAction || !Instance->Builder)
			{
				continue;
			}

			Instance->AudioComponents.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& InComponent)
			{
				return !InComponent.IsValid() || !InComponent->IsPlaying();
			});
			if (Instance->AudioComponents.IsEmpty())
			{
				continue;
			}

			if (InAction.Template.IsValid() && !(Instance->Template == InAction.Template))
			{
				Instance->Template = InAction.Template;
				Instance->Builder->SetTemplate(InAction.Template);
			}

			for (const TWeakObjectPtr<UAudioComponent>& AudioComponent : Instance->AudioComponents)
			{
				ResetBuiltInDefaults(*AudioComponent);
				ApplyParametersToComponent(*AudioComponent, InAction.SourceParameters, true);
			}
		}
	}
#endif // WITH_EDITOR

	void USubsonicMetaSoundTemplateSubscriber::BuildEventInstances(const Core::FExecutorScopeKey& InKey, const Core::FCollectionHandle& InCollection, FName InEventName, const Core::FSubsonicEvent& InEvent)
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

	FMetaSoundTemplateInstance* USubsonicMetaSoundTemplateSubscriber::FindOrBuildInstance(const Core::FExecutorScopeKey& InKey, const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction)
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

		Instance.AudioComponents.Reset();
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

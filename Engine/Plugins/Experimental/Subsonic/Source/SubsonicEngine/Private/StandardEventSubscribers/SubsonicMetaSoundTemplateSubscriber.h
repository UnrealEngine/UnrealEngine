// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Map.h"
#include "DocumentTemplates/MetasoundFrontendDocumentTemplate.h"
#include "StandardEventSubscribers/SubsonicEventSubscriberBase.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicMetaSoundTemplateSubscriber.generated.h"


// Forward Declarations
class UAudioComponent;
class UMetaSoundSourceBuilder;


namespace UE::Subsonic
{
	namespace Core
	{
		struct FSubsonicEvent;
	} // namespace Core

	struct FGeneratorSourceParameterStore;
	struct FSubsonicEventAction_MetaSoundTemplatePlay;

	// The transient MetaSound one Play MetaSound Template action builds for one executor.
	struct FMetaSoundTemplateInstance
	{
		TObjectPtr<UMetaSoundSourceBuilder> Builder;

		// The template the builder was last given.
		TInstancedStruct<FMetaSoundFrontendDocumentTemplate> Template;

		FName SoundName;

		// The action that last built or played this instance. Compared, never dereferenced: an edit can move another action to this one's index.
		const FSubsonicEventAction_MetaSoundTemplatePlay* SourceAction = nullptr;

		// Components playing this instance's MetaSound, overlapping voices included.
		TArray<TWeakObjectPtr<UAudioComponent>> AudioComponents;
	};

	/**
	 * Owns the transient MetaSounds of the Play MetaSound Template actions on one audio device, one per action and executor.
	 * They are built when the executor registers. The audio components they play on belong to USubsonicAudioComponentSubscriber.
	 * Building costs a generation hitch on executor load. The plan is to cache each template's resulting graph on the Subsonic asset.
	 */
	UCLASS()
	class USubsonicMetaSoundTemplateSubscriber final : public USubsonicEventSubscriberBase
	{
		GENERATED_BODY()

	public:
		virtual void Deinitialize() override;

		virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		// Plays the action's transient MetaSound on a new audio component, building it first if the action was added
		// after the executor registered. Template edits since the build reach the builder before playing.
		void Play(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction, const FGeneratorSourceParameterStore& InParameters);

#if WITH_EDITOR
		// Sends an edited action's template and parameters to the sounds it is playing, found by its handle on any executor.
		// Sounds that are not playing pick up the edit on their next play.
		// Known gap: executors of a child collection play an inherited action under their own collection handle, so edits in the parent do not reach them.
		void UpdatePlayingSounds(const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction);
#endif // WITH_EDITOR

	private:
		void BuildEventInstances(const Core::FExecutorScopeKey& InKey, const Core::FCollectionHandle& InCollection, FName InEventName, const Core::FSubsonicEvent& InEvent);

		FMetaSoundTemplateInstance* FindOrBuildInstance(const Core::FExecutorScopeKey& InKey, const Core::FActionHandle& InHandle, const FSubsonicEventAction_MetaSoundTemplatePlay& InAction);

		TMap<Core::FExecutorScopeKey, TMap<Core::FActionHandle, FMetaSoundTemplateInstance>> Instances;
	};
} // namespace UE::Subsonic

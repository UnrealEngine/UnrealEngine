// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "DocumentTemplates/MetasoundFrontendDocumentTemplate.h"
#include "StandardDataStores/SubsonicDataStoreBase.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "UObject/ObjectPtr.h"
#include "Templates/SharedPointer.h"

#include "SubsonicMetaSoundTemplateDataStore.generated.h"


// Forward Declarations
class UMetaSoundSourceBuilder;


namespace UE::Subsonic
{
	namespace Core
	{
		struct FSubsonicEvent;
	} // namespace Core

	class FSubsonicActiveSoundInstance;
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

		// A sound playing this instance's MetaSound, and the end of the builder's audition of it.
		struct FPlayingSound
		{
			TWeakPtr<FSubsonicActiveSoundInstance> Sound;

			// The OnFinished the builder's Audition gave for this sound: fired once it ends, which ends the audition and,
			// with the last one, live updates. Unbound when live updates are off.
			FSimpleDelegate OnAuditionFinished;
		};

		// Sounds playing this instance's MetaSound, overlapping voices included.
		TArray<FPlayingSound> PlayingSounds;

		// Ends the audition of every sound still listed, as when the instance goes away before they finish.
		void EndAuditions();
	};

	/**
	 * Owns the transient MetaSounds of the Play MetaSound Template actions on one audio device, one per action and executor.
	 * They are built when the executor registers. The sounds they play as belong to USubsonicActiveSoundDataStore.
	 * Building costs a generation hitch on executor load. The plan is to cache each template's resulting graph on the Subsonic asset.
	 */
	UCLASS()
	class USubsonicMetaSoundTemplateDataStore final : public USubsonicDataStoreBase
	{
		GENERATED_BODY()

	public:
		virtual void Deinitialize() override;

		virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		// Plays the action's transient MetaSound as a new sound, building it first if the action was added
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

		// Ends the audition of a sound the instance under InKey and InHandle played, once the sound has finished.
		void OnSoundFinished(const Core::FExecutorScopeKey& InKey, const Core::FActionHandle& InHandle, const FSubsonicActiveSoundInstance& InSound);

		TMap<Core::FExecutorScopeKey, TMap<Core::FActionHandle, FMetaSoundTemplateInstance>> Instances;
	};
} // namespace UE::Subsonic

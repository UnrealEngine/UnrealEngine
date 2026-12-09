// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "StandardDataStores/SubsonicDataStoreBase.h"
#include "SubsonicDataStoreInterface.h"
#include "SubsonicExecutor.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Tickable.h"

#include "SubsonicActiveSoundDataStore.generated.h"

#define UE_API SUBSONICENGINE_API


// Forward Declarations
class AActor;
class USceneComponent;
class UWorld;

namespace UE::Subsonic
{
	class FSubsonicActiveSoundInstance;

	namespace ActiveSoundDataStorePrivate
	{
		class FDataStoreImpl;
	} // namespace ActiveSoundDataStorePrivate

	/**
	 * Subsonic data store managing the named sounds the Sound and MetaSound Template actions address, per executor.
	 *
	 * A sound here is an FSubsonicActiveSoundInstance: an FActiveSound the audio device plays under an audio component id
	 * of its own, with no UAudioComponent behind it. Each name addresses one instance, plus the instances a release
	 * handed over to the device. Those stay tracked until their last completion settles them, and a sound that would
	 * loop forever is stopped rather than released.
	 *
	 * Completions come back through the delegate each instance registers under its own id. That delegate only records
	 * them, in an FActiveSoundCompletionQueue, since a report can arrive inside the action that caused it. The tick
	 * settles them first, on whichever instance each id belongs to; a finished instance, addressable or released, leaves
	 * the store before its OnFinished is raised, so the events its listeners execute never run while the store is being
	 * walked, and a listener that plays the same name again gets a new instance. The tick then stops each sound whose
	 * owner has been destroyed, as a UAudioComponent stops with its owner, and moves each sound with a transform source
	 * to where its source is.
	 */
	UCLASS(MinimalAPI)
	class USubsonicActiveSoundDataStore final : public USubsonicDataStoreBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		UE_API USubsonicActiveSoundDataStore();

		//~ Begin USubsonicDataStoreBase interface
		UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		UE_API virtual void Deinitialize() override;
		//~ End USubsonicDataStoreBase interface

		UE_INTERNAL virtual const UScriptStruct* GetAudioHandleType() const override;

		UE_INTERNAL virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		UE_INTERNAL virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		/**
		 * The named sound at the executor's scope, created when it does not exist yet, playing in World and following
		 * TransformSource, with Owner as its owner (see FSubsonicActiveSoundInstance). With bReleaseExisting, the sound
		 * already under the name is released first, so a new one takes the name: one still playing goes on to its end
		 * unless it would play forever, in which case it is stopped, and either stays tracked until its completion settles.
		 *
		 * Hold the returned pointer for as long as the sound is used: starting it gathers its owner's actor sound parameters,
		 * whose Blueprint implementation can execute an action that takes the name and drops this sound from the store.
		 */
		UE_INTERNAL UE_API TSharedPtr<FSubsonicActiveSoundInstance> AddActiveSound(const Core::FExecutorScopeKey& InKey, FName Name, UWorld* World
			, USceneComponent* TransformSource, AActor* Owner, bool bReleaseExisting = true);

		/** The named sound at the executor's scope, or null. Held as AddActiveSound's is. */
		UE_INTERNAL UE_API TSharedPtr<FSubsonicActiveSoundInstance> FindActiveSound(const Core::FExecutorScopeKey& InKey, FName Name);

		/**
		 * The sounds under the name at the executor's scope playing to an end of their own, addressable or released, which
		 * a One Shot's MaxCount counts. One the next play replaces is left out, as that play stops it (see
		 * FSubsonicActiveSoundInstance::IsReplacedByNextPlay).
		 */
		UE_INTERNAL UE_API int32 CountPlayingSounds(const Core::FExecutorScopeKey& InKey, FName Name) const;

		/**
		 * Stops the Count oldest of the sounds CountPlayingSounds counts under the name, as Steal does to make room for a new
		 * sound: released ones in the order they started, then the addressable one. Does nothing for a Count below one.
		 */
		UE_INTERNAL UE_API void StopOldestSounds(const Core::FExecutorScopeKey& InKey, FName Name, int32 Count);

		/** Stops and drops the named sound, and every sound released from the name that still plays. */
		UE_INTERNAL UE_API void RemoveActiveSound(const Core::FExecutorScopeKey& InKey, FName Name);

		/** Visits every sound on this device, addressable or released, for the editor surfaces that draw them. */
		UE_INTERNAL UE_API void ForEachActiveSound(TFunctionRef<void(const FSubsonicActiveSoundInstance&)> Visitor) const;

		/** Visits every sound at the executor's scope, addressable or released. */
		UE_INTERNAL UE_API void ForEachActiveSound(const Core::FExecutorScopeKey& InKey, TFunctionRef<void(const FSubsonicActiveSoundInstance&)> Visitor) const;

		/** Visits the sounds under the name at the executor's scope, addressable or released, for an action to update them. */
		UE_INTERNAL UE_API void ForEachActiveSound(const Core::FExecutorScopeKey& InKey, FName Name, TFunctionRef<void(FSubsonicActiveSoundInstance&)> Visitor);

		//~ Begin FTickableGameObject interface
		UE_API virtual void Tick(float DeltaTime) override;
		virtual bool IsTickableInEditor() const override { return true; }
		UE_API virtual TStatId GetStatId() const override;
		//~ End FTickableGameObject interface

	private:
		TSharedPtr<ActiveSoundDataStorePrivate::FDataStoreImpl> Impl;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API

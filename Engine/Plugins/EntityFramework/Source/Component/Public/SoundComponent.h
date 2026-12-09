// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"
#include "PlaybackPresentation.h"
#include "Templates/UniquePtr.h"
#include "UpdateConnector.h"
#include "SceneGraph.sound_component.gen.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "VerseField.h"
#include "VersePointer.h"
#include "VersePredicts.h"

class ASoundProxyActor;
class UAudioComponent;
class USoundBase;
struct FAudioParameter;
struct FMassActiveSoundAssetsFragment;
struct FMassActiveSoundFragment;

namespace verse
{
	class entity;
	class metasound;
	class player;
	class sound_component;
	class transform_component;

	/**
	 * Plays a sound at the entity's transform.
	 * The presentation is MassEngine's audio fragments on the owning entity when SceneGraph.Mass.Audio.Enabled is set,
	 * a transient ASoundProxyActor owning a UAudioComponent in an editor world,
	 * or a single UAudioComponent registered directly with the world, with no actor behind it, in a game world with the console variable off.
	 * The path is chosen once, at initialization.
	 * The editor world keeps the actor because an owned UAudioComponent is the only one the editor gives a sprite to,
	 * and that sprite is the only thing a sound has to click in a viewport.
	 * A game world has no actor and nothing to click.
	 *
	 * When the server runs Cadence, Play and Stop go through PredictedPlayback using PlayingInternal and StartCountInternal;
	 * otherwise bPlaying and StartCounter drive OnPlayStop.
	 */
	class sound_component : public component
	{
		SOUND_COMPONENT_DEF();

	public:
		COMPONENT_API sound_component();
		COMPONENT_API virtual ~sound_component();

		COMPONENT_API virtual void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override;

		// component interface
		COMPONENT_API virtual void OnInitializedInternal() override;
		COMPONENT_API virtual void OnUninitializingInternal() override;
		COMPONENT_API virtual void OnAddedToSceneInternal() override;
		COMPONENT_API virtual void OnBeginSimulationInternal() override;
		COMPONENT_API virtual void OnRemovingFromSceneInternal() override;

#if WITH_EDITOR
		COMPONENT_API virtual void SetHiddenInEditor(bool bHidden) override;
		COMPONENT_API virtual void SetRenderAsSelected(bool bSelected) override;
		COMPONENT_API FTopLevelAssetPath GetSoundAssetPath() const;
#endif // WITH_EDITOR

		COMPONENT_API virtual USoundBase* GetSound() const;
		UE_INTERNAL COMPONENT_API void GetParameters(TArray<FAudioParameter>& OutParameters) const;

		// Begin: playable interface
		COMPONENT_API virtual void Play();
		COMPONENT_API virtual void Stop();
		// End: playable interface

		/**
		 * Starts this sound, presented on the machines of the players Players names and on no others.
		 * An empty Players starts nothing. Call Play to reach everyone.
		 * Call on the authority: a client is refused.
		 * Lasts until the next Play, Stop, Enable or Disable, which governs the sound from then on.
		 * A machine the play does not name keeps whatever it was already playing rather than stopping it.
		 */
		UE_INTERNAL COMPONENT_API void PlayForPlayers(TConstArrayView<TNonNullPtr<player>> Players);

		// Begin: enabled interface
		COMPONENT_API virtual void Enable();
		COMPONENT_API virtual void Disable();
		COMPONENT_API virtual TOptional<EVerseTrue> IsEnabled();
		// End: enabled interface

		// the trigger with (FName) was fired (uint64) times in this update
		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTrigger, FName, uint64)
		FOnTrigger& OnTrigger() { return TriggerEvent; }

		/** Sets whether this component should create an audio component at all */
		COMPONENT_API void SetWantsImplementation(bool bWants);

		/**
		 * The engine audio component behind this sound, whether this component owns it or the proxy actor does.
		 * Null on the Mass path and whenever no implementation was wanted.
		 */
		COMPONENT_API UAudioComponent* GetAudioComponent() const;

#if !UE_BUILD_SHIPPING
		/**
		 * Debug hooks standing in for what a generated Verse subclass authors: the sound asset, AutoPlay and the MetaSound inputs.
		 * The abstract base declares none of them, and the SceneGraph.Mass.Test.ActiveSound harness constructs the base to exercise both presentations.
		 * Not for production code: the Verse class is the authoring surface.
		 */
		COMPONENT_API void DebugSetSoundAsset(TNotNull<metasound*> InSound);
		COMPONENT_API void DebugSetAutoPlay(bool bInAutoPlay);
		COMPONENT_API void DebugSetFloatParameter(FName InParameterName, float InValue);
		COMPONENT_API void DebugExecuteTrigger(FName InTriggerName);

		/** The audience the most recent play was published to, sorted and deduplicated; empty names everybody. */
		COMPONENT_API TConstArrayView<TNonNullPtr<player>> DebugGetPlayAudience() const;
#endif // !UE_BUILD_SHIPPING

		/**
		 * The playback delegates - OnStartCounterChanged, OnPlay, OnStop and OnDecision - report what this
		 * machine presents, not what was authored: a start this machine is not named in (see PlayForPlayers)
		 * is not broadcast. A stop is broadcast whether or not the start before it was.
		 */
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnStartCounterChanged, int64)
		FOnStartCounterChanged& OnStartCounterChanged() { return StartCounterChangedEvent; }

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundChanged, TNonNullPtr<metasound>)
		FOnSoundChanged& OnSoundChanged() { return SoundChangedEvent; }

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSoundComponentVariableChanged, sound_component*, const verse::string&);
		FOnSoundComponentVariableChanged& OnVariableChanged() { return VariableChangedEvent; }

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundComponentPlay, sound_component*);
		FOnSoundComponentPlay& OnPlay() { return PlayEvent; }

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundComponentStop, sound_component*);
		FOnSoundComponentStop& OnStop() { return StopEvent; }

		/** Broadcasts every Start, Stop and Fade decision for external presenters such as FSoundComponentBridge. */
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSoundComponentDecision, UE::SceneGraphPlayback::EPlaybackDecision);
		FOnSoundComponentDecision& OnDecision() { return DecisionEvent; }

		UE::SceneGraphPlayback::FPredictedPlayback& GetPredictedPlayback() { return PredictedPlayback; }

		// Client-predicted by-name MetaSound parameter setters behind the SetPredicts extension functions; prefer the generated SetPredicts<PropertyName>.
		COMPONENT_API void SetPredicts(verse::string const& PropertyName, double NewValue);
		COMPONENT_API void SetPredicts(verse::string const& PropertyName, int64 NewValue);
		COMPONENT_API void SetPredicts(verse::string const& PropertyName, bool NewValue);

	protected:
		friend class UE::SceneGraphPlayback::FPredictedPlayback;
		COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	private:
		/** What presents this sound, decided once at initialization. */
		enum class EPresentation : uint8
		{
			/** Nothing: a dedicated server has nothing to hear, and an actor-bridged sound is already presented by the actor it wraps. */
			None,
			/** MassEngine's audio fragments on the owning entity. */
			Mass,
			/** A UAudioComponent registered directly with the world, with no actor behind it. */
			AudioComponent,
			/** A transient ASoundProxyActor owning the UAudioComponent, for the editor sprite and the viewport selection that come with an owner. */
			ProxyActor,
		};

		COMPONENT_API void OnPropertyChangedFromVerse(verse::string const& PropertyName);
		COMPONENT_API void OnRep_Enabled();

		/** Spawns the proxy actor and builds the audio component it owns. */
		void CreateProxyActor(TNotNull<UWorld*> World);

		/** Builds the audio component this component owns and registers it with the world. */
		void CreateOwnerlessAudioComponent(TNotNull<UWorld*> World);

		/**
		 * Moves the presented audio component to the entity transform.
		 * On the proxy actor path that component is the actor's root, so the actor moves with it.
		 * The caller checks the component exists.
		 */
		void SyncAudioComponentTransform();

		/** Reads the console variable, whether anything wants an implementation, and the kind of world this sound initializes in. */
		EPresentation DecidePresentation() const;

		/**
		 * Map the authored state onto MassEngine's audio fragments.
		 * OutAssets is the const shared fragment carrying the sound asset, the only per-entity storage the Mass garbage collector reaches.
		 */
		void FillAudioFragments(FMassActiveSoundFragment& OutAudio, FMassActiveSoundAssetsFragment& OutAssets) const;

		/**
		 * Republish whichever of the playback fragment and the shared assets the current authored values moved, and raise ActiveSoundPlaybackChanged when the playback fragment did.
		 * An unchanged value stops here, the way the light path stops one: a republish that moves nothing still costs an archetype write and a signal.
		 * A new sound asset raises nothing, since it only reaches the next sound the entity starts.
		 * A play state or play epoch change also empties the queued triggers: the consumer fires what it finds queued on the sound it starts.
		 * No-op before the initialization publish and after the scene removal.
		 */
		void PublishAudioFragments();

		/** Empty the trigger queue of the parameters fragment, so nothing fired so far reaches the next sound the consumer starts. */
		void EmptyPendingTriggers();

		/**
		 * Raise ActiveSoundParametersChanged once the entity is in the scene, after a write to the parameters fragment.
		 */
		void SignalAudioParametersChanged();

		/**
		 * Read one reflected Verse property as a MetaSound parameter.
		 * False, leaving OutParameter untouched, for a property that is not a MetaSound input: a type with no parameter form,
		 * or a sound wave reference that resolves to nothing.
		 */
		bool TryBuildParameterFromProperty(FName InParameterName, const FProperty& InProperty, FAudioParameter& OutParameter);

		/** Hand one MetaSound parameter value to whichever presentation this sound has. */
		void ApplyParameterToPresentation(FAudioParameter&& InParameter);

		void UpdatePropertyOnPresentation(const FProperty& InProperty);

		// Shared body for the by-name SetPredicts overloads.
		template <typename FPropertyType>
		void SetScalarPredicts(verse::string const& PropertyName, typename FPropertyType::TCppType NewValue);

		// Close one client prediction window: push the now-authoritative value to the presentation, drop the entry.
		void ReconcilePredictedParam(FName PropertyName);

		void FireTrigger(FName InTriggerName, uint64 InNumTimesToTrigger);

		TPtr<bool> AutoPlay;
		TPtr<bool> Enabled;
		TVal<TNonNullPtr<metasound>> InternalMetaSoundAssetPath = {EDefaultConstructNonNullPtr::UnsafeDoNotUse};
		FOnTrigger TriggerEvent;

		struct FTriggerEntry
		{
			FTriggerEntry(const FString& InName) : CachedFName(FName(InName)) {}
			FName CachedFName;
			int64 LocalEpoch{0};
		};

		TMap<FString, FTriggerEntry> ActiveTriggers;

		/**
		 * This method will update this sound's transform
		 * @param DeltaTime
		 */
		COMPONENT_API virtual void UpdateTransform(/*const*/ float DeltaTime);

		COMPONENT_API void OnRep_StartCounter();
		COMPONENT_API void OnRep_Sound();

		COMPONENT_API void OnPlayStop();

		void PresentPlayback(UE::SceneGraphPlayback::EPlaybackDecision Decision);

		/**
		 * Replaces the audience the next play is presented to, on the authority.
		 * A client is refused: it reads the replicated audience and never writes one.
		 */
		void SetPlayAudience(TConstArrayView<TNonNullPtr<player>> Players);

		/** Whether PlayAudience names a player at this machine. True for an empty audience, which names everybody. */
		bool HasLocalPlayerInAudience() const;

		/** Cache pointer of this entity transform component */
		TWeakObjectPtr<transform_component> TransformComponent;

		/**
		 * Outered to the transient package by the audio device.
		 * Kept alive through AddReferencedObjects and destroyed on scene removal.
		 * Null on every path but the ownerless audio component one, where the proxy actor holds the component instead.
		 */
		TObjectPtr<UAudioComponent> AudioComponent;

		/**
		 * Transient actor owning the audio component on the proxy actor path.
		 * Scene removal clears this pointer at once and destroys the actor, at the commit when the removal runs in a transaction.
		 * Null on every other path, which is what GetAudioComponent reads to tell the two component owners apart.
		 */
		TObjectPtr<ASoundProxyActor> SoundProxy;

		struct FPublishedAudioFragments;

		/** Set at initialization, read by every lifecycle point, setter and parameter write. */
		EPresentation Presentation = EPresentation::None;

		/**
		 * The playback fragment and the shared assets as last published, allocated by the initialization publish and released at scene removal.
		 * Its presence marks that the Mass presentation published its fragments, which the setters and FireTrigger check before editing them.
		 * The parameter values are mirrored here for GetParameters.
		 * The trigger queue has no mirror: FireTrigger appends to the entity's copy.
		 */
		TUniquePtr<FPublishedAudioFragments> PublishedAudioFragments;

		FUpdateConnector UpdateTransformConnector;

		/** Should this component create an audio component at all */
		TPtr<bool> bWantsImplementation;

		TPtr<int64> StartCounter;
		FPredictedBool bPlaying{MakeWeakObjectPtr(this), [this] { OnPlayStop(); }};

		/** Replicated play audience; see PlayAudience in SoundComponent.native.verse. */
		TPtr<TArray<TNonNullPtr<player>>> PlayAudience;

		/**
		 * Whether this machine presents the most recent play; a presentation reads this with bPlaying.
		 * Latched when a play is decided rather than read from the audience at each publish, so a later
		 * play naming somebody else leaves a playback already sounding here running to its end.
		 * Latched by scene entry, by Play and PlayForPlayers on the authority, and by OnRep_StartCounter.
		 * Not replicated: every machine derives it from the same replicated audience.
		 * True by default, so a sound no per-player play ever names presents everywhere, and an
		 * uninitialized component, which has no world to resolve an audience against, needs no reset.
		 */
		bool bPresentsCurrentPlay = true;

		TPtr<bool> PlayingInternal;
		TPtr<int64> StartCountInternal;
		TPtr<double> LastPlayServerTimeInternal;
		/** Whether the sound asset loops, as asset reflection wrote it into the generated class: a dedicated server never loads the asset. */
		TVal<bool> LoopsInternal;
		UE::SceneGraphPlayback::FPredictedPlayback PredictedPlayback{*this};

		// Open client prediction windows for the by-name SetPredicts setters, keyed by UE property name.
		struct FPredictedParam
		{
			FVersePredictsTimer Timer;
			verse::string VerseName;
		};
		TMap<FName, FPredictedParam> ActivePredicts;

		FOnStartCounterChanged StartCounterChangedEvent;
		FOnSoundChanged SoundChangedEvent;
		FOnSoundComponentVariableChanged VariableChangedEvent;
		FOnSoundComponentPlay PlayEvent;
		FOnSoundComponentStop StopEvent;
		FOnSoundComponentDecision DecisionEvent;
	};
} // verse

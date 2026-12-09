// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SoundComponent.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "Audio/MassEngineActiveSoundFragments.h"
#include "AudioDevice.h"
#include "AutoRTFM.h"
#include "Component.gen.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityReplicationUtil.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "PlaybackPresentation.h"
#include "Player/VersePlayer.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphMassWorldSupport.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"
#include "SoundProxyActor.h"
#include "StructUtils/InstancedStruct.h"
#include "TransformEntityComponent.h"
#include "SceneGraph.sound_component.gen.ipp"
#include "VersePredicts.h"
#include "VerseVM/VVMNames.h"

namespace UE::SceneGraphConfig
{
	static bool bMassAudioEnabled = true;

	static FAutoConsoleVariableRef CVarMassAudioEnabled(
		MassAudioEnabledCVarName, bMassAudioEnabled,
		TEXT("Present SceneGraph sounds through Mass audio entities instead of a UAudioComponent. ")
		TEXT("Applies to sounds initialized after the change, in game worlds only."));

#if !UE_BUILD_SHIPPING
	static bool bMassAudioForceProxyActor = false;

	static FAutoConsoleVariableRef CVarMassAudioForceProxyActor(
		TEXT("SceneGraph.Mass.Audio.Debug.ForceProxyActor"), bMassAudioForceProxyActor,
		TEXT("Debug: game-world sounds take the proxy actor presentation editor worlds use, to measure the actor cost against the other two. ")
		TEXT("Applies to sounds initialized after the change."));
#endif // !UE_BUILD_SHIPPING
} // UE::SceneGraphConfig

DEFINE_LOG_CATEGORY_STATIC(LogSoundComponent, Log, All);

namespace verse
{
	SOUND_COMPONENT_IMPL()

	/**
	 * The playback fragment and the const shared assets as last handed to Mass, which is also what the next publish compares against.
	 * Parameters mirrors the values the setters wrote to the entity's parameters fragment, for GetParameters to read.
	 * A write issued while Mass is processing reaches the fragment at the next command flush, so the fragment can lag behind this mirror.
	 * The trigger queue has no mirror: the consumer drains the entity's copy.
	 */
	struct sound_component::FPublishedAudioFragments
	{
		FMassActiveSoundFragment Audio;
		FMassActiveSoundAssetsFragment Assets;
		TArray<FAudioParameter> Parameters;
	};

	sound_component::sound_component() = default;
	sound_component::~sound_component() = default;

	void sound_component::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
	{
		Super::GetLifetimeReplicatedProps(OutLifetimeProps);

		UE::Net::EntityReplicationUtil::MakeLifetimePropertiesPushBased(*this, *StaticClass(), OutLifetimeProps);
	}

	sound_component::EPresentation sound_component::DecidePresentation() const
	{
		// bWantsImplementation clear means an actor bridge already presents this sound, so nothing here presents it a second time.
		if (!bWantsImplementation.Get())
		{
			return EPresentation::None;
		}

		// A level-loaded entity initializes before AddedToScene assigns its world, so fall back to its level.
		// OwningWorld, not the outer: a streamed sublevel is outered to its own package world, which has no net driver.
		const UWorld* World = GetWorld();
		if (!World)
		{
			if (const ULevel* Level = GetTypedOuter<ULevel>())
			{
				World = Level->OwningWorld ? Level->OwningWorld.Get() : Level->GetTypedOuter<UWorld>();
			}
		}

		// With no world there is nothing to read the kind of world from, and the ownerless component is the presentation that assumes the least about one.
		if (!World)
		{
			return EPresentation::AudioComponent;
		}

		// An editor world keeps the actor: USceneComponent::CreateSpriteComponent gives the editor sprite only to a component with an owner,
		// and that sprite is the only thing a sound has to click in a viewport.
		if (!World->IsGameWorld())
		{
			return EPresentation::ProxyActor;
		}

#if !UE_BUILD_SHIPPING
		if (UE::SceneGraphConfig::bMassAudioForceProxyActor)
		{
			return EPresentation::ProxyActor;
		}
#endif // !UE_BUILD_SHIPPING

		// A dedicated server has nothing to hear.
		if (World->GetNetMode() == NM_DedicatedServer)
		{
			return EPresentation::None;
		}

		// The world has to host Mass as well: elsewhere nothing consumes the fragments.
		const bool bPresentsThroughMass = UE::SceneGraphConfig::bMassAudioEnabled
			&& UE::SceneGraphAPI::Mass::IsMassEnabled()
			&& UE::SceneGraphMass::DoesWorldHostMassEntities(this);
		return bPresentsThroughMass ? EPresentation::Mass : EPresentation::AudioComponent;
	}

	void sound_component::OnInitializedInternal()
	{
		Super::OnInitializedInternal();

		// TODO: Do we want to do validation that the sound has spatialization enabled if the transform is added?
		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
		checkf(TransformComponent.IsValid(), TEXT("This sound component is expecting a transform component"));

		Presentation = DecidePresentation();
		if (Presentation == EPresentation::Mass)
		{
			// Published before the entity exists so the fragments, reflected properties included, ride its creation instead of a later archetype move.
			// The entity has no fragments yet, so there is nothing for a comparison to find unchanged.
			PublishedAudioFragments = MakeUnique<FPublishedAudioFragments>();
			FPublishedAudioFragments& Fragments = *PublishedAudioFragments;
			FillAudioFragments(Fragments.Audio, Fragments.Assets);
			UE::SceneGraphAPI::Mass::AddFragmentInstances(GetEntityChecked(), Fragments.Audio, FMassActiveSoundParametersFragment());
			UE::SceneGraphAPI::Mass::AddConstFragmentToShare(GetEntityChecked(), FInstancedStruct::Make(Fragments.Assets));

			// A pre-scene write raises no signal, so filling the staged parameters fragment one property at a time costs no signal.
			for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
			{
				if (const FProperty* Prop = *It)
				{
					UpdatePropertyOnPresentation(*Prop);
				}
			}

			// The trigger epochs that pass replays were fired before this component existed, so only their TriggerEvent broadcasts stand.
			EmptyPendingTriggers();
		}
	}

	void sound_component::OnUninitializingInternal()
	{
		PredictedPlayback.Reset();
		PublishedAudioFragments.Reset();
		Presentation = EPresentation::None;
		TransformComponent.Reset();

		Super::OnUninitializingInternal();
	}

	void sound_component::OnAddedToSceneInternal()
	{
		component::OnAddedToSceneInternal();

		const TNotNull<UWorld*> World = GetWorldChecked();

		PredictedPlayback.OnEnteredScene();
		const bool bPredictedPlayback = PredictedPlayback.IsActive();

		// Joining mid-play reaches no decision callback, and a StartCounter that has not moved since reaches no RepNotify,
		// so the audience of the play already under way is resolved here, ahead of every presentation below.
		bPresentsCurrentPlay = HasLocalPlayerInAudience();

		if (Presentation == EPresentation::Mass)
		{
			// The fragments were published at initialization, and the SceneGraph transform flush writes FTransformFragment,
			// so no update connector is registered: TransformChanged carries the moves instead.
			// Disabling SceneGraph.CreateMassEntity in between leaves the sound with neither fragments nor a UAudioComponent.
			ensureMsgf(UE::SceneGraphAPI::Mass::IsMassEnabled()
				, TEXT("SceneGraph.CreateMassEntity was disabled after sound '%s' chose its Mass presentation")
				, *GetPathName());

			// A trigger fired between initialization and here is dropped, as the component presentations drop one fired before their component.
			EmptyPendingTriggers();

			// The manual OnReps are the same ones the component presentations below run, and for the same reason.
			// Between them they republish everything scene entry can have moved, including the sound asset, which only resolves once the entity has its world.
			if (bPredictedPlayback)
			{
				PublishAudioFragments();
			}
			else
			{
				OnRep_Enabled();
				OnRep_StartCounter();
			}
			return;
		}

		// Consumes the finalized entity transform right after the TransformComputation graph
		FUpdateDependencies Deps;
		Deps.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
		UpdateTransformConnector = UWorldExecutionSubsystem::GetPrePhysicsTransformUpdatedOrGlobal(World).RegisterObject(this, &sound_component::UpdateTransform, Deps);

		// A dedicated server and an actor-bridged sound present nothing at all.
		// A world that is tearing down (i.e. editor shutdown) can neither register a new component nor spawn an actor.
		if (Presentation == EPresentation::None || World->bIsTearingDown)
		{
			return;
		}

		if (Presentation == EPresentation::ProxyActor)
		{
			CreateProxyActor(World);
		}
		else
		{
			CreateOwnerlessAudioComponent(World);
		}

		// push all properties to the audio component
		if (GetAudioComponent())
		{
			for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
			{
				if (const FProperty* Prop = *It)
				{
					UpdatePropertyOnPresentation(*Prop);
				}
			}
		}

		if (World->IsGameWorld() && !bPredictedPlayback)
		{
			// When switching from relevant, to not relevant, to relevant again, OnRep are not called if their values didn't change, unless
			// replicated properties are set to REPNOTIFY_Always. Our replicated properties are defined in verse. So instead we manually call
			// the OnRep to make sure the client state matches the server state.
			OnRep_Enabled();
			OnRep_StartCounter();
		}
	}

	void sound_component::OnBeginSimulationInternal()
	{
		component::OnBeginSimulationInternal();

		if (PredictedPlayback.IsActive())
		{
			if (!UE::Net::EntityReplicationUtil::IsClientWorld(GetWorld()) && PredictedPlayback.IsInDefaultState() && Enabled.Get() && AutoPlay.Get())
			{
				Play();
			}
			return;
		}

		// If the StartCounter is in the default state make sure to set the Enable/Play state accordinly
		// If the StartCounter is not in the default state then the component contains replicated data so we don't want to accidentally Play()
		if (StartCounter.Get() == -1)
		{
			if (Enabled.Get())
			{
				Enable();

				if (AutoPlay.Get())
				{
					Play();
				}
			}
		}
	}

	void sound_component::OnRemovingFromSceneInternal()
	{
		PredictedPlayback.OnLeftScene();

		if (UpdateTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateTransformConnector);
		}

		if (Presentation == EPresentation::Mass)
		{
			// Serves the component-only removal, where the entity stays: stripping the authored fragments dispatches the audio destroy observers, which stop the sound.
			// When the whole entity leaves, entity::RemovingFromScene has already marked its Mass entity pending destroy, so this call is a no-op.
			// DestroyMassEntity then stops the sound.
			if (entity* OwningEntity = GetEntity())
			{
				UE::SceneGraphAPI::Mass::RemoveElements<FMassActiveSoundFragment, FMassActiveSoundParametersFragment, FMassActiveSoundAssetsFragment>(OwningEntity);
			}
			// A setter arriving before the entity leaves the scene must not republish onto the stripped entity.
			PublishedAudioFragments.Reset();
		}

		// The proxy owns its audio component, so destroying the actor is what takes that component with it.
		if (SoundProxy)
		{
			// Removal can run closed inside a Verse transaction, and destroying an actor notifies editor listeners that cannot run there.
			// The destroy then waits for the commit, and runs right away from open code.
			TWeakObjectPtr<ASoundProxyActor> WeakProxy = SoundProxy.Get();
			UE_AUTORTFM_ONCOMMIT(WeakProxy)
			{
				if (ASoundProxyActor* Proxy = WeakProxy.Get())
				{
					Proxy->Destroy();
				}
			};
			SoundProxy = nullptr;
		}

		if (AudioComponent)
		{
			AudioComponent->DestroyComponent();
			AudioComponent = nullptr;
		}

		component::OnRemovingFromSceneInternal();
	}

#if WITH_EDITOR
	void sound_component::SetHiddenInEditor(const bool bHidden)
	{
		// Only the proxy actor path has anything to hide: the other presentations draw nothing in a viewport.
		if (SoundProxy)
		{
			SoundProxy->SetIsTemporarilyHiddenInEditor(bHidden);
		}
	}

	void sound_component::SetRenderAsSelected(const bool bSelected)
	{
		if (SoundProxy)
		{
			SoundProxy->SetRenderSelected(bSelected);
		}
	}

	FTopLevelAssetPath sound_component::GetSoundAssetPath() const
	{
		return FTopLevelAssetPath(InternalMetaSoundAssetPath->GetSoftObjectPath().ToString());
	}
#endif //WITH_EDITOR

	USoundBase* sound_component::GetSound() const
	{
		return InternalMetaSoundAssetPath.Get()->Get<USoundBase>();
	}

	void sound_component::GetParameters(TArray<FAudioParameter>& OutParameters) const
	{
		OutParameters.Reset();

		// The presentation holds the values the sound plays. Under a client prediction window it has the predicted value,
		// while the property can already hold the replicated one.
		if (Presentation == EPresentation::Mass)
		{
			// The component's mirror, not the entity's fragment: a write deferred while Mass is processing has not reached the fragment yet.
			// The properties below stand in while the component holds no mirror.
			if (PublishedAudioFragments)
			{
				OutParameters = PublishedAudioFragments->Parameters;
				return;
			}
		}
		else if (const UAudioComponent* PresentedAudioComponent = GetAudioComponent())
		{
			OutParameters = PresentedAudioComponent->DefaultParameters;
			FAudioParameter::Merge(CopyTemp(PresentedAudioComponent->InstanceParameters), OutParameters);
			return;
		}

		// No presentation: a dedicated server, an actor-bridged sound, a sound not yet in the scene, or Mass before its fragments exist.
		// Nothing presented can differ from the properties there, so they supply the values.
		sound_component* const MutableThis = const_cast<sound_component*>(this);

		for (TFieldIterator<FProperty> It(GetClass()); It; ++It)
		{
			const FProperty* const Prop = *It;
			if (Prop == nullptr)
			{
				continue;
			}

			bool bWasUnmangled = false;
			const FString UnmangledName = Verse::Names::Private::UnmangleCasedName(Prop->GetFName(), &bWasUnmangled);
			if (!bWasUnmangled || UnmangledName.StartsWith(TEXT("___")))
			{
				continue;
			}

			FAudioParameter Parameter;
			if (MutableThis->TryBuildParameterFromProperty(FName(UnmangledName), *Prop, Parameter))
			{
				OutParameters.Add(MoveTemp(Parameter));
			}
		}
	}

	void sound_component::Play()
	{
		if (!Enabled.Get())
		{
			return;
		}

		// An empty audience reaches everybody. FPredictedBool::Set applies a repeated value, so every call that
		// gets this far publishes a start for the audience to be resolved against.
		SetPlayAudience({});

		// Reaching everybody includes this machine, whatever audience the authority last replicated here: on a
		// client the play is a local prediction the authority has not seen, so that audience cannot speak for it.
		// A refused prediction leaves this true while bPlaying is restored to false, which presents nothing, and
		// the next replicated start latches it again in OnRep_StartCounter.
		bPresentsCurrentPlay = true;

		if (PredictedPlayback.IsActive())
		{
			PredictedPlayback.Play();
			return;
		}

		if (bPlaying.Set(true))
		{
			OnPlayStop();
		}
	}

	void sound_component::PlayForPlayers(const TConstArrayView<TNonNullPtr<player>> Players)
	{
		// Shared Verse reaches this on every client each call, by design.
		if (VersePredicts().IsClientObject(this))
		{
			UE_LOGF(LogSoundComponent, Verbose, "PlayForPlayers: '%ls' was called on a client; per-player playback is authority only. Sound will not play.", *GetPathName());
			return;
		}

		if (Players.IsEmpty())
		{
			return;
		}

		if (!Enabled.Get())
		{
			UE_LOGF(LogSoundComponent, Verbose, "PlayForPlayers: '%ls' is disabled. Sound will not play.", *GetPathName());
			return;
		}

		SetPlayAudience(Players);

		// The authority is also a machine that may have to present this play, or stay out of it.
		bPresentsCurrentPlay = HasLocalPlayerInAudience();

		if (PredictedPlayback.IsActive())
		{
			PredictedPlayback.Play();
			return;
		}

		// Set applies a repeated value, so naming a new audience on a sound already playing still publishes a
		// start and every client resolves itself against the audience that came with it.
		// The one write Set refuses is one made while resimulating a frame, which only reaches the Cadence path above.
		if (bPlaying.Set(true))
		{
			OnPlayStop();
		}
	}

	void sound_component::SetPlayAudience(const TConstArrayView<TNonNullPtr<player>> Players)
	{
		// A refused prediction restores bPlaying through FPredictedBool's confirmation timer, but a TPtr write has
		// no such path, and the authority dirties PlayAudience only when its own copy moves, so it never resends a
		// value a client cleared. That client would resolve the next counter-only start against an empty audience.
		if (VersePredicts().IsClientObject(this))
		{
			return;
		}

		const TConstArrayView<TNonNullPtr<player>> CurrentAudience = PlayAudience.Get();

		// Early-return if the new audience is the same as the sound_component's current audience.
		if (CurrentAudience.Num() == Players.Num()
			&& CompareItems(CurrentAudience.GetData(), Players.GetData(), Players.Num()))
		{
			return;
		}

		// Sorted and deduplicated so the same players in another order compare equal below.
		TArray<TNonNullPtr<player>> NewAudience(Players);
		int32 UniqueCount = NewAudience.Num();
		if (UniqueCount > 1)
		{
			Algo::Sort(NewAudience);
			UniqueCount = Algo::Unique(NewAudience);
		}

		// Only the unique prefix is compared, so an audience that differed from the current one by order or repeats alone costs no resize.
		if (CurrentAudience.Num() == UniqueCount
			&& CompareItems(CurrentAudience.GetData(), NewAudience.GetData(), UniqueCount))
		{
			return;
		}

		// SetNumUninitialized: TNonNullPtr has no default constructor, so SetNum will not instantiate.
		// EAllowShrinking::No: the buffer moves into the property below, so reallocating it smaller buys nothing.
		NewAudience.SetNumUninitialized(UniqueCount, EAllowShrinking::No);

		PlayAudience.Set(MoveTemp(NewAudience), this);

		// Dirtied with StartCounter, per the PlayAudience declaration in SoundComponent.native.verse.
		UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &PlayAudience);
	}

	bool sound_component::HasLocalPlayerInAudience() const
	{
		const TConstArrayView<TNonNullPtr<player>> Audience = PlayAudience.Get();
		if (Audience.IsEmpty())
		{
			return true;
		}

		const UWorld* const World = GetWorld();
		const TArray<player*, TInlineAllocator<4>> LocalPlayers = player::GetLocalPlayers(World);
		for (player* const LocalPlayer : LocalPlayers)
		{
			if (Audience.Contains(LocalPlayer))
			{
				return true;
			}
		}

		return false;
	}

	void sound_component::Stop()
	{
		if (PredictedPlayback.IsActive())
		{
			PredictedPlayback.Stop();
			return;
		}

		// Already stopped
		if (!bPlaying)
		{
			return;
		}

		if (bPlaying.Set(false))
		{
			OnPlayStop();
		}
	}

	void sound_component::Enable()
	{
		if (Enabled.Get() == true)
		{
			return;
		}

		Enabled.Set(true, this);
		UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &Enabled);

		OnRep_Enabled();

		if (AutoPlay.Get())
		{
			Play();
		}
	}

	void sound_component::Disable()
	{
		if (Enabled.Get() == false)
		{
			return;
		}

		Enabled.Set(false, this);
		UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &Enabled);
		Stop();

		OnRep_Enabled();
	}

	TOptional<EVerseTrue> sound_component::IsEnabled()
	{
		if (Enabled.Get())
		{
			return TOptional<EVerseTrue>{EVerseTrue::Value};
		}

		return TOptional<EVerseTrue>{};
	}

	void sound_component::FillAudioFragments(FMassActiveSoundFragment& OutAudio, FMassActiveSoundAssetsFragment& OutAssets) const
	{
		// Under a prediction system the playback's decisions say whether the sound is presented, and each start it presents moves the epoch.
		const bool bPredictedPlayback = PredictedPlayback.IsActive();
		bool bDecidedPresented = Enabled.Get() && static_cast<bool>(bPlaying);
		if (bPredictedPlayback)
		{
			bDecidedPresented = PredictedPlayback.IsPresenting();
		}

		// A publish any other value moves - the enabled state, the sound asset, scene entry - reaches here too,
		// so without the second term one of those would start a play this machine is not named in.
		const bool bPresented = bDecidedPresented && bPresentsCurrentPlay;
		OutAudio.PlayState = bPresented ? EMassActiveSoundPlayState::Playing : EMassActiveSoundPlayState::Stopped;

		// The epoch magnitude is the write version of bPlaying, and its sign is the value PlayState above already carries.
		// The version lets a second Play restart a sound the consumer believes is still playing, as OnRep_StartCounter tells two plays apart.
		OutAudio.PlayEpoch = bPredictedPlayback ? PredictedPlayback.GetNumPresentedStarts() : static_cast<uint32>(FMath::Abs(bPlaying.GetEpoch()));

		// The volume, pitch and priority multipliers stay at their UAudioComponent defaults: sound_component authors none of them.
		OutAssets.Sound = GetSound();
	}

	void sound_component::PublishAudioFragments()
	{
		if (!PublishedAudioFragments)
		{
			return;
		}

		FMassActiveSoundFragment Audio;
		FMassActiveSoundAssetsFragment Assets;
		FillAudioFragments(Audio, Assets);

		// Unchanged values stop here, as the light path stops them: only what moved is worth an archetype write and a signal.
		const bool bAudioChanged = !(PublishedAudioFragments->Audio == Audio);
		const bool bAssetsChanged = !(PublishedAudioFragments->Assets == Assets);

		const bool bPlaybackChanged = PublishedAudioFragments->Audio.PlayState != Audio.PlayState || PublishedAudioFragments->Audio.PlayEpoch != Audio.PlayEpoch;
		if (bPlaybackChanged)
		{
			// The triggers still queued were fired before this transition, at the playback it ends or while the sound was stopped.
			// Emptied here, where the order of the calls is known, so the consumer can deliver whatever it finds queued to the sound it starts.
			EmptyPendingTriggers();
		}

		if (bAudioChanged)
		{
			PublishedAudioFragments->Audio = Audio;
			UE::SceneGraphAPI::Mass::AddFragmentInstances(GetEntityChecked(), PublishedAudioFragments->Audio);
		}

		// The asset is a Verse constant: the initialization publish runs before the entity has a world,
		// where it resolves to nothing, and scene entry republishes it resolved.
		if (bAssetsChanged)
		{
			PublishedAudioFragments->Assets = Assets;
			// A const shared fragment is swapped for the interned value of the new set rather than written in place.
			// Silent: no audio observer watches the assets type, and the next start reads the swapped value.
			UE::SceneGraphAPI::Mass::SwapConstFragmentToShare(GetEntityChecked(), FInstancedStruct::Make(PublishedAudioFragments->Assets), nullptr
				, EMassSharedFragmentSwapNotification::Silent);
		}

		// A new asset alone raises nothing: a sound already playing keeps playing the old one, exactly as the UAudioComponent path leaves its component alone.
		// Before scene entry the entity has no Mass state to signal, and its creation consumes the fragments as just published.
		if (bAudioChanged && IsInScene().IsSet())
		{
			UE::SceneGraphAPI::Mass::Signal(GetEntityChecked(), UE::Mass::Signals::ActiveSoundPlaybackChanged);
		}
	}

	void sound_component::EmptyPendingTriggers()
	{
		UE::SceneGraphAPI::Mass::ModifyFragment<FMassActiveSoundParametersFragment>(GetEntityChecked()
			, [](FMassActiveSoundParametersFragment& Parameters) { Parameters.PendingTriggers.Reset(); });
	}

	void sound_component::SignalAudioParametersChanged()
	{
		// Before scene entry the entity has no Mass state to signal, and its creation consumes the fragments as just written.
		if (IsInScene().IsSet())
		{
			UE::SceneGraphAPI::Mass::Signal(GetEntityChecked(), UE::Mass::Signals::ActiveSoundParametersChanged);
		}
	}

	UAudioComponent* sound_component::GetAudioComponent() const
	{
		// The two component-bearing presentations differ only in who owns the component, which is what every caller below is spared by reading it here.
		return SoundProxy ? SoundProxy->GetAudioComponent() : AudioComponent.Get();
	}

	void sound_component::FireTrigger(const FName InTriggerName, const uint64 InNumTimesToTrigger)
	{
		if (Presentation == EPresentation::Mass)
		{
			if (!PublishedAudioFragments)
			{
				return; // failed
			}

			// A refresh that found the trigger epoch unmoved fires nothing, and an empty write is not worth a signal.
			if (InNumTimesToTrigger > 0)
			{
				// The queue is the consumer's to drain, so a firing joins what it has not drained yet.
				UE::SceneGraphAPI::Mass::ModifyFragment<FMassActiveSoundParametersFragment>(GetEntityChecked()
					, [InTriggerName, InNumTimesToTrigger](FMassActiveSoundParametersFragment& Parameters)
					{
						// One queue entry per firing: a trigger is an event, and collapsing repeats would lose firings.
						for (uint64 i = 0; i < InNumTimesToTrigger; ++i)
						{
							Parameters.PendingTriggers.Add(InTriggerName);
						}
					});
				SignalAudioParametersChanged();
			}
		}
		else
		{
			UAudioComponent* PresentedAudioComponent = GetAudioComponent();
			if (!PresentedAudioComponent)
			{
				return; // failed
			}

			for (uint64 i = 0; i < InNumTimesToTrigger; ++i)
			{
				PresentedAudioComponent->SetTriggerParameter(InTriggerName);
			}
		}

		TriggerEvent.Broadcast(InTriggerName, InNumTimesToTrigger);
	}

	template <typename T, typename PropertyType>
	TOptional<T> TryGetValue(const FProperty& Property, TNotNull<UObject*> Container)
	{
		TOptional<T> Result;
		if (const PropertyType* CastedProperty = CastField<const PropertyType>(&Property))
		{
			if (const T* ValPtr = CastedProperty->template ContainerPtrToValuePtr<T>(Container))
			{
				Result = *ValPtr;
			}
		}

		return Result;
	}

	bool sound_component::TryBuildParameterFromProperty(const FName InParameterName, const FProperty& InProperty, FAudioParameter& OutParameter)
	{
		// handle arrays of properties
		if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(&InProperty))
		{
			FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(this));
			const int32 Num = ArrayHelper.Num();

			// property: object
			if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(ArrayProperty->Inner))
			{
				TArray<UObject*> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					// todo: support non-wave asset object types
					if (UObject* ObjPtr = ObjectProperty->GetPropertyValue(ArrayHelper.GetRawPtr(i)))
					{
						if (verse::sound_wave* SoundWave = Cast<verse::sound_wave>(ObjPtr))
						{
							if (USoundBase* SoundBase = SoundWave->Get<USoundBase>())
							{
								Values.Add(SoundBase);
							}
						}
					}
				}
				OutParameter = FAudioParameter(InParameterName, MoveTemp(Values));
				return true;
			}
			// property: float / double
			if (const FDoubleProperty* DoublePropPtr = CastField<FDoubleProperty>(ArrayProperty->Inner))
			{
				TArray<float> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					Values.Add(DoublePropPtr->GetPropertyValue(ArrayHelper.GetRawPtr(i)));
				}
				OutParameter = FAudioParameter(InParameterName, MoveTemp(Values));
				return true;
			}
			// property: int
			if (const FInt64Property* Int64PropPtr = CastField<FInt64Property>(ArrayProperty->Inner))
			{
				TArray<int32> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					Values.Add(Int64PropPtr->GetPropertyValue(ArrayHelper.GetRawPtr(i)));
				}
				OutParameter = FAudioParameter(InParameterName, MoveTemp(Values));
				return true;
			}
			// property: bool
			if (const FBoolProperty* BoolPropPtr = CastField<FBoolProperty>(ArrayProperty->Inner))
			{
				TArray<bool> Values;
				for (int32 i = 0; i < Num; ++i)
				{
					Values.Add(BoolPropPtr->GetPropertyValue(ArrayHelper.GetRawPtr(i)));
				}
				OutParameter = FAudioParameter(InParameterName, MoveTemp(Values));
				return true;
			}

			// the property was an array of a type with no parameter form
			return false;
		}

		// non-array properties:
		// property: object
		if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(&InProperty))
		{
			// todo: support other object types here
			if (ObjectProperty->PropertyClass == verse::sound_wave::StaticClass())
			{
				if (verse::sound_wave* SoundProp = Cast<verse::sound_wave>(ObjectProperty->GetObjectPropertyValue_InContainer(this)))
				{
					if (USoundBase* SoundBasePtr = (*SoundProp).Get<USoundBase>())
					{
						OutParameter = FAudioParameter(InParameterName, SoundBasePtr);
						return true;
					}
				}
			}
			return false;
		}
		// property: float / double
		if (const TOptional<double> DoubleVal = TryGetValue<double, FDoubleProperty>(InProperty, this))
		{
			OutParameter = FAudioParameter(InParameterName, static_cast<float>(DoubleVal.GetValue()));
			return true;
		}
		// property: int
		if (const TOptional<int64> Int64Val = TryGetValue<int64, FInt64Property>(InProperty, this))
		{
			OutParameter = FAudioParameter(InParameterName, static_cast<int32>(Int64Val.GetValue()));
			return true;
		}
		// property: bool
		if (const TOptional<bool> BoolVal = TryGetValue<bool, FBoolProperty>(InProperty, this))
		{
			OutParameter = FAudioParameter(InParameterName, BoolVal.GetValue());
			return true;
		}

		return false;
	}

	void sound_component::ApplyParameterToPresentation(FAudioParameter&& InParameter)
	{
		if (Presentation == EPresentation::Mass)
		{
			if (!PublishedAudioFragments)
			{
				return; // failed
			}

			// Merged rather than appended: the fragment holds the latest value per parameter name, so a sound restarting after a stop starts with the current values.
			// The mirror takes the value now, while the fragment write below can wait for a command flush.
			FAudioParameter::Merge({ InParameter }, PublishedAudioFragments->Parameters);

			// Edited in place so the write leaves the queued triggers next to it alone.
			UE::SceneGraphAPI::Mass::ModifyFragment<FMassActiveSoundParametersFragment>(GetEntityChecked()
				, [Parameter = MoveTemp(InParameter)](FMassActiveSoundParametersFragment& Parameters)
				{
					FAudioParameter::Merge({ Parameter }, Parameters.Parameters);
				});
			SignalAudioParametersChanged();
		}
		else if (UAudioComponent* PresentedAudioComponent = GetAudioComponent())
		{
			// The same call the per-type UAudioComponent setters end in, each wrapping one FAudioParameter.
			PresentedAudioComponent->SetParameters({ MoveTemp(InParameter) });
		}
	}

	void sound_component::UpdatePropertyOnPresentation(const FProperty& InProperty)
	{
		bool bWasUnmangled = false;
		FString UnmangledName = Verse::Names::Private::UnmangleCasedName(InProperty.GetFName(), &bWasUnmangled);

		if (!bWasUnmangled)
		{
			return;
		}

		// Handle metasound triggers
		// leading "___" indicates a metasound trigger
		if (UnmangledName.RemoveFromStart("___"))
		{
			if (const TOptional<int64> Int64Val = TryGetValue<int64, FInt64Property>(InProperty, this))
			{
				FTriggerEntry& Trigger = ActiveTriggers.FindOrAdd(UnmangledName, FTriggerEntry(UnmangledName));

				// Both epochs are allowed to overflow; treat them as modulo-2^64 counters.
				const uint64 ServerEpochUnsigned = uint64(Int64Val.GetValue());
				const uint64 LocalEpochUnsigned = uint64(Trigger.LocalEpoch);
				const uint64 TimesToFire = ServerEpochUnsigned - LocalEpochUnsigned;

				// Assuming a sane number of triggers; if TimesToFire is in the upper half of the uint64 range
				// it would mean the local epoch was ahead of the server.
				// This should be impossible (and very expensive if we let it happen).
				// To mitigate, we treat this case as a client-ahead error and ignore the update.
				constexpr uint64 Uint64HalfRange = 0x8000000000000000ULL;
				if (ensure(TimesToFire < Uint64HalfRange))
				{
					FireTrigger(Trigger.CachedFName, TimesToFire);
				}

				Trigger.LocalEpoch = Int64Val.GetValue();
			}

			return;
		}

		FAudioParameter Parameter;
		if (TryBuildParameterFromProperty(FName(UnmangledName), InProperty, Parameter))
		{
			ApplyParameterToPresentation(MoveTemp(Parameter));
		}
	}

	void sound_component::OnPropertyChangedFromVerse(verse::string const& PropertyName)
	{
		metasound* VerseSound = InternalMetaSoundAssetPath.Get();
		check(VerseSound);

		if (const FProperty* PropertyChanged = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName))))
		{
			// Under an open client prediction window: block the replicated echo; the window reconciles on expiry.
			if (ActivePredicts.Contains(PropertyChanged->GetFName()))
			{
				return;
			}

			// todo: check for PropertyChanged->GetPropertyFlags() & CPF_Net?
			MARK_PROPERTY_DIRTY(this, PropertyChanged);
			UpdatePropertyOnPresentation(*PropertyChanged);
			VariableChangedEvent.Broadcast(this, PropertyName);
		}
	}

	void sound_component::OnRep_Enabled()
	{
		if (PredictedPlayback.IsActive())
		{
			PredictedPlayback.MarkDirty();
			return;
		}

		if (Presentation == EPresentation::Mass)
		{
			// The enabled state folds into FMassActiveSoundFragment::PlayState, so the republish is the whole of it.
			PublishAudioFragments();
			return;
		}

		UAudioComponent* PresentedAudioComponent = GetAudioComponent();
		if (!PresentedAudioComponent)
		{
			return; // failed
		}

		if (Enabled.Get() == false)
		{
			PresentedAudioComponent->Deactivate();
		}
		else if (bPlaying && bPresentsCurrentPlay)
		{
			PresentedAudioComponent->Activate();
		}
	}

	void sound_component::SetWantsImplementation(bool bWants)
	{
		bWantsImplementation = bWants;
		UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &bWantsImplementation);
	}

	void sound_component::OnRep_StartCounter()
	{
		if (!IsInScene().IsSet())
		{
			return;
		}

		// Latched here, ahead of either path below, so a start a prediction defers still presents against the
		// audience of its own play; PlayAudience is already applied, per its declaration in SoundComponent.native.verse.
		bPresentsCurrentPlay = HasLocalPlayerInAudience();

		if (PredictedPlayback.IsActive())
		{
			PredictedPlayback.OnStartCounterReplicated();
			return;
		}

		const FPredictedBool::EPredictionState Prediction = bPlaying.OnServerValueChanged(StartCounter.Get());
		if (VersePredicts().IsClientObject(this) && FPredictedBool::IsCorrect(Prediction))
		{
			return;
		}

		OnPlayStop();
	}

	void sound_component::OnPlayStop()
	{
		if (!VersePredicts().IsClientObject(this))
		{
			StartCounter = bPlaying.GetEpoch();
			UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &StartCounter);
		}

		if (bPlaying && !bPresentsCurrentPlay)
		{
			return;
		}

		OnStartCounterChanged().Broadcast(bPlaying.GetEpoch());
		DecisionEvent.Broadcast(bPlaying ? UE::SceneGraphPlayback::EPlaybackDecision::Start : UE::SceneGraphPlayback::EPlaybackDecision::Stop);

		// The Mass path takes both directions the same way: the play state folds into the fragment and the consumer issues the transition.
		// The transform travels with the start, so there is no equivalent of the pre-play sync below.
		if (Presentation == EPresentation::Mass)
		{
			PublishAudioFragments();
			UE::SceneGraphPlayback::OnPlaybackDecision().Broadcast(*this, bPlaying ? UE::SceneGraphPlayback::EPlaybackDecision::Start : UE::SceneGraphPlayback::EPlaybackDecision::Stop);
			(bPlaying ? PlayEvent : StopEvent).Broadcast(this);
			return;
		}

		UAudioComponent* PresentedAudioComponent = GetAudioComponent();
		if (bPlaying)
		{
			if (PresentedAudioComponent)
			{
				// The start is also the one transform push the proxy's playing-only update cannot have made yet.
				SyncAudioComponentTransform();
				PresentedAudioComponent->Play();
			}
			UE::SceneGraphPlayback::OnPlaybackDecision().Broadcast(*this, UE::SceneGraphPlayback::EPlaybackDecision::Start);
			PlayEvent.Broadcast(this);
		}
		else
		{
			if (PresentedAudioComponent)
			{
				PresentedAudioComponent->Stop();
			}
			UE::SceneGraphPlayback::OnPlaybackDecision().Broadcast(*this, UE::SceneGraphPlayback::EPlaybackDecision::Stop);
			StopEvent.Broadcast(this);
		}
	}

	void sound_component::PresentPlayback(const UE::SceneGraphPlayback::EPlaybackDecision Decision)
	{
		using UE::SceneGraphPlayback::EPlaybackDecision;

		if (Decision == EPlaybackDecision::Silent)
		{
			return;
		}
		const bool bStart = Decision == EPlaybackDecision::Start;

		// The same audience rule the legacy path applies in OnPlayStop.
		if (bStart && !bPresentsCurrentPlay)
		{
			return;
		}

		DecisionEvent.Broadcast(Decision);

		if (Presentation == EPresentation::Mass)
		{
			/** The fragment takes the playback's presented state and start count; the Mass audio handle offers a stop and no fade. */
			PublishAudioFragments();
		}
		else if (UAudioComponent* PresentedAudioComponent = GetAudioComponent())
		{
			switch (Decision)
			{
			case EPlaybackDecision::Start:
				/** The start is also the one transform push the proxy's playing-only update cannot have made yet. */
				SyncAudioComponentTransform();
				PresentedAudioComponent->Play();
				break;
			case EPlaybackDecision::Stop:
				PresentedAudioComponent->Stop();
				break;
			case EPlaybackDecision::Fade:
				PresentedAudioComponent->FadeOut(UE::SceneGraphPlayback::FadeOutSeconds, 0.0f);
				break;
			case EPlaybackDecision::Silent:
				break;
			}
		}

		(bStart ? PlayEvent : StopEvent).Broadcast(this);
	}

	void sound_component::OnRep_Sound()
	{
		// The new asset lands in the const shared fragment so the next sound this entity starts uses it.
		if (Presentation == EPresentation::Mass)
		{
			PublishAudioFragments();
		}

		OnSoundChanged().Broadcast(InternalMetaSoundAssetPath.Get());
	}

#if !UE_BUILD_SHIPPING
	void sound_component::DebugSetSoundAsset(const TNotNull<metasound*> InSound)
	{
		// Init rather than Set: the field is a Verse constant, and this is the debug stand-in for the value a generated subclass constructs with.
		InternalMetaSoundAssetPath.Init(static_cast<metasound*>(InSound), this);
		OnRep_Sound();
	}

	void sound_component::DebugSetAutoPlay(const bool bInAutoPlay)
	{
		AutoPlay.Set(bInAutoPlay, this);
		UE::Net::EntityReplicationUtil::MarkPropertyDirty(*this, &AutoPlay);
	}

	void sound_component::DebugSetFloatParameter(const FName InParameterName, const float InValue)
	{
		ApplyParameterToPresentation(FAudioParameter(InParameterName, InValue));
	}

	void sound_component::DebugExecuteTrigger(const FName InTriggerName)
	{
		FireTrigger(InTriggerName, 1);
	}

	// The view is onto the property's own storage, so its data pointer moves only when the audience was rewritten.
	TConstArrayView<TNonNullPtr<player>> sound_component::DebugGetPlayAudience() const
	{
		return PlayAudience.Get();
	}
#endif // !UE_BUILD_SHIPPING

	void sound_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		sound_component* SoundComponent = (sound_component*)InThis;
		check(SoundComponent);

		Collector.AddReferencedObject(SoundComponent->AudioComponent, SoundComponent);
		Collector.AddReferencedObject(SoundComponent->SoundProxy, SoundComponent);
	}

	void sound_component::CreateProxyActor(const TNotNull<UWorld*> World)
	{
		FActorSpawnParameters SpawnParameters;
		// Keeps the proxy out of undo/redo, which the default RF_Transactional would put it in.
		SpawnParameters.ObjectFlags = RF_Transient;
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
#endif // WITH_EDITOR

		SoundProxy = World->SpawnActor<ASoundProxyActor>(SpawnParameters);
		if (!SoundProxy)
		{
			return;
		}

#if WITH_EDITOR
		SoundProxy->SetSelectionEntity(GetEntity());
#endif // WITH_EDITOR

		if (UAudioComponent* ProxyAudioComponent = SoundProxy->CreateAudioComponent(GetSound()))
		{
			ProxyAudioComponent->bAutoManageAttachment = false;
			ProxyAudioComponent->bStopWhenOwnerDestroyed = true;
			SyncAudioComponentTransform();
		}
	}

	void sound_component::CreateOwnerlessAudioComponent(const TNotNull<UWorld*> World)
	{
		// The world form of FCreateComponentParams makes AWorldSettings the owner, pooling every sound entity under one USoundConcurrency owner.
		// Built from the device instead, the component has no owner and lives in the transient package.
		// A USoundConcurrency rule limited to an owner then falls back to its Sound or Group bucket (FConcurrencyHandle::GetMode).
		// Such a rule therefore applies across the audio device rather than per entity.
		FAudioDevice* AudioDevice = World->GetAudioDeviceRaw();
		if (!AudioDevice && GEngine)
		{
			AudioDevice = GEngine->GetMainAudioDeviceRaw();
		}
		if (!AudioDevice)
		{
			return;
		}

		AudioComponent = FAudioDevice::CreateComponent(GetSound(), FAudioDevice::FCreateComponentParams(AudioDevice));
		if (AudioComponent)
		{
			// The device params pin the component to that device.
			// Cleared so UAudioComponent::GetAudioDevice resolves the world's current device, like an actor-owned component.
			AudioComponent->AudioDeviceID = INDEX_NONE;
			AudioComponent->SetFlags(RF_Transient);
			AudioComponent->bAutoManageAttachment = false;
			AudioComponent->RegisterComponentWithWorld(World);
			SyncAudioComponentTransform();
		}
	}

	void sound_component::SyncAudioComponentTransform()
	{
		// Where a sound is heard is presentation, not a read by predicted code.
		// Play() reaches here from client <predicts> code, where the gated getter refuses the read under an origin and tracks the transform otherwise.
		GetAudioComponent()->SetWorldTransform(UE::SceneGraphAPI::GetRenderGlobalFTransform(GetEntityChecked()));
	}

	void sound_component::UpdateTransform(float DeltaTime)
	{
		if (SoundProxy)
		{
			// The proxy follows the entity only while it is audible, since moving an actor is more than moving a component.
			SoundProxy->UpdateTransform(TransformComponent->GetGlobalFTransform());
		}
		else if (AudioComponent)
		{
			// A stopped component follows the entity too, so a later start is already in the right place.
			SyncAudioComponentTransform();
		}
	}

	template <typename FPropertyType>
	void sound_component::SetScalarPredicts(verse::string const& PropertyName, typename FPropertyType::TCppType NewValue)
	{
		const FPropertyType* TypedProperty = CastField<const FPropertyType>(GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName))));
		if (!ensureMsgf(TypedProperty != nullptr, TEXT("SetPredicts: property [%s] on [%s] is missing or not of the expected type; call ignored. Prefer the generated SetPredicts<PropertyName> functions, which catch this at compile time."), *FString(PropertyName), *GetName()))
		{
			return;
		}

		// Only exposed MetaSound inputs, which carry the property-interface RepNotify, may be set by name.
		const FString VerseRepNotify = Verse::Names::UEFuncToVerseName(TypedProperty->GetRepNotifyFunc().ToString());
		const int32 EndOfPath = VerseRepNotify.Find(TEXT(")"));
		const bool bIsExposedParameter = EndOfPath != INDEX_NONE && VerseRepNotify.RightChop(EndOfPath + 1).StartsWith(TEXT("___PropertyInterface_On_"));
		if (!ensureMsgf(bIsExposedParameter, TEXT("SetPredicts: property [%s] on [%s] is not an exposed MetaSound input; only generated parameters can be set by name. Call ignored."), *FString(PropertyName), *GetName()))
		{
			return;
		}

		using TCppType = typename FPropertyType::TCppType;

		const TCppType OldValue = TypedProperty->GetPropertyValue_InContainer(this);

		// Skip unchanged writes; avoids stomping the client prediction.
		if (OldValue == NewValue)
		{
			return;
		}

		TypedProperty->SetPropertyValue_InContainer(this, NewValue);

		// Same as a Verse property write.
		MARK_PROPERTY_DIRTY(this, TypedProperty);
		UpdatePropertyOnPresentation(*TypedProperty);
		VariableChangedEvent.Broadcast(this, PropertyName);

		// Client prediction window: block replicated echoes while open, reconcile the authoritative value once on expiry.
		if (VersePredicts().IsClientObject(this))
		{
			const FName PropertyFName = TypedProperty->GetFName();
			FPredictedParam& Param = ActivePredicts.FindOrAdd(PropertyFName);
			VersePredicts().ClientCancelTimer(Param.Timer);
			Param.VerseName = PropertyName;
			Param.Timer = VersePredicts().ClientStartConfirmationTimer(
				MakeWeakObjectPtr(this),
				[this, PropertyFName]
				{
					ReconcilePredictedParam(PropertyFName);
				});
		}
	}

	void sound_component::ReconcilePredictedParam(FName PropertyName)
	{
		FPredictedParam Param;
		if (!ActivePredicts.RemoveAndCopyValue(PropertyName, Param))
		{
			return;
		}

		// Window closed: push whatever the property now holds (server value if it arrived, else the prediction).
		if (const FProperty* PropertyChanged = GetClass()->FindPropertyByName(PropertyName))
		{
			UpdatePropertyOnPresentation(*PropertyChanged);
			VariableChangedEvent.Broadcast(this, Param.VerseName);
		}
	}

	void sound_component::SetPredicts(verse::string const& PropertyName, double NewValue)
	{
		SetScalarPredicts<FDoubleProperty>(PropertyName, NewValue);
	}

	void sound_component::SetPredicts(verse::string const& PropertyName, int64 NewValue)
	{
		// Reject metasound trigger counters (leading "___"); they are epoch counters, not scalars.
		if (const FProperty* Property = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName))))
		{
			bool bWasUnmangled = false;
			const FString UnmangledName = Verse::Names::Private::UnmangleCasedName(Property->GetFName(), &bWasUnmangled);
			if (bWasUnmangled && UnmangledName.StartsWith(TEXT("___")))
			{
				ensureMsgf(false, TEXT("SetPredicts: property [%s] on [%s] is a metasound trigger; triggers cannot be set this way. Call ignored."), *FString(PropertyName), *GetName());
				return;
			}
		}

		SetScalarPredicts<FInt64Property>(PropertyName, NewValue);
	}

	void sound_component::SetPredicts(verse::string const& PropertyName, bool NewValue)
	{
		SetScalarPredicts<FBoolProperty>(PropertyName, NewValue);
	}

	// Verse extension-function forwarders (SoundComponentParameters.native.verse). float -> double, int -> int64, logic -> bool.
	void SceneGraph::operator_U_2eSetPredicts_U(TNonNullPtr<sound_component> Component, verse::string const& PropertyName, double NewValue)
	{
		Component->SetPredicts(PropertyName, NewValue);
	}

	void SceneGraph::operator_U_2eSetPredicts_U(TNonNullPtr<sound_component> Component, verse::string const& PropertyName, int64 NewValue)
	{
		Component->SetPredicts(PropertyName, NewValue);
	}

	void SceneGraph::operator_U_2eSetPredicts_U(TNonNullPtr<sound_component> Component, verse::string const& PropertyName, bool NewValue)
	{
		Component->SetPredicts(PropertyName, NewValue);
	}
}

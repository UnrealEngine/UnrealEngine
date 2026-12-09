// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlaybackPresentation.h"

#include "Component.h"
#include "Containers/SparseSet.h"
#include "Engine/World.h"
#include "EntityReplicationUtil.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "NiagaraComponent.h"
#include "ParticleSystemEntityComponent.h"
#include "SoundComponent.h"
#include "TimerManager.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"
#include "VersePredictsContext.h"
#include "VersePredictsTypes.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMNames.h"
#include "WorldTickDriver.h"

namespace UE::SceneGraphPlayback
{
	namespace Private
	{
		static const FAnsiString LastPlayTimeField("LastPlayServerTimeInternal");

		static bool bReplayEndedOneShotsAtFirstSight = false;
		static FAutoConsoleVariableRef CVarReplayEndedOneShotsAtFirstSight(
			TEXT("SceneGraph.Predicts.ReplayEndedOneShotsAtFirstSight"),
			bReplayEndedOneShotsAtFirstSight,
			TEXT("If true, predicted playback (Cadence) plays a one-shot particle_system_component or sound_component the server has played again from the start when it enters the scene, however long ago it played, as the path without predicted playback does: ")
			TEXT("only where the component presents (not on a dedicated server), including on clients whose <predicts> circuit breaker tripped."),
			ECVF_Default);

		struct FWorldPlayback
		{
			using FBatch = TSparseSet<FPredictedPlayback*>;

			IPlaybackPrediction* Prediction = nullptr;
			FBatch InScene;
			FBatch Dirty;
			FBatch Spare;
			/** Stack-owned by NotifyFrameSettled; callbacks may remove entries while new work goes to Dirty. */
			FBatch* Settling = nullptr;

			bool IsEmpty() const
			{
				return Prediction == nullptr && InScene.IsEmpty() && Dirty.IsEmpty() && Settling == nullptr;
			}
		};

		static TMap<TObjectKey<const UWorld>, FWorldPlayback>& GetWorlds()
		{
			static TMap<TObjectKey<const UWorld>, FWorldPlayback> Worlds;
			return Worlds;
		}

		static IPlaybackPrediction* FindPrediction(const UWorld* World)
		{
			const FWorldPlayback* WorldPlayback = World ? GetWorlds().Find(TObjectKey<const UWorld>(World)) : nullptr;
			return WorldPlayback ? WorldPlayback->Prediction : nullptr;
		}

		static bool IsClient(const UWorld& World)
		{
			return World.GetNetMode() == NM_Client;
		}

		static bool IsClientBreakerTripped(const UWorld& World)
		{
			return IsClient(World)
				&& verse::FPredictsContextDelegates::IsClientCircuitBreakerTripped.IsBound()
				&& verse::FPredictsContextDelegates::IsClientCircuitBreakerTripped.Execute(&World);
		}

		static constexpr float ConfirmationSeconds = 2.0f;
		static constexpr double DefaultFirstSightOneShotSeconds = 1.0;

		static bool HasServerCounterpart(const UWorld& World, const UObject& Component)
		{
			if (VersePredicts().IsClientObject(&Component))
			{
				return true;
			}
			// Iris can create the component before its first predicts payload arrives.
			UReplicationSystem* System = UE::Net::FReplicationSystemUtil::GetReplicationSystem(&World);
			const UObjectReplicationBridge* Bridge = System ? System->GetReplicationBridgeAs<UObjectReplicationBridge>() : nullptr;
			return Bridge && Bridge->GetReplicatedRefHandle(&Component).IsValid();
		}

		enum class EPlaybackStep : uint8 { Forward, Resimulated, AligningServerState };

		static EPlaybackStep GetPlaybackStep(UWorld& World)
		{
			if (!IsClient(World) || !UE::WorldTickDriver::IsResimulatingFrame(&World))
			{
				return EPlaybackStep::Forward;
			}
			const IPlaybackPrediction* Prediction = FindPrediction(&World);
			return Prediction && Prediction->IsAligningServerState() ? EPlaybackStep::AligningServerState : EPlaybackStep::Resimulated;
		}

		static TOptional<double> GetServerTime(const UWorld& World)
		{
			if (const IPlaybackPrediction* Prediction = FindPrediction(&World))
			{
				const TOptional<double> SimulationTime = Prediction->GetServerSimulationTimeSeconds();
				if (SimulationTime.IsSet())
				{
					return SimulationTime;
				}
				if (IsClient(World) && Prediction->IsRunning())
				{
					return TOptional<double>();
				}
			}
			if (const AGameStateBase* GameState = World.GetGameState())
			{
				return GameState->GetServerWorldTimeSeconds();
			}
			return IsClient(World) ? TOptional<double>() : TOptional<double>(World.GetTimeSeconds());
		}

		/** Matches a class's <predicts> var entry against Name, with or without a Verse module qualifier prefix. */
		static bool IsVarNamed(const FAnsiString& VarName, const FAnsiStringView Name)
		{
			if (!VarName.EndsWith(Name, ESearchCase::CaseSensitive))
			{
				return false;
			}
			const int32 QualifierLength = VarName.Len() - Name.Len();
			if (QualifierLength == 0)
			{
				return true;
			}
			const ANSICHAR Before = VarName[QualifierLength - 1];
			return !FCharAnsi::IsAlnum(Before) && Before != '_';
		}

		struct FComponentFieldLayout
		{
			const FBoolProperty* PlayingProperty = nullptr;
			const FInt64Property* StartCountProperty = nullptr;
			const FDoubleProperty* LastPlayTimeProperty = nullptr;
			FAnsiString PlayingFieldName;
			FAnsiString StartCountFieldName;
		};

		static FComponentFieldLayout BuildFieldLayout(const UClass* BaseClass)
		{
			FComponentFieldLayout Layout;
			const UVerseClass* VerseClass = CastChecked<UVerseClass>(BaseClass);
			const FName LastPlayTimePropertyName = ::Verse::Names::VersePropToUEFName(TEXT("LastPlayServerTimeInternal"));
			Layout.LastPlayTimeProperty = CastField<FDoubleProperty>(VerseClass->FindPropertyByName(LastPlayTimePropertyName));
			for (const TPair<FAnsiString, FPredictsVarInfo>& Var : VerseClass->PredictsVars)
			{
				if (Layout.PlayingProperty == nullptr && IsVarNamed(Var.Key, ANSITEXTVIEW("PlayingInternal")))
				{
					Layout.PlayingProperty = CastField<FBoolProperty>(VerseClass->FindPropertyByName(Var.Value.PropertyName));
					Layout.PlayingFieldName = Var.Key;
				}
				else if (Layout.StartCountProperty == nullptr && IsVarNamed(Var.Key, ANSITEXTVIEW("StartCountInternal")))
				{
					Layout.StartCountProperty = CastField<FInt64Property>(VerseClass->FindPropertyByName(Var.Value.PropertyName));
					Layout.StartCountFieldName = Var.Key;
				}
			}
			check(Layout.PlayingProperty != nullptr && Layout.StartCountProperty != nullptr && Layout.LastPlayTimeProperty != nullptr);
			return Layout;
		}

		static const FComponentFieldLayout& GetFieldLayout(const bool bIsParticle)
		{
			if (bIsParticle)
			{
				static const FComponentFieldLayout ParticleLayout = BuildFieldLayout(verse::particle_system_component::StaticClass());
				return ParticleLayout;
			}
			static const FComponentFieldLayout SoundLayout = BuildFieldLayout(verse::sound_component::StaticClass());
			return SoundLayout;
		}

		static void OnPredictsFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame)
		{
			if (verse::sound_component* Sound = Cast<verse::sound_component>(&Object))
			{
				Sound->GetPredictedPlayback().OnFieldsReceived(WorldContext, Fields, ServerFrame);
			}
			else if (verse::particle_system_component* ParticleSystem = Cast<verse::particle_system_component>(&Object))
			{
				ParticleSystem->GetPredictedPlayback().OnFieldsReceived(WorldContext, Fields, ServerFrame);
			}
		}

		static void OnClientBreakerChanged(const UWorld* World)
		{
			if (World == nullptr)
			{
				return;
			}
			FWorldPlayback* WorldPlayback = GetWorlds().Find(TObjectKey<const UWorld>(World));
			if (WorldPlayback == nullptr)
			{
				return;
			}
			for (FPredictedPlayback* Playback : WorldPlayback->InScene)
			{
				Playback->MarkDirty();
			}
		}

	}

	void RegisterPlaybackFields()
	{
		static bool bInitialized = false;
		if (!bInitialized)
		{
			bInitialized = true;
			const FName PropertyName = ::Verse::Names::VersePropToUEFName(TEXT("LastPlayServerTimeInternal"));
			for (UClass* Class : {verse::sound_component::StaticClass(), verse::particle_system_component::StaticClass()})
			{
				VersePredicts().RegisterNativeReplicatedField(Class, Private::LastPlayTimeField, PropertyName, IVersePredictsModule::ENativeFieldReplication::IncludeInFullState);
			}
			IVersePredictsModule::ClientOnFieldsReceived.AddStatic(&Private::OnPredictsFieldsReceived);
			verse::FPredictsContextDelegates::OnClientCircuitBreakerChanged.AddStatic(&Private::OnClientBreakerChanged);
		}
	}

	FOnPlaybackDecision& OnPlaybackDecision()
	{
		static FOnPlaybackDecision Delegate;
		return Delegate;
	}

	void SetPrediction(const UWorld& World, IPlaybackPrediction* Prediction)
	{
		const TObjectKey<const UWorld> Key(&World);
		Private::FWorldPlayback& WorldPlayback = Private::GetWorlds().FindOrAdd(Key);
		WorldPlayback.Prediction = Prediction;
		if (WorldPlayback.IsEmpty())
		{
			Private::GetWorlds().Remove(Key);
		}
	}

	void NotifyFrameSettled(const UWorld& World)
	{
		const TObjectKey<const UWorld> Key(&World);
		Private::FWorldPlayback* WorldPlayback = Private::GetWorlds().Find(Key);
		if (WorldPlayback == nullptr || WorldPlayback->Dirty.IsEmpty() || WorldPlayback->Settling != nullptr)
		{
			return;
		}

		Private::FWorldPlayback::FBatch Batch = MoveTemp(WorldPlayback->Dirty);
		WorldPlayback->Dirty = MoveTemp(WorldPlayback->Spare);
		WorldPlayback->Settling = &Batch;

		// Removing a later playback leaves its sparse slot empty. Re-entry queues it for the next pass.
		for (int32 Index = 0, End = Batch.GetMaxIndex(); Index < End; ++Index)
		{
			const FSetElementId Id = FSetElementId::FromInteger(Index);
			if (Batch.IsValidId(Id))
			{
				Batch[Id]->Settle();
			}
		}

		// The active batch keeps the entry alive, but a callback may have moved it by adding another world.
		Private::FWorldPlayback& Finished = Private::GetWorlds().FindChecked(Key);
		Finished.Settling = nullptr;
		Batch.Reset();
		Finished.Spare = MoveTemp(Batch);
		if (Finished.IsEmpty())
		{
			Private::GetWorlds().Remove(Key);
		}
	}

	void MarkPlaybackDirtyIfCue(UObject& Object)
	{
		if (verse::sound_component* Sound = Cast<verse::sound_component>(&Object))
		{
			Sound->GetPredictedPlayback().MarkDirty();
		}
		else if (verse::particle_system_component* ParticleSystem = Cast<verse::particle_system_component>(&Object))
		{
			ParticleSystem->GetPredictedPlayback().MarkDirty();
		}
	}

	bool IsCue(const UObject& Object)
	{
		return Object.IsA<verse::sound_component>() || Object.IsA<verse::particle_system_component>();
	}

	FPredictedPlayback::FPredictedPlayback(verse::sound_component& InSound)
		: Component(&InSound)
		, bIsParticle(false)
	{
	}

	FPredictedPlayback::FPredictedPlayback(verse::particle_system_component& InParticle)
		: Component(&InParticle)
		, bIsParticle(true)
	{
	}

	FPredictedPlayback::~FPredictedPlayback()
	{
		bInScene = false;
		CancelPendingWork();
	}

	void FPredictedPlayback::Reset()
	{
		OnLeftScene();
		LastServerState = {};
	}

	UWorld* FPredictedPlayback::GetWorld() const
	{
		const verse::component* Live = Component.Get();
		return Live ? Live->GetWorld() : nullptr;
	}

	bool FPredictedPlayback::IsOwnerEnabled() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->Enabled.Get()
			: static_cast<const verse::sound_component*>(Live)->Enabled.Get();
	}

	bool FPredictedPlayback::IsOwnerLoop() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->LoopsInternal.Get()
			: static_cast<const verse::sound_component*>(Live)->LoopsInternal.Get();
	}

	bool FPredictedPlayback::PresentsAsLoop() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->IsPlaybackLooping()
			: static_cast<const verse::sound_component*>(Live)->LoopsInternal.Get();
	}

	bool FPredictedPlayback::ReplaysAsWithoutPrediction() const
	{
		if (!Private::bReplayEndedOneShotsAtFirstSight)
		{
			return false;
		}
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->Implementation.IsValid()
			: static_cast<const verse::sound_component*>(Live)->Presentation != verse::sound_component::EPresentation::None;
	}

	double FPredictedPlayback::GetLastPlayServerTime() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->LastPlayServerTimeInternal.Get()
			: static_cast<const verse::sound_component*>(Live)->LastPlayServerTimeInternal.Get();
	}

	void FPredictedPlayback::SetLastPlayServerTime(const double ServerTime)
	{
		verse::component* Live = Component.Get();
		if (bIsParticle)
		{
			verse::particle_system_component* Particle = static_cast<verse::particle_system_component*>(Live);
			Particle->LastPlayServerTimeInternal.Set(ServerTime, Particle);
		}
		else
		{
			verse::sound_component* Sound = static_cast<verse::sound_component*>(Live);
			Sound->LastPlayServerTimeInternal.Set(ServerTime, Sound);
		}
	}

	void FPredictedPlayback::PresentDecision(const EPlaybackDecision Decision)
	{
		verse::component* Live = Component.Get();
		if (bIsParticle)
		{
			static_cast<verse::particle_system_component*>(Live)->PresentPlayback(Decision);
		}
		else
		{
			static_cast<verse::sound_component*>(Live)->PresentPlayback(Decision);
		}
	}

	bool FPredictedPlayback::IsActive() const
	{
		if (!Component.IsValid())
		{
			return false;
		}
		const IPlaybackPrediction* Prediction = Private::FindPrediction(GetWorld());
		return Prediction != nullptr && Prediction->IsServerRunning();
	}

	bool FPredictedPlayback::ReadPlaying() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->PlayingInternal.Get()
			: static_cast<const verse::sound_component*>(Live)->PlayingInternal.Get();
	}

	int64 FPredictedPlayback::ReadStartCount() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->StartCountInternal.Get()
			: static_cast<const verse::sound_component*>(Live)->StartCountInternal.Get();
	}

	bool FPredictedPlayback::IsInDefaultState() const
	{
		return !ReadPlaying() && ReadStartCount() == 0 && GetLastPlayServerTime() < 0.0;
	}

	double FPredictedPlayback::Patience(const UWorld& World)
	{
		/** Longer than the jitter resims put into the real state: two frames, and no less than 50 ms. */
		return FMath::Max(2.0 * static_cast<double>(World.GetDeltaSeconds()), 0.05);
	}

	void FPredictedPlayback::ResetRecord()
	{
		CancelPendingWork();
		bServerRooted = false;
		bKnownReplicatedOnClient = false;
		bUsingStartCounterFallback = false;
		FallbackStartCounter = -1;
		bPresentedPlaying = false;
		bPresentedEnabled = true;
		PresentedStartCount = 0;
		LastHeardTime = -UE_BIG_NUMBER;
		DifferenceSince.Reset();
		LastPredictedCallFrame.Reset();
		bStartOutstanding = false;
		bAwaitingFirstValues = false;
		SceneEntryClientTime = -1.0;
		SceneEntryServerTime.Reset();
	}

	bool FPredictedPlayback::HasServerCounterpart(const UWorld& World)
	{
		if (bKnownReplicatedOnClient)
		{
			return true;
		}
		if (Private::HasServerCounterpart(World, *Component.Get()))
		{
			bKnownReplicatedOnClient = true;
			return true;
		}
		return false;
	}

	void FPredictedPlayback::MarkDirty()
	{
		const UWorld* World = GetWorld();
		if (!bInScene || World == nullptr)
		{
			return;
		}
		ListedWorld = TObjectKey<const UWorld>(World);
		Private::GetWorlds().FindOrAdd(ListedWorld).Dirty.Add(this);
	}

	void FPredictedPlayback::OnFieldsReceived(const UObject* WorldContext, const TConstArrayView<FPredictsReceivedField> Fields, const uint64 ServerFrame)
	{
		if (!Component.IsValid())
		{
			return;
		}

		const Private::FComponentFieldLayout& Layout = Private::GetFieldLayout(bIsParticle);

		const void* Playing = nullptr;
		const void* Count = nullptr;
		const void* Time = nullptr;
		for (const FPredictsReceivedField& Field : Fields)
		{
			if (Field.Property == Layout.PlayingProperty)
			{
				Playing = Field.Value;
			}
			else if (Field.Property == Layout.StartCountProperty)
			{
				Count = Field.Value;
			}
			else if (Field.Property == Layout.LastPlayTimeProperty)
			{
				Time = Field.Value;
			}
		}
		if (Playing == nullptr && Count == nullptr)
		{
			return;
		}
		if (Playing != nullptr)
		{
			LastServerState.bPlaying = Layout.PlayingProperty->GetPropertyValue(Playing);
		}
		if (Count != nullptr)
		{
			LastServerState.StartCount = Layout.StartCountProperty->GetPropertyValue(Count);
		}
		UWorld* ComponentWorld = GetWorld();
		if (!bInScene || bAwaitingFirstValues)
		{
			// A stop needs no timestamp. A start is dated only by the timestamp staged with that start.
			FirstServerPlayback.Reset();
			if (Playing != nullptr && Count != nullptr && (!LastServerState.bPlaying || Time != nullptr))
			{
				const double LastPlayTime = Time ? Layout.LastPlayTimeProperty->GetPropertyValue(Time) : -1.0;
				// The connection has a world before the component enters the scene, and its frame can arrive before the server's config.
				const UWorld* ClientWorld = WorldContext ? WorldContext->GetWorld() : ComponentWorld;
				FirstServerPlayback = FFirstPlaybackTime{LastPlayTime, ServerFrame, ClientWorld ? ClientWorld->GetTimeSeconds() : -1.0};
			}
		}
		bKnownReplicatedOnClient = true;
		if (UWorld* World = ComponentWorld)
		{
			if (bUsingStartCounterFallback)
			{
				bUsingStartCounterFallback = false;
				// Re-arm resyncs the Predicts state from the server; align the presented count on an already-sounding cue so only newer plays fire.
				if (bStartOutstanding && LastServerState.bPlaying && !bAwaitingFirstValues)
				{
					bPresentedPlaying = IsOwnerEnabled();
					PresentedStartCount = LastServerState.StartCount;
				}
				StorePlaybackState(LastServerState);
			}

			// A payload stamped before this client's latest predicted call was already in flight when the call ran; keep the call's deadline.
			bool bPredatesLocalPrediction = false;
			if (ServerFrame != 0 && LastPredictedCallFrame.IsSet())
			{
				uint64 LocalFrame = 0;
				const IPlaybackPrediction* Prediction = Private::FindPrediction(World);
				if (Prediction != nullptr && Prediction->IsRunning() && Prediction->MapServerFrameToLocal(ServerFrame, LocalFrame))
				{
					bPredatesLocalPrediction = LocalFrame <= LastPredictedCallFrame.GetValue();
				}
			}
			if (!bPredatesLocalPrediction)
			{
				if (ConfirmationTimer.IsValid())
				{
					World->GetTimerManager().ClearTimer(ConfirmationTimer);
					ConfirmationTimer.Invalidate();
				}
				bPredictionExpired = false;
			}
			MarkDirty();
		}
	}

	void FPredictedPlayback::OnStartCounterReplicated()
	{
		const int64 NewCounter = ReadStartCounter();
		if (!bUsingStartCounterFallback)
		{
			if (const UWorld* World = GetWorld(); World != nullptr && Private::IsClientBreakerTripped(*World))
			{
				if (NewCounter != FallbackStartCounter)
				{
					MarkDirty();
				}
			}
			else
			{
				FallbackStartCounter = NewCounter;
			}
			return;
		}
		if (NewCounter == FallbackStartCounter)
		{
			return;
		}
		FallbackStartCounter = NewCounter;
		if (UWorld* World = GetWorld(); World != nullptr && bInScene)
		{
			ReconcileStartCounterFallback(*World, true);
		}
	}

	void FPredictedPlayback::OnEnteredScene()
	{
		ResetRecord();
		bInScene = true;

		UWorld* World = GetWorld();
		if (World == nullptr)
		{
			return;
		}

		ListedWorld = TObjectKey<const UWorld>(World);
		Private::GetWorlds().FindOrAdd(ListedWorld).InScene.Add(this);
		FallbackStartCounter = ReadStartCounter();

		/** What is presented first follows the real state as it stands at entry. A client waits for the server to send it; any other machine holds it already. */
		bAwaitingFirstValues = true;
		SceneEntryClientTime = World->GetTimeSeconds();
		SceneEntryServerTime = Private::GetServerTime(*World);
		if (Private::IsClient(*World))
		{
			if (FirstServerPlayback.IsSet())
			{
				bKnownReplicatedOnClient = true;
				MarkDirty();
			}
			else if (Private::IsClientBreakerTripped(*World))
			{
				MarkDirty();
			}
		}
		else if (IsActive())
		{
			MarkDirty();
		}
	}

	void FPredictedPlayback::OnLeftScene()
	{
		bInScene = false;
		ResetRecord();
		/** What the vars hold goes stale out of the scene: the next entry waits for values again. */
		FirstServerPlayback.Reset();
	}

	void FPredictedPlayback::WriteRealState(UWorld& World, const bool bPlaying, const int64 StartCount)
	{
		if (bPlaying == ReadPlaying() && StartCount == ReadStartCount())
		{
			return;
		}

		StorePlaybackState({bPlaying, StartCount});

		if (!Private::IsClient(World))
		{
			const Private::FComponentFieldLayout& Layout = Private::GetFieldLayout(bIsParticle);
			verse::component* Live = Component.Get();
			IVersePredictsModule& Predicts = VersePredicts();
			if (!bServerRooted)
			{
				// Adding the root registers the object before the dirty marks and keeps it reachable for later clients.
				Predicts.ServerAddExtraRoot(&World, Live);
				bServerRooted = true;
			}
			Predicts.ServerMarkObjectFieldDirty(&World, Live, Layout.PlayingFieldName);
			Predicts.ServerMarkObjectFieldDirty(&World, Live, Layout.StartCountFieldName);
			if (bPlaying)
			{
				Predicts.ServerMarkObjectFieldDirty(&World, Live, Private::LastPlayTimeField);
			}
		}
	}

	void FPredictedPlayback::StorePlaybackState(const FPlaybackState& State)
	{
		verse::component* Live = Component.Get();
		if (bIsParticle)
		{
			verse::particle_system_component* Particle = static_cast<verse::particle_system_component*>(Live);
			Particle->PlayingInternal.Set(State.bPlaying, Particle);
			Particle->StartCountInternal.Set(State.StartCount, Particle);
		}
		else
		{
			verse::sound_component* Sound = static_cast<verse::sound_component*>(Live);
			Sound->PlayingInternal.Set(State.bPlaying, Sound);
			Sound->StartCountInternal.Set(State.StartCount, Sound);
		}
	}

	int64 FPredictedPlayback::ReadStartCounter() const
	{
		const verse::component* Live = Component.Get();
		return bIsParticle
			? static_cast<const verse::particle_system_component*>(Live)->StartCounter.Get()
			: static_cast<const verse::sound_component*>(Live)->StartCounter.Get();
	}

	void FPredictedPlayback::AdvanceServerStartCounter(const bool bPlaying)
	{
		verse::component* Live = Component.Get();
		const int64 Magnitude = FMath::Abs(ReadStartCounter()) + 1;
		const int64 NextEpoch = bPlaying ? Magnitude : -Magnitude;
		if (bIsParticle)
		{
			verse::particle_system_component* Particle = static_cast<verse::particle_system_component*>(Live);
			Particle->StartCounter.Set(NextEpoch, Particle);
			UE::Net::EntityReplicationUtil::MarkPropertyDirty(*Particle, &Particle->StartCounter);
		}
		else
		{
			verse::sound_component* Sound = static_cast<verse::sound_component*>(Live);
			Sound->StartCounter.Set(NextEpoch, Sound);
			UE::Net::EntityReplicationUtil::MarkPropertyDirty(*Sound, &Sound->StartCounter);
		}
	}

	void FPredictedPlayback::Play()
	{
		UWorld* World = GetWorld();
		if (World == nullptr)
		{
			return;
		}

		const Private::EPlaybackStep Step = Private::GetPlaybackStep(*World);
		if (Step == Private::EPlaybackStep::AligningServerState)
		{
			return;
		}

		/** A one-shot counts every play. A loop counts a play only while it is on, which restarts it: turning it on is the level alone. */
		if (!Private::IsClient(*World))
		{
			SetLastPlayServerTime(Private::GetServerTime(*World).GetValue());
			AdvanceServerStartCounter(true);
		}
		const bool bCounts = !IsOwnerLoop() || ReadPlaying();
		WriteRealState(*World, true, ReadStartCount() + (bCounts ? 1 : 0));

		if (Step == Private::EPlaybackStep::Forward)
		{
			DecideForwardPlay(*World);
			return;
		}

		/** The play last presented, run again at its own instant: what was presented takes the number the play has now. */
		if (FMath::Abs(World->GetTimeSeconds() - LastHeardTime) <= Patience(*World))
		{
			PresentedStartCount = ReadStartCount();
		}
		MarkDirty();
	}

	void FPredictedPlayback::Stop()
	{
		UWorld* World = GetWorld();
		if (World == nullptr)
		{
			return;
		}

		const Private::EPlaybackStep Step = Private::GetPlaybackStep(*World);
		if (Step == Private::EPlaybackStep::AligningServerState)
		{
			return;
		}

		const bool bWasPlaying = ReadPlaying();
		if (!Private::IsClient(*World) && bWasPlaying)
		{
			AdvanceServerStartCounter(false);
		}
		WriteRealState(*World, false, ReadStartCount());

		if (Step == Private::EPlaybackStep::Forward)
		{
			if (bWasPlaying || bStartOutstanding)
			{
				DecideForwardStop(*World);
			}
			return;
		}

		if (bWasPlaying)
		{
			MarkDirty();
		}
	}

	void FPredictedPlayback::Emit(const EPlaybackDecision Decision)
	{
		check(IsInGameThread());
		verse::component* Live = Component.Get();
		if (Live == nullptr)
		{
			return;
		}
		if (Decision == EPlaybackDecision::Start)
		{
			++NumPresentedStarts;
		}

		OnPlaybackDecision().Broadcast(*Live, Decision);
		if (Component.IsValid())
		{
			PresentDecision(Decision);
		}
	}

	void FPredictedPlayback::CancelPendingWork()
	{
		if (ConfirmationTimer.IsValid())
		{
			if (const UWorld* World = ListedWorld.ResolveObjectPtr())
			{
				World->GetTimerManager().ClearTimer(ConfirmationTimer);
			}
			ConfirmationTimer.Invalidate();
		}
		bPredictionExpired = false;
		if (Private::FWorldPlayback* WorldPlayback = Private::GetWorlds().Find(ListedWorld))
		{
			if (!bInScene)
			{
				WorldPlayback->InScene.Remove(this);
			}
			WorldPlayback->Dirty.Remove(this);
			if (WorldPlayback->Settling != nullptr)
			{
				WorldPlayback->Settling->Remove(this);
			}
			if (WorldPlayback->IsEmpty())
			{
				Private::GetWorlds().Remove(ListedWorld);
			}
		}
		if (!bInScene)
		{
			ListedWorld = {};
		}
	}

	void FPredictedPlayback::EmitStart(UWorld& World)
	{
		bStartOutstanding = true;
		LastHeardTime = World.GetTimeSeconds();
		Emit(EPlaybackDecision::Start);
	}

	void FPredictedPlayback::EndIfStarted(EPlaybackDecision Decision)
	{
		if (bStartOutstanding)
		{
			bStartOutstanding = false;
			Emit(Decision);
		}
	}

	void FPredictedPlayback::NoteForwardCall(const UWorld& World)
	{
		if (Private::IsClient(World))
		{
			const IPlaybackPrediction* Prediction = Private::FindPrediction(&World);
			if (Prediction != nullptr && Prediction->IsRunning())
			{
				LastPredictedCallFrame = Prediction->GetFrame();
			}
			if (bInScene && HasServerCounterpart(World))
			{
				bPredictionExpired = false;
				ListedWorld = TObjectKey<const UWorld>(&World);
				World.GetTimerManager().SetTimer(ConfirmationTimer, FTimerDelegate::CreateWeakLambda(&World, [this]()
				{
					ConfirmationTimer.Invalidate();
					bPredictionExpired = true;
					MarkDirty();
				}), Private::ConfirmationSeconds, false);
			}
		}
		bAwaitingFirstValues = false;
		FirstServerPlayback.Reset();
		DifferenceSince.Reset();
	}

	bool FPredictedPlayback::ResolveLocalPrediction(const UWorld& World)
	{
		if (!bPredictionExpired)
		{
			return false;
		}

		const FPlaybackState Current{ReadPlaying(), ReadStartCount()};
		if (Current == LastServerState)
		{
			return false;
		}

		StorePlaybackState(LastServerState);
		if (IPlaybackPrediction* Prediction = Private::FindPrediction(&World); Prediction != nullptr && Prediction->IsRunning())
		{
			Prediction->ReviseCapturedPlaybackState(*Component.Get(), LastPredictedCallFrame.Get(0));
		}
		return true;
	}

	void FPredictedPlayback::DecideForwardPlay(UWorld& World)
	{
		NoteForwardCall(World);
		bPresentedPlaying = true;

		/** The last play, predicted again after a correction took its number back: it was presented already. */
		const int64 StartCount = ReadStartCount();
		if (StartCount <= PresentedStartCount && bStartOutstanding && World.GetTimeSeconds() - LastHeardTime <= Patience(World))
		{
			PresentedStartCount = StartCount;
			Emit(EPlaybackDecision::Silent);
			return;
		}

		PresentedStartCount = StartCount;
		EmitStart(World);
	}

	void FPredictedPlayback::DecideForwardStop(UWorld& World)
	{
		NoteForwardCall(World);
		bPresentedPlaying = false;
		EndIfStarted(EPlaybackDecision::Stop);
	}

	TOptional<bool> FPredictedPlayback::ShouldStartAtFirstSight(const UWorld& World, const FFirstPlaybackTime& Time) const
	{
		if (PresentsAsLoop())
		{
			return true;
		}
		if (Time.LastPlayTime < 0.0)
		{
			return false;
		}
		if (ReplaysAsWithoutPrediction())
		{
			return true;
		}

		const double Duration = bIsParticle
			? static_cast<verse::particle_system_component*>(Component.Get())->EstimateOneShotDuration()
			: Private::DefaultFirstSightOneShotSeconds;

		if (Time.ServerFrame != 0 && Time.ClientReceiptTime >= 0.0)
		{
			if (const IPlaybackPrediction* Prediction = Private::FindPrediction(&World))
			{
				if (const TOptional<double> PacketTime = Prediction->DecodeServerFrameTimeSeconds(Time.ServerFrame))
				{
					const double ClientPlayTime = Time.ClientReceiptTime - (PacketTime.GetValue() - Time.LastPlayTime);
					return ClientPlayTime >= SceneEntryClientTime || World.GetTimeSeconds() - ClientPlayTime < Duration;
				}
				if (!Prediction->IsServerRunning())
				{
					return {};
				}
			}
		}

		const TOptional<double> ServerTime = Private::GetServerTime(World);
		if (!ServerTime.IsSet())
		{
			return {};
		}
		return (SceneEntryServerTime.IsSet() && Time.LastPlayTime >= SceneEntryServerTime.GetValue()) || ServerTime.GetValue() - Time.LastPlayTime < Duration;
	}

	void FPredictedPlayback::DecideFirstSight(UWorld& World, FPlaybackState State, const FFirstPlaybackTime& Time)
	{
		bool bStart = false;
		if (State.bPlaying)
		{
			if (!IsOwnerEnabled())
			{
				return;
			}
			const TOptional<bool> Start = ShouldStartAtFirstSight(World, Time);
			if (!Start.IsSet())
			{
				MarkDirty();
				return;
			}
			bStart = Start.GetValue();
		}

		bAwaitingFirstValues = false;
		bPresentedPlaying = State.bPlaying;
		PresentedStartCount = State.StartCount;
		FirstServerPlayback.Reset();
		DifferenceSince.Reset();
		if (bStart)
		{
			EmitStart(World);
		}
	}

	void FPredictedPlayback::ReconcileStartCounterFallback(UWorld& World, const bool bNewStartCounterEpoch)
	{
		const bool bEnabled = IsOwnerEnabled();
		const bool bServerPlaying = FallbackStartCounter > 0;
		const bool bShouldPlay = bEnabled && bServerPlaying;

		if (bNewStartCounterEpoch)
		{
			if (ConfirmationTimer.IsValid())
			{
				World.GetTimerManager().ClearTimer(ConfirmationTimer);
				ConfirmationTimer.Invalidate();
			}
			bPredictionExpired = false;
			DifferenceSince.Reset();
			bAwaitingFirstValues = false;
			FirstServerPlayback.Reset();
			bPresentedPlaying = bShouldPlay;
			if (bShouldPlay)
			{
				EmitStart(World);
			}
			else
			{
				EndIfStarted(EPlaybackDecision::Stop);
			}
			return;
		}

		// Initial transition to fallback or an Enabled change while cut off: start active loops, keep already-sounding cues, and end unconfirmed or stopped ones.
		const bool bLoop = PresentsAsLoop();
		const bool bHadUnconfirmedStart = ConfirmationTimer.IsValid() || bPredictionExpired || ReadPlaying() != LastServerState.bPlaying || ReadStartCount() != LastServerState.StartCount;
		if (ConfirmationTimer.IsValid())
		{
			World.GetTimerManager().ClearTimer(ConfirmationTimer);
			ConfirmationTimer.Invalidate();
		}
		bPredictionExpired = false;
		DifferenceSince.Reset();

		if (bAwaitingFirstValues)
		{
			bAwaitingFirstValues = false;
			FirstServerPlayback.Reset();
			bPresentedPlaying = bShouldPlay;
			if (bShouldPlay && (bLoop || ReplaysAsWithoutPrediction()))
			{
				EmitStart(World);
			}
			return;
		}

		bPresentedPlaying = bShouldPlay;
		if (!bShouldPlay)
		{
			EndIfStarted(!bLoop && bHadUnconfirmedStart ? EPlaybackDecision::Fade : EPlaybackDecision::Stop);
		}
		else if (bLoop && !bStartOutstanding)
		{
			EmitStart(World);
		}
		else if (!bLoop && !bServerPlaying && bStartOutstanding)
		{
			EndIfStarted(EPlaybackDecision::Stop);
		}
	}

	void FPredictedPlayback::Settle()
	{
		UWorld* World = GetWorld();
		if (World == nullptr || !bInScene)
		{
			return;
		}

		const bool bClient = Private::IsClient(*World);
		const bool bEnabled = IsOwnerEnabled();
		const bool bJustDisabled = bPresentedEnabled && !bEnabled;
		bPresentedEnabled = bEnabled;
		if (bJustDisabled && bIsParticle)
		{
			static_cast<verse::particle_system_component*>(Component.Get())->PresentDisabled();
			// A presenter's completion callback may remove the component from the scene.
			if (!bInScene || GetWorld() != World)
			{
				return;
			}
		}
		if (bClient && Private::IsClientBreakerTripped(*World))
		{
			const int64 CurrentCounter = ReadStartCounter();
			const bool bNewEpoch = CurrentCounter != FallbackStartCounter;
			bUsingStartCounterFallback = true;
			FallbackStartCounter = CurrentCounter;
			ReconcileStartCounterFallback(*World, bNewEpoch);
			return;
		}
		if (bAwaitingFirstValues)
		{
			if (!bClient)
			{
				DecideFirstSight(*World, {ReadPlaying(), ReadStartCount()}, {GetLastPlayServerTime()});
			}
			else if (FirstServerPlayback.IsSet())
			{
				DecideFirstSight(*World, LastServerState, FirstServerPlayback.GetValue());
			}
			return;
		}
		const bool bRestoredServerState = bClient && ResolveLocalPrediction(*World);
		const bool bPlaying = ReadPlaying();

		// A start still playing but not yet enabled has not been heard or discarded. A stop consumes it without playing.
		const int64 StartCount = !bEnabled && bPlaying ? FMath::Min(PresentedStartCount, ReadStartCount()) : ReadStartCount();
		const bool bShouldPlay = bEnabled && bPlaying;
		if (bShouldPlay == bPresentedPlaying && StartCount == PresentedStartCount)
		{
			DifferenceSince.Reset();
			return;
		}

		const bool bLoop = PresentsAsLoop();
		const double Now = World->GetTimeSeconds();

		/** A start the player has not heard is presented at once. */
		if (bShouldPlay && StartCount > PresentedStartCount)
		{
			bPresentedPlaying = true;
			PresentedStartCount = StartCount;
			DifferenceSince.Reset();
			EmitStart(*World);
			return;
		}

		/**
		 * Any other difference waits out the patience while this client's own calls are within the history: until they leave it, a resim can still
		 * move the real state for a frame or two. A difference that is the server's alone does not jitter and is presented at once.
		 */
		const IPlaybackPrediction* Prediction = Private::FindPrediction(World);
		const bool bPatienceApplies = bClient && !bRestoredServerState && Prediction != nullptr && Prediction->IsRunning() && LastPredictedCallFrame.IsSet() && LastPredictedCallFrame.GetValue() >= Prediction->GetOldestHistoryFrame();
		if (bPatienceApplies)
		{
			if (!DifferenceSince.IsSet())
			{
				DifferenceSince = Now;
			}
			if (Now - DifferenceSince.GetValue() < Patience(*World))
			{
				MarkDirty();
				return;
			}
		}

		const bool bHeardMoreThanPlayed = !bLoop && StartCount < PresentedStartCount;
		bPresentedPlaying = bShouldPlay;
		PresentedStartCount = StartCount;
		DifferenceSince.Reset();

		if (bHeardMoreThanPlayed || !bShouldPlay)
		{
			EndIfStarted(bHeardMoreThanPlayed ? EPlaybackDecision::Fade : EPlaybackDecision::Stop);
		}
		else if (bLoop && !bStartOutstanding)
		{
			/** A one-shot that should be playing and is not stays silent: starting it now would repeat its opening. */
			EmitStart(*World);
		}
	}
}

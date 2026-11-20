// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::ReportsSpec
{
	/** A tracked source with one byte of opaque state, standing in for state a source caches beyond its transform (Verse <predicts> vars). */
	class FOpaqueSource : public ICadenceStateSource
	{
	public:
		explicit FOpaqueSource(AActor* InActor)
			: Actor(InActor)
		{
		}

		uint8 Value = 3;

		virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
		{
			if (!Actor.IsValid())
			{
				return false;
			}
			OutState.X = Actor->GetActorLocation();
			OutState.R = Actor->GetActorQuat();
			return true;
		}
		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			return Actor.IsValid() && Actor->SetActorLocationAndRotation(State.X, State.R);
		}
		virtual bool IsValid_GameThread() const override
		{
			return Actor.IsValid();
		}
		virtual void SaveOpaqueState_GameThread(TArray<uint8>& OutBytes) const override
		{
			OutBytes = { Value };
		}
		virtual void LoadOpaqueState_GameThread(TConstArrayView<uint8> Bytes) override
		{
			Value = Bytes.Num() > 0 ? Bytes[0] : 0;
		}

	private:
		TWeakObjectPtr<AActor> Actor;
	};

	/** A tracked source that holds a scale besides its actor's pose and is judged on it, as an entity transform is. */
	class FScaleSource : public ICadenceStateSource
	{
	public:
		explicit FScaleSource(AActor* InActor)
			: Actor(InActor)
		{
		}

		FVector Scale = FVector::OneVector;
		/** What the source declares; a spec narrows it to make the scale a field nobody may judge. */
		ECadenceStateFields ComparedFields = ECadenceStateFields::TransformOnly | ECadenceStateFields::Scale;
		/** False for a scale the source writes into its state and never takes back. */
		bool bRestoresScale = true;

		virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
		{
			if (!Actor.IsValid())
			{
				return false;
			}
			OutState.X = Actor->GetActorLocation();
			OutState.R = Actor->GetActorQuat();
			OutState.S = Scale;
			return true;
		}
		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			if (bRestoresScale)
			{
				Scale = State.S;
			}
			return Actor.IsValid() && Actor->SetActorLocationAndRotation(State.X, State.R);
		}
		virtual bool IsValid_GameThread() const override
		{
			return Actor.IsValid();
		}
		virtual ECadenceStateFields GetComparedFields() const override
		{
			return ComparedFields;
		}

	private:
		TWeakObjectPtr<AActor> Actor;
	};

	/** A tracked source that draws at its actor's pose and counts the render offsets it is handed, as an entity's mesh does. */
	class FDrawnSource : public ICadenceStateSource
	{
	public:
		explicit FDrawnSource(AActor* InActor)
			: Actor(InActor)
		{
		}

		/** The offsets handed over, the clears left out. */
		int32 NumOffsets = 0;
		/** The longest of them, in cm. */
		double LongestOffsetCm = 0.0;

		virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
		{
			if (!Actor.IsValid())
			{
				return false;
			}
			OutState.X = Actor->GetActorLocation();
			OutState.R = Actor->GetActorQuat();
			return true;
		}
		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			return Actor.IsValid() && Actor->SetActorLocationAndRotation(State.X, State.R);
		}
		virtual bool IsValid_GameThread() const override
		{
			return Actor.IsValid();
		}
		virtual bool GetVisualTransform_GameThread(FTransform& OutWorld) const override
		{
			if (!Actor.IsValid())
			{
				return false;
			}
			OutWorld = Actor->GetActorTransform();
			return true;
		}
		virtual void SetVisualOffset_GameThread(const FVector* Translation, const FQuat* Rotation) override
		{
			if (Translation != nullptr && Rotation != nullptr)
			{
				++NumOffsets;
				LongestOffsetCm = FMath::Max(LongestOffsetCm, Translation->Size());
			}
		}

	private:
		TWeakObjectPtr<AActor> Actor;
	};

	/**
	 * A drawn source whose pose is relative to something it follows, as an entity's transform is to its parent.
	 * A rewind can leave it following something else.
	 */
	class FFollowingSource : public FDrawnSource
	{
	public:
		FFollowingSource(AActor* InActor, const UObject* InFollowed)
			: FDrawnSource(InActor)
			, Followed(InFollowed)
		{
		}

		/** What the next rewind leaves the source following, once a spec sets it. */
		TWeakObjectPtr<const UObject> FollowedAfterRewind;
		/** The times the source was told its offset is gone. */
		int32 NumClears = 0;

		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			if (const UObject* Next = FollowedAfterRewind.Get())
			{
				Followed = Next;
				FollowedAfterRewind.Reset();
			}
			return FDrawnSource::RestoreState_GameThread(State);
		}
		virtual bool GetVisualLocalTransform_GameThread(FTransform& OutLocal, const UObject*& OutFollowed) const override
		{
			OutFollowed = Followed.Get();
			return GetVisualTransform_GameThread(OutLocal);
		}
		virtual void SetVisualOffset_GameThread(const FVector* Translation, const FQuat* Rotation) override
		{
			NumClears += (Translation == nullptr || Rotation == nullptr) ? 1 : 0;
			FDrawnSource::SetVisualOffset_GameThread(Translation, Rotation);
		}

	private:
		TWeakObjectPtr<const UObject> Followed;
	};

	static AActor* SpawnTrackableActor(UWorld& World, const FVector& Location)
	{
		AActor* Actor = World.SpawnActor<AActor>();
		if (Actor == nullptr)
		{
			return nullptr;
		}
		USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Actor->SetActorLocation(Location);
		return Actor;
	}
}

/** cadence.Debug.Reports: what a client reports when it compares server state with its prediction, and when it resimulates. */
BEGIN_DEFINE_CADENCE_SPEC(FCadenceReportsSpec, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.Tests.Reports", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TArray<FCadenceCorrectionReport> Corrections;
	TArray<FCadenceResimReport> Resims;
	FDelegateHandle CorrectionHandle;
	FDelegateHandle ResimHandle;
	UCadenceStateCacheSubsystem* StateCache = nullptr;

	/** The default worlds with cadence.Debug.Reports on, Cadence engaged on both sides and the report listeners attached; false (with an error) if any of that fails. */
	virtual bool SetUpWorlds() override;

	/** A recent client frame whose slot has a server stamp, and the server frame that maps onto it; false if none. */
	bool FindStampedFrame(int32 FramesBack, uint64& OutLocalFrame, int32& OutServerFrame) const;
END_DEFINE_CADENCE_SPEC(FCadenceReportsSpec)

bool FCadenceReportsSpec::SetUpWorlds()
{
	Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
	if (!UE::Cadence::Tests::FWorldsSpecBase::SetUpWorlds())
	{
		return false;
	}
	const bool bEngaged = Fixture.TickUntilEngaged(300);
	StateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
	if (!bEngaged || StateCache == nullptr)
	{
		AddError(TEXT("Cadence didn't engage on the client within 300 ticks"));
		return false;
	}
	CorrectionHandle = UE::Cadence::Reports::OnCorrection().AddLambda([this](const FCadenceCorrectionReport& Report) { Corrections.Add(Report); });
	ResimHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report) { Resims.Add(Report); });
	return true;
}

bool FCadenceReportsSpec::FindStampedFrame(int32 FramesBack, uint64& OutLocalFrame, int32& OutServerFrame) const
{
	const UWorld* ClientWorld = Fixture.ClientContext.World;
	const uint64 Current = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
	// Fixed Tick maps server to local frames through the tick offset, which GetCadenceServerFrameNumber applies; no slot carries a stamp.
	if (CadenceMode == UE::Cadence::Tests::ECadenceMode::FixedTick)
	{
		const uint64 CurrentServer = UCadenceSubsystem::GetCadenceServerFrameNumber(ClientWorld);
		if (CurrentServer <= static_cast<uint64>(FramesBack))
		{
			return false;
		}
		const int32 ServerFrame = static_cast<int32>(CurrentServer - static_cast<uint64>(FramesBack));
		uint64 Mapped = 0;
		if (!StateCache->MapServerFrameToLocal(ServerFrame, Mapped))
		{
			return false;
		}
		OutLocalFrame = Mapped;
		OutServerFrame = ServerFrame;
		return true;
	}
	const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
	for (int32 Back = FramesBack; Back < FramesBack + 8 && static_cast<uint64>(Back) < Current; ++Back)
	{
		const uint64 Frame = Current - Back;
		const FCadenceFrameMeta* Meta = StateCache->FindFrameMeta(Frame);
		if (Meta == nullptr || Meta->ServerStamp == INDEX_NONE || StepSeconds <= 0.0)
		{
			continue;
		}
		const int32 ServerFrame = static_cast<int32>(UCadenceSubsystem::EncodeStamp(Meta->ServerStamp, Meta->CarrySeconds / StepSeconds));
		uint64 Mapped = 0;
		if (StateCache->MapServerFrameToLocal(ServerFrame, Mapped))
		{
			OutLocalFrame = Mapped;
			OutServerFrame = ServerFrame;
			return true;
		}
	}
	return false;
}

void FCadenceReportsSpec::Define()
{
	using namespace UE::Cadence::Tests::Private::ReportsSpec;

	AfterEach([this]()
	{
		UE::Cadence::Reports::OnCorrection().Remove(CorrectionHandle);
		UE::Cadence::Reports::OnResim().Remove(ResimHandle);
		Corrections.Reset();
		Resims.Reset();
		StateCache = nullptr;
		Fixture.TearDown();
	});

	DefineForEachCadenceMode([this]()
	{
		It("reports a client's position and rotation error against the server's state, and the resim it queued", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const FVector Location(100.0, 0.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*ClientWorld, Location);
			if (Actor == nullptr || StateCache->RegisterActorSource(Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}
			Fixture.Tick(10);

			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			const FQuat ServerRotation(FVector::UpVector, UE_DOUBLE_HALF_PI);
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), ServerRotation, nullptr, nullptr, nullptr, nullptr);

			if (Corrections.Num() != 1)
			{
				AddError(FString::Printf(TEXT("Expected one correction report, got %d"), Corrections.Num()));
				return;
			}
			const FCadenceCorrectionReport& Correction = Corrections[0];
			TestTrue(TEXT("The client world"), Correction.World == ClientWorld);
			TestTrue(TEXT("The tracked actor"), Correction.Object == Actor);
			TestEqual(TEXT("The local frame the server frame maps to"), Correction.LocalFrame, LocalFrame);
			TestEqual(TEXT("The server frame"), Correction.ServerFrame, ServerFrame);
			TestEqual(TEXT("200 cm of position error"), Correction.PosErrCm, 200.0, 0.01);
			TestEqual(TEXT("90 degrees of rotation error"), Correction.RotErrDeg, 90.0, 0.01);
			TestFalse(TEXT("Not opaque state"), Correction.bOpaque);
			TestTrue(TEXT("Above the state cache's thresholds"), Correction.bAboveThreshold);

			Fixture.Tick(3);
			const FCadenceResimReport* Resim = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (Resim == nullptr)
			{
				AddError(TEXT("No resim report from the client"));
				return;
			}
			TestEqual(TEXT("The resim rewinds to the corrected frame"), Resim->RewindFrame, LocalFrame);
			TestTrue(TEXT("The head is at or past the rewind frame"), Resim->HeadFrame + 1 >= Resim->RewindFrame);
			TestEqual(TEXT("Replays every recorded frame from the rewind frame to the head"), static_cast<uint64>(Resim->ReplayedFrames), Resim->HeadFrame + 1 - Resim->RewindFrame);
			TestTrue(TEXT("At least the corrected actor is a target"), Resim->NumTargets >= 1);
			TestTrue(TEXT("Measured some CPU time, under a second"), Resim->CpuSeconds > 0.0 && Resim->CpuSeconds < 1.0);
			AddInfo(FString::Printf(TEXT("Resim over %d frame(s) took %.9f s"), Resim->ReplayedFrames, Resim->CpuSeconds));
		});

		It("reports a state within the thresholds as not above them", [this]()
		{
			const FVector Location(0.0, 100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			if (Actor == nullptr || StateCache->RegisterActorSource(Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(0.001, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			if (Corrections.Num() != 1)
			{
				AddError(FString::Printf(TEXT("Expected one correction report, got %d"), Corrections.Num()));
				return;
			}
			TestEqual(TEXT("A thousandth of a centimetre"), Corrections[0].PosErrCm, 0.001, 0.0001);
			TestFalse(TEXT("Not above the thresholds"), Corrections[0].bAboveThreshold);
		});

		It("scale divergence is replayed", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const FVector Location(200.0, 0.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*ClientWorld, Location);
			const TSharedRef<FScaleSource> Source = MakeShared<FScaleSource>(Actor);
			if (Actor == nullptr || StateCache->RegisterSource(Source, Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track a scaled source on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			// The pose the client predicted and another scale: the variable frame may not skip the resim on the pose alone.
			const FVector ServerScale(2.0, 2.0, 2.0);
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location, FQuat::Identity, &ServerScale, nullptr, nullptr, nullptr);
			if (Corrections.Num() != 1)
			{
				AddError(FString::Printf(TEXT("Expected one correction report, got %d"), Corrections.Num()));
				return;
			}
			TestEqual(TEXT("No position error"), Corrections[0].PosErrCm, 0.0, 0.01);
			TestEqual(TEXT("A scale error of one, the server's 2 against the predicted 1"), Corrections[0].ScaleErr, 1.0, 0.001);
			TestTrue(TEXT("Above the thresholds, by the scale alone"), Corrections[0].bAboveThreshold);

			Fixture.Tick(3);
			const FCadenceResimReport* Resim = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (Resim == nullptr)
			{
				AddError(TEXT("No resim report from the client"));
				return;
			}
			TestFalse(TEXT("The resim replayed, not skipped on the matching pose"), Resim->bSkipped);
			TestTrue(FString::Printf(TEXT("The source took the server's scale %s, got %s"), *ServerScale.ToString(), *Source->Scale.ToString()), Source->Scale.Equals(ServerScale, 0.001));
		});

		It("state push carries the scale", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const FVector Location(300.0, 0.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*ClientWorld, Location);
			const TSharedRef<FScaleSource> Source = MakeShared<FScaleSource>(Actor);
			if (Actor == nullptr || StateCache->RegisterSource(Source, Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track a scaled source on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			// What ClientReceiveCadenceState hands over: the pose the client predicted and another scale.
			const FVector ServerScale(3.0, 3.0, 3.0);
			StateCache->ReceiveOwnerState(Actor, Location, FQuat::Identity, ServerScale, ServerFrame);
			if (Corrections.Num() != 1)
			{
				AddError(FString::Printf(TEXT("Expected one correction report, got %d"), Corrections.Num()));
				return;
			}
			TestEqual(TEXT("A scale error of two, the pushed 3 against the predicted 1"), Corrections[0].ScaleErr, 2.0, 0.001);
			TestTrue(TEXT("Above the thresholds, by the pushed scale"), Corrections[0].bAboveThreshold);

			Fixture.Tick(3);
			const FCadenceResimReport* Resim = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (Resim == nullptr)
			{
				AddError(TEXT("No resim report from the client"));
				return;
			}
			TestFalse(TEXT("The resim replayed, not skipped on the matching pose"), Resim->bSkipped);
			TestTrue(FString::Printf(TEXT("The source took the pushed scale %s, got %s"), *ServerScale.ToString(), *Source->Scale.ToString()), Source->Scale.Equals(ServerScale, 0.001));
		});

		It("reports whether opaque state matched", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			AActor* Actor = SpawnTrackableActor(*ClientWorld, FVector(0.0, 0.0, 50.0));
			if (Actor == nullptr || StateCache->RegisterSource(MakeShared<FOpaqueSource>(Actor), Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an opaque source on the client"));
				return;
			}
			Fixture.Tick(10);
			const uint64 Current = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
			TArray<uint8> Cached;
			if (Current < 3 || !StateCache->ReadOpaqueState(Actor, Current - 2, Cached) || !StateCache->ReadOpaqueState(Actor, Current - 3, Cached))
			{
				AddError(TEXT("No cached opaque state"));
				return;
			}

			const uint8 Matching[] = { 3 };
			const uint8 Different[] = { 7 };
			StateCache->TryConsumeAuthoritativeOpaqueState(Actor, Current - 2, Matching);
			StateCache->TryConsumeAuthoritativeOpaqueState(Actor, Current - 3, Different);
			if (Corrections.Num() != 2)
			{
				AddError(FString::Printf(TEXT("Expected two correction reports, got %d"), Corrections.Num()));
				return;
			}
			TestTrue(TEXT("Matching: the client world and the actor"), Corrections[0].World == ClientWorld && Corrections[0].Object == Actor);
			TestEqual(TEXT("Matching: the local frame"), Corrections[0].LocalFrame, Current - 2);
			TestTrue(TEXT("Matching: opaque"), Corrections[0].bOpaque);
			TestTrue(TEXT("Matching: matched"), Corrections[0].bOpaqueMatched);
			TestFalse(TEXT("Matching: not above the thresholds"), Corrections[0].bAboveThreshold);
			TestTrue(TEXT("Different: opaque"), Corrections[1].bOpaque);
			TestFalse(TEXT("Different: not matched"), Corrections[1].bOpaqueMatched);
			TestTrue(TEXT("Different: above the thresholds"), Corrections[1].bAboveThreshold);
		});

		It("reports a correction once the server's state is stored, so a listener may untrack the source", [this]()
		{
			const FVector Location(-100.0, 0.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			const int32 SourceId = Actor ? StateCache->RegisterActorSource(Actor) : INDEX_NONE;
			if (SourceId == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			bool bStoredWhenReported = false;
			const FDelegateHandle Handle = UE::Cadence::Reports::OnCorrection().AddLambda([this, SourceId, &bStoredWhenReported](const FCadenceCorrectionReport& Report)
			{
				TArray<UObject*> Authoritative;
				StateCache->GetAuthoritativeObjectsAtFrame(Report.LocalFrame, Authoritative);
				bStoredWhenReported = Authoritative.Contains(Report.Object);
				StateCache->UnregisterSource(SourceId);
			});
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			UE::Cadence::Reports::OnCorrection().Remove(Handle);
			TestTrue(TEXT("The server's state was in the slot when the correction was reported"), bStoredWhenReported);
			TestFalse(TEXT("The listener untracked the source"), StateCache->IsTracked(Actor));
			Fixture.Tick(3);
		});

		It("reports an opaque correction once the server's state is stored, so a listener may untrack the source", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			AActor* Actor = SpawnTrackableActor(*ClientWorld, FVector(0.0, -100.0, 50.0));
			const int32 SourceId = Actor ? StateCache->RegisterSource(MakeShared<FOpaqueSource>(Actor), Actor) : INDEX_NONE;
			if (SourceId == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an opaque source on the client"));
				return;
			}
			Fixture.Tick(10);
			const uint64 Frame = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) - 2;
			TArray<uint8> Cached;
			if (!StateCache->ReadOpaqueState(Actor, Frame, Cached))
			{
				AddError(TEXT("No cached opaque state"));
				return;
			}
			TArray<uint8> StoredWhenReported;
			const FDelegateHandle Handle = UE::Cadence::Reports::OnCorrection().AddLambda([this, SourceId, &StoredWhenReported](const FCadenceCorrectionReport& Report)
			{
				StateCache->ReadOpaqueState(Report.Object, Report.LocalFrame, StoredWhenReported);
				StateCache->UnregisterSource(SourceId);
			});
			const uint8 Different[] = { 7 };
			StateCache->TryConsumeAuthoritativeOpaqueState(Actor, Frame, Different);
			UE::Cadence::Reports::OnCorrection().Remove(Handle);
			TestTrue(TEXT("The server's opaque state was in the slot when the correction was reported"), StoredWhenReported.Num() == 1 && StoredWhenReported[0] == 7);
			TestFalse(TEXT("The listener untracked the source"), StateCache->IsTracked(Actor));
			Fixture.Tick(3);
		});

		It("a declined owner push leaves no received frame", [this]()
		{
			/**
			 * Untracked, so the cache declines every state:
			 * the stock path applies what TryConsumeAuthoritativeState declines, the owner-state push drops it.
			 */
			const FVector Location(100.0, -100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			if (Actor == nullptr)
			{
				AddError(TEXT("Couldn't spawn an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->ReceiveOwnerState(Actor, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, FVector::OneVector, ServerFrame);
			TestFalse(TEXT("A payload copy with an older stamp than a dropped owner push reaches the stock path"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame - 1, Location + FVector(100.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestEqual(TEXT("Nothing dropped"), Corrections.Num(), 0);

			TestFalse(TEXT("A stock state at the frame reaches the stock path"), StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
			TestTrue(TEXT("A payload copy with an older stamp than an applied state is claimed"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame - 1, Location + FVector(100.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			if (Corrections.Num() != 1)
			{
				AddError(FString::Printf(TEXT("Expected one correction report, got %d"), Corrections.Num()));
				return;
			}
			TestTrue(TEXT("Dropped as older than the frame the object holds"), Corrections[0].Dropped == ECadenceDroppedArrival::Older);
			TestEqual(TEXT("The dropped frame"), Corrections[0].ServerFrame, ServerFrame - 1);
			TestTrue(TEXT("The actor"), Corrections[0].Object == Actor);

			/**
			 * Tracked, registered this frame: the ring has no slot for the stamped frame,
			 * so the push is declined at the no-cached-prediction return,
			 * which its caller drops, and leaves no mark either.
			 */
			AActor* Tracked = SpawnTrackableActor(*Fixture.ClientContext.World, Location + FVector(0.0, 300.0, 0.0));
			if (Tracked == nullptr || StateCache->RegisterActorSource(Tracked) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track a second actor on the client"));
				return;
			}
			FCadenceSourceState Cached;
			if (!TestFalse(TEXT("No slot for the stamped frame yet"), StateCache->ReadCapturedState(Tracked, LocalFrame, Cached)))
			{
				return;
			}
			Corrections.Reset();
			TestFalse(TEXT("The owner push with no slot to land in is not claimed"), StateCache->ReceiveOwnerState(Tracked, Location + FVector(200.0, 300.0, 0.0), FQuat::Identity, FVector::OneVector, ServerFrame));
			TestFalse(TEXT("A payload copy with an older stamp than a dropped owner push reaches the stock path, tracked"),
				StateCache->TryConsumeAuthoritativeState(Tracked, ServerFrame - 1, Location + FVector(100.0, 300.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestEqual(TEXT("Nothing dropped, tracked"), Corrections.Num(), 0);
		});

		It("a correction dropped with its source keeps its frame", [this]()
		{
			/**
			 * A divergent landing counts its frame and queues the resim that would apply it,
			 * and unregistering the source drops that resim.
			 * The object keeps its local state until the server writes it again,
			 * and the frame goes on ordering later payload copies.
			 */
			const FVector Location(100.0, -100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			const int32 SourceId = Actor != nullptr ? StateCache->RegisterActorSource(Actor) : INDEX_NONE;
			if (SourceId == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			if (!TestTrue(TEXT("The divergent state lands"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr)))
			{
				return;
			}
			StateCache->UnregisterSource(SourceId);
			TestFalse(TEXT("The source is gone"), StateCache->IsTracked(Actor));
			Corrections.Reset();
			TestTrue(TEXT("A payload copy older than the landed frame is still refused"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame - 1, Location + FVector(100.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestTrue(TEXT("The refusal is reported as older, under the copy's frame"),
				Corrections.Num() == 1 && Corrections[0].Dropped == ECadenceDroppedArrival::Older && Corrections[0].ServerFrame == ServerFrame - 1);
			TestFalse(TEXT("A copy newer than the landed frame reaches the stock path"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame + 1, Location + FVector(300.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
		});

		It("captures of an added object", [this]()
		{
			/**
			 * A predicted write that created its object announces it as an add, frames ahead of the registration.
			 * Until the add the object read as the default state, so the captures up to the add frame hold that.
			 * The captures after the add were taken with no source to read: they hold what the object holds at registration.
			 * An object a plain write announced was there before, at a state nobody recorded.
			 */
			const FVector Location(100.0, 200.0, 50.0);
			AActor* Added = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			AActor* Written = SpawnTrackableActor(*Fixture.ClientContext.World, Location + FVector(0.0, 300.0, 0.0));
			if (Added == nullptr || Written == nullptr)
			{
				AddError(TEXT("Couldn't spawn two actors on the client"));
				return;
			}
			Fixture.Tick(10);
			const uint64 AddFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
			const uint64 CaptureBeforeAdd = StateCache->FreshFrameAtOrBefore(AddFrame);
			if (CaptureBeforeAdd == TNumericLimits<uint64>::Max())
			{
				AddError(TEXT("No capture at or before the add frame"));
				return;
			}
			StateCache->TrackPredictedState(Added, IReplicatedMovementHandler::EPredictedAccess::Add);
			StateCache->TrackPredictedState(Written, IReplicatedMovementHandler::EPredictedAccess::Write);
			/** Frames between the add and the registration, as when the add ran inside a replay or early in a frame of several steps. */
			Fixture.Tick(3);
			/** The newest capture, the frame after the head: the state the next frame starts from. */
			const uint64 NewestCapture = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
			if (!TestTrue(TEXT("Captures lie between the add and the newest one"), AddFrame + 1 < NewestCapture))
			{
				return;
			}
			if (StateCache->RegisterActorSource(Added) == INDEX_NONE || StateCache->RegisterActorSource(Written) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track the two actors on the client"));
				return;
			}

			FCadenceSourceState Captured;
			if (TestTrue(TEXT("The added actor holds a slot at the capture before its add"), StateCache->ReadCapturedState(Added, CaptureBeforeAdd, Captured)))
			{
				TestTrue(FString::Printf(TEXT("That slot holds the default state, not the actor's place; got %s"), *Captured.Summary.X.ToString()),
					Captured.Summary.X.IsNearlyZero() && Captured.Summary.R.Equals(FQuat::Identity) && Captured.Summary.S.Equals(FVector::OneVector) && Captured.Opaque.IsEmpty());
			}
			if (TestTrue(TEXT("The added actor holds a slot at the first capture after its add"), StateCache->ReadCapturedState(Added, AddFrame + 1, Captured)))
			{
				TestTrue(FString::Printf(TEXT("That slot holds the actor's place; got %s"), *Captured.Summary.X.ToString()), Captured.Summary.X.Equals(Location, 0.01));
			}
			if (TestTrue(TEXT("The added actor holds a slot at the newest capture"), StateCache->ReadCapturedState(Added, NewestCapture, Captured)))
			{
				TestTrue(FString::Printf(TEXT("That slot holds the actor's place; got %s"), *Captured.Summary.X.ToString()), Captured.Summary.X.Equals(Location, 0.01));
			}
			TestFalse(TEXT("An actor a plain write announced holds no slot before its write"), StateCache->ReadCapturedState(Written, CaptureBeforeAdd, Captured));
			TestFalse(TEXT("It holds none after its write either, until its first capture as a registered source"), StateCache->ReadCapturedState(Written, AddFrame + 1, Captured));
		});

		It("replay for an added object written again", [this]()
		{
			/**
			 * Predicted code that writes an object again after the write that created it, before the registration,
			 * moved it through captures no source recorded, which the registration can only fill with one state.
			 * The registration then asks for a replay from the capture at or before the add, which records each frame's own state.
			 * An added object nothing wrote again holds the state of every capture after its add: no replay is asked for.
			 */
			const FVector Location(100.0, 200.0, 50.0);
			AActor* WrittenLater = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			AActor* WrittenSameFrame = SpawnTrackableActor(*Fixture.ClientContext.World, Location + FVector(0.0, 300.0, 0.0));
			AActor* WrittenOnce = SpawnTrackableActor(*Fixture.ClientContext.World, Location + FVector(0.0, 600.0, 0.0));
			if (WrittenLater == nullptr || WrittenSameFrame == nullptr || WrittenOnce == nullptr)
			{
				AddError(TEXT("Couldn't spawn three actors on the client"));
				return;
			}
			Fixture.Tick(10);
			const uint64 AddFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
			const uint64 CaptureBeforeAdd = StateCache->FreshFrameAtOrBefore(AddFrame);
			if (CaptureBeforeAdd == TNumericLimits<uint64>::Max())
			{
				AddError(TEXT("No capture at or before the add frame"));
				return;
			}
			StateCache->TrackPredictedState(WrittenLater, IReplicatedMovementHandler::EPredictedAccess::Add);
			StateCache->TrackPredictedState(WrittenOnce, IReplicatedMovementHandler::EPredictedAccess::Add);
			/** Written again in the frame of its add, as a replay of that frame writes an object no rewind could restore yet. */
			StateCache->TrackPredictedState(WrittenSameFrame, IReplicatedMovementHandler::EPredictedAccess::Add);
			StateCache->TrackPredictedState(WrittenSameFrame, IReplicatedMovementHandler::EPredictedAccess::Write);
			Fixture.Tick(1);
			StateCache->TrackPredictedState(WrittenLater, IReplicatedMovementHandler::EPredictedAccess::Write);
			Fixture.Tick(2);
			if (StateCache->RegisterActorSource(WrittenLater) == INDEX_NONE || StateCache->RegisterActorSource(WrittenSameFrame) == INDEX_NONE || StateCache->RegisterActorSource(WrittenOnce) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track the three actors on the client"));
				return;
			}

			TArray<FCadenceGTResimTarget> Queued;
			StateCache->TakePendingGTResims(Queued);
			for (const AActor* Actor : { WrittenLater, WrittenSameFrame })
			{
				const TCHAR* When = Actor == WrittenLater ? TEXT("a frame after its add") : TEXT("in the frame of its add");
				const FCadenceGTResimTarget* Replay = Queued.FindByPredicate([Actor](const FCadenceGTResimTarget& Target) { return Target.Object.Get() == Actor; });
				if (TestNotNull(*FString::Printf(TEXT("The registration queues a replay for the actor written again %s"), When), Replay))
				{
					TestTrue(FString::Printf(TEXT("That replay starts at the capture at or before the add, frame %llu: got frame %llu"), (unsigned long long)CaptureBeforeAdd, (unsigned long long)Replay->LocalFrame), Replay->LocalFrame == CaptureBeforeAdd);
					TestTrue(FString::Printf(TEXT("Only a replay serves it, and it records captures with nothing to correct from, for the actor written again %s"), When), Replay->bReplaysInput && Replay->bRecordsCaptures);
				}
			}
			TestFalse(TEXT("The actor nothing wrote again after its add gets no replay"),
				Queued.ContainsByPredicate([WrittenOnce](const FCadenceGTResimTarget& Target) { return Target.Object.Get() == WrittenOnce; }));
		});

		It("last real state of an added object", [this]()
		{
			/**
			 * The server holds no state for an object a predicted write created,
			 * so its last real state is the default one it read as until the add.
			 * A resim queued for it that fell out of the restorable history is corrected at the head from that state,
			 * where an object the server sent no state for keeps its prediction.
			 * So does an added object whose resim was queued to record captures: no state disagreed with its prediction.
			 */
			const FVector Location(100.0, 200.0, 50.0);
			const FVector WrittenLocation = Location + FVector(0.0, 300.0, 0.0);
			const FVector RecordedLocation = Location + FVector(0.0, 600.0, 0.0);
			AActor* Added = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			AActor* Written = SpawnTrackableActor(*Fixture.ClientContext.World, WrittenLocation);
			AActor* Recorded = SpawnTrackableActor(*Fixture.ClientContext.World, RecordedLocation);
			if (Added == nullptr || Written == nullptr || Recorded == nullptr)
			{
				AddError(TEXT("Couldn't spawn three actors on the client"));
				return;
			}
			Fixture.Tick(10);
			StateCache->TrackPredictedState(Added, IReplicatedMovementHandler::EPredictedAccess::Add);
			StateCache->TrackPredictedState(Written, IReplicatedMovementHandler::EPredictedAccess::Write);
			StateCache->TrackPredictedState(Recorded, IReplicatedMovementHandler::EPredictedAccess::Add);
			if (StateCache->RegisterActorSource(Added) == INDEX_NONE || StateCache->RegisterActorSource(Written) == INDEX_NONE || StateCache->RegisterActorSource(Recorded) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track the three actors on the client"));
				return;
			}
			/** A few captures, so both actors hold a live slot whatever the registration gave them. */
			Fixture.Tick(3);

			/** The frame flow's own call and arguments, with a resim queued one frame below the history for each actor. */
			const uint64 LiveFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
			const uint64 OldestRestorable = StateCache->GetOldestRestorableFrame(LiveFrame);
			if (OldestRestorable == 0)
			{
				AddError(TEXT("The history starts at frame 0: no frame is below it"));
				return;
			}
			FCadenceGTResimTarget TooOld[3];
			TooOld[0].Object = Added;
			TooOld[0].LocalFrame = OldestRestorable - 1;
			TooOld[1].Object = Written;
			TooOld[1].LocalFrame = OldestRestorable - 1;
			TooOld[2].Object = Recorded;
			TooOld[2].LocalFrame = OldestRestorable - 1;
			TooOld[2].bReplaysInput = true;
			TooOld[2].bRecordsCaptures = true;
			StateCache->RequeuePendingGTResims(TooOld);
			AddExpectedMessagePlain(TEXT("the oldest the state rings can restore"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			Corrections.Reset();
			TestEqual(TEXT("The three queued resims are below the history"), StateCache->AgeOutPendingGTResims(OldestRestorable, LiveFrame), 3);

			TestTrue(TEXT("The added actor is corrected at the head from its last real state"),
				Corrections.ContainsByPredicate([Added](const FCadenceCorrectionReport& Correction) { return Correction.Object == Added && Correction.bTimeoutCorrected; }));
			FCadenceSourceState Live;
			const bool bAddedLive = StateCache->ReadCapturedState(Added, LiveFrame, Live);
			TestTrue(FString::Printf(TEXT("The added actor's live slot holds the default state; got %s"), *Live.Summary.X.ToString()), bAddedLive && Live.Summary.X.IsNearlyZero());
			TestFalse(TEXT("The actor a plain write announced gets no correction: the server sent no state for it"),
				Corrections.ContainsByPredicate([Written](const FCadenceCorrectionReport& Correction) { return Correction.Object == Written; }));
			const bool bWrittenLive = StateCache->ReadCapturedState(Written, LiveFrame, Live);
			TestTrue(FString::Printf(TEXT("Its live slot keeps the prediction; got %s"), *Live.Summary.X.ToString()), bWrittenLive && Live.Summary.X.Equals(WrittenLocation, 0.01));
			TestFalse(TEXT("The added actor whose resim was queued to record captures gets no correction: no state disagreed with its prediction"),
				Corrections.ContainsByPredicate([Recorded](const FCadenceCorrectionReport& Correction) { return Correction.Object == Recorded; }));
			const bool bRecordedLive = StateCache->ReadCapturedState(Recorded, LiveFrame, Live);
			TestTrue(FString::Printf(TEXT("Its live slot keeps the prediction; got %s"), *Live.Summary.X.ToString()), bRecordedLive && Live.Summary.X.Equals(RecordedLocation, 0.01));

			/** The correction is applied at the head: the added actor stands at the default state, the others where they were. */
			Fixture.Tick(2);
			TestTrue(FString::Printf(TEXT("The added actor stands at the default state after the correction; got %s"), *Added->GetActorLocation().ToString()), Added->GetActorLocation().IsNearlyZero(0.01));
			TestTrue(FString::Printf(TEXT("The actor a plain write announced stands where it was; got %s"), *Written->GetActorLocation().ToString()), Written->GetActorLocation().Equals(WrittenLocation, 0.01));
			TestTrue(FString::Printf(TEXT("The actor whose resim recorded captures stands where it was; got %s"), *Recorded->GetActorLocation().ToString()), Recorded->GetActorLocation().Equals(RecordedLocation, 0.01));
		});

		It("add older than the frame records", [this]()
		{
			/**
			 * A predicted add no source registers for is forgotten once the frame records have turned over.
			 * A registration that comes later is that of an object that was there all along:
			 * no capture is filled for it and it has no last real state.
			 */
			const FVector Location(100.0, 200.0, 50.0);
			UWorld* ClientWorld = Fixture.ClientContext.World;
			AActor* Added = SpawnTrackableActor(*ClientWorld, Location);
			if (Added == nullptr)
			{
				AddError(TEXT("Couldn't spawn an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			StateCache->TrackPredictedState(Added, IReplicatedMovementHandler::EPredictedAccess::Add);
			const uint64 ForgottenPast = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + static_cast<uint64>(StateCache->GetFrameRecordCapacity()) + 1;
			for (int32 Guard = 4 * StateCache->GetFrameRecordCapacity() + 100; UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) <= ForgottenPast && Guard > 0; --Guard)
			{
				Fixture.Tick(1);
			}
			if (UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) <= ForgottenPast)
			{
				AddError(TEXT("The client didn't run past the frame records it holds"));
				return;
			}
			if (StateCache->RegisterActorSource(Added) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track the actor on the client"));
				return;
			}
			FCadenceSourceState Captured;
			TestFalse(TEXT("The registration fills no capture: the actor holds no slot at the newest one"), StateCache->ReadCapturedState(Added, UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + 1, Captured));

			/** A resim queued below the history then finds no last real state to correct from, and the actor keeps its place. */
			Fixture.Tick(3);
			const uint64 LiveFrame = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + 1;
			const uint64 OldestRestorable = StateCache->GetOldestRestorableFrame(LiveFrame);
			if (OldestRestorable == 0)
			{
				AddError(TEXT("The history starts at frame 0: no frame is below it"));
				return;
			}
			FCadenceGTResimTarget TooOld;
			TooOld.Object = Added;
			TooOld.LocalFrame = OldestRestorable - 1;
			StateCache->RequeuePendingGTResims(MakeArrayView(&TooOld, 1));
			AddExpectedMessagePlain(TEXT("the oldest the state rings can restore"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			Corrections.Reset();
			TestEqual(TEXT("The queued resim is below the history"), StateCache->AgeOutPendingGTResims(OldestRestorable, LiveFrame), 1);
			TestFalse(TEXT("The actor gets no correction: its add was forgotten, and the server sent no state for it"),
				Corrections.ContainsByPredicate([Added](const FCadenceCorrectionReport& Correction) { return Correction.Object == Added; }));
			Fixture.Tick(2);
			TestTrue(FString::Printf(TEXT("The actor stands where it was; got %s"), *Added->GetActorLocation().ToString()), Added->GetActorLocation().Equals(Location, 0.01));
		});

		It("replication behind a payload's frame", [this]()
		{
			/**
			 * Untracked, so the record alone judges each arrival, and the stock path applies what the cache declines.
			 * Replication sends the newest state and its packets apply in order,
			 * so its copy of a write whose payload landed first is no older write.
			 */
			const FVector Location(100.0, -100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			if (Actor == nullptr)
			{
				AddError(TEXT("Couldn't spawn an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			TestFalse(TEXT("The payload's copy of a write reaches the stock path"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			Corrections.Reset();
			TestFalse(TEXT("Replication's copy of that write, stamped a frame earlier, reaches the stock path too"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame - 1, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
			TestEqual(TEXT("Nothing dropped while replication arrives behind the payload"), Corrections.Num(), 0);
			TestTrue(TEXT("A payload copy stamped that earlier frame is still claimed"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame - 1, Location + FVector(100.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestTrue(TEXT("It is dropped as older, under its frame"),
				Corrections.Num() == 1 && Corrections[0].Dropped == ECadenceDroppedArrival::Older && Corrections[0].ServerFrame == ServerFrame - 1);
		});

		It("a payload copy behind replication at one frame", [this]()
		{
			/** Untracked, so the record alone judges each arrival, and the stock path applies what the cache declines. */
			const FVector Location(100.0, -100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			if (Actor == nullptr)
			{
				AddError(TEXT("Couldn't spawn an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			TestFalse(TEXT("Replication's copy of the frame reaches the stock path"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
			Corrections.Reset();
			TestTrue(TEXT("The payload's copy of that frame, with another state, is claimed"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(100.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestTrue(TEXT("The drop is reported as older, under the copy's frame"),
				Corrections.Num() == 1 && Corrections[0].Dropped == ECadenceDroppedArrival::Older && Corrections[0].ServerFrame == ServerFrame);

			/**
			 * The other order: the payload's copy of a frame applies,
			 * and replication's copy of that frame then takes it over.
			 */
			Corrections.Reset();
			TestFalse(TEXT("The payload's copy of a newer frame reaches the stock path"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame + 1, Location + FVector(300.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestFalse(TEXT("Replication's copy of that frame reaches the stock path behind it"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame + 1, Location + FVector(400.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
			TestEqual(TEXT("Nothing dropped while replication arrives second"), Corrections.Num(), 0);
			TestTrue(TEXT("A second payload copy of the frame replication took over is claimed"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame + 1, Location + FVector(300.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
		});

		It("a payload copy behind replication the stock path applied", [this]()
		{
			/**
			 * Tracked, with the game-thread resim off:
			 * the cache declines replication's copy of a frame and the stock path applies it.
			 */
			const FVector Location(100.0, -100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			if (Actor == nullptr || StateCache->RegisterActorSource(Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			FCadenceSourceState Cached;
			if (!TestTrue(TEXT("The ring holds a prediction for the stamped frame"), StateCache->ReadCapturedState(Actor, LocalFrame, Cached)))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.GTResim.Enable"), 0);
			TestFalse(TEXT("The game-thread resim reads off"), UCadenceSubsystem::IsGameThreadResimEnabled());
			TestFalse(TEXT("Replication's copy of the frame reaches the stock path while the resim is off"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
			Fixture.CVars.SetInt(TEXT("cadence.GTResim.Enable"), 1);
			TestTrue(TEXT("The game-thread resim reads on again"), UCadenceSubsystem::IsGameThreadResimEnabled());

			/**
			 * The resim back on, the payload's copy of that frame finds a slot holding the prediction alone:
			 * the record still puts it behind.
			 */
			Corrections.Reset();
			const int32 ResimsBefore = Resims.Num();
			TestTrue(TEXT("The payload's copy of that frame is claimed"),
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(100.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
					IReplicatedMovementHandler::EChannel::Payload));
			TestTrue(TEXT("It is dropped as older, under its frame"),
				Corrections.Num() == 1 && Corrections[0].Dropped == ECadenceDroppedArrival::Older && Corrections[0].ServerFrame == ServerFrame);
			Fixture.Tick(3);
			TestEqual(TEXT("No resim ran for the dropped copy"), Resims.Num(), ResimsBefore);
		});

		It("reports nothing while the reports cvar is off", [this]()
		{
			Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 0);
			const FVector Location(100.0, 100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			if (Actor == nullptr || StateCache->RegisterActorSource(Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Fixture.Tick(3);
			TestEqual(TEXT("No correction reports"), Corrections.Num(), 0);
			TestEqual(TEXT("No resim reports"), Resims.Num(), 0);
		});

		It("teleport-sized correction snaps", [this]()
		{
			const FVector Location(500.0, 0.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
			const TSharedRef<FDrawnSource> Source = MakeShared<FDrawnSource>(Actor);
			if (Actor == nullptr || StateCache->RegisterSource(Source, Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track a drawn source on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			// The correction is the length of a teleport across a map, and the shipped cadence.RenderSmoothing.MaxErrorCm judges it: the spec sets no cvar.
			const uint64 SnapsBefore = StateCache->GetCounters().NumVisualSnaps;
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(5800.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Fixture.Tick(3);

			TestEqual(FString::Printf(TEXT("No render offset handed over for a correction of 5,800 cm (the longest was %.1f cm)"), Source->LongestOffsetCm), Source->NumOffsets, 0);
			TestEqual(TEXT("One visual snap counted"), static_cast<int64>(StateCache->GetCounters().NumVisualSnaps - SnapsBefore), static_cast<int64>(1));
		});

		It("changed followed object drops fade", [this]()
		{
			const FVector Location(500.0, 0.0, 50.0);
			UWorld& ClientWorld = *Fixture.ClientContext.World;
			AActor* Actor = SpawnTrackableActor(ClientWorld, Location);
			AActor* Followed = SpawnTrackableActor(ClientWorld, FVector::ZeroVector);
			AActor* FollowedNext = SpawnTrackableActor(ClientWorld, FVector::ZeroVector);
			const TSharedRef<FFollowingSource> Source = MakeShared<FFollowingSource>(Actor, Followed);
			if (Actor == nullptr || Followed == nullptr || FollowedNext == nullptr || StateCache->RegisterSource(Source, Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track a following source on the client"));
				return;
			}
			// A fade long against the spec: the first correction's offset is still close to whole when the second lands.
			Fixture.CVars.SetInt(TEXT("cadence.RenderSmoothing.Mode"), 1);
			Fixture.CVars.SetString(TEXT("cadence.RenderSmoothing.HalfLife"), TEXT("2.0"));
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Fixture.Tick(3);
			FVector Translation;
			FQuat Rotation;
			if (!TestTrue(TEXT("A correction across which the source follows the same object leaves it a fading offset"), StateCache->GetVisualOffset(Actor, Translation, Rotation)))
			{
				return;
			}

			// The next correction's rewind leaves the source following another object.
			// Its poses on either side of the correction are relative to two things.
			Source->FollowedAfterRewind = FollowedNext;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp for the second correction"));
				return;
			}
			const int32 ClearsBefore = Source->NumClears;
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(400.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Fixture.Tick(3);

			if (Source->FollowedAfterRewind.IsValid())
			{
				AddError(TEXT("The second correction didn't rewind the source"));
				return;
			}
			TestFalse(TEXT("No offset is left fading, 2 s of half-life or not: neither the first correction's nor one for the second"), StateCache->GetVisualOffset(Actor, Translation, Rotation));
			TestEqual(TEXT("The source was told once that its offset is gone"), Source->NumClears - ClearsBefore, 1);
		});
	});

	// Only the variable frame has a skip test.
	DefineForCadenceMode(UE::Cadence::Tests::ECadenceMode::VariableTick, [this]()
	{
		It("undeclared scale is not judged", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const FVector Location(400.0, 0.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*ClientWorld, Location);
			const TSharedRef<FScaleSource> Source = MakeShared<FScaleSource>(Actor);
			Source->ComparedFields = ECadenceStateFields::TransformOnly;
			Source->bRestoresScale = false;
			if (Actor == nullptr || StateCache->RegisterSource(Source, Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track a source on the client"));
				return;
			}
			Fixture.Tick(10);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			// A scale the captures did not hold and the rewind does not take back: the aligned state differs from the slot's prediction on a field the source does not declare.
			Source->Scale = FVector(5.0, 5.0, 5.0);
			Resims.Reset();
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);

			Fixture.Tick(3);
			const FCadenceResimReport* Resim = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (Resim == nullptr)
			{
				AddError(TEXT("No resim report from the client"));
				return;
			}
			TestTrue(TEXT("The resim was skipped on the matching pose: the source does not declare its scale"), Resim->bSkipped);
		});
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR

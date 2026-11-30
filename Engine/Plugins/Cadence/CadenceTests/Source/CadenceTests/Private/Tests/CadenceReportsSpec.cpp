// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Components/SceneComponent.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Math/Transform.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"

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
		virtual void SetVisualOffset_GameThread(const FVector* Translation, const FQuat* Rotation, const FVector* Scale) override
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
		virtual void SetVisualOffset_GameThread(const FVector* Translation, const FQuat* Rotation, const FVector* Scale) override
		{
			NumClears += (Translation == nullptr || Rotation == nullptr) ? 1 : 0;
			FDrawnSource::SetVisualOffset_GameThread(Translation, Rotation, Scale);
		}

	private:
		TWeakObjectPtr<const UObject> Followed;
	};

	/**
	 * A tracked source whose state is relative to a dependent it names, as an entity transform under an origin is.
	 * It keeps what a replay hands back.
	 */
	class FDependentSource : public ICadenceStateSource
	{
	public:
		explicit FDependentSource(AActor* InActor)
			: Actor(InActor)
		{
		}

		/** What one call of a replay handed the source. */
		enum class ERestore : uint8
		{
			/** The dependent a capture recorded. */
			Recorded,
			/** That the source named no dependent at a capture. */
			None,
			/** Its own dependent, to take back. */
			Live
		};

		/** One call of a replay: what it handed and, for a dependent a capture recorded, its transform with the tag and the object it came with. */
		struct FRestore
		{
			FTransform DependentTransform = FTransform::Identity;
			uint32 DependentTag = 0;
			TWeakObjectPtr<UObject> DependentObject;
			ERestore Restore = ERestore::Recorded;
		};

		/** The dependent as it stands and the tag that tells it from another: a test moves the one and changes the other. */
		FTransform DependentTransform = FTransform::Identity;
		uint32 DependentTag = 1;
		/** The object the dependent follows, for a test that names one. */
		TWeakObjectPtr<UObject> DependentObject;
		/** False while the source's state is relative to nothing. */
		bool bNamesDependent = true;
		/** Every call of a replay, in order. */
		TArray<FRestore> Restores;
		mutable int32 NumDependentReads = 0;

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
		virtual bool ReadDependentTransform_GameThread(FCadenceDependentTransform& OutDependent) const override
		{
			++NumDependentReads;
			OutDependent.Transform = DependentTransform;
			OutDependent.Tag = DependentTag;
			OutDependent.Object = DependentObject;
			return bNamesDependent;
		}
		/** The source's own dependent stays as it is: a replay hands a capture's over, and the source keeps its own aside meanwhile. */
		virtual void RestoreDependentTransform_GameThread(const FCadenceDependentTransform* InDependent) override
		{
			Restores.Add(InDependent != nullptr ? FRestore{ InDependent->Transform, InDependent->Tag, InDependent->Object } : FRestore{ FTransform::Identity, 0, nullptr, ERestore::None });
		}
		virtual void RestoreLiveDependentTransform_GameThread() override
		{
			Restores.Add({ FTransform::Identity, 0, nullptr, ERestore::Live });
		}

	private:
		TWeakObjectPtr<AActor> Actor;
	};

	/** A tracked source whose state reads or not, switched by the first rewind that restores it once a test arms the switch. */
	class FSwitchedSource : public ICadenceStateSource
	{
	public:
		explicit FSwitchedSource(AActor* InActor)
			: Actor(InActor)
		{
		}

		bool bReadable = true;
		/** What bReadable becomes when a rewind next restores the source. */
		TOptional<bool> ReadableAfterRestore;

		virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
		{
			if (!bReadable || !Actor.IsValid())
			{
				return false;
			}
			OutState.X = Actor->GetActorLocation();
			OutState.R = Actor->GetActorQuat();
			return true;
		}
		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			if (ReadableAfterRestore.IsSet())
			{
				bReadable = ReadableAfterRestore.GetValue();
				ReadableAfterRestore.Reset();
			}
			return Actor.IsValid() && Actor->SetActorLocationAndRotation(State.X, State.R);
		}
		virtual bool IsValid_GameThread() const override
		{
			return Actor.IsValid();
		}

	private:
		TWeakObjectPtr<AActor> Actor;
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

	/**
	 * A new client actor at Location tracked through a source that names a dependent.
	 * Null, with an error, when it could not be tracked.
	 */
	TSharedPtr<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource> TrackDependentSource(const FVector& Location, AActor*& OutActor);

	/**
	 * Runs the ticks a dozen captures take, with the dependent of each of Sources one step further along X in each tick.
	 * OutCapturedX holds, per capture frame, the X its capture read.
	 */
	void CaptureMovingDependents(TConstArrayView<TSharedPtr<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource>> Sources, TMap<uint64, double>& OutCapturedX);

	/**
	 * The frames from FirstFrame up to the live slot, that slot left out, at which Object's source holds a capture.
	 * They are what a replay from FirstFrame restores, in order.
	 */
	TArray<uint64> CapturedFramesFrom(const UObject* Object, uint64 FirstFrame) const;

	/**
	 * The newest capture at least FramesBack frames behind Frame, for a replay to rewind to.
	 * False, with an error, when none is held.
	 */
	bool FindCaptureBehind(uint64 Frame, uint64 FramesBack, uint64& OutCaptureFrame);

	/**
	 * The calls a replay makes on the state cache from RewindFrame to the live slot.
	 * They are the resim bracket, the rewind, then the recapture of every frame up to the present.
	 */
	void ReplayFrom(uint64 RewindFrame);

	/** Checks that a replay handed Source what Expected holds, in order, one per frame of Frames, then had it take its own dependent back. */
	void CheckRestores(const UE::Cadence::Tests::Private::ReportsSpec::FDependentSource& Source, TConstArrayView<uint64> Frames,
		TConstArrayView<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource::FRestore> Expected);
END_DEFINE_CADENCE_SPEC(FCadenceReportsSpec)

bool FCadenceReportsSpec::SetUpWorlds()
{
	Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
	/** The tests on a dependent transform read what a replay hands back: the switch is set here, whatever the environment holds. */
	Fixture.CVars.SetInt(TEXT("cadence.StateCache.RestoreDependentTransforms"), 1);
	const IConsoleVariable* RestoreDependentsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.StateCache.RestoreDependentTransforms"));
	if (!TestNotNull(TEXT("cadence.StateCache.RestoreDependentTransforms exists"), RestoreDependentsCVar))
	{
		return false;
	}
	if (!TestTrue(TEXT("cadence.StateCache.RestoreDependentTransforms reads 1"), RestoreDependentsCVar->GetInt() == 1))
	{
		return false;
	}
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

TSharedPtr<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource> FCadenceReportsSpec::TrackDependentSource(const FVector& Location, AActor*& OutActor)
{
	using namespace UE::Cadence::Tests::Private::ReportsSpec;

	OutActor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
	if (OutActor == nullptr)
	{
		AddError(TEXT("Couldn't spawn an actor on the client"));
		return nullptr;
	}
	const TSharedRef<FDependentSource> Source = MakeShared<FDependentSource>(OutActor);
	if (StateCache->RegisterSource(Source, OutActor) == INDEX_NONE)
	{
		AddError(TEXT("Couldn't track a source with a dependent on the client"));
		return nullptr;
	}
	return Source;
}

void FCadenceReportsSpec::CaptureMovingDependents(TConstArrayView<TSharedPtr<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource>> Sources, TMap<uint64, double>& OutCapturedX)
{
	const UWorld* ClientWorld = Fixture.ClientContext.World;
	const uint64 FirstCapture = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + 1;
	uint64 NewestCapture = FirstCapture;
	/** A dozen captures, however many ticks they take: the fixed tick runs a frame every few ticks. */
	for (int32 Step = 1; NewestCapture < FirstCapture + 12 && Step <= 240; ++Step)
	{
		const double X = 100.0 * Step;
		for (const TSharedPtr<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource>& Source : Sources)
		{
			Source->DependentTransform.SetLocation(FVector(X, 0.0, 0.0));
		}
		Fixture.Tick(1);
		/** A tick can take several captures or none, and each one it took read the dependent where this step put it. */
		const uint64 Captured = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + 1;
		for (uint64 Frame = NewestCapture + 1; Frame <= Captured; ++Frame)
		{
			OutCapturedX.Add(Frame, X);
		}
		NewestCapture = Captured;
	}
}

TArray<uint64> FCadenceReportsSpec::CapturedFramesFrom(const UObject* Object, uint64 FirstFrame) const
{
	TArray<uint64> Frames;
	const uint64 LiveSlotFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
	FCadenceSourceState Captured;
	for (uint64 Frame = FirstFrame; Frame < LiveSlotFrame; ++Frame)
	{
		if (StateCache->ReadCapturedState(Object, Frame, Captured))
		{
			Frames.Add(Frame);
		}
	}
	return Frames;
}

bool FCadenceReportsSpec::FindCaptureBehind(uint64 Frame, uint64 FramesBack, uint64& OutCaptureFrame)
{
	OutCaptureFrame = (Frame > FramesBack) ? StateCache->FreshFrameAtOrBefore(Frame - FramesBack) : TNumericLimits<uint64>::Max();
	if (OutCaptureFrame == TNumericLimits<uint64>::Max())
	{
		AddError(FString::Printf(TEXT("No capture %llu frames behind frame %llu"), static_cast<unsigned long long>(FramesBack), static_cast<unsigned long long>(Frame)));
		return false;
	}
	return true;
}

void FCadenceReportsSpec::CheckRestores(const UE::Cadence::Tests::Private::ReportsSpec::FDependentSource& Source, TConstArrayView<uint64> Frames,
	TConstArrayView<UE::Cadence::Tests::Private::ReportsSpec::FDependentSource::FRestore> Expected)
{
	using ERestore = UE::Cadence::Tests::Private::ReportsSpec::FDependentSource::ERestore;

	if (!TestEqual(TEXT("The replay made one call per capture it restored, then one for the source to take its own dependent back"), Source.Restores.Num(), Expected.Num() + 1))
	{
		return;
	}
	for (int32 Index = 0; Index < Expected.Num(); ++Index)
	{
		const FString Where = Frames.IsValidIndex(Index) ? FString::Printf(TEXT("Frame %llu"), static_cast<unsigned long long>(Frames[Index])) : FString(TEXT("A capture past the frames given"));
		const bool bExpectsNone = Expected[Index].Restore == ERestore::None;
		if (!TestTrue(FString::Printf(TEXT("%s was handed %s"), *Where, bExpectsNone ? TEXT("that it named no dependent") : TEXT("the dependent it recorded")), Source.Restores[Index].Restore == Expected[Index].Restore) || bExpectsNone)
		{
			continue;
		}
		const double ExpectedX = Expected[Index].DependentTransform.GetLocation().X;
		const double HandedX = Source.Restores[Index].DependentTransform.GetLocation().X;
		TestTrue(FString::Printf(TEXT("%s was handed the dependent at X %.0f: got X %.1f"), *Where, ExpectedX, HandedX), FMath::IsNearlyEqual(HandedX, ExpectedX, 0.01));
		TestEqual(FString::Printf(TEXT("%s was handed it under the tag it was captured under"), *Where), Source.Restores[Index].DependentTag, Expected[Index].DependentTag);
		TestTrue(FString::Printf(TEXT("%s was handed it with %s"), *Where, Expected[Index].DependentObject.IsValid() ? TEXT("the object it was captured with") : TEXT("no object")),
			Source.Restores[Index].DependentObject.IsValid() == Expected[Index].DependentObject.IsValid() && Source.Restores[Index].DependentObject == Expected[Index].DependentObject);
	}
	TestTrue(TEXT("The last call had the source take its own dependent back"), Source.Restores.Last().Restore == ERestore::Live);
}

void FCadenceReportsSpec::ReplayFrom(uint64 RewindFrame)
{
	const uint64 LiveSlotFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
	TArray<UObject*> Restored;
	TArray<UObject*> Skipped;
	StateCache->SetResimInProgress(true);
	StateCache->RewindAllToFrame(RewindFrame, Restored, Skipped, LiveSlotFrame);
	for (uint64 Frame = RewindFrame + 1; Frame <= LiveSlotFrame; ++Frame)
	{
		StateCache->RecaptureFrame(Frame, Restored, LiveSlotFrame);
	}
	StateCache->SetResimInProgress(false);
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

		It("reports a head correction for each object read both before and after a resim, in the order read before it", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const FVector Location(100.0, 0.0, 50.0);
			AActor* Corrected = SpawnTrackableActor(*ClientWorld, Location);
			AActor* Still = SpawnTrackableActor(*ClientWorld, FVector(0.0, 300.0, 50.0));
			AActor* Leaving = SpawnTrackableActor(*ClientWorld, FVector(0.0, -300.0, 50.0));
			AActor* Arriving = SpawnTrackableActor(*ClientWorld, FVector(300.0, 300.0, 50.0));
			if (Corrected == nullptr || Still == nullptr || Leaving == nullptr || Arriving == nullptr)
			{
				AddError(TEXT("Couldn't spawn the actors on the client"));
				return;
			}
			const TSharedRef<FSwitchedSource> LeavingSource = MakeShared<FSwitchedSource>(Leaving);
			const TSharedRef<FSwitchedSource> ArrivingSource = MakeShared<FSwitchedSource>(Arriving);
			if (StateCache->RegisterActorSource(Corrected) == INDEX_NONE || StateCache->RegisterSource(LeavingSource, Leaving) == INDEX_NONE
				|| StateCache->RegisterActorSource(Still) == INDEX_NONE || StateCache->RegisterSource(ArrivingSource, Arriving) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track the actors on the client"));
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
			StateCache->TryConsumeAuthoritativeState(Corrected, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			LeavingSource->ReadableAfterRestore = false;
			ArrivingSource->bReadable = false;
			ArrivingSource->ReadableAfterRestore = true;

			TArray<FCadenceTrackedState> Before;
			StateCache->ReadTrackedStates(Before);
			TArray<const UObject*> Expected;
			for (const FCadenceTrackedState& Tracked : Before)
			{
				if (Tracked.Object.Get() != Leaving)
				{
					Expected.Add(Tracked.Object.Get());
				}
			}
			TestTrue(TEXT("The leaving actor is read before the resim"), Expected.Num() + 1 == Before.Num());
			TestFalse(TEXT("The arriving actor is not read before the resim"), Expected.Contains(Arriving));

			Resims.Reset();
			Fixture.Tick(3);
			const FCadenceResimReport* Resim = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (Resim == nullptr)
			{
				AddError(TEXT("No resim report from the client"));
				return;
			}
			TestFalse(TEXT("The resim's rewind stopped the leaving actor from being read"), LeavingSource->bReadable);
			TestTrue(TEXT("The resim's rewind started the arriving actor being read"), ArrivingSource->bReadable);

			TArray<const UObject*> Reported;
			for (const FCadenceHeadCorrection& Head : Resim->HeadCorrections)
			{
				Reported.Add(Head.Object);
			}
			TestTrue(FString::Printf(TEXT("One head correction per object read on both sides, in the order read before the resim: expected %d, got %d"), Expected.Num(), Reported.Num()), Reported == Expected);
			TestFalse(TEXT("No head correction for the actor that stopped being read"), Reported.Contains(Leaving));
			TestFalse(TEXT("No head correction for the actor that started being read"), Reported.Contains(Arriving));

			const FCadenceHeadCorrection* CorrectedHead = Resim->HeadCorrections.FindByPredicate([Corrected](const FCadenceHeadCorrection& Head) { return Head.Object == Corrected; });
			const FCadenceHeadCorrection* StillHead = Resim->HeadCorrections.FindByPredicate([Still](const FCadenceHeadCorrection& Head) { return Head.Object == Still; });
			if (!TestNotNull(TEXT("A head correction for the corrected actor"), CorrectedHead) || !TestNotNull(TEXT("A head correction for the actor nobody corrected"), StillHead))
			{
				return;
			}
			TestEqual(TEXT("The corrected actor moved the 200 cm the server put it"), CorrectedHead->PosCm, 200.0, 0.01);
			TestEqual(TEXT("The corrected actor did not turn"), CorrectedHead->RotDeg, 0.0, 0.01);
			TestEqual(TEXT("The corrected actor moved along its forward axis"), CorrectedHead->AlongHeadingCm, 200.0, 0.01);
			TestEqual(TEXT("The actor nobody corrected did not move"), StillHead->PosCm, 0.0, 0.01);
			TestTrue(TEXT("The largest head correction is at least the corrected actor's"), Resim->MaxHeadCorrectionCm >= CorrectedHead->PosCm);
		});

		It("reports only the second resim's head corrections when a client resimulates twice", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const FVector Location(100.0, 0.0, 50.0);
			AActor* Corrected = SpawnTrackableActor(*ClientWorld, Location);
			AActor* Still = SpawnTrackableActor(*ClientWorld, FVector(0.0, 300.0, 50.0));
			AActor* Leaving = SpawnTrackableActor(*ClientWorld, FVector(0.0, -300.0, 50.0));
			if (Corrected == nullptr || Still == nullptr || Leaving == nullptr)
			{
				AddError(TEXT("Couldn't spawn the actors on the client"));
				return;
			}
			const TSharedRef<FSwitchedSource> LeavingSource = MakeShared<FSwitchedSource>(Leaving);
			if (StateCache->RegisterActorSource(Corrected) == INDEX_NONE || StateCache->RegisterSource(LeavingSource, Leaving) == INDEX_NONE || StateCache->RegisterActorSource(Still) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track the actors on the client"));
				return;
			}
			Fixture.Tick(10);

			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp for the first resim"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(Corrected, ServerFrame, Location + FVector(200.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Resims.Reset();
			Fixture.Tick(3);
			const FCadenceResimReport* First = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (First == nullptr)
			{
				AddError(TEXT("No report of the first resim from the client"));
				return;
			}
			TestEqual(TEXT("The first resim reports a head correction for each of the three actors"), First->HeadCorrections.Num(), 3);
			Fixture.Tick(10);

			if (!FindStampedFrame(2, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp for the second resim"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(Corrected, ServerFrame, Location + FVector(350.0, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			LeavingSource->ReadableAfterRestore = false;

			TArray<FCadenceTrackedState> Before;
			StateCache->ReadTrackedStates(Before);
			TArray<const UObject*> Expected;
			for (const FCadenceTrackedState& Tracked : Before)
			{
				if (Tracked.Object.Get() != Leaving)
				{
					Expected.Add(Tracked.Object.Get());
				}
			}

			Resims.Reset();
			Fixture.Tick(3);
			const FCadenceResimReport* Second = Resims.FindByPredicate([ClientWorld](const FCadenceResimReport& Report) { return Report.World == ClientWorld; });
			if (Second == nullptr)
			{
				AddError(TEXT("No report of the second resim from the client"));
				return;
			}
			TestFalse(TEXT("The second resim's rewind stopped the leaving actor from being read"), LeavingSource->bReadable);

			TArray<const UObject*> Reported;
			for (const FCadenceHeadCorrection& Head : Second->HeadCorrections)
			{
				Reported.Add(Head.Object);
			}
			TestTrue(FString::Printf(TEXT("The second report holds only its own head corrections: expected %d, got %d"), Expected.Num(), Reported.Num()), Reported == Expected);
			TestFalse(TEXT("No head correction in the second report for the actor that stopped being read"), Reported.Contains(Leaving));

			const FCadenceHeadCorrection* CorrectedHead = Second->HeadCorrections.FindByPredicate([Corrected](const FCadenceHeadCorrection& Head) { return Head.Object == Corrected; });
			const FCadenceHeadCorrection* StillHead = Second->HeadCorrections.FindByPredicate([Still](const FCadenceHeadCorrection& Head) { return Head.Object == Still; });
			if (!TestNotNull(TEXT("A head correction for the corrected actor in the second report"), CorrectedHead) || !TestNotNull(TEXT("A head correction for the actor nobody corrected in the second report"), StillHead))
			{
				return;
			}
			TestEqual(TEXT("The second resim moved the corrected actor the 150 cm between the two server states"), CorrectedHead->PosCm, 150.0, 0.01);
			TestEqual(TEXT("The actor nobody corrected did not move in the second resim"), StillHead->PosCm, 0.0, 0.01);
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

		It("frees the resim report storage at the first resim after the reports cvar is turned off", [this]()
		{
			UWorld* ClientWorld = Fixture.ClientContext.World;
			const UCadenceSubsystem* Cadence = UCadenceSubsystem::GetActiveFor(ClientWorld);
			const FVector Location(100.0, 100.0, 50.0);
			AActor* Actor = SpawnTrackableActor(*ClientWorld, Location);
			if (Cadence == nullptr || Actor == nullptr || StateCache->RegisterActorSource(Actor) == INDEX_NONE)
			{
				AddError(TEXT("Couldn't track an actor on the client"));
				return;
			}

			/** The driver's other scratch arrays only grow, so a drop in this entry is the report storage going away. */
			const auto ResimAndReadScratchBytes = [this, Cadence, Actor, &Location](double OffsetCm, uint64& OutBytes)
			{
				Fixture.Tick(10);
				uint64 LocalFrame = 0;
				int32 ServerFrame = 0;
				if (!FindStampedFrame(2, LocalFrame, ServerFrame))
				{
					return false;
				}
				const uint64 ResimsBefore = Cadence->GetDriverStats().TotalPhysicsResims + Cadence->GetDriverStats().TotalGameThreadResims + Cadence->GetDriverStats().TotalHeadGameThreadResims;
				StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + FVector(OffsetCm, 0.0, 0.0), FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
				Fixture.Tick(3);
				UE::Cadence::FCadenceMemoryFootprint Footprint;
				Cadence->GetMemoryFootprint(Footprint);
				const UE::Cadence::FCadenceMemoryFootprint::FEntry* Scratch = Footprint.Find(TEXT("Driver.Scratch"));
				OutBytes = Scratch ? Scratch->Bytes : 0;
				return Cadence->GetDriverStats().TotalPhysicsResims + Cadence->GetDriverStats().TotalGameThreadResims + Cadence->GetDriverStats().TotalHeadGameThreadResims > ResimsBefore;
			};

			uint64 BytesWithReports = 0;
			uint64 BytesAfterReportsOff = 0;
			if (!ResimAndReadScratchBytes(200.0, BytesWithReports))
			{
				AddError(TEXT("No resim on the client with reports on"));
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 0);
			if (!ResimAndReadScratchBytes(350.0, BytesAfterReportsOff))
			{
				AddError(TEXT("No resim on the client with reports off"));
				return;
			}
			TestTrue(FString::Printf(TEXT("The driver's scratch shrank once a resim found reports off: %llu bytes with reports, %llu after"), BytesWithReports, BytesAfterReportsOff), BytesAfterReportsOff < BytesWithReports);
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
			FVector Scale;
			if (!TestTrue(TEXT("A correction across which the source follows the same object leaves it a fading offset"), StateCache->GetVisualOffset(Actor, Translation, Rotation, Scale)))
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
			TestFalse(TEXT("No offset is left fading, 2 s of half-life or not: neither the first correction's nor one for the second"), StateCache->GetVisualOffset(Actor, Translation, Rotation, Scale));
			TestEqual(TEXT("The source was told once that its offset is gone"), Source->NumClears - ClearsBefore, 1);
		});

		It("replay restores the dependent transform", [this]()
		{
			/**
			 * A source whose state is relative to a dependent names that dependent's transform with every capture.
			 * A replay hands each capture it restores its own back, under the tag the source named with it.
			 * A source that never named a dependent gets no call.
			 */
			AActor* Actor = nullptr;
			AActor* FreeActor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			const TSharedPtr<FDependentSource> FreeSource = TrackDependentSource(FVector(100.0, 600.0, 50.0), FreeActor);
			if (!Source.IsValid() || !FreeSource.IsValid())
			{
				return;
			}
			FreeSource->bNamesDependent = false;
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World), 4, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from the rewind frame to the head"), Frames.Num() >= 2))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add({ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), Source->DependentTag });
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
			TestEqual(TEXT("The source that never named a dependent got no call"), FreeSource->Restores.Num(), 0);
		});

		It("dependent transform back after replay", [this]()
		{
			/**
			 * A source keeps its own dependent aside while a replay hands it those of its captures.
			 * The replay has it take its own back once, after every capture's: at the live slot, or when it ends short of it.
			 * It reads no dependent of the source meanwhile.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World), 4, RewindFrame))
			{
				return;
			}
			const auto IsLive = [](const FDependentSource::FRestore& Restore) { return Restore.Restore == FDependentSource::ERestore::Live; };
			const int32 ReadsBefore = Source->NumDependentReads;

			ReplayFrom(RewindFrame);
			TestTrue(FString::Printf(TEXT("A replay up to the live slot handed captures' dependents, then had the source take its own back, once and last: %d calls, %d of them for its own"),
				Source->Restores.Num(), Source->Restores.FilterByPredicate(IsLive).Num()),
				Source->Restores.Num() >= 2 && IsLive(Source->Restores.Last()) && Source->Restores.FilterByPredicate(IsLive).Num() == 1);
			TestEqual(TEXT("The replay read no dependent of the source, which may be a capture's by then"), Source->NumDependentReads - ReadsBefore, 0);

			/** Cut short: the rewind alone, with no frame replayed up to the live slot. */
			Source->Restores.Reset();
			TArray<UObject*> Restored;
			TArray<UObject*> Skipped;
			StateCache->SetResimInProgress(true);
			StateCache->RewindAllToFrame(RewindFrame, Restored, Skipped, UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1);
			StateCache->SetResimInProgress(false);
			TestTrue(FString::Printf(TEXT("A replay cut short handed the rewind frame's dependent, then had the source take its own back: %d calls, %d of them for its own"),
				Source->Restores.Num(), Source->Restores.FilterByPredicate(IsLive).Num()),
				Source->Restores.Num() == 2 && !IsLive(Source->Restores[0]) && IsLive(Source->Restores[1]));
		});

		It("dependent transform back with the prediction", [this]()
		{
			/**
			 * A replay that is skipped or stops short puts the head's prediction back and replays no frame up to the live slot.
			 * The source takes its own dependent back with that prediction, so what is computed before the bracket closes reads it where it stands.
			 * Closing the bracket then has nothing left to hand back.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World), 4, RewindFrame))
			{
				return;
			}
			const auto IsLive = [](const FDependentSource::FRestore& Restore) { return Restore.Restore == FDependentSource::ERestore::Live; };
			const uint64 LiveSlotFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
			TArray<UObject*> Restored;
			TArray<UObject*> Skipped;
			StateCache->SetResimInProgress(true);
			StateCache->RewindAllToFrame(RewindFrame, Restored, Skipped, LiveSlotFrame);
			StateCache->RestorePredictedAtFrame(LiveSlotFrame, Restored);
			/** Read while the bracket is open and judged once it is closed, so a failure leaves the state cache out of the bracket. */
			const TArray<FDependentSource::FRestore> BeforeClose = Source->Restores;
			StateCache->SetResimInProgress(false);

			TestTrue(TEXT("The rewind restored the source"), Restored.Contains(Actor));
			TestTrue(FString::Printf(TEXT("The prediction put back had the source take its own dependent back, after the rewind frame's: %d calls before the bracket closed, %d of them for its own"),
				BeforeClose.Num(), BeforeClose.FilterByPredicate(IsLive).Num()),
				BeforeClose.Num() == 2 && !IsLive(BeforeClose[0]) && IsLive(BeforeClose[1]));
			TestEqual(TEXT("Closing the bracket handed nothing more back"), Source->Restores.Num(), BeforeClose.Num());
		});

		It("replay hands back the tag of each capture", [this]()
		{
			/**
			 * A capture taken under another dependent than the one in place recorded a transform in that dependent's space.
			 * A replay hands it back under the tag it was captured under, which is how the source tells.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World), 4, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from the rewind frame to the head"), Frames.Num() >= 2))
			{
				return;
			}
			/** Another dependent from here on, as a change of what the source follows that brought no state with it. */
			const FVector PresentLocation(-500.0, 0.0, 0.0);
			const uint32 CapturedTag = Source->DependentTag;
			const uint32 PresentTag = CapturedTag + 1;
			Source->DependentTag = PresentTag;
			Source->DependentTransform.SetLocation(PresentLocation);
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add({ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), CapturedTag });
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
		});

		It("dependent object gone comes back null", [this]()
		{
			/**
			 * A source may name the object its dependent follows, and a replay hands it back with the capture that read it.
			 * The record holds it weakly: once the object is gone a replay hands the same captures back with their transform and no object.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			AActor* Followed = SpawnTrackableActor(*Fixture.ClientContext.World, FVector(100.0, 900.0, 50.0));
			if (!Source.IsValid() || !TestNotNull(TEXT("The actor the dependent follows"), Followed))
			{
				return;
			}
			Source->DependentObject = Followed;
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World), 4, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from the rewind frame to the head"), Frames.Num() >= 2))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add({ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), Source->DependentTag, Followed });
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);

			/** The followed object goes, and the source names none from then on. */
			Followed->Destroy();
			Source->DependentObject = nullptr;
			Source->Restores.Reset();
			for (FDependentSource::FRestore& Restore : Expected)
			{
				Restore.DependentObject = nullptr;
			}
			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
		});

		It("replicated state moves the dependent record", [this]()
		{
			/**
			 * A replicated state that lands under another dependent than its capture recorded is in the new dependent's space,
			 * and so is every capture after it: their records take the dependent in place, and the captures before keep theirs.
			 * A payload copy tells nothing of what a state follows and moves no record.
			 */
			const FVector Location(100.0, 300.0, 50.0);
			const FVector PayloadLocation(100.0, 600.0, 50.0);
			AActor* Actor = nullptr;
			AActor* PayloadActor = nullptr;
			const TSharedPtr<FDependentSource> Sources[] = { TrackDependentSource(Location, Actor), TrackDependentSource(PayloadLocation, PayloadActor) };
			if (!Sources[0].IsValid() || !Sources[1].IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(Sources, CapturedX);
			/** Another dependent in place for both, then one state for each at the same frame: replication's and a payload copy. */
			const FVector PresentLocation(-500.0, 0.0, 0.0);
			const uint32 CapturedTag = Sources[0]->DependentTag;
			const uint32 PresentTag = CapturedTag + 1;
			for (const TSharedPtr<FDependentSource>& Source : Sources)
			{
				Source->DependentTag = PresentTag;
				Source->DependentTransform.SetLocation(PresentLocation);
			}
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(3, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			StateCache->TryConsumeAuthoritativeState(PayloadActor, ServerFrame, PayloadLocation, FQuat::Identity, nullptr, nullptr, nullptr, nullptr,
				IReplicatedMovementHandler::EChannel::Payload);
			/** The states sit in their slots: the replays they asked for are left out, the test runs its own from further back. */
			TArray<FCadenceGTResimTarget> Queued;
			StateCache->TakePendingGTResims(Queued);
			const uint64 LandedFrame = StateCache->SnapToCaptureFrame(LocalFrame);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(LandedFrame, 2, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			const TArray<uint64> PayloadFrames = CapturedFramesFrom(PayloadActor, RewindFrame);
			if (!TestTrue(FString::Printf(TEXT("Both sources hold captures on each side of the landed frame %llu"), static_cast<unsigned long long>(LandedFrame)),
				Frames.Num() >= 2 && Frames[0] < LandedFrame && Frames.Contains(LandedFrame) && PayloadFrames == Frames))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			TArray<FDependentSource::FRestore> PayloadExpected;
			for (const uint64 Frame : Frames)
			{
				const FDependentSource::FRestore Recorded = { FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), CapturedTag };
				const FDependentSource::FRestore Moved = { FTransform(PresentLocation), PresentTag };
				Expected.Add(Frame < LandedFrame ? Recorded : Moved);
				PayloadExpected.Add(Recorded);
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Sources[0], Frames, Expected);
			CheckRestores(*Sources[1], PayloadFrames, PayloadExpected);
		});

		It("capture that named no dependent hands none back", [this]()
		{
			/**
			 * A source may name a dependent at some captures and none at others.
			 * A replay hands each capture what it recorded: the dependent, or that the source named none.
			 * The captures a source holds from before it first named one count as naming none.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			/** None, then a dependent, then none again: a dozen captures of each. */
			TMap<uint64, double> UnnamedX;
			TMap<uint64, double> CapturedX;
			Source->bNamesDependent = false;
			CaptureMovingDependents(MakeArrayView(&Source, 1), UnnamedX);
			Source->bNamesDependent = true;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			Source->bNamesDependent = false;
			CaptureMovingDependents(MakeArrayView(&Source, 1), UnnamedX);
			TArray<uint64> NamedFrames;
			CapturedX.GetKeys(NamedFrames);
			NamedFrames.Sort();
			uint64 RewindFrame = 0;
			if (!TestTrue(TEXT("The source named a dependent at some captures"), NamedFrames.Num() > 0) || !FindCaptureBehind(NamedFrames[0], 3, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from before it named a dependent to after it named none again"),
				Frames.Num() >= 3 && Frames[0] < NamedFrames[0] && Frames.Contains(NamedFrames[0]) && Frames.Last() > NamedFrames.Last()))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				const double* NamedX = CapturedX.Find(Frame);
				Expected.Add(NamedX != nullptr ? FDependentSource::FRestore{ FTransform(FVector(*NamedX, 0.0, 0.0)), Source->DependentTag } : FDependentSource::FRestore{ FTransform::Identity, 0, nullptr, FDependentSource::ERestore::None });
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
		});

		It("replicated state records a dependent set or reset", [this]()
		{
			/**
			 * A replicated state may land with no dependent in place where its capture recorded one, or with one in place where it recorded none.
			 * Either is another dependent than the capture's.
			 * The captures from the landed one on take what is in place, and the captures before keep theirs.
			 * A source that had named no dependent before the landing holds its earlier captures as naming none.
			 */
			const FVector ResetLocation(100.0, 300.0, 50.0);
			const FVector SetLocation(100.0, 600.0, 50.0);
			AActor* ResetActor = nullptr;
			AActor* SetActor = nullptr;
			const TSharedPtr<FDependentSource> ResetSource = TrackDependentSource(ResetLocation, ResetActor);
			const TSharedPtr<FDependentSource> SetSource = TrackDependentSource(SetLocation, SetActor);
			if (!ResetSource.IsValid() || !SetSource.IsValid())
			{
				return;
			}
			SetSource->bNamesDependent = false;
			const TSharedPtr<FDependentSource> Sources[] = { ResetSource, SetSource };
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(Sources, CapturedX);
			/** The one names none from here on, the other names a dependent, then one replicated state for each at the same frame. */
			const FVector PresentLocation(-500.0, 0.0, 0.0);
			ResetSource->bNamesDependent = false;
			SetSource->bNamesDependent = true;
			SetSource->DependentTransform.SetLocation(PresentLocation);
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(3, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->TryConsumeAuthoritativeState(ResetActor, ServerFrame, ResetLocation, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			StateCache->TryConsumeAuthoritativeState(SetActor, ServerFrame, SetLocation, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			/** The states sit in their slots: the replays they asked for are left out, the test runs its own from further back. */
			TArray<FCadenceGTResimTarget> Queued;
			StateCache->TakePendingGTResims(Queued);
			const uint64 LandedFrame = StateCache->SnapToCaptureFrame(LocalFrame);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(LandedFrame, 2, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(ResetActor, RewindFrame);
			if (!TestTrue(FString::Printf(TEXT("Both sources hold captures on each side of the landed frame %llu"), static_cast<unsigned long long>(LandedFrame)),
				Frames.Num() >= 2 && Frames[0] < LandedFrame && Frames.Contains(LandedFrame) && CapturedFramesFrom(SetActor, RewindFrame) == Frames))
			{
				return;
			}
			TArray<FDependentSource::FRestore> ResetExpected;
			TArray<FDependentSource::FRestore> SetExpected;
			for (const uint64 Frame : Frames)
			{
				const FDependentSource::FRestore Recorded = { FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), ResetSource->DependentTag };
				const FDependentSource::FRestore InPlace = { FTransform(PresentLocation), SetSource->DependentTag };
				const FDependentSource::FRestore Unnamed = { FTransform::Identity, 0, nullptr, FDependentSource::ERestore::None };
				ResetExpected.Add(Frame < LandedFrame ? Recorded : Unnamed);
				SetExpected.Add(Frame < LandedFrame ? Unnamed : InPlace);
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*ResetSource, Frames, ResetExpected);
			CheckRestores(*SetSource, Frames, SetExpected);
		});

		It("dependent change lands at its server frame", [this]()
		{
			/**
			 * A change of what a source's state is relative to comes with the server frame it was made at, and with no state.
			 * The captures from the one that frame lands in on take the dependent in place, and the captures before keep theirs.
			 * It queues no resim: a replay that comes for another reason reads the frames against the right dependent.
			 * A source first captured after that frame has every capture it holds take the dependent in place.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			/** Tracked late: its first capture comes after the frame the change is stamped with. */
			AActor* LateActor = nullptr;
			const TSharedPtr<FDependentSource> LateSource = TrackDependentSource(FVector(100.0, 600.0, 50.0), LateActor);
			if (!LateSource.IsValid())
			{
				return;
			}
			/** A few captures of it, however many ticks they take. */
			const uint64 TrackedAtFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
			for (int32 Step = 0; UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) < TrackedAtFrame + 3 && Step < 60; ++Step)
			{
				Fixture.Tick(1);
			}
			/** Another dependent in place for both, as replication leaves it, and no state with it. */
			const FVector PresentLocation(-500.0, 0.0, 0.0);
			const uint32 CapturedTag = Source->DependentTag;
			const uint32 PresentTag = CapturedTag + 1;
			for (const TSharedPtr<FDependentSource>& Changed : { Source, LateSource })
			{
				Changed->DependentTag = PresentTag;
				Changed->DependentTransform.SetLocation(PresentLocation);
			}
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(6, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			TArray<FCadenceGTResimTarget> QueuedBefore;
			StateCache->TakePendingGTResims(QueuedBefore);
			StateCache->ConsumeAuthoritativeDependentChange(Actor, ServerFrame);
			StateCache->ConsumeAuthoritativeDependentChange(LateActor, ServerFrame);
			TArray<FCadenceGTResimTarget> Queued;
			StateCache->TakePendingGTResims(Queued);
			TestEqual(TEXT("A change of dependent queued no resim"), Queued.Num(), 0);

			const uint64 LandedFrame = StateCache->SnapToCaptureFrame(LocalFrame);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(LandedFrame, 2, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			const TArray<uint64> LateFrames = CapturedFramesFrom(LateActor, RewindFrame);
			if (!TestTrue(FString::Printf(TEXT("The first source holds captures on each side of the landed frame %llu, the late one only after it"), static_cast<unsigned long long>(LandedFrame)),
				Frames.Num() >= 2 && Frames[0] < LandedFrame && Frames.Contains(LandedFrame) && LateFrames.Num() >= 1 && LateFrames[0] > LandedFrame))
			{
				return;
			}
			const FDependentSource::FRestore Moved = { FTransform(PresentLocation), PresentTag };
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add(Frame < LandedFrame ? FDependentSource::FRestore{ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), CapturedTag } : Moved);
			}
			TArray<FDependentSource::FRestore> LateExpected;
			LateExpected.Init(Moved, LateFrames.Num());

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
			/** A replay from before a source's first capture leaves that source out: one from that capture hands it its own. */
			LateSource->Restores.Reset();
			ReplayFrom(LateFrames[0]);
			CheckRestores(*LateSource, LateFrames, LateExpected);
		});

		It("dependent change older than the history moves every record", [this]()
		{
			/**
			 * A change of what a source's state is relative to may be stamped with a frame from before the oldest capture held.
			 * Every capture held was then taken after it: all of them take the dependent in place.
			 */
			/**
			 * A server frame that maps to a frame with no capture held at or before it.
			 * It is counted back from the oldest capture's own, which the walk back from the head finds.
			 */
			const auto FindServerFrameBeforeEveryCapture = [this](int32& OutServerFrame)
			{
				const UWorld* ClientWorld = Fixture.ClientContext.World;
				const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
				uint64 OldestCapture = TNumericLimits<uint64>::Max();
				for (uint64 Frame = StateCache->FreshFrameAtOrBefore(Head); Frame != TNumericLimits<uint64>::Max(); Frame = (Frame > 0) ? StateCache->FreshFrameAtOrBefore(Frame - 1) : TNumericLimits<uint64>::Max())
				{
					OldestCapture = Frame;
				}
				for (int64 Back = 1; OldestCapture != TNumericLimits<uint64>::Max() && Back <= 16; ++Back)
				{
					int64 Candidate = 0;
					if (CadenceMode == UE::Cadence::Tests::ECadenceMode::FixedTick)
					{
						/** Fixed Tick maps through the tick offset, which the head's server frame carries. */
						Candidate = static_cast<int64>(UCadenceSubsystem::GetCadenceServerFrameNumber(ClientWorld)) - static_cast<int64>(Head - OldestCapture) - Back;
					}
					else
					{
						const FCadenceFrameMeta* Meta = StateCache->FindFrameMeta(OldestCapture);
						Candidate = (Meta != nullptr && Meta->ServerStamp > Back) ? UCadenceSubsystem::EncodeStamp(Meta->ServerStamp - Back, 0.0) : 0;
					}
					uint64 MappedFrame = 0;
					if (Candidate > 0 && StateCache->MapServerFrameToLocal(static_cast<int32>(Candidate), MappedFrame) && StateCache->FreshFrameAtOrBefore(MappedFrame) == TNumericLimits<uint64>::Max())
					{
						OutServerFrame = static_cast<int32>(Candidate);
						return true;
					}
				}
				return false;
			};
			/**
			 * Under the variable frame the first captures predate the clocks' stamps, and no stamp maps before them.
			 * The history turns over first.
			 */
			int32 ServerFrame = 0;
			for (int32 Turn = 0; !FindServerFrameBeforeEveryCapture(ServerFrame) && Turn < 40; ++Turn)
			{
				Fixture.Tick(16);
			}

			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			/** Another dependent in place, as replication leaves it, and no state with it. */
			const FVector PresentLocation(-500.0, 0.0, 0.0);
			const uint32 PresentTag = Source->DependentTag + 1;
			Source->DependentTag = PresentTag;
			Source->DependentTransform.SetLocation(PresentLocation);
			if (!TestTrue(TEXT("A server frame maps before the oldest capture held"), FindServerFrameBeforeEveryCapture(ServerFrame)))
			{
				return;
			}
			StateCache->ConsumeAuthoritativeDependentChange(Actor, ServerFrame);

			/** Every capture the source holds, from its first one. */
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, 0);
			if (!TestTrue(TEXT("The source holds captures up to the head"), Frames.Num() >= 2))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			Expected.Init({ FTransform(PresentLocation), PresentTag }, Frames.Num());

			ReplayFrom(Frames[0]);
			CheckRestores(*Source, Frames, Expected);
		});

		It("dependent change that cannot be filed moves no record", [this]()
		{
			/**
			 * A change that comes with no server frame cannot be filed at one, and a change for an object nothing tracks has no record to move.
			 * A replay then hands every capture the dependent it recorded.
			 */
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			AActor* Untracked = SpawnTrackableActor(*Fixture.ClientContext.World, FVector(100.0, 900.0, 50.0));
			if (!Source.IsValid() || !TestNotNull(TEXT("The actor nothing tracks"), Untracked))
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			/** Another dependent in place, as replication leaves it, and no state with it. */
			const uint32 CapturedTag = Source->DependentTag;
			Source->DependentTag = CapturedTag + 1;
			Source->DependentTransform.SetLocation(FVector(-500.0, 0.0, 0.0));
			uint64 LocalFrame = 0;
			int32 ServerFrame = 0;
			if (!FindStampedFrame(6, LocalFrame, ServerFrame))
			{
				AddError(TEXT("No recent client frame with a server stamp"));
				return;
			}
			StateCache->ConsumeAuthoritativeDependentChange(Actor, 0);
			StateCache->ConsumeAuthoritativeDependentChange(Actor, INDEX_NONE);
			StateCache->ConsumeAuthoritativeDependentChange(Untracked, ServerFrame);

			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(StateCache->SnapToCaptureFrame(LocalFrame), 2, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from the rewind frame to the head"), Frames.Num() >= 2))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add({ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), CapturedTag });
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
		});

		It("dependent restore cvar off", [this]()
		{
			/** The kill switch: the captures still record the dependent, and a replay hands nothing back. */
			Fixture.CVars.SetInt(TEXT("cadence.StateCache.RestoreDependentTransforms"), 0);
			const IConsoleVariable* RestoreCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.StateCache.RestoreDependentTransforms"));
			CADENCE_TEST_NOT_NULL(TEXT("cadence.StateCache.RestoreDependentTransforms exists"), RestoreCVar);
			if (!TestTrue(TEXT("cadence.StateCache.RestoreDependentTransforms reads 0"), RestoreCVar->GetInt() == 0))
			{
				return;
			}
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(FVector(100.0, 300.0, 50.0), Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World), 4, RewindFrame))
			{
				return;
			}
			ReplayFrom(RewindFrame);
			TestEqual(TEXT("With the cvar at 0 the replay handed no dependent transform back"), Source->Restores.Num(), 0);

			/** The cvar back at 1, the captures taken while it was 0 hand back what they recorded. */
			Fixture.CVars.SetInt(TEXT("cadence.StateCache.RestoreDependentTransforms"), 1);
			if (!TestTrue(TEXT("cadence.StateCache.RestoreDependentTransforms reads 1 again"), RestoreCVar->GetInt() == 1))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from the rewind frame to the head"), Frames.Num() >= 2))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add({ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), Source->DependentTag });
			}
			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
		});
	});

	// Only the variable frame has a skip test.
	// Only it keeps a replicated state for the payload's copy.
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

		It("kept replicated state moves no dependent record", [this]()
		{
			/**
			 * A replicated state kept for the payload's copy lands after its batch, when the dependent in place may be a later frame's.
			 * A change of dependent filed meanwhile holds from its own frame on.
			 * The captures before it, the kept state's included, keep what they recorded.
			 */
			/** Wide enough for the fixture's frames whatever their length: how long a state is kept is not what this test judges. */
			Fixture.CVars.SetString(TEXT("cadence.VariableFrame.TransformWaitsForPayloadSteps"), TEXT("4"));
			const IConsoleVariable* WaitCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.VariableFrame.TransformWaitsForPayloadSteps"));
			CADENCE_TEST_NOT_NULL(TEXT("cadence.VariableFrame.TransformWaitsForPayloadSteps exists"), WaitCVar);
			if (!TestTrue(TEXT("cadence.VariableFrame.TransformWaitsForPayloadSteps reads 4"), WaitCVar->GetFloat() == 4.0f))
			{
				return;
			}
			/** The first frames predate the clocks' stamps: the captures below are taken once a frame carries one, so each of them does. */
			uint64 PayloadLocal = 0;
			int32 PayloadServer = 0;
			for (int32 Step = 0; !FindStampedFrame(0, PayloadLocal, PayloadServer) && Step < 60; ++Step)
			{
				Fixture.Tick(1);
			}
			const FVector Location(100.0, 300.0, 50.0);
			AActor* Actor = nullptr;
			const TSharedPtr<FDependentSource> Source = TrackDependentSource(Location, Actor);
			if (!Source.IsValid())
			{
				return;
			}
			TMap<uint64, double> CapturedX;
			CaptureMovingDependents(MakeArrayView(&Source, 1), CapturedX);
			/** Three frames, oldest first: the payload stream's, the kept state's right after it, and the change's. */
			uint64 KeptLocal = 0;
			uint64 ChangeLocal = 0;
			int32 KeptServer = 0;
			int32 ChangeServer = 0;
			if (!TestTrue(TEXT("A stamped client frame 8 frames back, for the payload stream"), FindStampedFrame(8, PayloadLocal, PayloadServer))
				|| !TestTrue(TEXT("A stamped client frame 7 frames back, for the kept state"), FindStampedFrame(7, KeptLocal, KeptServer))
				|| !TestTrue(TEXT("A stamped client frame 3 frames back, for the change"), FindStampedFrame(3, ChangeLocal, ChangeServer)))
			{
				return;
			}
			const uint64 KeptFrame = StateCache->SnapToCaptureFrame(KeptLocal);
			const uint64 ChangeFrame = StateCache->SnapToCaptureFrame(ChangeLocal);
			if (!TestTrue(FString::Printf(TEXT("The three server frames come in order (%d, %d, %d) and the kept state's capture %llu is before the change's %llu"), PayloadServer, KeptServer, ChangeServer,
				static_cast<unsigned long long>(KeptFrame), static_cast<unsigned long long>(ChangeFrame)), PayloadServer < KeptServer && KeptServer < ChangeServer && KeptFrame < ChangeFrame))
			{
				return;
			}
			/** A payload copy: the source's state arrives along the payload from here, and the stream stands at that frame. */
			StateCache->TryConsumeAuthoritativeState(Actor, PayloadServer, Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr, IReplicatedMovementHandler::EChannel::Payload);
			Corrections.Reset();
			TestTrue(TEXT("The replicated state of the next frame is claimed"), StateCache->TryConsumeAuthoritativeState(Actor, KeptServer, Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr));
			if (!TestTrue(TEXT("It is kept for the payload's copy"), Corrections.Num() == 1 && Corrections[0].Dropped == ECadenceDroppedArrival::LeftToPayload && Corrections[0].ServerFrame == KeptServer))
			{
				return;
			}
			/** Another dependent in place, filed at the later frame, as the batch of that frame leaves it. */
			const FVector PresentLocation(-500.0, 0.0, 0.0);
			const uint32 CapturedTag = Source->DependentTag;
			const uint32 PresentTag = CapturedTag + 1;
			Source->DependentTag = PresentTag;
			Source->DependentTransform.SetLocation(PresentLocation);
			StateCache->ConsumeAuthoritativeDependentChange(Actor, ChangeServer);
			/** The replicated state of that batch lands the kept one first. */
			const uint64 LandedBefore = StateCache->GetCounters().NumReplicationLandedAfterPayloadWait;
			StateCache->TryConsumeAuthoritativeState(Actor, ChangeServer, Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			if (!TestEqual(TEXT("The newer replicated state landed the kept one"), StateCache->GetCounters().NumReplicationLandedAfterPayloadWait, LandedBefore + 1))
			{
				return;
			}
			/** The states sit in their slots: the replays they asked for are left out, the test runs its own from further back. */
			TArray<FCadenceGTResimTarget> Queued;
			StateCache->TakePendingGTResims(Queued);
			uint64 RewindFrame = 0;
			if (!FindCaptureBehind(KeptFrame, 2, RewindFrame))
			{
				return;
			}
			const TArray<uint64> Frames = CapturedFramesFrom(Actor, RewindFrame);
			if (!TestTrue(TEXT("The source holds captures from before the kept state's frame to after the change's"),
				Frames.Num() >= 3 && Frames[0] < KeptFrame && Frames.Contains(KeptFrame) && Frames.Contains(ChangeFrame)))
			{
				return;
			}
			TArray<FDependentSource::FRestore> Expected;
			for (const uint64 Frame : Frames)
			{
				Expected.Add(Frame < ChangeFrame ? FDependentSource::FRestore{ FTransform(FVector(CapturedX.FindRef(Frame), 0.0, 0.0)), CapturedTag } : FDependentSource::FRestore{ FTransform(PresentLocation), PresentTag });
			}

			ReplayFrom(RewindFrame);
			CheckRestores(*Source, Frames, Expected);
		});
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR

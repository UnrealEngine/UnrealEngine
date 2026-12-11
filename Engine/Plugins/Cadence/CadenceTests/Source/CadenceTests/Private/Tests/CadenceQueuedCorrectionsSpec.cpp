// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec
{
	/** How far the server's state lies from where the client holds the actor. */
	static const FVector ServerOffset(200.0, 0.0, 0.0);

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

/** A correction the client has queued is served, or delivered from the server's last state, when the resim it waited for cannot run: an aborted resim, a history that starts over, a disengage. */
BEGIN_DEFINE_CADENCE_SPEC(FCadenceQueuedCorrectionsSpec, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.Tests.StateCache.QueuedCorrections", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UCadenceStateCacheSubsystem* StateCache = nullptr;

	virtual bool SetUpWorlds() override;
	/** A recent client frame whose slot has a server stamp, and the server frame that maps onto it; false if none. */
	bool FindStampedFrame(int32 FramesBack, uint64& OutLocalFrame, int32& OutServerFrame) const;
	/** A tracked client actor at Location with a server state ServerOffset away landed a few frames back, so its correction is queued; null with an error when that fails. */
	AActor* SpawnWithQueuedCorrection(const FVector& Location, uint64& OutLocalFrame, int32 FramesBack = 2);
	void TestAbortedResim();
	void TestHistoryReset();
	void TestDisengage();
	void TestDisengageMidSpread();
	void TestUnconfirmedAtDisengage();
END_DEFINE_CADENCE_SPEC(FCadenceQueuedCorrectionsSpec)

bool FCadenceQueuedCorrectionsSpec::SetUpWorlds()
{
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
	return true;
}

bool FCadenceQueuedCorrectionsSpec::FindStampedFrame(int32 FramesBack, uint64& OutLocalFrame, int32& OutServerFrame) const
{
	const UWorld* ClientWorld = Fixture.ClientContext.World;
	const uint64 Current = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
	/** The fixed tick maps server to local frames through the tick offset; no slot carries a stamp. */
	if (CadenceMode == UE::Cadence::Tests::ECadenceMode::FixedTick)
	{
		const uint64 CurrentServer = UCadenceSubsystem::GetCadenceServerFrameNumber(ClientWorld);
		if (CurrentServer <= static_cast<uint64>(FramesBack))
		{
			return false;
		}
		OutServerFrame = static_cast<int32>(CurrentServer - static_cast<uint64>(FramesBack));
		return StateCache->MapServerFrameToLocal(OutServerFrame, OutLocalFrame);
	}
	const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
	for (int32 Back = FramesBack; Back < FramesBack + 8 && static_cast<uint64>(Back) < Current; ++Back)
	{
		const FCadenceFrameMeta* Meta = StateCache->FindFrameMeta(Current - Back);
		if (Meta == nullptr || Meta->ServerStamp == INDEX_NONE || StepSeconds <= 0.0)
		{
			continue;
		}
		OutServerFrame = static_cast<int32>(UCadenceSubsystem::EncodeStamp(Meta->ServerStamp, Meta->CarrySeconds / StepSeconds));
		if (StateCache->MapServerFrameToLocal(OutServerFrame, OutLocalFrame))
		{
			return true;
		}
	}
	return false;
}

AActor* FCadenceQueuedCorrectionsSpec::SpawnWithQueuedCorrection(const FVector& Location, uint64& OutLocalFrame, int32 FramesBack)
{
	using namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec;

	AActor* Actor = SpawnTrackableActor(*Fixture.ClientContext.World, Location);
	if (Actor == nullptr || StateCache->RegisterActorSource(Actor) == INDEX_NONE)
	{
		AddError(TEXT("Couldn't track an actor on the client"));
		return nullptr;
	}
	Fixture.Tick(10 + FramesBack);
	int32 ServerFrame = 0;
	FCadenceSourceState Captured;
	if (!FindStampedFrame(FramesBack, OutLocalFrame, ServerFrame) || !StateCache->ReadCapturedState(Actor, OutLocalFrame, Captured))
	{
		AddError(TEXT("No recent client frame with a server stamp and a capture of the actor"));
		return nullptr;
	}
	StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, Location + ServerOffset, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
	return Actor;
}

void FCadenceQueuedCorrectionsSpec::TestAbortedResim()
{
	using namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec;

	UWorld* ClientWorld = Fixture.ClientContext.World;
	const FVector EarlyLocation(100.0, 0.0, 50.0);
	const FVector LateLocation(100.0, 500.0, 50.0);

	/** The early actor is tracked first, so its captures reach back to frames the late one has none for. */
	AActor* Early = SpawnTrackableActor(*ClientWorld, EarlyLocation);
	AActor* Parent = SpawnTrackableActor(*ClientWorld, EarlyLocation + FVector(0.0, 0.0, 300.0));
	if (Early == nullptr || Parent == nullptr || StateCache->RegisterActorSource(Early) == INDEX_NONE)
	{
		AddError(TEXT("Couldn't track the early actor on the client"));
		return;
	}
	Fixture.Tick(12);
	const uint64 EarlyFrame = StateCache->FreshFrameAtOrBefore(UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) - 1);
	uint64 LateFrame = 0;
	AActor* Late = SpawnWithQueuedCorrection(LateLocation, LateFrame);
	if (Late == nullptr)
	{
		return;
	}
	FCadenceSourceState Captured;
	if (!TestTrue(TEXT("the early actor holds a capture at its frame, the late one does not, and the late one's correction is at a later frame"),
		EarlyFrame != TNumericLimits<uint64>::Max() && EarlyFrame < LateFrame && StateCache->ReadCapturedState(Early, EarlyFrame, Captured) && !StateCache->ReadCapturedState(Late, EarlyFrame, Captured)))
	{
		return;
	}

	/** The early actor's correction is queued at its frame, and then the actor is attached: a rewind to that frame restores nothing. */
	FCadenceGTResimTarget EarlyTarget;
	EarlyTarget.Object = Early;
	EarlyTarget.LocalFrame = EarlyFrame;
	StateCache->RequeuePendingGTResims(MakeArrayView(&EarlyTarget, 1));
	Early->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
	AddExpectedMessagePlain(TEXT("GT resim ABORTED"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("DROPPED OUT OF tracking"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	/** Fixed Tick alone has a physics resim to go on with once the replay is declined. */
	AddExpectedMessagePlain(TEXT("GT replay DECLINED"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	Fixture.Tick(6);

	const FVector LateNow = Late->GetActorLocation();
	AddInfo(FString::Printf(TEXT("QUEUEDABORT|%s|early lf=%llu late lf=%llu|late actor at %s, server %s"), LexToString(CadenceMode),
		static_cast<unsigned long long>(EarlyFrame), static_cast<unsigned long long>(LateFrame), *LateNow.ToString(), *(LateLocation + ServerOffset).ToString()));
	TestTrue(FString::Printf(TEXT("the late actor is corrected to the server's state all the same: at %s"), *LateNow.ToString()), LateNow.Equals(LateLocation + ServerOffset, 0.01));
}

void FCadenceQueuedCorrectionsSpec::TestHistoryReset()
{
	using namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec;

	UWorld* ClientWorld = Fixture.ClientContext.World;
	UCadenceSubsystem* Cadence = ClientWorld->GetSubsystem<UCadenceSubsystem>();
	const FVector Location(100.0, 0.0, 50.0);
	uint64 LocalFrame = 0;
	AActor* Actor = SpawnWithQueuedCorrection(Location, LocalFrame);
	if (Actor == nullptr || Cadence == nullptr)
	{
		return;
	}

	/** What a changed physics step or history depth tells the subsystems: the frame-keyed history starts over. */
	AddExpectedMessagePlain(TEXT("the oldest the state rings can restore"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Cadence->OnHistoryBudgetChanged().Broadcast();
	Fixture.Tick(6);

	const FVector Now = Actor->GetActorLocation();
	AddInfo(FString::Printf(TEXT("QUEUEDRESET|%s|correction at lf=%llu|actor at %s, server %s"), LexToString(CadenceMode),
		static_cast<unsigned long long>(LocalFrame), *Now.ToString(), *(Location + ServerOffset).ToString()));
	TestTrue(FString::Printf(TEXT("the actor takes the server's last state at the head: at %s"), *Now.ToString()), Now.Equals(Location + ServerOffset, 0.01));
}

void FCadenceQueuedCorrectionsSpec::TestDisengage()
{
	using namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec;

	UWorld* ClientWorld = Fixture.ClientContext.World;
	UCadenceSubsystem* Cadence = ClientWorld->GetSubsystem<UCadenceSubsystem>();
	const FVector Location(100.0, 0.0, 50.0);
	uint64 LocalFrame = 0;
	AActor* Actor = SpawnWithQueuedCorrection(Location, LocalFrame);
	if (Actor == nullptr || Cadence == nullptr)
	{
		return;
	}

	Cadence->Disengage();

	const FVector Now = Actor->GetActorLocation();
	AddInfo(FString::Printf(TEXT("QUEUEDDISENGAGE|%s|correction at lf=%llu|actor at %s, server %s"), LexToString(CadenceMode),
		static_cast<unsigned long long>(LocalFrame), *Now.ToString(), *(Location + ServerOffset).ToString()));
	TestFalse(TEXT("the client stopped running Cadence"), UCadenceSubsystem::IsRunning(ClientWorld));
	TestTrue(FString::Printf(TEXT("the actor stands on the server's last state: at %s"), *Now.ToString()), Now.Equals(Location + ServerOffset, 0.01));
}

void FCadenceQueuedCorrectionsSpec::TestDisengageMidSpread()
{
	using namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec;

	Fixture.CVars.SetInt(TEXT("cadence.Resim.ResimSpread.Enable"), 1);
	Fixture.CVars.SetInt(TEXT("cadence.Resim.ResimSpread.ForceSlices"), 3);
	UWorld* ClientWorld = Fixture.ClientContext.World;
	UCadenceSubsystem* Cadence = ClientWorld->GetSubsystem<UCadenceSubsystem>();
	const FVector Location(100.0, 0.0, 50.0);
	uint64 LocalFrame = 0;
	/** Far enough back for the resim to take more than one slice. */
	AActor* Actor = SpawnWithQueuedCorrection(Location, LocalFrame, 6);
	if (Actor == nullptr || Cadence == nullptr)
	{
		return;
	}

	/** The first slice corrects the history behind it and leaves the head as the client predicted it. */
	Fixture.Tick(1);
	const bool bInFlight = Cadence->GetDriverStats().bResimSpreadInFlight;
	const FVector MidSpread = Actor->GetActorLocation();
	Cadence->Disengage();

	const FVector Now = Actor->GetActorLocation();
	AddInfo(FString::Printf(TEXT("SPREADDISENGAGE|%s|correction at lf=%llu|in flight %d|actor at %s before, %s after, server %s"), LexToString(CadenceMode),
		static_cast<unsigned long long>(LocalFrame), bInFlight ? 1 : 0, *MidSpread.ToString(), *Now.ToString(), *(Location + ServerOffset).ToString()));
	TestTrue(TEXT("the Variable frame's resim was in flight as a ResimSpread when Cadence disengaged"), bInFlight || CadenceMode == UE::Cadence::Tests::ECadenceMode::FixedTick);
	TestFalse(TEXT("the client stopped running Cadence"), UCadenceSubsystem::IsRunning(ClientWorld));
	TestTrue(FString::Printf(TEXT("the actor stands on the server's last state: at %s"), *Now.ToString()), Now.Equals(Location + ServerOffset, 0.01));
}

void FCadenceQueuedCorrectionsSpec::TestUnconfirmedAtDisengage()
{
	using namespace UE::Cadence::Tests::Private::QueuedCorrectionsSpec;

	Fixture.CVars.SetInt(TEXT("cadence.StateCache.MispredictTimeout.Enable"), 1);
	UWorld* ClientWorld = Fixture.ClientContext.World;
	UCadenceSubsystem* Cadence = ClientWorld->GetSubsystem<UCadenceSubsystem>();
	const FVector Location(100.0, 0.0, 50.0);
	const FVector ServerLocation = Location + ServerOffset;
	const FVector PredictedLocation = ServerLocation + FVector(0.0, 400.0, 0.0);
	uint64 LocalFrame = 0;
	AActor* Actor = SpawnWithQueuedCorrection(Location, LocalFrame);
	if (Actor == nullptr || Cadence == nullptr)
	{
		return;
	}
	/** The correction is served, and the server is heard a second time with the same state: a source that cannot say what the server sends is judged once it was heard twice. */
	Fixture.Tick(6);
	int32 ServerFrame = 0;
	if (!FindStampedFrame(2, LocalFrame, ServerFrame))
	{
		AddError(TEXT("No recent client frame with a server stamp for the second state"));
		return;
	}
	StateCache->TryConsumeAuthoritativeState(Actor, ServerFrame, ServerLocation, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
	Fixture.Tick(4);
	if (!TestTrue(FString::Printf(TEXT("the actor stands on the server's state before the client's own change: at %s"), *Actor->GetActorLocation().ToString()), Actor->GetActorLocation().Equals(ServerLocation, 0.01)))
	{
		return;
	}

	/** The client's own change, which the server never makes and so never sends; no correction is queued for it. */
	Actor->SetActorLocation(PredictedLocation);
	Cadence->Disengage();

	const FVector Now = Actor->GetActorLocation();
	AddInfo(FString::Printf(TEXT("UNCONFIRMEDDISENGAGE|%s|actor at %s, predicted %s, server %s"), LexToString(CadenceMode), *Now.ToString(), *PredictedLocation.ToString(), *ServerLocation.ToString()));
	TestFalse(TEXT("the client stopped running Cadence"), UCadenceSubsystem::IsRunning(ClientWorld));
	TestTrue(FString::Printf(TEXT("the actor is back on the last state the server sent: at %s"), *Now.ToString()), Now.Equals(ServerLocation, 0.01));
}

void FCadenceQueuedCorrectionsSpec::Define()
{
	AfterEach([this]()
	{
		StateCache = nullptr;
		Fixture.TearDown();
	});

	DefineForEachCadenceMode([this]()
	{
		It("a resim that restores nothing at its rewind frame leaves a later frame's correction queued, and the next resim serves it", [this]() { TestAbortedResim(); });
		It("a correction queued when the history starts over is delivered at the head from the server's last state", [this]() { TestHistoryReset(); });
		It("a correction queued when Cadence disengages is applied from the server's last state", [this]() { TestDisengage(); });
		It("a correction a ResimSpread holds when Cadence disengages is applied from the server's last state", [this]() { TestDisengageMidSpread(); });
		It("a predicted state the server never confirmed is put back on the server's last state when Cadence disengages", [this]() { TestUnconfirmedAtDisengage(); });
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR

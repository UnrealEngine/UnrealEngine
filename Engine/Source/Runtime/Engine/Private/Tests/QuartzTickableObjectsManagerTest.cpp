// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Sound/QuartzQuantizationUtilities.h"
#include "Sound/QuartzSubscription.h"

namespace QuartzTickableObjectsManagerTest
{
	// The bridge Resolve is a plain function pointer, so the redirect target is held in a file-scope weak ptr.
	static TWeakPtr<FQuartzTickableObjectsManager> GTestManagerWeak;

	static TWeakPtr<FQuartzTickableObjectsManager> ResolveTestManager(const UWorld* /*InWorld*/)
	{
		return GTestManagerWeak;
	}

	// Subscriber that removes itself from the manager during QuartzTick() (ShouldUnsubscribe -> QuartzUnsubscribe),
	// which is exactly the re-entrant mutation that used to walk the limited-update branch off the end of the array.
	class FTestQuartzTickableObject : public FQuartzTickableObject
	{
	public:
		bool bShouldUnsubscribe = false;

	protected:
		virtual bool ShouldUnsubscribe() override { return bShouldUnsubscribe; }
	};
}

// Regression test for FQuartzTickableObjectsManager::Tick(): in the amortized "limited" branch a subscriber that
// unsubscribes during its own QuartzTick() shrinks the live array. With a stale subscriber count that walk read
// past the end. This drives that exact scenario (limit < count, every subscriber self-unsubscribes).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuartzTickableObjectsManagerReentrantUnsubscribeTest,
	"System.Engine.Audio.Quartz.TickableObjectsManagerReentrantUnsubscribe",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FQuartzTickableObjectsManagerReentrantUnsubscribeTest::RunTest(const FString& Parameters)
{
	using namespace QuartzTickableObjectsManagerTest;

	IConsoleVariable* MaxPerTickCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.Quartz.MaxSubscribersToUpdatePerTick"));
	if (!TestNotNull(TEXT("au.Quartz.MaxSubscribersToUpdatePerTick cvar exists"), MaxPerTickCVar))
	{
		return false;
	}

	const int32 OldMaxPerTick = MaxPerTickCVar->GetInt();
	FQuartzTickableObjectManagerBridge::FResolveFn OldResolve = GetQuartzTickableObjectManagerBridge().Resolve;

	// Limit (3) < subscriber count (4) forces the limited branch.
	constexpr int32 NumSubscribers = 4;
	MaxPerTickCVar->Set(3, ECVF_SetByCode);

	TSharedPtr<FQuartzTickableObjectsManager> Manager = MakeShared<FQuartzTickableObjectsManager>();
	GTestManagerWeak = Manager;
	GetQuartzTickableObjectManagerBridge().Resolve = &ResolveTestManager;

	// FQuartzTickableObject::Init only needs a non-null world; our Resolve ignores it.
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false);
	World->AddToRoot();

	TArray<TUniquePtr<FTestQuartzTickableObject>> Subscribers;
	for (int32 Index = 0; Index < NumSubscribers; ++Index)
	{
		TUniquePtr<FTestQuartzTickableObject> Subscriber = MakeUnique<FTestQuartzTickableObject>();
		Subscriber->bShouldUnsubscribe = true;
		Subscriber->Init(World);
		Subscribers.Add(MoveTemp(Subscriber));
	}

	TestTrue(TEXT("manager is tickable with subscribers registered"), Manager->IsTickable());

	// Each Tick removes subscribers mid-walk; a few ticks drain them all. Before the fix this read out of bounds.
	for (int32 TickIndex = 0; TickIndex < NumSubscribers; ++TickIndex)
	{
		Manager->Tick(0.0f);
	}

	TestFalse(TEXT("all subscribers unsubscribed; manager no longer tickable"), Manager->IsTickable());

	// Restore global state before destroying the subscribers/world.
	GetQuartzTickableObjectManagerBridge().Resolve = OldResolve;
	GTestManagerWeak.Reset();
	MaxPerTickCVar->Set(OldMaxPerTick, ECVF_SetByCode);

	Subscribers.Empty();
	Manager.Reset();

	World->RemoveFromRoot();
	World->DestroyWorld(false);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

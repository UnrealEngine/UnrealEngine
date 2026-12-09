// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCoreTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "RuntimeEditCore/RuntimeEditLocks.h"
#include "RuntimeEditCore/RuntimeEditOperationHandler.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

BEGIN_DEFINE_SPEC(FRuntimeEditLocksSpec, "RuntimeEdit.Core.Locks", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UWorld> World;
	ULevel* Level = nullptr;
END_DEFINE_SPEC(FRuntimeEditLocksSpec)

void FRuntimeEditLocksSpec::Define()
{
	using namespace UE::RuntimeEdit;
	using namespace UE::RuntimeEdit::Test;

	BeforeEach([this]()
	{
		// A world only as an identity: nothing initializes, ticks or spawns into it.
		World.Reset(NewObject<UWorld>(GetTransientPackage()));
		Level = MakeLevel(*World, *World);
	});

	AfterEach([this]()
	{
		Level = nullptr;
		World.Reset();
	});

	Describe(TEXT("FLockHolder"), [this]()
	{
		It(TEXT("equals a holder of the same kind and id only"), [this]()
		{
			const APlayerController* First = MakePlayer(*World);
			const APlayerController* Second = MakePlayer(*World);
			const FGuid BatchId = FGuid::NewGuid();
			const FLockHolder FirstPlayerHolder = FLockHolder::MakePlayer(*First->PlayerState);
			const FLockHolder EditorHolder = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.User"));
			const FLockHolder BatchHolder = FLockHolder::MakeBatch(BatchId);

			TestTrue(TEXT("Same player"), FirstPlayerHolder == FLockHolder::MakePlayer(*First->PlayerState));
			TestFalse(TEXT("Another player"), FirstPlayerHolder == FLockHolder::MakePlayer(*Second->PlayerState));
			TestTrue(TEXT("Same editor"), EditorHolder == FLockHolder::MakeEditor(TEXT("RuntimeEditTest.User")));
			TestFalse(TEXT("An editor id differing in case"), EditorHolder == FLockHolder::MakeEditor(TEXT("RuntimeEditTest.user")));
			TestTrue(TEXT("Same batch"), BatchHolder == FLockHolder::MakeBatch(BatchId));
			TestFalse(TEXT("Another kind with the same id"), BatchHolder == FLockHolder::MakeEditor(BatchId.ToString()));
			TestFalse(TEXT("Unset by default"), FLockHolder().IsSet());
		});

		It(TEXT("is the requester's player or, for an editor with no player, its accountable id, and unset otherwise"), [this]()
		{
			APlayerController* PlayerController = MakePlayer(*World);
			const FLockHolder PlayerHolder = FLockHolder::MakePlayer(*PlayerController->PlayerState);

			FRuntimeEditRequester PlayerRequester;
			PlayerRequester.Origin = ERuntimeEditOrigin::PlayerConnection;
			PlayerRequester.PlayerController = PlayerController;
			FRuntimeEditRequester EditorRequester;
			EditorRequester.Origin = ERuntimeEditOrigin::EditorConnection;
			EditorRequester.AccountableId = TEXT("RuntimeEditTest.User");
			FRuntimeEditRequester EditorWithPlayer = EditorRequester;
			EditorWithPlayer.PlayerController = PlayerController;
			FRuntimeEditRequester SystemRequester;
			SystemRequester.Origin = ERuntimeEditOrigin::System;
			SystemRequester.AccountableId = TEXT("RuntimeEditTest.Game");

			TestTrue(TEXT("Player"), FLockHolder::ForRequester(PlayerRequester) == PlayerHolder);
			TestTrue(TEXT("Editor"), FLockHolder::ForRequester(EditorRequester) == FLockHolder::MakeEditor(TEXT("RuntimeEditTest.User")));
			TestTrue(TEXT("Editor with a player"), FLockHolder::ForRequester(EditorWithPlayer) == PlayerHolder);
			TestFalse(TEXT("System"), FLockHolder::ForRequester(SystemRequester).IsSet());

			PlayerController->PlayerState = nullptr;
			TestFalse(TEXT("A player with no player state"), FLockHolder::ForRequester(PlayerRequester).IsSet());
		});
	});

	Describe(TEXT("FindEditParent"), [this]()
	{
		It(TEXT("follows actor attachment, and gives a component its actor"), [this]()
		{
			AActor* Parent = NewObject<AActor>(Level);
			AActor* Child = NewObject<AActor>(Level);
			USceneComponent* ParentRoot = NewObject<USceneComponent>(Parent);
			USceneComponent* ChildRoot = NewObject<USceneComponent>(Child);
			Parent->SetRootComponent(ParentRoot);
			Child->SetRootComponent(ChildRoot);
			ChildRoot->SetupAttachment(ParentRoot);

			TestTrue(TEXT("An attached actor"), FindEditParent(*Child) == Parent);
			TestNull(TEXT("An actor attached to nothing"), FindEditParent(*Parent));
			TestTrue(TEXT("A component"), FindEditParent(*ChildRoot) == Child);
		});

		It(TEXT("asks a registered resolver first, and core's rule for what it does not know"), [this]()
		{
			AActor* Parent = NewObject<AActor>(Level);
			AActor* Child = NewObject<AActor>(Level);
			{
				FScopedFakeParents Parents;
				Parents.Parents.Add(Child, Parent);

				TestTrue(TEXT("The resolver's answer"), FindEditParent(*Child) == Parent);
				TestNull(TEXT("Core's rule for the rest"), FindEditParent(*Parent));
			}
			TestNull(TEXT("Not asked once unregistered"), FindEditParent(*Child));
		});

		It(TEXT("lets a resolver say that an object it knows has no parent, over core's rule"), [this]()
		{
			AActor* Parent = NewObject<AActor>(Level);
			AActor* Child = NewObject<AActor>(Level);
			USceneComponent* ParentRoot = NewObject<USceneComponent>(Parent);
			USceneComponent* ChildRoot = NewObject<USceneComponent>(Child);
			Parent->SetRootComponent(ParentRoot);
			Child->SetRootComponent(ChildRoot);
			ChildRoot->SetupAttachment(ParentRoot);
			FScopedFakeLockSource Locks;
			Locks.Locks.Add(Parent, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other")));
			FScopedFakeParents Parents;
			Parents.Roots.Add(Child);

			TestNull(TEXT("No parent"), FindEditParent(*Child));
			TestFalse(TEXT("Not blocked by what it is attached to"), FindLockBlocker(*World, *Child, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")), EEditEffect::Modify).IsSet());
		});
	});

	Describe(TEXT("FLockQuery"), [this]()
	{
		It(TEXT("blocks a subject someone else holds, never the holder's own"), [this]()
		{
			FScopedFakeLockSource Locks;
			AActor* Door = NewObject<AActor>(Level);
			const FLockHolder Self = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self"));
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));

			TestFalse(TEXT("Nothing locked"), FindLockBlocker(*World, *Door, Self, EEditEffect::Modify).IsSet());

			Locks.Locks.Add(Door, Other);
			TestTrue(TEXT("Held by someone else"), FindLockBlocker(*World, *Door, Self, EEditEffect::Modify) == Other);

			Locks.Locks.Add(Door, Self);
			TestFalse(TEXT("Held by the holder"), FindLockBlocker(*World, *Door, Self, EEditEffect::Modify).IsSet());
		});

		It(TEXT("blocks a subject under or over one someone else holds, and a create only under it"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* Frame = NewObject<AActor>(Level);
			AActor* Door = NewObject<AActor>(Level);
			AActor* Knob = NewObject<AActor>(Level);
			AActor* Elsewhere = NewObject<AActor>(Level);
			Parents.Parents.Add(Door, Frame);
			Parents.Parents.Add(Knob, Door);
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));
			Locks.Locks.Add(Door, Other);

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			TestTrue(TEXT("Under it"), Query.FindBlocker(*Knob, EEditEffect::Modify) == Other);
			TestTrue(TEXT("Over it"), Query.FindBlocker(*Frame, EEditEffect::Transform) == Other);
			TestTrue(TEXT("Deleting it"), Query.FindBlocker(*Door, EEditEffect::Delete) == Other);
			TestTrue(TEXT("Creating under it"), Query.FindBlocker(*Knob, EEditEffect::Create) == Other);
			TestFalse(TEXT("Creating over it"), Query.FindBlocker(*Frame, EEditEffect::Create).IsSet());
			TestFalse(TEXT("Elsewhere"), Query.FindBlocker(*Elsewhere, EEditEffect::Modify).IsSet());
		});

		It(TEXT("blocks a holder that is unset for any lock, and ignores a lock that names no holder"), [this]()
		{
			FScopedFakeLockSource Locks;
			AActor* Door = NewObject<AActor>(Level);
			AActor* Gate = NewObject<AActor>(Level);
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));
			Locks.Locks.Add(Door, Other);
			Locks.Locks.Add(Gate, FLockHolder());

			TestTrue(TEXT("No holder"), FindLockBlocker(*World, *Door, FLockHolder(), EEditEffect::Modify) == Other);
			TestFalse(TEXT("A lock with no holder"), FindLockBlocker(*World, *Gate, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")), EEditEffect::Modify).IsSet());
		});

		It(TEXT("ends a walk through edit parents that a resolver made into a cycle"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* First = NewObject<AActor>(Level);
			AActor* Second = NewObject<AActor>(Level);
			AActor* Locked = NewObject<AActor>(Level);
			Parents.Parents.Add(First, Second);
			Parents.Parents.Add(Second, First);
			Locks.Locks.Add(Locked, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other")));
			Locks.Locks.Add(Second, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			TestFalse(TEXT("Nothing blocks, and the walk ends"), Query.FindBlocker(*First, EEditEffect::Modify).IsSet());
		});

		It(TEXT("ends the walk it makes when gathering a lock held inside a cycle of edit parents"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* First = NewObject<AActor>(Level);
			AActor* Second = NewObject<AActor>(Level);
			AActor* Elsewhere = NewObject<AActor>(Level);
			Parents.Parents.Add(First, Second);
			Parents.Parents.Add(Second, First);
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));
			Locks.Locks.Add(First, Other);

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			TestFalse(TEXT("Made, and nothing blocks an object outside the cycle"), Query.FindBlocker(*Elsewhere, EEditEffect::Modify).IsSet());
			TestTrue(TEXT("The other member of the cycle is blocked"), Query.FindBlocker(*Second, EEditEffect::Modify) == Other);
		});

		It(TEXT("treats a duplicate like the other edits that carry children: blocked under or over a lock"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* Frame = NewObject<AActor>(Level);
			AActor* Door = NewObject<AActor>(Level);
			AActor* Knob = NewObject<AActor>(Level);
			Parents.Parents.Add(Door, Frame);
			Parents.Parents.Add(Knob, Door);
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));
			Locks.Locks.Add(Door, Other);

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			TestTrue(TEXT("Under it"), Query.FindBlocker(*Knob, EEditEffect::Duplicate) == Other);
			TestTrue(TEXT("Over it"), Query.FindBlocker(*Frame, EEditEffect::Duplicate) == Other);
		});

		It(TEXT("reaches a lock two levels up or two levels down"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* Frame = NewObject<AActor>(Level);
			AActor* Door = NewObject<AActor>(Level);
			AActor* Knob = NewObject<AActor>(Level);
			Parents.Parents.Add(Door, Frame);
			Parents.Parents.Add(Knob, Door);
			const FLockHolder Self = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self"));
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));

			Locks.Locks.Add(Frame, Other);
			TestTrue(TEXT("Two levels up"), FindLockBlocker(*World, *Knob, Self, EEditEffect::Modify) == Other);

			Locks.Locks.Reset();
			Locks.Locks.Add(Knob, Other);
			TestTrue(TEXT("Two levels down"), FindLockBlocker(*World, *Frame, Self, EEditEffect::Modify) == Other);
		});

		It(TEXT("reaches a lock however long the chain of edit parents"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			TArray<AActor*> Chain;
			for (int32 Index = 0; Index < 1000; ++Index)
			{
				AActor* Link = NewObject<AActor>(Level);
				if (!Chain.IsEmpty())
				{
					Parents.Parents.Add(Link, Chain.Last());
				}
				Chain.Add(Link);
			}
			const FLockHolder Self = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self"));
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));

			Locks.Locks.Add(Chain[0], Other);
			TestTrue(TEXT("At the top of the chain"), FindLockBlocker(*World, *Chain.Last(), Self, EEditEffect::Modify) == Other);

			Locks.Locks.Reset();
			Locks.Locks.Add(Chain.Last(), Other);
			TestTrue(TEXT("At the bottom of the chain"), FindLockBlocker(*World, *Chain[0], Self, EEditEffect::Modify) == Other);
		});

		It(TEXT("asks the sources about each object once, however many subjects share it"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			TArray<AActor*> Chain;
			for (int32 Index = 0; Index < 100; ++Index)
			{
				AActor* Link = NewObject<AActor>(Level);
				if (!Chain.IsEmpty())
				{
					Parents.Parents.Add(Link, Chain.Last());
				}
				Chain.Add(Link);
			}
			AActor* Sibling = NewObject<AActor>(Level);
			Parents.Parents.Add(Sibling, Chain[Chain.Num() - 2]);

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));
			const int32 CallsWhenMade = Locks.FindHolderCalls;

			TestFalse(TEXT("Nothing blocks the bottom of the chain"), Query.FindBlocker(*Chain.Last(), EEditEffect::Modify).IsSet());
			TestEqual(TEXT("Each object of the chain is asked about once"), Locks.FindHolderCalls - CallsWhenMade, Chain.Num());

			TestFalse(TEXT("Nothing blocks it the second time"), Query.FindBlocker(*Chain.Last(), EEditEffect::Modify).IsSet());
			TestFalse(TEXT("Nothing blocks a sibling under the same parents"), Query.FindBlocker(*Sibling, EEditEffect::Delete).IsSet());
			TestEqual(TEXT("Only the sibling is asked about again"), Locks.FindHolderCalls - CallsWhenMade, Chain.Num() + 1);
		});

		It(TEXT("keeps blocking every subject under a parent someone else holds, once it found the holder"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* Frame = NewObject<AActor>(Level);
			AActor* Door = NewObject<AActor>(Level);
			AActor* Knob = NewObject<AActor>(Level);
			AActor* Hinge = NewObject<AActor>(Level);
			Parents.Parents.Add(Door, Frame);
			Parents.Parents.Add(Knob, Door);
			Parents.Parents.Add(Hinge, Door);
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));
			Locks.Locks.Add(Frame, Other);

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			TestTrue(TEXT("The first subject"), Query.FindBlocker(*Knob, EEditEffect::Modify) == Other);
			TestTrue(TEXT("The same subject again"), Query.FindBlocker(*Knob, EEditEffect::Modify) == Other);
			TestTrue(TEXT("A subject sharing its parents"), Query.FindBlocker(*Hinge, EEditEffect::Create) == Other);
			TestTrue(TEXT("A parent the first walk passed"), Query.FindBlocker(*Door, EEditEffect::Delete) == Other);
		});

		It(TEXT("reads every registered lock source, for the subject, its parents and its children"), [this]()
		{
			FScopedFakeLockSource FirstSource;
			FScopedFakeLockSource SecondSource;
			FScopedFakeParents Parents;
			AActor* Door = NewObject<AActor>(Level);
			AActor* Gate = NewObject<AActor>(Level);
			AActor* Frame = NewObject<AActor>(Level);
			AActor* Knob = NewObject<AActor>(Level);
			Parents.Parents.Add(Knob, Frame);
			const FLockHolder FirstHolder = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.First"));
			const FLockHolder SecondHolder = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Second"));
			FirstSource.Locks.Add(Door, FirstHolder);
			SecondSource.Locks.Add(Gate, SecondHolder);
			SecondSource.Locks.Add(Knob, SecondHolder);

			const FLockQuery Query(*World, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self")));

			TestTrue(TEXT("The first source"), Query.FindBlocker(*Door, EEditEffect::Modify) == FirstHolder);
			TestTrue(TEXT("The second source"), Query.FindBlocker(*Gate, EEditEffect::Modify) == SecondHolder);
			TestTrue(TEXT("The second source, below"), Query.FindBlocker(*Frame, EEditEffect::Modify) == SecondHolder);
		});

		It(TEXT("keeps reading a lock source registered twice until both registrations are gone"), [this]()
		{
			AActor* Door = NewObject<AActor>(Level);
			const FLockHolder Self = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Self"));
			const FLockHolder Other = FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other"));
			{
				FScopedFakeLockSource Locks;
				Locks.Locks.Add(Door, Other);
				{
					const FLockSourceRegistration Again(Locks);
				}
				TestTrue(TEXT("Read once one registration went"), FindLockBlocker(*World, *Door, Self, EEditEffect::Modify) == Other);
			}
			TestFalse(TEXT("Not read once both went"), FindLockBlocker(*World, *Door, Self, EEditEffect::Modify).IsSet());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

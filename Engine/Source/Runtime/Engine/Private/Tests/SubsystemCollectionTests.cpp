// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsystemCollectionTestTypes.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Subsystems/SubsystemCollection.h"
#include "Templates/Function.h"
#include "Templates/NonNullPointer.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

#include <initializer_list>

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsystemCollectionTestTypes)

bool USubsystemCollectionTestSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return Hooks != nullptr && Hooks->EnabledClasses.Contains(GetClass()) && Super::ShouldCreateSubsystem(Outer);
}

void USubsystemCollectionTestSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (Hooks == nullptr)
	{
		return;
	}
	Hooks->Events.Add(FString::Printf(TEXT("InitializeBegin %s"), *GetClass()->GetName()));
	if (Hooks->OnInitialize)
	{
		Hooks->OnInitialize(*this, Collection);
	}
	Hooks->Events.Add(FString::Printf(TEXT("InitializeEnd %s"), *GetClass()->GetName()));
}

void USubsystemCollectionTestSubsystem::Deinitialize()
{
	if (Hooks != nullptr && Hooks->bRecordDeinitialize)
	{
		Hooks->Events.Add(FString::Printf(TEXT("Deinitialize %s"), *GetClass()->GetName()));
	}
	Super::Deinitialize();
}

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SubsystemCollectionTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	/** A collection of the test base type that records its two hooks. */
	class FRecordingCollection : public FSubsystemCollection<USubsystemCollectionTestSubsystem>
	{
	public:
		explicit FRecordingCollection(FSubsystemCollectionTestHooks& InHooks)
			: Hooks(InHooks)
		{
		}

		using FSubsystemCollectionBase::AddAndInitializeSubsystem;

		/** Called from OnSubsystemAdded, after the event is recorded. */
		TFunction<void(USubsystem& Subsystem)> OnAdded;

	protected:
		virtual void OnSubsystemAdded(TNonNullPtr<USubsystem> Subsystem) override
		{
			FSubsystemCollectionBase::OnSubsystemAdded(Subsystem);
			Hooks.Events.Add(FString::Printf(TEXT("Added %s"), *Subsystem->GetClass()->GetName()));
			if (OnAdded)
			{
				OnAdded(*Subsystem);
			}
		}

		virtual void OnPreRemoveSubsystem(TNonNullPtr<USubsystem> Subsystem) override
		{
			Hooks.Events.Add(FString::Printf(TEXT("PreRemove %s"), *Subsystem->GetClass()->GetName()));
			FSubsystemCollectionBase::OnPreRemoveSubsystem(Subsystem);
		}

	private:
		FSubsystemCollectionTestHooks& Hooks;
	};

	/** Sets the hooks of the test subsystems for its lifetime, and owns a collection that it deinitializes at the end. */
	struct FScopedCollection
	{
		FScopedCollection()
			: Collection(Hooks)
		{
			USubsystemCollectionTestSubsystem::Hooks = &Hooks;
		}

		~FScopedCollection()
		{
			Collection.OnAdded = nullptr;
			Hooks.OnInitialize = nullptr;
			Collection.Deinitialize();
			USubsystemCollectionTestSubsystem::Hooks = nullptr;
		}

		/** Makes the puller's Initialize create the dependency through InitializeDependency. */
		void MakePullerInitializeDependency()
		{
			Hooks.OnInitialize = [](USubsystemCollectionTestSubsystem& Subsystem, FSubsystemCollectionBase& InCollection)
			{
				if (Subsystem.IsA<USubsystemCollectionTestPuller>())
				{
					InCollection.InitializeDependency<USubsystemCollectionTestDependency>();
				}
			};
		}

		/** Initializes the collection with no class enabled, then enables the puller and the dependency for a later add. */
		void InitializeEmptyThenEnablePullerAndDependency()
		{
			Collection.Initialize(GetTransientPackage());
			Hooks.EnabledClasses.Add(USubsystemCollectionTestPuller::StaticClass());
			Hooks.EnabledClasses.Add(USubsystemCollectionTestDependency::StaticClass());
		}

		FString JoinEvents() const
		{
			return FString::Join(Hooks.Events, TEXT(", "));
		}

		FSubsystemCollectionTestHooks Hooks;
		FRecordingCollection Collection;
	};

	FString JoinExpected(std::initializer_list<const TCHAR*> Events)
	{
		return FString::Join(Events, TEXT(", "));
	}
} // namespace UE::SubsystemCollectionTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionLateAddNotifiesOnceTheWholeAddIsInitializedTest
	, "System.Engine.Subsystems.Collection.LateAddNotifiesOnceTheWholeAddIsInitialized", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionLateAddNotifiesOnceTheWholeAddIsInitializedTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.MakePullerInitializeDependency();
	Scoped.InitializeEmptyThenEnablePullerAndDependency();

	FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestPuller::StaticClass());

	return TestEqual(TEXT("Both subsystems are initialized before either is notified, and the dependency is notified first"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestPuller"),
		TEXT("InitializeBegin SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestPuller"),
		TEXT("Added SubsystemCollectionTestDependency"),
		TEXT("Added SubsystemCollectionTestPuller"),
	}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionInitialPopulationNotifiesOnceEverySubsystemIsInitializedTest
	, "System.Engine.Subsystems.Collection.InitialPopulationNotifiesOnceEverySubsystemIsInitialized", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionInitialPopulationNotifiesOnceEverySubsystemIsInitializedTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.MakePullerInitializeDependency();
	Scoped.Hooks.EnabledClasses.Add(USubsystemCollectionTestPuller::StaticClass());
	Scoped.Hooks.EnabledClasses.Add(USubsystemCollectionTestDependency::StaticClass());

	Scoped.Collection.Initialize(GetTransientPackage());

	// The collection picks which of the two classes it creates first, so only the last two events are fixed.
	const TArray<FString>& Events = Scoped.Hooks.Events;
	UTEST_EQUAL(TEXT("Each subsystem is initialized once and notified once"), Events.Num(), 6);
	UTEST_EQUAL(TEXT("The dependency is notified once every Initialize has returned"), Events[4], FString(TEXT("Added SubsystemCollectionTestDependency")));
	UTEST_EQUAL(TEXT("The puller is notified after its dependency"), Events[5], FString(TEXT("Added SubsystemCollectionTestPuller")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionAddFromTheAddedHookIsNotifiedBeforeItReturnsTest
	, "System.Engine.Subsystems.Collection.AddFromTheAddedHookIsNotifiedBeforeItReturns", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionAddFromTheAddedHookIsNotifiedBeforeItReturnsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.MakePullerInitializeDependency();
	Scoped.InitializeEmptyThenEnablePullerAndDependency();
	Scoped.Hooks.EnabledClasses.Add(USubsystemCollectionTestLate::StaticClass());
	Scoped.Collection.OnAdded = [&Scoped](USubsystem& Subsystem)
	{
		if (Subsystem.IsA<USubsystemCollectionTestDependency>())
		{
			FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestLate::StaticClass());
			Scoped.Hooks.Events.Add(TEXT("ActivateReturned"));
		}
	};

	FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestPuller::StaticClass());

	return TestEqual(TEXT("The add made from the hook notifies its own subsystem before it returns, and the pending puller comes after"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestPuller"),
		TEXT("InitializeBegin SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestPuller"),
		TEXT("Added SubsystemCollectionTestDependency"),
		TEXT("InitializeBegin SubsystemCollectionTestLate"),
		TEXT("InitializeEnd SubsystemCollectionTestLate"),
		TEXT("Added SubsystemCollectionTestLate"),
		TEXT("ActivateReturned"),
		TEXT("Added SubsystemCollectionTestPuller"),
	}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionSingleAddIsNotifiedBeforeItReturnsTest
	, "System.Engine.Subsystems.Collection.SingleAddIsNotifiedBeforeItReturns", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionSingleAddIsNotifiedBeforeItReturnsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.Collection.Initialize(GetTransientPackage());
	Scoped.Hooks.EnabledClasses.Add(USubsystemCollectionTestLate::StaticClass());

	Scoped.Collection.AddAndInitializeSubsystem(USubsystemCollectionTestLate::StaticClass());
	Scoped.Hooks.Events.Add(TEXT("AddReturned"));

	return TestEqual(TEXT("A subsystem added on its own is notified before the add returns"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestLate"),
		TEXT("InitializeEnd SubsystemCollectionTestLate"),
		TEXT("Added SubsystemCollectionTestLate"),
		TEXT("AddReturned"),
	}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionDeinitializeFromTheAddedHookSkipsWhatIsPendingTest
	, "System.Engine.Subsystems.Collection.DeinitializeFromTheAddedHookSkipsWhatIsPending", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionDeinitializeFromTheAddedHookSkipsWhatIsPendingTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.MakePullerInitializeDependency();
	Scoped.InitializeEmptyThenEnablePullerAndDependency();
	Scoped.Collection.OnAdded = [&Scoped](USubsystem& Subsystem)
	{
		// The puller is still pending when its dependency is notified.
		if (Subsystem.IsA<USubsystemCollectionTestDependency>())
		{
			Scoped.Collection.Deinitialize();
		}
	};

	// Added directly: an activation walks the list of live collections, which Deinitialize changes.
	Scoped.Collection.AddAndInitializeSubsystem(USubsystemCollectionTestPuller::StaticClass());

	return TestEqual(TEXT("The puller the collection no longer holds is not notified"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestPuller"),
		TEXT("InitializeBegin SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestPuller"),
		TEXT("Added SubsystemCollectionTestDependency"),
	}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionSubsystemRemovedDuringTheAddGetsNeitherHookTest
	, "System.Engine.Subsystems.Collection.SubsystemRemovedDuringTheAddGetsNeitherHook", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionSubsystemRemovedDuringTheAddGetsNeitherHookTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.InitializeEmptyThenEnablePullerAndDependency();
	Scoped.Hooks.bRecordDeinitialize = true;
	Scoped.Hooks.OnInitialize = [](USubsystemCollectionTestSubsystem& Subsystem, FSubsystemCollectionBase& InCollection)
	{
		if (Subsystem.IsA<USubsystemCollectionTestPuller>())
		{
			InCollection.InitializeDependency<USubsystemCollectionTestDependency>();
			FSubsystemCollectionBase::DeactivateExternalSubsystem(USubsystemCollectionTestDependency::StaticClass());
		}
	};

	FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestPuller::StaticClass());

	return TestEqual(TEXT("The dependency removed while the puller is still inside Initialize is deinitialized and gets neither hook"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestPuller"),
		TEXT("InitializeBegin SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestDependency"),
		TEXT("Deinitialize SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestPuller"),
		TEXT("Added SubsystemCollectionTestPuller"),
	}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionSubsystemRemovedDuringItsOwnInitializeGetsNeitherHookTest
	, "System.Engine.Subsystems.Collection.SubsystemRemovedDuringItsOwnInitializeGetsNeitherHook", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionSubsystemRemovedDuringItsOwnInitializeGetsNeitherHookTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.Collection.Initialize(GetTransientPackage());
	Scoped.Hooks.EnabledClasses.Add(USubsystemCollectionTestLate::StaticClass());
	Scoped.Hooks.bRecordDeinitialize = true;
	Scoped.Hooks.OnInitialize = [](USubsystemCollectionTestSubsystem& Subsystem, FSubsystemCollectionBase& InCollection)
	{
		FSubsystemCollectionBase::DeactivateExternalSubsystem(USubsystemCollectionTestLate::StaticClass());
	};

	FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestLate::StaticClass());
	Scoped.Hooks.Events.Add(TEXT("ActivateReturned"));

	return TestEqual(TEXT("The subsystem removed from inside its own Initialize is deinitialized and gets neither hook"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestLate"),
		TEXT("Deinitialize SubsystemCollectionTestLate"),
		TEXT("InitializeEnd SubsystemCollectionTestLate"),
		TEXT("ActivateReturned"),
	}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubsystemCollectionSubsystemReplacedFromTheAddedHookIsNotifiedOnceTest
	, "System.Engine.Subsystems.Collection.SubsystemReplacedFromTheAddedHookIsNotifiedOnce", UE::SubsystemCollectionTests::TestFlags)
bool FSubsystemCollectionSubsystemReplacedFromTheAddedHookIsNotifiedOnceTest::RunTest(const FString& Parameters)
{
	using namespace UE::SubsystemCollectionTests;
	FScopedCollection Scoped;
	Scoped.MakePullerInitializeDependency();
	Scoped.InitializeEmptyThenEnablePullerAndDependency();
	Scoped.Hooks.bRecordDeinitialize = true;
	bool bHasReplaced = false;
	Scoped.Collection.OnAdded = [&bHasReplaced](USubsystem& Subsystem)
	{
		// The puller is still pending when its dependency is notified.
		if (Subsystem.IsA<USubsystemCollectionTestDependency>() && !bHasReplaced)
		{
			bHasReplaced = true;
			FSubsystemCollectionBase::DeactivateExternalSubsystem(USubsystemCollectionTestPuller::StaticClass());
			FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestPuller::StaticClass());
		}
	};

	FSubsystemCollectionBase::ActivateExternalSubsystem(USubsystemCollectionTestPuller::StaticClass());

	return TestEqual(TEXT("The first puller, removed while pending, gets neither hook, and its replacement is notified once"), Scoped.JoinEvents(), JoinExpected({
		TEXT("InitializeBegin SubsystemCollectionTestPuller"),
		TEXT("InitializeBegin SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestDependency"),
		TEXT("InitializeEnd SubsystemCollectionTestPuller"),
		TEXT("Added SubsystemCollectionTestDependency"),
		TEXT("Deinitialize SubsystemCollectionTestPuller"),
		TEXT("InitializeBegin SubsystemCollectionTestPuller"),
		TEXT("InitializeEnd SubsystemCollectionTestPuller"),
		TEXT("Added SubsystemCollectionTestPuller"),
	}));
}

#endif // WITH_DEV_AUTOMATION_TESTS

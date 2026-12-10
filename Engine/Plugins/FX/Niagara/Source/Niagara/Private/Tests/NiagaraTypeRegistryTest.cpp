// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/ParallelFor.h"
#include "AutoRTFM.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Tasks/Task.h"
#include "UObject/GarbageCollection.h"
#include "NiagaraTypeRegistry.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraEvents.h"
#include "NiagaraSimCache.h"
#include "NiagaraTypes.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/ReferencerFinder.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectBaseUtility.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>

namespace NiagaraTypeRegistryTest
{
	// Registry slots are never freed, so a test that registers types under a new path on every run uses up slots for good.
	// Stable paths give a rerun the same type identities, which rebind the slots the last run left instead of taking new
	// ones. Unique paths are for the tests that need a run to allocate fresh slots.
	enum class EPackagePath : uint8 { Stable, Unique };

	// Each test registers enums in its own package so it can invalidate them without touching any other registered type.
	// The package sits in a folder named after the test, and invalidation uses the folder with a trailing slash, so no
	// test's path is a prefix of another's.
	struct FTestPackage
	{
		// The package is rooted so it outlives any garbage collection a test runs.
		explicit FTestPackage(const TCHAR* TestName, EPackagePath PathKind = EPackagePath::Stable)
			: Path(PathKind == EPackagePath::Stable
				? FString::Printf(TEXT("/Temp/NiagaraTypeRegistryTest/%s/"), TestName)
				: FString::Printf(TEXT("/Temp/NiagaraTypeRegistryTest/%s_%s/"), TestName, *FGuid::NewGuid().ToString(EGuidFormats::Digits)))
			, Package(CreatePackage(*(Path + TEXT("Types"))))
		{
			Package->AddToRoot();
		}

		// Releases the registry's references, then moves the package out of the test folder so the next run creates a new
		// package at the same path instead of finding this one before garbage collection has run. Invalidating has to come
		// first: the registry matches the package name it recorded, which the rename changes.
		~FTestPackage()
		{
			FNiagaraTypeRegistry::InvalidateTypesByPath(Path);
			Package->RemoveFromRoot();
			const FName RetiredName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(TEXT("/Temp/NiagaraTypeRegistryTestRetired")));
			Package->Rename(*RetiredName.ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
			Package->MarkAsGarbage();
		}

		UEnum* MakeEnum(const TCHAR* Name) const
		{
			return NewObject<UEnum>(Package, FName(Name), RF_Transient);
		}

		// The folder holding the package, with a trailing slash. Invalidate with this rather than the package name.
		const FString Path;
		UPackage* Package;
	};

	// Whether the type lists include Type. An unmounted type drops out of them but still resolves.
	bool IsListed(const FNiagaraTypeDefinition& Type)
	{
		return FNiagaraTypeRegistry::GetRegisteredTypes().Contains(Type);
	}

	// Repoints every reference to From at To the way the editor's force delete does (package reload works the same way):
	// each referencer is serialized and has its AddReferencedObjects run through a collector that writes the replacement
	// back. The registry's references are reported by the GC object referencer, so its roots are rewritten too.
	void ReplaceReferences(FAutomationTestBase& Test, UObject* From, UObject* To)
	{
		const TArray<UObject*> Referencers = FReferencerFinder::GetAllReferencers(TArray<UObject*>{ From }, nullptr);
		Test.TestTrue(TEXT("The registry's references are found the way the editor finds them"), Referencers.Contains(FGCObject::GGCObjectReferencer));

		const TMap<UObject*, UObject*> Replacements{ { From, To } };
		for (UObject* Referencer : Referencers)
		{
			FArchiveReplaceObjectRef<UObject> ReplaceArchive(Referencer, Replacements);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryRegisterResolveTest, "System.Plugins.Niagara.TypeRegistry.RegisterAndResolve", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryRegisterResolveTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("RegisterResolve"));
	UEnum* Enum = TestPackage.MakeEnum(TEXT("RegisterAndResolve"));

	const FNiagaraTypeDefinition Type(Enum);
	const FNiagaraTypeDefinitionHandle Handle(Type);
	TestTrue(TEXT("A new type resolves to a valid definition"), Handle->IsValid());
	TestTrue(TEXT("A new type resolves to its own object"), Handle->GetEnum() == Enum);
	TestTrue(TEXT("Registering the same definition again gives the same handle"), FNiagaraTypeDefinitionHandle(Type) == Handle);
	TestTrue(TEXT("A definition built fresh, with no cached index, gives the same handle"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(Enum)) == Handle);
	TestTrue(TEXT("A copy of the resolved definition gives the same handle"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(*Handle)) == Handle);
	TestTrue(TEXT("The type is listed by GetRegisteredTypes"), FNiagaraTypeRegistry::GetRegisteredTypes().Contains(Type));
	TestFalse(TEXT("A default handle resolves to an invalid type"), FNiagaraTypeDefinitionHandle()->IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryTypeObjectQueryTest, "System.Plugins.Niagara.TypeRegistry.TypeObjectQueries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryTypeObjectQueryTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("TypeObjectQueries"));
	NiagaraTypeRegistryTest::FTestPackage OtherPackage(TEXT("TypeObjectQueriesOther"));
	UEnum* RegisteredEnum = TestPackage.MakeEnum(TEXT("QueryRegistered"));
	UEnum* UnregisteredEnum = OtherPackage.MakeEnum(TEXT("QueryUnregistered"));

	TestFalse(TEXT("Null isn't a registered type"), FNiagaraTypeRegistry::IsRegisteredTypeObject(nullptr));

	const auto IsInPackage = [](const UPackage* Package)
	{
		return FNiagaraTypeRegistry::AnyRegisteredTypeObject([Package](const UObject& TypeObject) { return TypeObject.GetPackage() == Package; });
	};

	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(RegisteredEnum) };
	TestTrue(TEXT("A registered type's object is found"), FNiagaraTypeRegistry::IsRegisteredTypeObject(RegisteredEnum));
	TestTrue(TEXT("The predicate sees a registered type's object"), IsInPackage(TestPackage.Package));
	TestFalse(TEXT("An object that was never registered isn't found"), FNiagaraTypeRegistry::IsRegisteredTypeObject(UnregisteredEnum));
	TestFalse(TEXT("The predicate doesn't see an object that was never registered"), IsInPackage(OtherPackage.Package));

	FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
	TestTrue(TEXT("An unmounted type's object is still found, since compiles can still use it"), FNiagaraTypeRegistry::IsRegisteredTypeObject(RegisteredEnum));
	TestTrue(TEXT("The predicate still sees an unmounted type's object"), IsInPackage(TestPackage.Package));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryStaleIndexTest, "System.Plugins.Niagara.TypeRegistry.StaleCachedIndexIsIgnored", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryStaleIndexTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("StaleIndex"));
	UEnum* FirstEnum = TestPackage.MakeEnum(TEXT("StaleFirst"));
	UEnum* SecondEnum = TestPackage.MakeEnum(TEXT("StaleSecond"));

	const FNiagaraTypeDefinitionHandle FirstHandle{ FNiagaraTypeDefinition(FirstEnum) };
	const FNiagaraTypeDefinitionHandle SecondHandle{ FNiagaraTypeDefinition(SecondEnum) };

	// A copy keeps the first type's cached index after its object is changed; registering it used to hit a checkf
	FNiagaraTypeDefinition Changed = *FirstHandle;
	Changed.ClassStructOrEnum = SecondEnum;
	TestTrue(TEXT("A definition with a stale cached index registers as the type it now names"), FNiagaraTypeDefinitionHandle(Changed) == SecondHandle);
	TestTrue(TEXT("The first type is unaffected"), FirstHandle->GetEnum() == FirstEnum);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryInvalidateRebindTest, "System.Plugins.Niagara.TypeRegistry.InvalidateAndRebind", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryInvalidateRebindTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("InvalidateRebind"));
	NiagaraTypeRegistryTest::FTestPackage RenamedPackage(TEXT("InvalidateRebindRenamed"));
	UEnum* OriginalEnum = TestPackage.MakeEnum(TEXT("Rebind"));

	FNiagaraLwcStructConverter Converter;
	Converter.AddConversionStep(4, 0, 4, 0, ENiagaraStructConversionType::CopyOnly);

	const FNiagaraTypeDefinition OriginalType(OriginalEnum);
	const FNiagaraTypeDefinitionHandle Handle(OriginalType);
	FNiagaraTypeRegistry::RegisterStructConverter(OriginalType, Converter);
	TestTrue(TEXT("The struct converter is returned for the type"), FNiagaraTypeRegistry::GetStructConverter(OriginalType).IsValid());

	const FNiagaraTypeDefinition& ResolvedBeforeUnmount = *Handle;
	FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
	TestTrue(TEXT("An unmounted type still resolves to its object"), Handle->GetEnum() == OriginalEnum);
	TestFalse(TEXT("An unmounted type isn't listed"), NiagaraTypeRegistryTest::IsListed(OriginalType));
	TestTrue(TEXT("A definition resolved before the unmount is still readable"), ResolvedBeforeUnmount.GetEnum() == OriginalEnum);
	TestTrue(TEXT("The struct converter is still returned while the type is unmounted"), FNiagaraTypeRegistry::GetStructConverter(OriginalType).IsValid());

	// Recreate the type at the same path, the way a remounted plugin does
	OriginalEnum->Rename(nullptr, RenamedPackage.Package, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	UEnum* RecreatedEnum = TestPackage.MakeEnum(TEXT("Rebind"));
	const FNiagaraTypeDefinitionHandle RecreatedHandle{ FNiagaraTypeDefinition(RecreatedEnum) };
	TestTrue(TEXT("A type recreated at the same path gets its old index back"), RecreatedHandle == Handle);
	TestTrue(TEXT("The old handle resolves to the recreated object"), Handle->GetEnum() == RecreatedEnum);
	TestTrue(TEXT("The recreated type is listed again"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(RecreatedEnum)));
	TestTrue(TEXT("The struct converter survives the unmount"), FNiagaraTypeRegistry::GetStructConverter(FNiagaraTypeDefinition(RecreatedEnum)).IsValid());

	// The renamed original now has a different path, so a stale copy of it registers as a new type instead of asserting
	TestFalse(TEXT("A stale copy of the original registers as a different type"), FNiagaraTypeDefinitionHandle(OriginalType) == Handle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistrySuspendUnmountTest, "System.Plugins.Niagara.TypeRegistry.SuspendedUnmountIsDeferred", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistrySuspendUnmountTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("SuspendUnmount"));
	UEnum* Enum = TestPackage.MakeEnum(TEXT("Suspend"));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(Enum) };

	{
		FNiagaraTypeRegistry::FSuspendPluginUnmounting Suspend;
		FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
		TestTrue(TEXT("An unmount while suspended leaves the type listed"), NiagaraTypeRegistryTest::IsListed(*Handle));
	}
	TestFalse(TEXT("The unmount is applied when the suspension ends"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(Enum)));
	TestTrue(TEXT("The unmounted type still resolves to its object"), Handle->GetEnum() == Enum);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryConcurrencyTest, "System.Plugins.Niagara.TypeRegistry.ConcurrentRegisterAndResolve", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryConcurrencyTest::RunTest(const FString& Parameters)
{
	// Without threading for performance ParallelFor runs every task on this thread, and the run would race nothing
	if (!FApp::ShouldUseThreadingForPerformance())
	{
		AddInfo(TEXT("Skipped: needs worker threads."));
		return true;
	}

	// One more than a chunk holds, so the run's new slots always cross a chunk boundary and publish a new chunk mid-race.
	// The path is unique so every run allocates; each run costs this many slots for good.
	constexpr int32 NumEnums = 513;
	constexpr int32 NumTasks = 16;
	constexpr int32 NumIterations = 20000;

	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("Concurrency"), NiagaraTypeRegistryTest::EPackagePath::Unique);
	TArray<UEnum*> Enums;
	for (int32 EnumIndex = 0; EnumIndex < NumEnums; ++EnumIndex)
	{
		Enums.Add(TestPackage.MakeEnum(*FString::Printf(TEXT("Concurrent%d"), EnumIndex)));
	}

	// Every task registers the same fresh types in a different order (forcing slot allocation, pointer-cache growth and
	// lookups to race), resolves them, and checks each one against the first handle another task got for it
	TArray<std::atomic<int32>> FirstSeen;
	FirstSeen.SetNum(NumEnums);
	TArray<FNiagaraTypeDefinitionHandle> FirstHandles;
	FirstHandles.SetNum(NumEnums);
	std::atomic<int32> NumMismatches = 0;

	ParallelFor(NumTasks, [&Enums, &FirstSeen, &FirstHandles, &NumMismatches](int32 TaskIndex)
	{
		uint32 Seed = uint32(TaskIndex) * 2654435761u + 1;
		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			Seed = Seed * 1664525u + 1013904223u;
			const int32 EnumIndex = int32(Seed % uint32(NumEnums));

			const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(Enums[EnumIndex]) };
			if (Handle->GetEnum() != Enums[EnumIndex] || FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition::GetFloatDef())->GetScriptStruct() != FNiagaraTypeDefinition::GetFloatStruct())
			{
				++NumMismatches;
			}

			int32 Expected = 0;
			if (FirstSeen[EnumIndex].compare_exchange_strong(Expected, 1))
			{
				FirstHandles[EnumIndex] = Handle;
				FirstSeen[EnumIndex].store(2, std::memory_order_release);
			}
			else
			{
				while (FirstSeen[EnumIndex].load(std::memory_order_acquire) != 2)
				{
					FPlatformProcess::YieldThread();
				}
				if (!(FirstHandles[EnumIndex] == Handle))
				{
					++NumMismatches;
				}
			}

			if (Iteration % 4096 == 0)
			{
				FNiagaraTypeRegistry::GetRegisteredTypes();
			}
		}
	});

	TestEqual(TEXT("Concurrent registration gives every type one index, and every handle resolves to its own type"), NumMismatches.load(), 0);
	return true;
}

// Registers more types than the registry's fixed chunk table holds (16 chunks of 512 slots), from many tasks at once, so
// overflow chunks are published mid-race and the later slots resolve through the overflow list. The path is stable, so a
// rerun rebinds the slots the first run took instead of allocating more.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryOverflowChunksTest, "System.Plugins.Niagara.TypeRegistry.OverflowChunks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryOverflowChunksTest::RunTest(const FString& Parameters)
{
	constexpr int32 NumEnums = 9000;

	// The overflow chunks are still tested on one thread, just not published mid-race
	if (!FApp::ShouldUseThreadingForPerformance())
	{
		AddInfo(TEXT("Without threading for performance the registrations run on this thread, so nothing races."));
	}

	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("OverflowChunks"));
	TArray<UEnum*> Enums;
	Enums.Reserve(NumEnums);
	for (int32 EnumIndex = 0; EnumIndex < NumEnums; ++EnumIndex)
	{
		Enums.Add(TestPackage.MakeEnum(*FString::Printf(TEXT("Overflow%d"), EnumIndex)));
	}

	TArray<FNiagaraTypeDefinitionHandle> Handles;
	Handles.SetNum(NumEnums);
	ParallelFor(NumEnums, [&Enums, &Handles](int32 EnumIndex)
	{
		Handles[EnumIndex] = FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(Enums[EnumIndex]));
	});

	std::atomic<int32> NumMismatches = 0;
	ParallelFor(NumEnums, [&Enums, &Handles, &NumMismatches](int32 EnumIndex)
	{
		const FNiagaraTypeDefinitionHandle Registered{ FNiagaraTypeDefinition(Enums[EnumIndex]) };
		if (!(Registered == Handles[EnumIndex]) || Handles[EnumIndex]->GetEnum() != Enums[EnumIndex])
		{
			++NumMismatches;
		}
	});

	TestEqual(TEXT("Every type, including those in overflow chunks, keeps its index and resolves to its own object"), NumMismatches.load(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryReRegisterSameObjectTest, "System.Plugins.Niagara.TypeRegistry.SameObjectReRegisteredAfterUnmount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryReRegisterSameObjectTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("ReRegisterSameObject"));
	UEnum* Enum = TestPackage.MakeEnum(TEXT("ReRegister"));

	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(Enum) };
	const FNiagaraTypeDefinition CopyWithCachedIndex = *Handle;

	FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
	TestTrue(TEXT("A fresh definition of the still-live object gets its old index back"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(Enum)) == Handle);
	TestTrue(TEXT("A copy that still carries the cached index gets the same index back"), FNiagaraTypeDefinitionHandle(CopyWithCachedIndex) == Handle);
	TestTrue(TEXT("The handle still resolves to the object"), Handle->GetEnum() == Enum);
	TestFalse(TEXT("Registering the same object again doesn't end the unmount; only a plugin mount does"), NiagaraTypeRegistryTest::IsListed(CopyWithCachedIndex));

	FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
	TestTrue(TEXT("A second unmount leaves the type resolving to its object"), Handle->GetEnum() == Enum);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryConcurrentInvalidationTest, "System.Plugins.Niagara.TypeRegistry.ConcurrentInvalidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryConcurrentInvalidationTest::RunTest(const FString& Parameters)
{
	// Without worker threads a launched worker runs inline, and its loop never sees bStop
	if (!FPlatformProcess::SupportsMultithreading())
	{
		AddInfo(TEXT("Skipped: needs worker threads."));
		return true;
	}

	constexpr int32 NumEnums = 64;
	constexpr int32 NumWorkers = 8;
	// Every republish retires an entry for good, so this is kept small
	constexpr int32 NumInvalidations = 250;

	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("ConcurrentInvalidation"));
	TArray<UEnum*> Enums;
	TArray<FNiagaraTypeDefinitionHandle> Handles;
	for (int32 EnumIndex = 0; EnumIndex < NumEnums; ++EnumIndex)
	{
		Enums.Add(TestPackage.MakeEnum(*FString::Printf(TEXT("Invalidation%d"), EnumIndex)));
		Handles.Add(FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(Enums.Last())));
	}

	// The workers re-register live objects (fresh definitions and copies carrying a cached index) and resolve them while
	// the game thread unmounts the package and keeps republishing its slots (setting a converter publishes a new entry).
	// Neither side renames or creates objects, so the only race is the registry's. Every result must keep the type's index
	// and resolve to its own object: an unmount doesn't invalidate a live object.
	std::atomic<bool> bStop = false;
	std::atomic<int32> NumMismatches = 0;
	std::atomic<int32> NumRegistrations = 0;
	// An operation that sees this count change was still running when an invalidation finished, so the two overlapped
	std::atomic<int32> NumInvalidationsDone = 0;
	std::atomic<int32> NumOverlappedRegistrations = 0;
	TArray<UE::Tasks::FTask> Workers;
	for (int32 WorkerIndex = 0; WorkerIndex < NumWorkers; ++WorkerIndex)
	{
		Workers.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Enums, &Handles, &bStop, &NumMismatches, &NumRegistrations, &NumInvalidationsDone, &NumOverlappedRegistrations, WorkerIndex]()
		{
			uint32 Seed = uint32(WorkerIndex) * 2654435761u + 1;
			while (!bStop.load(std::memory_order_relaxed))
			{
				Seed = Seed * 1664525u + 1013904223u;
				const int32 EnumIndex = int32(Seed % uint32(NumEnums));
				const int32 InvalidationsDoneAtStart = NumInvalidationsDone.load();

				const FNiagaraTypeDefinition& Resolved = *Handles[EnumIndex];
				if (!Resolved.IsValid() || Resolved.GetEnum() != Enums[EnumIndex])
				{
					++NumMismatches;
				}

				// Seed % NumEnums keeps the low bits, so a high bit picks the path; otherwise each enum would only take one of them
				const FNiagaraTypeDefinitionHandle Registered = ((Seed >> 16) & 1)
					? FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(Enums[EnumIndex]))
					: FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(Resolved.IsValid() ? Resolved : FNiagaraTypeDefinition(Enums[EnumIndex])));
				if (!(Registered == Handles[EnumIndex]))
				{
					++NumMismatches;
				}
				++NumRegistrations;
				if (NumInvalidationsDone.load() != InvalidationsDoneAtStart)
				{
					++NumOverlappedRegistrations;
				}
			}
		}));
	}

	while (NumRegistrations.load() == 0)
	{
		FPlatformProcess::YieldThread();
	}

	// The loop runs on past NumInvalidations, yielding between passes, until a registration has overlapped an invalidation, so
	// the overlap doesn't depend on how the workers were scheduled. The cap bounds the entries a stalled run retires.
	constexpr int32 MaxInvalidations = NumInvalidations * 8;
	FNiagaraLwcStructConverter Converter;
	Converter.AddConversionStep(4, 0, 4, 0, ENiagaraStructConversionType::CopyOnly);
	for (int32 Invalidation = 0; Invalidation < NumInvalidations || (NumOverlappedRegistrations.load() == 0 && Invalidation < MaxInvalidations); ++Invalidation)
	{
		if (Invalidation >= NumInvalidations)
		{
			FPlatformProcess::YieldThread();
		}
		FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
		const int32 EnumIndex = Invalidation % NumEnums;
		FNiagaraTypeRegistry::RegisterStructConverter(FNiagaraTypeDefinition(Enums[EnumIndex]), Converter);
		++NumInvalidationsDone;
	}
	bStop = true;
	UE::Tasks::Wait(Workers);
	const bool bWorkersOverlapped = NumOverlappedRegistrations.load() > 0;

	TestTrue(TEXT("The workers registered while the game thread was invalidating"), bWorkersOverlapped);
	TestEqual(TEXT("Every registration and resolve during the concurrent unmount kept the type's index and object"), NumMismatches.load(), 0);

	for (int32 EnumIndex = 0; EnumIndex < NumEnums; ++EnumIndex)
	{
		FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
		const FNiagaraTypeDefinitionHandle Registered{ FNiagaraTypeDefinition(Enums[EnumIndex]) };
		if (!(Registered == Handles[EnumIndex]) || Handles[EnumIndex]->GetEnum() != Enums[EnumIndex])
		{
			AddError(FString::Printf(TEXT("Enum %d did not get its index back after the race"), EnumIndex));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryGarbageCollectedTypeTest, "System.Plugins.Niagara.TypeRegistry.GarbageCollectedTypeIsInvalidated", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryGarbageCollectedTypeTest::RunTest(const FString& Parameters)
{
	if (!UObjectBaseUtility::IsGarbageEliminationEnabled())
	{
		AddInfo(TEXT("Skipped: needs gc.GarbageEliminationEnabled, without which the registry's reference keeps a garbage object alive"));
		return true;
	}

	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("GarbageCollectedType"));
	UEnum* Enum = TestPackage.MakeEnum(TEXT("Collected"));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(Enum) };
	const FNiagaraTypeDefinition& ResolvedBeforeCollection = *Handle;
	const FWeakObjectPtr WeakEnum(Enum);

	// A forcibly deleted type: the registry's root is the only reference left, and the object is marked as garbage
	Enum->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	TestFalse(TEXT("The registry doesn't keep a garbage-marked type alive"), WeakEnum.IsValid(true));
	TestFalse(TEXT("A garbage-collected type resolves to an invalid definition"), Handle->IsValid());
	TestFalse(TEXT("A reference resolved before the collection reads as an invalid type"), ResolvedBeforeCollection.IsValid());
	return true;
}

// An unmount releases the registry's reference without invalidating the slot. The slot is invalidated by the GC that
// destroys the object, or, while something else keeps the object alive, once it's marked as garbage (the plugin manager's
// leak handling does that to whatever outlives an unmount).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryUnmountedUntilCollectedTest, "System.Plugins.Niagara.TypeRegistry.UnmountedTypeResolvesUntilCollected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryUnmountedUntilCollectedTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("UnmountedUntilCollected"));
	UEnum* CollectedEnum = TestPackage.MakeEnum(TEXT("UnmountedCollected"));
	UEnum* KeptEnum = TestPackage.MakeEnum(TEXT("UnmountedKept"));
	const FNiagaraTypeDefinitionHandle CollectedHandle{ FNiagaraTypeDefinition(CollectedEnum) };
	const FNiagaraTypeDefinitionHandle KeptHandle{ FNiagaraTypeDefinition(KeptEnum) };
	const FNiagaraTypeDefinition& ResolvedBeforeUnmount = *CollectedHandle;
	const FWeakObjectPtr WeakCollectedEnum(CollectedEnum);
	TStrongObjectPtr<UEnum> KeepAlive(KeptEnum);

	FNiagaraTypeRegistry::InvalidateTypesByPath(TestPackage.Path);
	TestTrue(TEXT("An unmounted type resolves to its object"), CollectedHandle->GetEnum() == CollectedEnum && KeptHandle->GetEnum() == KeptEnum);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The registry doesn't keep an unmounted type alive"), WeakCollectedEnum.IsValid(true));
	TestFalse(TEXT("An unmounted type is invalid once GC destroys its object"), CollectedHandle->IsValid());
	TestFalse(TEXT("A reference resolved before the unmount reads as an invalid type once the object is destroyed"), ResolvedBeforeUnmount.IsValid());
	TestTrue(TEXT("An unmounted type that something else keeps alive still resolves after GC"), KeptHandle->GetEnum() == KeptEnum);

	KeptEnum->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("An unmounted type is invalid once its object is marked as garbage"), KeptHandle->IsValid());
	return true;
}

// GC clears the registry's root for a garbage type during reachability analysis, but the registry only invalidates the slot
// in PostReachabilityAnalysis, which runs after the GC lock is released. A registration in between must not root the object
// again, or the slot stays live and points at the object after it's purged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryGarbageNotReRootedTest, "System.Plugins.Niagara.TypeRegistry.GarbageTypeIsNotRootedAgainAfterReachability", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryGarbageNotReRootedTest::RunTest(const FString& Parameters)
{
	if (!UObjectBaseUtility::IsGarbageEliminationEnabled())
	{
		AddInfo(TEXT("Skipped: needs gc.GarbageEliminationEnabled, without which the registry's reference keeps a garbage object alive"));
		return true;
	}

	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("GarbageNotReRooted"));
	UEnum* Enum = TestPackage.MakeEnum(TEXT("ReRooted"));
	const FNiagaraTypeDefinition Type(Enum);
	const FNiagaraTypeDefinitionHandle Handle(Type);
	const FNiagaraTypeDefinition& ResolvedBeforeCollection = *Handle;
	const FWeakObjectPtr WeakEnum(Enum);

	FNiagaraLwcStructConverter Converter;
	Converter.AddConversionStep(4, 0, 4, 0, ENiagaraStructConversionType::CopyOnly);

	// Broadcast iterates from the last handler, and AddLambda compacts the list before appending, so a handler added now
	// always runs before the registry's: after GC cleared the root, before the registry checks it. Setting a converter
	// republishes the slot. PublishLocked refuses to root the garbage object; ClearDestroyedRetiredObjects would also catch it.
	bool bHookRan = false;
	const FDelegateHandle Hook = FCoreUObjectDelegates::PostReachabilityAnalysis.AddLambda([&Type, &Converter, &bHookRan]()
	{
		bHookRan = true;
		FNiagaraTypeRegistry::RegisterStructConverter(Type, Converter);
	});

	Enum->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(Hook);

	TestTrue(TEXT("The registration ran between reachability analysis and the registry's handler"), bHookRan);
	TestFalse(TEXT("The registry doesn't keep a garbage-marked type alive"), WeakEnum.IsValid(true));
	TestFalse(TEXT("A garbage type registered again after reachability analysis resolves to an invalid definition"), Handle->IsValid());
	TestFalse(TEXT("A reference resolved before the collection reads as an invalid type"), ResolvedBeforeCollection.IsValid());
	return true;
}

// A type recreated at the same path without an unmount (the way reinstancing does it) rebinds its slot, which replaces the
// entry a reader may still hold. That reference keeps naming the old object while it's alive, and reads as an invalid type
// once GC destroys it, instead of pointing at freed or reused memory.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryRebindRetiredEntryTest, "System.Plugins.Niagara.TypeRegistry.ReplacedEntryClearedWhenObjectDestroyed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryRebindRetiredEntryTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("RebindRetiredEntry"));
	UEnum* OldEnum = TestPackage.MakeEnum(TEXT("Rebound"));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(OldEnum) };
	const FNiagaraTypeDefinition& ResolvedBeforeRebind = *Handle;
	const FWeakObjectPtr WeakOldEnum(OldEnum);

	// Move the old object out of the way and create a new one at its path. After the rebind nothing references the old one.
	OldEnum->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	UEnum* NewEnum = TestPackage.MakeEnum(TEXT("Rebound"));
	const FNiagaraTypeDefinitionHandle NewHandle{ FNiagaraTypeDefinition(NewEnum) };
	TestTrue(TEXT("The recreated type rebinds the same slot"), NewHandle == Handle && Handle->GetEnum() == NewEnum);
	TestTrue(TEXT("A reference from before the rebind still names the old object while it's alive"), ResolvedBeforeRebind.IsValid() && ResolvedBeforeRebind.GetEnum() == OldEnum);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	TestFalse(TEXT("The old object is collected once the slot no longer roots it"), WeakOldEnum.IsValid(true));
	TestFalse(TEXT("A reference from before the rebind reads as an invalid type once the old object is destroyed"), ResolvedBeforeRebind.IsValid());
	TestTrue(TEXT("Its enum accessor returns null instead of failing a checked cast"), ResolvedBeforeRebind.GetEnum() == nullptr);
	TestTrue(TEXT("The handle still resolves to the recreated type"), Handle->GetEnum() == NewEnum);
	return true;
}

// A package reload loads a new object at the old path and repoints every reference to the old one, the registry's root
// included, without registering anything. The slot must follow its root to the new object: if it kept naming the old one,
// nothing would root that object any more and the next GC would leave the slot pointing at freed memory.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryReplacedRootRebindTest, "System.Plugins.Niagara.TypeRegistry.ReplacedReferenceRebindsSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryReplacedRootRebindTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("ReplacedRootRebind"));
	UEnum* OldEnum = TestPackage.MakeEnum(TEXT("Reloaded"));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(OldEnum) };
	const FNiagaraTypeDefinition& ResolvedBeforeReload = *Handle;
	const FWeakObjectPtr WeakOldEnum(OldEnum);

	// Reload moves the old package aside and loads the new object at the original path
	OldEnum->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	UEnum* NewEnum = TestPackage.MakeEnum(TEXT("Reloaded"));
	NiagaraTypeRegistryTest::ReplaceReferences(*this, OldEnum, NewEnum);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// Compare pointers without dereferencing: on failure the slot names the destroyed object
	TestFalse(TEXT("The old object is collected once its references are repointed"), WeakOldEnum.IsValid(true));
	TestTrue(TEXT("The slot follows its root to the reloaded object"), Handle->ClassStructOrEnum == NewEnum);
	TestTrue(TEXT("Registering the reloaded object gives the same handle"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(NewEnum)) == Handle);
	TestFalse(TEXT("A reference from before the reload reads as an invalid type once the old object is destroyed"), ResolvedBeforeReload.IsValid());
	return true;
}

// Replacing a registered type's references is what force delete, consolidation and package reload do. The slot only
// changes during the next GC, so the editor can finish compiles before that GC, and nothing is pending once it's done.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryChangesPendingGCTest, "System.Plugins.Niagara.TypeRegistry.ReplacedReferenceIsPendingUntilGC", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryChangesPendingGCTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("ChangesPendingGC"));
	UEnum* OldEnum = TestPackage.MakeEnum(TEXT("Pending"));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(OldEnum) };

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("Nothing is pending right after a GC"), FNiagaraTypeRegistry::HasTypeChangesPendingGC());

	OldEnum->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	UEnum* NewEnum = TestPackage.MakeEnum(TEXT("Pending"));
	NiagaraTypeRegistryTest::ReplaceReferences(*this, OldEnum, NewEnum);
	TestTrue(TEXT("A replaced reference is pending"), FNiagaraTypeRegistry::HasTypeChangesPendingGC());
	TestTrue(TEXT("The slot doesn't change before GC"), Handle->ClassStructOrEnum == OldEnum);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("Nothing is pending once GC has moved the slot"), FNiagaraTypeRegistry::HasTypeChangesPendingGC());
	TestTrue(TEXT("GC moved the slot to the new object"), Handle->ClassStructOrEnum == NewEnum);
	return true;
}

// Force delete repoints references to a deleted user struct at a fallback struct, a different type. The slot must not
// follow its root there: it's invalidated, and the registry stops rooting the replacement.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryReplacedRootOtherTypeTest, "System.Plugins.Niagara.TypeRegistry.ReplacedReferenceToOtherTypeInvalidatesSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryReplacedRootOtherTypeTest::RunTest(const FString& Parameters)
{
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("ReplacedRootOtherType"));
	UEnum* DeletedEnum = TestPackage.MakeEnum(TEXT("Deleted"));
	UEnum* FallbackEnum = TestPackage.MakeEnum(TEXT("Fallback"));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(DeletedEnum) };
	const FNiagaraTypeDefinition& ResolvedBeforeDelete = *Handle;
	const FWeakObjectPtr WeakDeletedEnum(DeletedEnum);
	const FWeakObjectPtr WeakFallbackEnum(FallbackEnum);

	NiagaraTypeRegistryTest::ReplaceReferences(*this, DeletedEnum, FallbackEnum);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// Compare pointers without dereferencing: on failure the slot names the destroyed object
	TestFalse(TEXT("The deleted object is collected"), WeakDeletedEnum.IsValid(true));
	TestFalse(TEXT("A slot whose root was replaced by a different type is invalidated"), Handle->IsValid());
	TestFalse(TEXT("A reference from before the delete reads as an invalid type once the object is destroyed"), ResolvedBeforeDelete.IsValid());

	// The replacement was rooted through the first GC's reachability analysis, so it goes with the next one
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The registry doesn't keep the replacement alive"), WeakFallbackEnum.IsValid(true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryCoreTypesTest, "System.Plugins.Niagara.TypeRegistry.CoreTypesUseReservedSlots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryCoreTypesTest::RunTest(const FString& Parameters)
{
	// Resolving to the same entry as GetCoreType proves a handle holds the reserved slot index: no two slots share an entry
	auto UsesReservedSlot = [](const FNiagaraTypeDefinition& Type, ENiagaraCoreType CoreType)
	{
		return &*FNiagaraTypeDefinitionHandle(Type) == &FNiagaraTypeRegistry::GetCoreType(CoreType);
	};

	for (int32 CoreIndex = 0; CoreIndex < int32(ENiagaraCoreType::Count); ++CoreIndex)
	{
		const ENiagaraCoreType CoreType = ENiagaraCoreType(CoreIndex);
		const FNiagaraTypeDefinition& Core = FNiagaraTypeRegistry::GetCoreType(CoreType);
		if (!Core.IsValid() || !UsesReservedSlot(Core, CoreType))
		{
			AddError(FString::Printf(TEXT("Core type %d is not valid or doesn't resolve to its reserved slot"), CoreIndex));
		}
	}

	// Written out here rather than taken from the registry's own source table, so a swapped or misplaced entry fails. The static
	// defs (GetFloatDef() and so on) are copied from the registry, so they can't serve as the expectation.
	const TPair<ENiagaraCoreType, const UObject*> ExpectedObjects[] =
	{
		{ ENiagaraCoreType::ParameterMap, FNiagaraParameterMap::StaticStruct() },
		{ ENiagaraCoreType::ID, FNiagaraID::StaticStruct() },
		{ ENiagaraCoreType::RandInfo, FNiagaraRandInfo::StaticStruct() },
		{ ENiagaraCoreType::Numeric, FNiagaraNumeric::StaticStruct() },
		{ ENiagaraCoreType::Float, FNiagaraFloat::StaticStruct() },
		{ ENiagaraCoreType::Bool, FNiagaraBool::StaticStruct() },
		{ ENiagaraCoreType::Int, FNiagaraInt32::StaticStruct() },
		{ ENiagaraCoreType::Vec2, TVariantStructure<FVector2f>::Get() },
		{ ENiagaraCoreType::Vec3, TVariantStructure<FVector3f>::Get() },
		{ ENiagaraCoreType::Vec4, TVariantStructure<FVector4f>::Get() },
		{ ENiagaraCoreType::Color, TBaseStructure<FLinearColor>::Get() },
		{ ENiagaraCoreType::Position, FNiagaraPosition::StaticStruct() },
		{ ENiagaraCoreType::Quat, TVariantStructure<FQuat4f>::Get() },
		{ ENiagaraCoreType::Matrix4, FNiagaraMatrix::StaticStruct() },
		{ ENiagaraCoreType::Wildcard, FNiagaraWildcard::StaticStruct() },
		{ ENiagaraCoreType::Half, FNiagaraHalf::StaticStruct() },
		{ ENiagaraCoreType::HalfVec2, FNiagaraHalfVector2::StaticStruct() },
		{ ENiagaraCoreType::HalfVec3, FNiagaraHalfVector3::StaticStruct() },
		{ ENiagaraCoreType::HalfVec4, FNiagaraHalfVector4::StaticStruct() },
		{ ENiagaraCoreType::UObject, UObject::StaticClass() },
		{ ENiagaraCoreType::UMaterial, UMaterialInterface::StaticClass() },
		{ ENiagaraCoreType::UTexture, UTexture::StaticClass() },
		{ ENiagaraCoreType::UTextureRenderTarget, UTextureRenderTarget::StaticClass() },
		{ ENiagaraCoreType::UStaticMesh, UStaticMesh::StaticClass() },
		{ ENiagaraCoreType::USimCache, UNiagaraSimCache::StaticClass() },
		{ ENiagaraCoreType::CollisionEvent, FNiagaraCollisionEventPayload::StaticStruct() },
		{ ENiagaraCoreType::Double, FNiagaraDouble::StaticStruct() },
		{ ENiagaraCoreType::Vector2D, TBaseStructure<FVector2D>::Get() },
		{ ENiagaraCoreType::Vector, TBaseStructure<FVector>::Get() },
		{ ENiagaraCoreType::Vector4, TBaseStructure<FVector4>::Get() },
		{ ENiagaraCoreType::QuatD, TBaseStructure<FQuat>::Get() },
	};
	static_assert(UE_ARRAY_COUNT(ExpectedObjects) == int32(ENiagaraCoreType::Count), "Every core type needs an expected object");
	for (const TPair<ENiagaraCoreType, const UObject*>& Expected : ExpectedObjects)
	{
		const UObject* Actual = FNiagaraTypeRegistry::GetCoreType(Expected.Key).ClassStructOrEnum;
		if (Actual != Expected.Value)
		{
			AddError(FString::Printf(TEXT("Core slot %d holds %s, expected %s"), int32(Expected.Key), *GetNameSafe(Actual), *GetNameSafe(Expected.Value)));
		}
	}

	TestTrue(TEXT("GetFloatDef uses the Float slot"), UsesReservedSlot(FNiagaraTypeDefinition::GetFloatDef(), ENiagaraCoreType::Float));
	TestTrue(TEXT("GetVec4Def uses the Vec4 slot"), UsesReservedSlot(FNiagaraTypeDefinition::GetVec4Def(), ENiagaraCoreType::Vec4));
	TestTrue(TEXT("GetUTextureDef uses the UTexture slot"), UsesReservedSlot(FNiagaraTypeDefinition::GetUTextureDef(), ENiagaraCoreType::UTexture));
	TestTrue(TEXT("GetCollisionEventDef uses the CollisionEvent slot"), UsesReservedSlot(FNiagaraTypeDefinition::GetCollisionEventDef(), ENiagaraCoreType::CollisionEvent));
	TestTrue(TEXT("The LWC GetVectorDef uses the Vector slot"), UsesReservedSlot(FNiagaraTypeHelper::GetVectorDef(), ENiagaraCoreType::Vector));
	TestTrue(TEXT("The LWC GetDoubleDef uses the Double slot"), UsesReservedSlot(FNiagaraTypeHelper::GetDoubleDef(), ENiagaraCoreType::Double));
	TestTrue(TEXT("A fresh definition of a core struct uses its reserved slot"), UsesReservedSlot(FNiagaraTypeDefinition(FNiagaraFloat::StaticStruct()), ENiagaraCoreType::Float));
	TestFalse(TEXT("The static variant of a core type is a different type"), UsesReservedSlot(FNiagaraTypeDefinition::GetBoolDef().ToStaticDef(), ENiagaraCoreType::Bool));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryCoreHandleTest, "System.Plugins.Niagara.TypeRegistry.CoreHandlesAreConstants", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryCoreHandleTest::RunTest(const FString& Parameters)
{
	constexpr FNiagaraTypeDefinitionHandle FloatHandle = FNiagaraTypeDefinitionHandle::Core(ENiagaraCoreType::Float);
	TestTrue(TEXT("A constant core handle equals a handle built from the static definition"), FloatHandle == FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition::GetFloatDef()));
	TestTrue(TEXT("A constant core handle resolves to the core definition"), *FloatHandle == FNiagaraTypeDefinition::GetFloatDef());
	TestTrue(TEXT("Is() recognizes a handle built from a definition"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(FNiagaraFloat::StaticStruct())).Is(ENiagaraCoreType::Float));
	TestFalse(TEXT("Is() rejects a different core type"), FloatHandle.Is(ENiagaraCoreType::Int));

	TestTrue(TEXT("A default-constructed variable has the Vec4 type"), FNiagaraVariableBase().GetType() == FNiagaraTypeDefinition::GetVec4Def());
	return true;
}

// The registry's writer runs in the open, so a registration or invalidation made inside a transaction stays when the
// transaction aborts. Only runs where the AutoRTFM runtime is enabled (a target built with the AutoRTFM compiler).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryTransactionTest, "System.Plugins.Niagara.TypeRegistry.Transactions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryTransactionTest::RunTest(const FString& Parameters)
{
	// Transact runs the functor non-transactionally when the runtime is off. IsTransactional() avoids linking the AutoRTFM module.
	bool bRuntimeEnabled = false;
	AutoRTFM::Transact([&bRuntimeEnabled]()
	{
		AutoRTFM::Open([&bRuntimeEnabled]() { bRuntimeEnabled = AutoRTFM::IsTransactional(); });
	});
	if (!bRuntimeEnabled)
	{
		AddInfo(TEXT("The AutoRTFM runtime isn't enabled in this build, so there's nothing to test."));
		return true;
	}

	// Unique, so the registrations below allocate new slots inside the transaction on every run, not just the first
	NiagaraTypeRegistryTest::FTestPackage TestPackage(TEXT("Transaction"), NiagaraTypeRegistryTest::EPackagePath::Unique);
	UEnum* AbortedEnum = TestPackage.MakeEnum(TEXT("TransactionAborted"));
	UEnum* CommittedEnum = TestPackage.MakeEnum(TEXT("TransactionCommitted"));
	UEnum* InvalidatedEnum = TestPackage.MakeEnum(TEXT("TransactionInvalidated"));

	// Written from the open, so the values survive an abort
	FNiagaraTypeDefinitionHandle HandleFromAbortedTransaction;
	bool bValidInsideAbortedTransaction = false;
	bool bCoreTypeValidInside = false;

	const AutoRTFM::ETransactionResult AbortedResult = AutoRTFM::Transact([AbortedEnum, &HandleFromAbortedTransaction, &bValidInsideAbortedTransaction, &bCoreTypeValidInside]()
	{
		const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(AbortedEnum) };
		const bool bValid = Handle->IsValid() && Handle->GetEnum() == AbortedEnum;
		const bool bCoreTypeValid = FNiagaraVariableBase().GetType() == FNiagaraTypeDefinition::GetVec4Def();
		AutoRTFM::Open([Handle, bValid, bCoreTypeValid, &HandleFromAbortedTransaction, &bValidInsideAbortedTransaction, &bCoreTypeValidInside]()
		{
			HandleFromAbortedTransaction = Handle;
			bValidInsideAbortedTransaction = bValid;
			bCoreTypeValidInside = bCoreTypeValid;
		});
		AutoRTFM::AbortTransaction();
	});
	TestTrue(TEXT("The first transaction aborted"), AbortedResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestTrue(TEXT("A type registered inside a transaction resolves inside it"), bValidInsideAbortedTransaction);
	TestTrue(TEXT("A default variable resolves to Vec4 inside a transaction"), bCoreTypeValidInside);
	TestTrue(TEXT("A registration made inside an aborted transaction keeps its index"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(AbortedEnum)) == HandleFromAbortedTransaction);
	TestTrue(TEXT("The type registered inside the aborted transaction still resolves"), HandleFromAbortedTransaction->GetEnum() == AbortedEnum);

	// The category getters allocate their arrays in the open, which an abort would leak, so they're read in the committed one
	FNiagaraTypeDefinitionHandle HandleFromCommittedTransaction;
	int32 NumUserVariableTypesInside = 0;
	const AutoRTFM::ETransactionResult CommittedResult = AutoRTFM::Transact([CommittedEnum, &HandleFromCommittedTransaction, &NumUserVariableTypesInside]()
	{
		HandleFromCommittedTransaction = FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(CommittedEnum));
		NumUserVariableTypesInside = FNiagaraTypeRegistry::GetRegisteredUserVariableTypes().Num() + FNiagaraTypeRegistry::GetNumericTypes().Num();
	});
	TestTrue(TEXT("The second transaction committed"), CommittedResult == AutoRTFM::ETransactionResult::Committed);
	TestTrue(TEXT("The category lists can be read inside a transaction"), NumUserVariableTypesInside > 0);
	TestTrue(TEXT("A registration made inside a committed transaction resolves after it"), HandleFromCommittedTransaction->GetEnum() == CommittedEnum);
	TestTrue(TEXT("Registering the same type outside the transaction gives the same handle"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(CommittedEnum)) == HandleFromCommittedTransaction);

	const FNiagaraTypeDefinitionHandle InvalidatedHandle{ FNiagaraTypeDefinition(InvalidatedEnum) };
	const FString PackagePath = TestPackage.Path;
	const AutoRTFM::ETransactionResult InvalidatedResult = AutoRTFM::Transact([&PackagePath]()
	{
		{
			FNiagaraTypeRegistry::FSuspendPluginUnmounting Suspend;
			FNiagaraTypeRegistry::InvalidateTypesByPath(PackagePath);
		}
		AutoRTFM::AbortTransaction();
	});
	TestTrue(TEXT("The third transaction aborted"), InvalidatedResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestFalse(TEXT("An unmount queued and released inside an aborted transaction still happened"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(InvalidatedEnum)));
	TestTrue(TEXT("The unmounted type registers again with its old index"), FNiagaraTypeDefinitionHandle(FNiagaraTypeDefinition(InvalidatedEnum)) == InvalidatedHandle);

	// The abort skips the guard's destructor, so its abort handler has to end the suspension
	const AutoRTFM::ETransactionResult SuspendAbortedResult = AutoRTFM::Transact([]()
	{
		FNiagaraTypeRegistry::FSuspendPluginUnmounting Suspend;
		AutoRTFM::AbortTransaction();
	});
	TestTrue(TEXT("The fourth transaction aborted"), SuspendAbortedResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	NiagaraTypeRegistryTest::FTestPackage SuspendPackage(TEXT("TransactionSuspend"), NiagaraTypeRegistryTest::EPackagePath::Unique);
	UEnum* SuspendEnum = SuspendPackage.MakeEnum(TEXT("TransactionSuspendAborted"));
	const FNiagaraTypeDefinitionHandle SuspendHandle{ FNiagaraTypeDefinition(SuspendEnum) };
	FNiagaraTypeRegistry::InvalidateTypesByPath(SuspendPackage.Path);
	TestFalse(TEXT("An unmount after aborting with unmounting suspended applies at once"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(SuspendEnum)));

	// A guard made outside a transaction and destroyed in one that aborts is alive again afterwards, so it can't have resumed
	NiagaraTypeRegistryTest::FTestPackage OuterSuspendPackage(TEXT("TransactionOuterSuspend"), NiagaraTypeRegistryTest::EPackagePath::Unique);
	UEnum* OuterSuspendEnum = OuterSuspendPackage.MakeEnum(TEXT("TransactionOuterSuspend"));
	const FNiagaraTypeDefinitionHandle OuterSuspendHandle{ FNiagaraTypeDefinition(OuterSuspendEnum) };
	TOptional<FNiagaraTypeRegistry::FSuspendPluginUnmounting> OuterSuspend;
	OuterSuspend.Emplace();
	const AutoRTFM::ETransactionResult OuterSuspendResult = AutoRTFM::Transact([&OuterSuspend]()
	{
		OuterSuspend.Reset();
		AutoRTFM::AbortTransaction();
	});
	TestTrue(TEXT("The fifth transaction aborted"), OuterSuspendResult == AutoRTFM::ETransactionResult::AbortedByRequest);
	FNiagaraTypeRegistry::InvalidateTypesByPath(OuterSuspendPackage.Path);
	TestTrue(TEXT("A guard destroyed in an aborted transaction still suspends unmounting"), NiagaraTypeRegistryTest::IsListed(*OuterSuspendHandle));
	OuterSuspend.Reset();
	TestFalse(TEXT("Destroying the guard after the abort ends the suspension"), NiagaraTypeRegistryTest::IsListed(*OuterSuspendHandle));
	return true;
}

// Goes through the real unmount path: an explicitly loaded content plugin is mounted, a type is registered under its mount
// point, and unmounting the plugin (IPluginManager::OnPluginUnmounted) unlists it until GC destroys it. A new object at the
// same path after remounting gets the old index back. The second pass unmounts while unmounting is suspended, as
// FortGlobals does, then remounts with the object still alive (IPluginManager::OnNewPluginContentMounted).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeRegistryPluginRemountTest, "System.Plugins.Niagara.TypeRegistry.PluginUnmountAndRemount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeRegistryPluginRemountTest::RunTest(const FString& Parameters)
{
	IPluginManager& PluginManager = IPluginManager::Get();
	const FString PluginName = FString::Printf(TEXT("NiagaraTypeRegistryTest%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString PluginDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), PluginName));
	const FString PluginFile = FPaths::Combine(PluginDir, PluginName + TEXT(".uplugin"));
	IFileManager::Get().MakeDirectory(*FPaths::Combine(PluginDir, TEXT("Content")), true);
	FFileHelper::SaveStringToFile(TEXT("{ \"FileVersion\": 3, \"FriendlyName\": \"Niagara type registry test\", \"CanContainContent\": true, \"ExplicitlyLoaded\": true }"), *PluginFile);

	auto Mount = [this, &PluginManager, &PluginName]()
	{
		return TestTrue(TEXT("The test plugin mounts"), PluginManager.MountExplicitlyLoadedPlugin(PluginName));
	};
	auto Unmount = [this, &PluginManager, &PluginName]()
	{
		FText Reason;
		const bool bUnmounted = PluginManager.UnmountExplicitlyLoadedPlugin(PluginName, &Reason);
		if (!bUnmounted)
		{
			AddError(FString::Printf(TEXT("The test plugin didn't unmount: %s"), *Reason.ToString()));
		}
		return bUnmounted;
	};
	// Moves an object out of the plugin, so the next one can take its path and the old one can be collected.
	auto Retire = [](UObject* Object)
	{
		Object->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		Object->MarkAsGarbage();
	};
	auto MakeEnum = [&PluginName]()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/%s/RemountEnum"), *PluginName));
		return NewObject<UEnum>(Package, TEXT("RemountEnum"), RF_Public | RF_Transient);
	};

	if (TestTrue(TEXT("The test plugin is added"), PluginManager.AddToPluginsList(PluginFile)) && Mount())
	{
		UEnum* FirstEnum = MakeEnum();
		const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(FirstEnum) };
		TestTrue(TEXT("A type under the plugin's mount point registers"), Handle->IsValid() && Handle->GetEnum() == FirstEnum);

		if (Unmount())
		{
			TestFalse(TEXT("Unmounting the plugin unlists its type"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(FirstEnum)));
			TestTrue(TEXT("The unmounted type resolves to its object until GC destroys it"), Handle->GetEnum() == FirstEnum);
			Retire(FirstEnum);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			TestFalse(TEXT("The unmounted type is invalid once its object is destroyed"), Handle->IsValid());

			if (Mount())
			{
				UEnum* SecondEnum = MakeEnum();
				const FNiagaraTypeDefinitionHandle RemountedHandle{ FNiagaraTypeDefinition(SecondEnum) };
				TestTrue(TEXT("A new object at the same path gets the old index back"), RemountedHandle == Handle);
				TestTrue(TEXT("The old handle resolves to the new object"), Handle->IsValid() && Handle->GetEnum() == SecondEnum);

				{
					FNiagaraTypeRegistry::FSuspendPluginUnmounting Suspend;
					if (Unmount())
					{
						TestTrue(TEXT("While unmounting is suspended the type stays listed"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(SecondEnum)));
					}
				}
				TestFalse(TEXT("The deferred unmount unlists the type when the suspension ends"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(SecondEnum)));
				TestTrue(TEXT("The deferred unmount leaves the type resolving to its object"), Handle->GetEnum() == SecondEnum);

				if (Mount())
				{
					TestTrue(TEXT("Remounting the plugin lists a type whose object outlived the unmount"), NiagaraTypeRegistryTest::IsListed(FNiagaraTypeDefinition(SecondEnum)));
					Unmount();
				}
				Retire(SecondEnum);
			}
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	PluginManager.RemoveFromPluginsList(PluginFile);
	IFileManager::Get().DeleteDirectory(*PluginDir, false, true);
	return true;
}

#endif

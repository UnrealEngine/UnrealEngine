// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#include "HAL/PlatformProcess.h"
#include "TestCommon/Expectations.h"
#include "TestHarness.h"
#include "TestObject.h"
#include "UObject/Class.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/UObjectAnnotation.h"
#include "Tasks/Task.h"
#include "Async/ParallelFor.h"
#include "Async/ManualResetEvent.h"

TEST_CASE("UObjectAnnotation::ThreadSafety", "[UObjectAnnotation]")
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	FUObjectAnnotationSparseBool AnnotationTest;
	FGCObject::StaticInit();

	UE::FManualResetEvent DoneEvent;
	UE::Tasks::FTask WatchdogTask =
		UE::Tasks::Launch(
			TEXT("WatchdogTask"),
			[&DoneEvent]()
			{
				double StartTime = FPlatformTime::Seconds();
				while (!DoneEvent.WaitFor(UE::FMonotonicTimeSpan::FromSeconds(1)))
				{
					if (FPlatformTime::Seconds() - StartTime > 60.0f)
					{
						UE_LOGF(LogTemp, Fatal, "UObjectAnnotation::ThreadSafety is non responsive and likely dead-locked. Aborting program.");
					}
				}
			}
		);

	ParallelFor(16,
		[&AnnotationTest](int32)
		{
			TStrongObjectPtr<UPackage> Package = nullptr;
			{
				FGCScopeGuard Guard;
				Package = TStrongObjectPtr<UPackage>(NewObject<UPackage>());
			}

			for (int32 Index = 0; Index < 1000; ++Index)
			{
				AnnotationTest.Set(Package.Get());
				CHECK(AnnotationTest.Get(Package.Get()));

				FPlatformProcess::YieldCycles(FMath::RandRange(0, 10000));

				if (IsInGameThread())
				{
					Package = TStrongObjectPtr<UPackage>(NewObject<UPackage>());
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				}
				else
				{
					AnnotationTest.Clear(Package.Get());
					CHECK(!AnnotationTest.Get(Package.Get()));
				}

				FPlatformProcess::YieldCycles(FMath::RandRange(0, 10000));
			}

			Package->ClearInternalFlags(EInternalObjectFlags::Async);
		}
	);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	DoneEvent.Notify();
	WatchdogTask.Wait();
}

TEST_CASE("UObjectAnnotation::GarbageCollectionUnregistersAnnotation", "[UObjectAnnotation]")
{
	FUObjectAnnotationSparseBool AnnotationTest;
	FGCObject::StaticInit();

	UObject* OldPackage = nullptr;
	{
		TStrongObjectPtr<UPackage> Package(NewObject<UPackage>());
		OldPackage = Package.Get();

		AnnotationTest.Set(OldPackage);
		CHECK(AnnotationTest.Get(OldPackage));
	}

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// Garbage collection should have unregistered the annotation automatically.
	CHECK(!AnnotationTest.Get(OldPackage));
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/RemoteObjectDataFuture.h"
#include "AutoRTFM.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PreprocessorHelpers.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Fork.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/RemoteObjectSerialization.h"
#include "UObject/GarbageCollection.h"

static int32 GRemoteObjectsAsyncSerialization = 0;
static FAutoConsoleVariableRef CVarRemoteObjectsAsyncSerialization(
	TEXT("ro.AsyncSerializeObjectData"),
	GRemoteObjectsAsyncSerialization,
	TEXT("When enabled, StartSerializingObjectData serializes remote object data on a worker thread instead of inline on the calling thread"));

namespace UE::RemoteObject::Serialization
{

FRemoteObjectDataFuture::~FRemoteObjectDataFuture()
{
	// The task writes into *Result so it must not outlive this object
	Wait();
}

FRemoteObjectDataFuture& FRemoteObjectDataFuture::operator=(FRemoteObjectDataFuture&& Other)
{
	if (this != &Other)
	{
		// The task writes into *Result so it has to complete before Result is replaced
		Wait();
		Result = MoveTemp(Other.Result);
		Task = MoveTemp(Other.Task);
	}
	return *this;
}

bool FRemoteObjectDataFuture::IsValid() const
{
	return Result.IsValid();
}

bool FRemoteObjectDataFuture::IsReady() const
{
	return Result.IsValid() && (!Task.IsValid() || Task.IsCompleted());
}

void FRemoteObjectDataFuture::Wait()
{
	if (Task.IsValid())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WaitForRemoteObjectData);
		Task.Wait();
	}
}

FRemoteObjectData& FRemoteObjectDataFuture::GetObjectData()
{
	Wait();
	checkf(Result.IsValid(), TEXT("Accessing the object data of a FRemoteObjectDataFuture that holds no results"));
	return Result->ObjectData;
}

TArray<UObject*>& FRemoteObjectDataFuture::GetSerializedObjects()
{
	Wait();
	checkf(Result.IsValid(), TEXT("Accessing the serialized objects of a FRemoteObjectDataFuture that holds no results"));
	return Result->SerializedObjects;
}

TSet<UObject*>& FRemoteObjectDataFuture::GetReferencedObjects()
{
	Wait();
	checkf(Result.IsValid(), TEXT("Accessing the referenced objects of a FRemoteObjectDataFuture that holds no results"));
	return Result->ReferencedObjects;
}

FUObjectMigrationContext* FRemoteObjectDataFuture::GetMigrationContext()
{
	Wait();
	checkf(Result.IsValid(), TEXT("Accessing the migration context of a FRemoteObjectDataFuture that holds no results"));
	return Result->MigrationContext.GetPtrOrNull();
}

void FRemoteObjectDataFuture::FResult::AddReferencedObjects(FReferenceCollector& Collector)
{
	// The task holds FGCScopeGuard while serializing so GC can only run before it acquires the lock (SerializedObjects is already gathered then and
	// doesn't change afterwards) or after serialization is complete.
	// ReferencedObjects is not exposed to GC. While the task runs it only contains objects referenced by the (GC visible) objects in SerializedObjects,
	// but once the caller starts modifying the serialized objects that's no longer guaranteed, so this future is not meant to be kept around across GC.
	// Eliminating references is disallowed so that SerializedObjects stays valid even if the serialized objects get marked as garbage (which also
	// keeps them alive for as long as this future exists).
	Collector.AllowEliminatingReferences(false);
	Collector.AddReferencedObjects(ObjectPtrWrap(SerializedObjects));
	Collector.AllowEliminatingReferences(true);
}

void GatherObjectsToSerialize(TArray<UObject*>& OutObjectsToSerialize, UObject* InObject, const FUObjectMigrationContext* MigrationContext, ERemoteObjectSerializationFlags InFlags);
void SerializeObjectDataInternal(FRemoteObjectData& OutObjectData, TSet<UObject*>& OutReferencedObjects, TArray<UObject*>& ObjectsToSerialize, UObject* RequestedObject, const FUObjectMigrationContext* MigrationContext);


FRemoteObjectDataFuture StartSerializingObjectData(UObject* InObject, TOptional<FUObjectMigrationContext> MigrationContext, ERemoteObjectSerializationFlags InFlags)
{
	checkf(InObject, TEXT("StartSerializingObjectData: InObject must not be null"));
	// Work launched onto another thread escapes the transaction and can't be rolled back with it. For now this check is only enforced when ro.AsyncSerializeObjectData != 0
	checkf(!GRemoteObjectsAsyncSerialization || !AutoRTFM::IsClosed(), TEXT("StartSerializingObjectData can not be called inside an AutoRTFM transaction"));

	FRemoteObjectDataFuture Future;
	Future.Result = MakeUnique<FRemoteObjectDataFuture::FResult>();
	FRemoteObjectDataFuture::FResult* Result = Future.Result.Get();

	// The future owns the migration context so that it outlives the task
	Result->MigrationContext = MoveTemp(MigrationContext);

	{
		TOptional<FScopedObjectMigrationContext> ScopedMigrationContext;
		if (Result->MigrationContext)
		{
			ScopedMigrationContext.Emplace(*Result->MigrationContext);
		}
		GatherObjectsToSerialize(Result->SerializedObjects, InObject, Result->MigrationContext.GetPtrOrNull(), InFlags);
	}

	// Result stays valid until the task completes because the future waits for it before releasing Result.
	// InObject stays valid because GatherObjectsToSerialize guarantees it's in SerializedObjects which FResult exposes to GC.
	auto SerializeObjectDataBody = [Result, InObject]()
	{
		// The current migration context is only available on the game thread (serializing inline or a task picked up by Wait())
		// todo: make FUObjectMigrationContext::SetCurrentMigrationContext use thread-local storage
		TOptional<FScopedObjectMigrationContext> ScopedMigrationContext;
		if (Result->MigrationContext && IsInGameThread())
		{
			ScopedMigrationContext.Emplace(*Result->MigrationContext);
		}
		FGCScopeGuard Guard; // serialization of a few objects is usually quick so no extra care is needed to make sure the lock is released asap
		SerializeObjectDataInternal(Result->ObjectData, Result->ReferencedObjects, Result->SerializedObjects, InObject, Result->MigrationContext.GetPtrOrNull());
	};

	// Dedicated servers still support threading even though FApp::ShouldUseThreadingForPerformance() returns false for them,
	// but builds running without any worker threads at all have to serialize inline.
	if (GRemoteObjectsAsyncSerialization && (FPlatformProcess::SupportsMultithreading() || FForkProcessHelper::IsForkedMultithreadInstance()))
	{
		Future.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(SerializeObjectDataBody));
	}
	else
	{
		SerializeObjectDataBody();
	}

	return Future;
}

} // namespace UE::RemoteObject::Serialization

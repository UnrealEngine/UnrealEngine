// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteObject.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Class.h"
#include "UObject/GCObject.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "UObject/RemoteObjectTransfer.h"
#include "UObject/RemoteObjectSerialization.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/ObjectHandlePrivate.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include <atomic>

namespace UE::RemoteObject::Private
{

FRemoteServerId RemoteServerId;
std::atomic<uint64> RemoteObjectSerialNumber(1);

class FRemoteObjectMaps
{
	mutable FCriticalSection ObjectMapCritical;
	TMap<FRemoteObjectId, UE::RemoteObject::Handle::FRemoteObjectStub*> RemoteObjects;
	TMap<FRemoteObjectId, UObject*> IdToObjectMap;

public:

	bool IsRemote(FRemoteObjectId ObjectId) const
	{
		FScopeLock MapLock(&ObjectMapCritical);
		bool bResult = !IdToObjectMap.Contains(ObjectId);
		return bResult;
	}

	void MapObject(UObject* Object)
	{
		FRemoteObjectId Id = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);
		{
			FScopeLock MapLock(&ObjectMapCritical);
			UObject*& MappedObject = IdToObjectMap.FindOrAdd(Id);
			MappedObject = Object;
		}
	}

	void UnmapObject(UObject* Object)
	{
		FRemoteObjectId Id = UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);
		{
			FScopeLock MapLock(&ObjectMapCritical);
			IdToObjectMap.Remove(Id);
		}
	}

	UObject* FindObject(FRemoteObjectId Id)
	{
		FScopeLock MapLock(&ObjectMapCritical);
		UObject** MappedObject = IdToObjectMap.Find(Id);
		return MappedObject ? *MappedObject : nullptr;
	}

	UE::RemoteObject::Handle::FRemoteObjectStub* FindRemoteObjectStub(FRemoteObjectId Id)
	{
		using namespace UE::RemoteObject::Handle;

		FScopeLock MapLock(&ObjectMapCritical);
		FRemoteObjectStub* ExistingStub = RemoteObjects.FindChecked(Id);
		return ExistingStub;
	}

	UE::RemoteObject::Handle::FRemoteObjectStub* FindOrAddRemoteObjectStub(FRemoteObjectId Id)
	{
		using namespace UE::RemoteObject::Handle;

		FScopeLock MapLock(&ObjectMapCritical);
		FRemoteObjectStub*& ExistingStub = RemoteObjects.FindOrAdd(Id);
		if (!ExistingStub)
		{
			ExistingStub = new FRemoteObjectStub();
			ExistingStub->Id = Id;
			ExistingStub->RemoteServerId = Id.GetServerId();
		}
		return ExistingStub;
	}

	UE::RemoteObject::Handle::FRemoteObjectStub* FindOrAddRemoteObjectStub(UObject* Object, FRemoteServerId DestinationServerId)
	{
		using namespace UE::RemoteObject::Handle;

		FScopeLock MapLock(&ObjectMapCritical);
		FRemoteObjectStub*& ExistingStub = RemoteObjects.FindOrAdd(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object));
		if (!ExistingStub)
		{
			ExistingStub = new FRemoteObjectStub(Object);
		}
		ExistingStub->RemoteServerId = DestinationServerId;
		return ExistingStub;
	}
};
FRemoteObjectMaps* ObjectMaps = nullptr;

void InitRemoteObjects()
{
	ObjectMaps = new FRemoteObjectMaps();

	uint32 ServerIdNumber = 0;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MultiServerLocalId="), ServerIdNumber))
	{
		if (!FParse::Value(FCommandLine::Get(), TEXT("LocalPeerId="), ServerIdNumber))
		{
			ServerIdNumber = 1;
		}
	}
	checkf(ServerIdNumber != 0, TEXT("Remote Server Id=%u is not valid"), ServerIdNumber);
	RemoteServerId = FRemoteServerId(ServerIdNumber);

	if (!FCoreUObjectDelegates::RemoteObjectTransferDelegate.IsBound())
	{
		FCoreUObjectDelegates::RemoteObjectTransferDelegate.BindStatic(&UE::RemoteObject::Serialization::Disk::SaveObjectToDisk);
	}
	if (!FCoreUObjectDelegates::RequestRemoteObjectDelegate.IsBound())
	{
		FCoreUObjectDelegates::RequestRemoteObjectDelegate.BindStatic(&UE::RemoteObject::Serialization::Disk::LoadObjectFromDisk);
	}

	FCoreDelegates::OnEndFrame.AddStatic(&TickRemoteObjectRequests);
}

void MarkAsRemote(UObject* Object, FRemoteServerId DestinationServerId)
{
	static_assert(sizeof(FObjectHandle) == sizeof(UObject*));
	FUObjectItem* ObjectItem = GUObjectArray.ObjectToObjectItem(Object);
	ObjectItem->SetFlags(EInternalObjectFlags::Remote);
	ObjectItem->ClearFlags(EInternalObjectFlags_RootFlags);
	ObjectMaps->FindOrAddRemoteObjectStub(Object, DestinationServerId);
}

void MarkAsLocal(UObject* Object)
{
	FUObjectItem* ObjectItem = GUObjectArray.ObjectToObjectItem(Object);
	ObjectItem->ClearFlags(EInternalObjectFlags::Remote);
}

void MapObject(UObject* Object)
{
	ObjectMaps->MapObject(Object);
}

void UnmapObject(UObject* Object)
{
	ObjectMaps->UnmapObject(Object);
}

UObject* FindObject(FRemoteObjectId ObjectId)
{
	UObject* Object = ObjectMaps->FindObject(ObjectId);
	return Object;
}

UE::RemoteObject::Handle::FRemoteObjectStub* FindRemoteObjectStub(FRemoteObjectId ObjectId)
{
	return ObjectMaps->FindRemoteObjectStub(ObjectId);
}

} // namespace UE::RemoteObject::Private

namespace UE::RemoteObject
{
	FRemoteServerId GetGlobalServerId()
	{
		return UE::RemoteObject::Private::RemoteServerId;
	}
}

namespace UE::RemoteObject::Handle
{

FRemoteObjectStub::FRemoteObjectStub(UObject* Object)
{
	using namespace UE::CoreUObject::Private;

	Id = FObjectHandleUtils::GetRemoteId(Object);
	if (UObject* Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object))
	{
		OuterId = FObjectHandleUtils::GetRemoteId(Outer);
	}
}

bool IsRemote(FRemoteObjectId ObjectId)
{
	return UE::RemoteObject::Private::ObjectMaps->IsRemote(ObjectId);
}

bool IsRemote(UObject* Object)
{
	const int32 InternalIndex = GUObjectArray.ObjectToIndex(Object);
	bool bResult = InternalIndex >= 0 && GUObjectArray.IndexToObject(InternalIndex)->HasAnyFlags(EInternalObjectFlags::Remote);
	return bResult;
}

UObject* ResolveObject(const FRemoteObjectStub* Stub)
{
	using namespace UE::RemoteObject::Transfer;
	using namespace UE::RemoteObject::Private;

	UObject* Object = ObjectMaps->FindObject(Stub->Id);
	bool bRemoteObject = false;
	if (Object)
	{
		bRemoteObject = IsRemote(Object);
	}
	else
	{
		bRemoteObject = IsRemote(Stub->Id);
	}
	if (bRemoteObject)
	{
		UObject* Outer = Object ? Object->GetOuter() : ObjectMaps->FindObject(Stub->OuterId);
		Object = MigrateObjectFromRemoteServer(Stub->Id, Stub->RemoteServerId, Outer);
	}
	if (Object)
	{
		MarkAsLocal(Object);
	}
	else
	{
		Object = nullptr;
	}
	return Object;
}

COREUOBJECT_API UObject* ResolveObject(UObject* Object)
{
	using namespace UE::RemoteObject::Private;

	FRemoteObjectStub* Stub = ObjectMaps->FindRemoteObjectStub(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object));
	return ResolveObject(Stub);
}

} // namespace UE::RemoteObject::Handle

namespace UE::CoreUObject::Private
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	void FObjectHandleUtils::ChangeRemoteId(UObjectBase* Object, FRemoteObjectId Id)
	{
		using namespace UE::RemoteObject::Private;
		UnmapObject((UObject*)Object);
		Object->RemoteId = Id;
		MapObject((UObject*)Object);
	}

	FRemoteObjectHandlePrivate::FRemoteObjectHandlePrivate(UObject* Object)
	{
		if (Object)
		{
			PointerOrHandle = UPTRINT(Object);
		}
		else
		{
			PointerOrHandle = 0;
		}
	}

	FRemoteObjectHandlePrivate::FRemoteObjectHandlePrivate(UE::RemoteObject::Handle::FRemoteObjectStub* RemoteInfo)
	{
		PointerOrHandle = UPTRINT(RemoteInfo) | 1;
	}

	FRemoteObjectHandlePrivate FRemoteObjectHandlePrivate::ConvertToRemoteHandle(UObject* Object)
	{
		using namespace UE::RemoteObject::Handle;
		using namespace UE::RemoteObject::Private;		

		FRemoteObjectStub* Stub = ObjectMaps->FindRemoteObjectStub(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object));
		return FRemoteObjectHandlePrivate(Stub);
	}

	FRemoteObjectHandlePrivate FRemoteObjectHandlePrivate::FromIdNoResolve(FRemoteObjectId ObjectId)
	{
		using namespace UE::RemoteObject::Handle;
		using namespace UE::RemoteObject::Private;

		UObject* Obj = nullptr;
		if (ObjectId.IsValid())
		{
			Obj = ObjectMaps->FindObject(ObjectId);
			if (Obj && !Obj->HasAnyInternalFlags(EInternalObjectFlags::Remote))
			{
				return FRemoteObjectHandlePrivate(Obj);
			}
			else if (FRemoteObjectStub* Stub = ObjectMaps->FindOrAddRemoteObjectStub(ObjectId))
			{
				return FRemoteObjectHandlePrivate(Stub);
			}
			check(false);
		}
		return FRemoteObjectHandlePrivate(Obj);
	}
#endif // UE_WITH_REMOTE_OBJECT_HANDLE

} // namespace UE::CoreUObject::Private

FRemoteObjectId FRemoteObjectId::Generate()
{
	using namespace UE::RemoteObject::Private;

	return FRemoteObjectId(RemoteServerId, RemoteObjectSerialNumber.fetch_add(1));
}

FRemoteObjectId FRemoteObjectId::FromObject(const UObject* Object)
{
	return UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Object);
}

FArchive& operator<<(FArchive& Ar, FRemoteObjectId& Id)
{
	Ar << Id.Id;
	return Ar;
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteObjectSerialization.h"
#include "UObject/RemoteObject.h"
#include "UObject/RemoteObjectTransfer.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Templates/Casts.h"
#include "Async/Async.h"
#include "UObject/ObjectHandlePrivate.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

namespace UE::RemoteObject::Serialization::Disk
{

FString GenerateRemoteObjectFilename(FRemoteObjectId ObjectId)
{
	return FPaths::Combine(*FPaths::ProjectSavedDir(), *(ObjectId.ToString() + TEXT(".tmp")));
}

void LoadObjectFromDisk(FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
{
	TUniquePtr<FArchive> FileReader{ IFileManager::Get().CreateFileReader(*GenerateRemoteObjectFilename(ObjectId)) };
	checkf(FileReader.IsValid(), TEXT("Unable to create file reader for remote object %s"), *ObjectId.ToString());
	FRemoteObjectData* ObjectData = new FRemoteObjectData();
	
	*FileReader << ObjectData->Bytes;
	FileReader->Close();

	UE::RemoteObject::Transfer::OnObjectDataReceived(ObjectId, ObjectData);
}

void SaveObjectToDisk(FRemoteObjectId ObjectId, FRemoteServerId ServerId, FRemoteObjectData& ObjectData)
{
	TUniquePtr<FArchive> FileWriter{ IFileManager::Get().CreateFileWriter(*GenerateRemoteObjectFilename(ObjectId)) };
	checkf(FileWriter.IsValid(), TEXT("Unable to create file writer for remote object %s"), *ObjectId.ToString());
	
	*FileWriter << ObjectData.Bytes;
	FileWriter->Close();
}

} // namespace UE::RemoteObject::Serialization::Disk

namespace UE::RemoteObject::Serialization
{

enum class ERemoteReferenceType : uint8
{
	None = 0,
	IdOnly = 1,
	PathName = 2
};

FArchive& operator<<(FArchive& Ar, ERemoteReferenceType& RefType)
{
	uint8 SerialziedType = (uint8)RefType;
	Ar << SerialziedType;
	RefType = (ERemoteReferenceType)SerialziedType;
	return Ar;
}

class FArchiveRemoteObjectWriter : public FMemoryWriter
{
	UObject* RootObject = nullptr;	
	TArray<UObject*>& ObjectsToSerialize;
	const TSet<UObject*>& SerializedObjects;
	TArray<FName>& Names;
	TMap<FName, int32>& NameMap;

	ERemoteReferenceType WriteObjectReference(UObject*& Obj)
	{
		using namespace UE::CoreUObject::Private;

		ERemoteReferenceType Type = ERemoteReferenceType::None;
		FRemoteObjectId Id;

		if (Obj)
		{
			Id = FObjectHandleUtils::GetRemoteId(Obj);

			if (Obj == RootObject || UE::RemoteObject::Handle::IsRemote(Obj) || Obj->IsIn(RootObject) || (Id.GetServerId().IsValid() && Id.GetServerId() != UE::RemoteObject::GetGlobalServerId()))
			{
				Type = ERemoteReferenceType::IdOnly;
			}
			else
			{
				Type = ERemoteReferenceType::PathName;
			}
		}

		*this << Type;
		// Always serialize unique id as objects may not exist on the other server and then we may need to pull them from this server
		if (Type != ERemoteReferenceType::None)
		{
			*this << Id;
		}

		if (Type == ERemoteReferenceType::PathName)
		{
			FString PathName = GetPathNameSafe(Obj);
			*this << PathName;
		}

		return Type;
	}

public:

	FArchiveRemoteObjectWriter(UObject* InRootObject, FRemoteObjectData& OutBytes, TArray<UObject*>& OutObjectsToSerialize, const TSet<UObject*>& InSerializedObjects, TArray<FName>& InOutNames, TMap<FName, int32>& InOutNameMap)
		: FMemoryWriter(OutBytes.Bytes)
		, RootObject(InRootObject)
		, ObjectsToSerialize(OutObjectsToSerialize)
		, SerializedObjects(InSerializedObjects)
		, Names(InOutNames)
		, NameMap(InOutNameMap)
	{
		SetPortFlags(PPF_IncludeTransient);
	}

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		FRemoteObjectId ObjId;
		ERemoteReferenceType RefType = WriteObjectReference(Obj);
		if (RefType == ERemoteReferenceType::IdOnly)
		{
			if (Obj && Obj->IsIn(RootObject))
			{
				ObjectsToSerialize.Add(Obj);
			}			
		}
		if (Obj)
		{
			// Map all references we encounter during serialization, especially if they're objects that are not going to be serialized
			// because we may end up needing to resolve them later if a remote server requests them with their unique id.
			// Note: we could just hash all objects with their FRemoteObjectId in UObjectHash.cpp but for now we can limit the memory impact by hashing 
			// only those we encounter when serializing objects that are actually going to be migrated
			UE::RemoteObject::Private::MapObject(Obj);
		}

		return *this;
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		int32 NameIndex = -1;
		if (int32* ExistingNameIndex = NameMap.Find(Name))
		{
			NameIndex = *ExistingNameIndex;
		}
		else
		{
			NameIndex = Names.Add(Name);
			NameMap.Add(Name, NameIndex);
		}
		*this << NameIndex;
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FObjectPtr& Value) override 
	{ 
		return FArchiveUObject::SerializeObjectPtr(*this, Value); 
	}
	virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
	virtual FArchive& operator<<(FWeakObjectPtr& Value) override { return FArchiveUObject::SerializeWeakObjectPtr(*this, Value); }
};

void SerializeRemoteObject(UObject* Object, FArchive& Ar)
{
	using namespace UE::RemoteObject;
	using namespace UE::RemoteObject::Private;
	using namespace UE::CoreUObject::Private;

	FName Name = Object->GetFName();
	FRemoteObjectId Id = FObjectHandleUtils::GetRemoteId(Object);
	UClass* Class = Object->GetClass();
	UObject* Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object);

	MapObject(Class);
	MapObject(Outer);

	Ar << Name;
	Ar << Id;
	Ar << Class;
	Ar << Outer;

	Object->Serialize(Ar);
}

class FArchiveRemoteObjectReader : public FMemoryReader
{
	TArray<FName>& Names;
	TMap<FRemoteObjectId, TArray<FObjectPtr*>> IdToPtrMap;

	void StoreUnresolvedHandle(FRemoteObjectId Id, FObjectPtr* Ptr)
	{
		TArray<FObjectPtr*>& HandleList = IdToPtrMap.FindOrAdd(Id);
		HandleList.Add(Ptr);
	}

	ERemoteReferenceType ReadObjectReference(FObjectPtr& Value)
	{
		ERemoteReferenceType Type;		
		*this << Type;

		if (Type != ERemoteReferenceType::None)
		{
			FRemoteObjectId ObjId;
			*this << ObjId;

			bool bNeedsResolvingWithId = true;
			if (Type == ERemoteReferenceType::PathName)
			{
				FString PathName;
				*this << PathName;
				checkf(!PathName.IsEmpty(), TEXT("Serialized remote object with empty path name but it should've been ERemoteReferenceType::None"));

				// Try to resolve path name immediately as we expect the object to exist in memory.
				UObject* Obj = ::FindObject<UObject>(nullptr, *PathName);
				if (Obj)
				{
					Value = FObjectPtr(Obj);
					bNeedsResolvingWithId = false;
				}
			}
			if (bNeedsResolvingWithId)
			{
				// If the serialized reference was not found in memory or if the reference was serialized as id-only 
				// keep it as an unresolved ObjectPtr and store a pointer to it so that we can try to resolve it after all objects have been deserialize
#if UE_WITH_REMOTE_OBJECT_HANDLE
				FObjectHandle Handle = FObjectHandle::FromIdNoResolve(ObjId);
				Value = FObjectPtr(Handle);
				if (!Value.IsResolved())
				{
					StoreUnresolvedHandle(ObjId, &Value);
				}
#endif // UE_WITH_REMOTE_OBJECT_HANDLE
			}
		}
		else
		{
			Value = FObjectPtr();
		}
		return Type;
	}

public:

	FArchiveRemoteObjectReader(const FRemoteObjectData& InBytes, TArray<FName>& InNames)
		: FMemoryReader(InBytes.Bytes)
		, Names(InNames)
	{
		SetPortFlags(PPF_IncludeTransient);
	}

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		FObjectPtr Value;
		ReadObjectReference(Value);
		check(Value.IsResolved());
		Obj = Value.Get();
		return *this;
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		int32 NameIndex = -1;
		*this << NameIndex;
		Name = Names[NameIndex];
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FObjectPtr& Value) override 
	{
		ReadObjectReference(Value);
		return *this;
	}

	virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
	virtual FArchive& operator<<(FWeakObjectPtr& Value) override { return FArchiveUObject::SerializeWeakObjectPtr(*this, Value); }

	/**
	* Fixup (resolve) all deserialized FObjectPtrs
	*/
	void ResolveObjectPtrs(const TArray<UObject*>& SerializedObjects)
	{
		for (UObject* Obj : SerializedObjects)
		{
			if (TArray<FObjectPtr*>* UnresolvedPtrs = IdToPtrMap.Find(UE::CoreUObject::Private::FObjectHandleUtils::GetRemoteId(Obj)))
			{
				for (FObjectPtr* Ptr : *UnresolvedPtrs)
				{
					*Ptr = FObjectPtr(Obj);
				}
			}
		}
	}
};

UObject* DeserializeRemoteObject(FArchive& Ar, UObject* DestinationOuter)
{
	using namespace UE::RemoteObject;
	using namespace UE::RemoteObject::Private;

	FName Name;
	FRemoteObjectId Id;
	FObjectPtr ClassPtr;
	FObjectPtr OuterPtr;

	Ar << Name;
	Ar << Id;
	Ar << ClassPtr;
	Ar << OuterPtr;

	UClass* Class = CastChecked<UClass>(ClassPtr.Get());
	UObject* Outer = OuterPtr.Get();

	UObject* Object = NewObject<UObject>(Outer, Class, Name, RF_NoFlags, nullptr, false, nullptr, nullptr, Id);
	MapObject(Object);
	MarkAsLocal(Object);

	Object->Serialize(Ar);

	return Object;
}

void SerializeNames(FArchive& Ar, TArray<FName>& InNames)
{
	int32 NumNames = InNames.Num();
	Ar << NumNames;
	for (FName& Name : InNames)
	{
		FString NameString = Name.ToString();
		Ar << NameString;
	}
}

void DeserializeNames(FArchive& Ar, TArray<FName>& OutNames)
{
	int32 NumNames = 0;
	Ar << NumNames;
	for (int32 NameIndex = 0; NameIndex < NumNames; ++NameIndex)
	{
		FString NameString;
		Ar << NameString;
		OutNames.Add(FName(NameString, FNAME_Add));
	}
}

FRemoteObjectData* SerializeObjectData(UObject* Object, TSet<UObject*>& OutObjects)
{
	using namespace UE::RemoteObject;

	FRemoteObjectData* ObjectData = new FRemoteObjectData();
	TArray<UObject*> ObjectsToSerialize;
	TArray<FName> Names;
	TMap<FName, int32> NameMap;
	int32 Version = 0;
	int64 HeaderOffset = 0;

	{
		FArchiveRemoteObjectWriter Ar(Object, *ObjectData, ObjectsToSerialize, OutObjects, Names, NameMap);
		ObjectsToSerialize.Add(Object);

		Ar << Version;
		const int64 OffsetOfHeaderOffset = Ar.Tell();
		Ar << HeaderOffset;

		for (int32 ObjectIndex = 0; ObjectIndex < ObjectsToSerialize.Num(); ++ObjectIndex)
		{
			UObject* ObjectToSerialize = ObjectsToSerialize[ObjectIndex];
			if (!OutObjects.Contains(ObjectToSerialize))
			{
				OutObjects.Add(ObjectToSerialize);
				SerializeRemoteObject(ObjectToSerialize, Ar);
			}
		}

		HeaderOffset = Ar.Tell();
		Ar.Seek(OffsetOfHeaderOffset);
		Ar << HeaderOffset;
		Ar.Seek(HeaderOffset);

		int32 NumObjects = OutObjects.Num();
		Ar << NumObjects;
		SerializeNames(Ar, Names);
	}

	return ObjectData;
}

void DeserializeObjectData(FRemoteObjectData& ObjectData, UObject* DestinationOuter, TArray<UObject*>& OutObjects)
{
	int32 Version = 0;
	int64 HeaderOffset = 0;
	int32 NumObjects = 0;
	TArray<FName> Names;

	FArchiveRemoteObjectReader Ar(ObjectData, Names);

	Ar << Version;
	Ar << HeaderOffset;

	const int64 ObjectDataOffset = Ar.Tell();
	Ar.Seek(HeaderOffset);

	Ar << NumObjects;
	DeserializeNames(Ar, Names);

	Ar.Seek(ObjectDataOffset);

	for (int32 ObjectIndex = 0; ObjectIndex < NumObjects; ++ObjectIndex)
	{
		OutObjects.Add(DeserializeRemoteObject(Ar, ObjectIndex == 0 ? DestinationOuter : nullptr));
	}

	Ar.ResolveObjectPtrs(OutObjects);
}

} // namespace UE::RemoveObject::Serialization
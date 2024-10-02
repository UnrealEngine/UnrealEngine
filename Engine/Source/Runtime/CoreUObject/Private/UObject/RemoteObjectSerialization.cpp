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
#include "Serialization/ArchiveSerializedPropertyChain.h"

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

const FRemoteObjectConstructionParams* FRemoteObjectConstructionOverrides::Find(FName InName, UObject* InOuter) const
{
	const FRemoteObjectId OuterId(InOuter);
	// At the moment the number of serialized objects is usually pretty low (< 10) so no need for hash table lookups
	for (const FRemoteObjectConstructionParams& RemoteObjectParams : Overrides)
	{
		if (RemoteObjectParams.Name == InName && RemoteObjectParams.OuterId == OuterId)
		{
			return &RemoteObjectParams;
		}
	}
	return nullptr;
}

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

#ifndef UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
#define UE_WITH_REMOTEOBJECTWRITER_DEBUGGING 0
#endif

class FArchiveRemoteObjectWriter : public FMemoryWriter
{
	UObject* RootObject = nullptr;
	FRemoteObjectData& ObjectData;
	TArray<UObject*>& ObjectsToSerialize;
	const TSet<UObject*>& SerializedObjects;
	TArray<FName>& Names;
	TMap<FName, int32>& NameMap;

#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
	FString SerializationScope;	

	struct FSerializeStats
	{
		int64 Size = 0;
		int64 Count = 0;
	};
	TMap<FString, TMap<FProperty*, FSerializeStats>> ObjectPropertyStats;
	TMap<FString, FSerializeStats> PathNameStats;
#endif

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
#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
			const int64 StartPos = Tell();
#endif

			FString PathName = GetPathNameSafe(Obj);
			*this << PathName;

#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
			FSerializeStats& Stats = PathNameStats.FindOrAdd(PathName);
			Stats.Count++;
			Stats.Size += Tell() - StartPos;
#endif
		}

		return Type;
	}

public:

	FArchiveRemoteObjectWriter(UObject* InRootObject, FRemoteObjectData& OutBytes, TArray<UObject*>& OutObjectsToSerialize, const TSet<UObject*>& InSerializedObjects, TArray<FName>& InOutNames, TMap<FName, int32>& InOutNameMap)
		: FMemoryWriter(OutBytes.Bytes)
		, RootObject(InRootObject)
		, ObjectData(OutBytes)
		, ObjectsToSerialize(OutObjectsToSerialize)
		, SerializedObjects(InSerializedObjects)
		, Names(InOutNames)
		, NameMap(InOutNameMap)
	{
		SetPortFlags(PPF_IncludeTransient);
	}

	virtual ~FArchiveRemoteObjectWriter()
	{
#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
		DumpStatsToLog();
#endif
	}

	int32 AddNameToNameMap(const FName& Name)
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
		return NameIndex;
	}

	FORCEINLINE UObject* GetRootObject() const
	{
		return RootObject;
	}

#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
	void DumpStatsToLog()
	{
		UE_LOG(LogRemoteObject, Log, TEXT("Object Data stats for %s %s (Total: %d):"), *FRemoteObjectId(RootObject).ToString(), *GetFullNameSafe(RootObject), ObjectData.Bytes.Num());

		for (const TPair<FString, TMap<FProperty*, FSerializeStats>>& ObjectStatsPair : ObjectPropertyStats)
		{
			const FString& Obj = ObjectStatsPair.Key;
			const TMap<FProperty*, FSerializeStats>& PropStats = ObjectStatsPair.Value;

			int64 Total = 0;
			for (const TPair<FProperty*, FSerializeStats>& PropertyPair : PropStats)
			{
				const FSerializeStats& Stats = PropertyPair.Value;
				Total += Stats.Size;
			}

			UE_LOG(LogRemoteObject, Log, TEXT("  Data serialized for %s (Total: %lld):"), *Obj, Total);
			
			for (const TPair<FProperty*, FSerializeStats>& PropertyPair : PropStats)
			{
				FProperty* Prop = PropertyPair.Key;
				const FSerializeStats& Stats = PropertyPair.Value;
				UE_LOG(LogRemoteObject, Log, TEXT("    %s: size: %lld, count: %lld"), Prop ? *GetFullNameSafe(Prop) : TEXT("Native Serialize"), Stats.Size, Stats.Count);
			}
		}

		{
			int64 PathNameTotalCount = 0;
			int64 PathNameTotalSize = 0;
			for (const TPair<FString, FSerializeStats>& StatPair : PathNameStats)
			{
				PathNameTotalCount += StatPair.Value.Count;
				PathNameTotalSize += StatPair.Value.Size;
			}

			UE_LOG(LogRemoteObject, Log, TEXT("  Serialized %lld PathNames (Total: %lld):"), PathNameTotalCount, PathNameTotalSize);
			for (const TPair<FString, FSerializeStats>& StatPair : PathNameStats)
			{
				UE_LOG(LogRemoteObject, Log, TEXT("    %s: size: %lld, count: %lld"), *StatPair.Key, StatPair.Value.Size, StatPair.Value.Count);
			}
		}
		
	}

	void SetSerializationScope(const TCHAR* InScope)
	{
		SerializationScope = InScope;
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		FProperty* CurrentProperty = nullptr;
		if (const FArchiveSerializedPropertyChain* PropChain = GetSerializedPropertyChain())
		{
			if (PropChain->GetNumProperties())
			{
				CurrentProperty = PropChain->GetPropertyFromRoot(0);
			}
		}

		TMap<FProperty*, FSerializeStats>& ObjectStats = ObjectPropertyStats.FindOrAdd(SerializationScope);
		FSerializeStats& PropertyStats = ObjectStats.FindOrAdd(CurrentProperty);

		const int64 StartPos = Tell();
		
		FMemoryWriter::Serialize(Data, Num);

		PropertyStats.Size += Tell() - StartPos;
		PropertyStats.Count++;		
	}
#endif // UE_WITH_REMOTEOBJECTWRITER_DEBUGGING

	virtual FArchive& operator<<(UObject*& Obj) override
	{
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
		int32 NameIndex = AddNameToNameMap(Name);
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

struct FRemoteObjectWriterScope
{
	FArchiveRemoteObjectWriter& Writer;

	FRemoteObjectWriterScope(FArchiveRemoteObjectWriter& InWriter, const TCHAR* InScope)
		: Writer(InWriter)
	{
#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
		Writer.SetSerializationScope(InScope);
#endif
	}
	FRemoteObjectWriterScope(FArchiveRemoteObjectWriter& InWriter, UObject* InObjectScope)
		: Writer(InWriter)
	{
#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
		UObject* Root = Writer.GetRootObject();
		UObject* RootOuter = UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Root);
		Writer.SetSerializationScope(*InObjectScope->GetFullName(RootOuter));
#endif
	}
	~FRemoteObjectWriterScope()
	{
#if UE_WITH_REMOTEOBJECTWRITER_DEBUGGING
		Writer.SetSerializationScope(nullptr);
#endif
	}
};

FArchive& operator<<(FArchive& Ar, FRemoteObjectHeader& Header)
{
	Ar << Header.Name;
	Ar << Header.RemoteId;
	Ar << Header.Class;
	Ar << Header.Outer;
	Ar << Header.Archetype;
	return Ar;
}

void SerializeRemoteObject(UObject* Object, FArchive& Ar, FRemoteObjectHeader& OutHeader)
{
	using namespace UE::RemoteObject;
	using namespace UE::RemoteObject::Private;
	using namespace UE::CoreUObject::Private;

	OutHeader.Name = Object->GetFName();
	OutHeader.RemoteId = FObjectHandleUtils::GetRemoteId(Object);
	OutHeader.Class = Object->GetClass();
	UObject* Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object);
	OutHeader.Outer = Outer;
	OutHeader.Archetype = Object->GetArchetype();

	MapObject(OutHeader.Class.Get());
	MapObject(Outer);
	MapObject(OutHeader.Archetype.Get());

	Object->Serialize(Ar);
}

class FArchiveRemoteObjectReader : public FMemoryReader
{
	TArray<FName>& Names;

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
};

/**
* Archive that replaces unresolved FObjectPtrs (TObjectPtrs<>) with actual pointers to deserialized objects
*/
class FArchiveRemoteReferencePatcher : public FArchiveUObject
{
	TMap<FRemoteObjectId, UObject*> IdToObjectMap;

	void InitObjectMap(const TArray<UObject*>& DeserializedObjects)
	{
		for (UObject* Obj : DeserializedObjects)
		{
			IdToObjectMap.Add(FRemoteObjectId(Obj), Obj);
		}
	}

	void PatchObjectReference(FObjectPtr& Value)
	{
#if UE_WITH_REMOTE_OBJECT_HANDLE
		using namespace UE::RemoteObject::Handle;
		const FRemoteObjectStub* Stub = Value.GetHandleRef().ToStub();
		if (UObject** ResolvedObject = IdToObjectMap.Find(Stub->Id))
		{
			Value = FObjectPtr(*ResolvedObject);
		}
#endif
	}

public:

	FArchiveRemoteReferencePatcher(const TArray<UObject*>& DeserializedObjects)
	{
		ArIsObjectReferenceCollector = true;
		SetIsPersistent(false);
		InitObjectMap(DeserializedObjects);
	}

	virtual FArchive& operator<<(FObjectPtr& Value) override
	{
		if (!Value.IsResolved())
		{
			PatchObjectReference(Value);
		}
		return *this;
	}
};

FRemoteObjectConstructionOverrides::FRemoteObjectConstructionOverrides(const TArray<FRemoteObjectHeader>& InObjectHeaders)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	Overrides.Reserve(InObjectHeaders.Num());
	for (const FRemoteObjectHeader& Header : InObjectHeaders)
	{
		FRemoteObjectConstructionParams& Params = Overrides.Emplace_GetRef();
		Params.Name = Header.Name;
#if UE_WITH_REMOTE_OBJECT_HANDLE
		Params.OuterId = GetRemoteObjectId(Header.Outer.GetHandle());
#endif
		Params.RemoteId = Header.RemoteId;
		Params.SerialNumber = Header.SerialNumber;
	}
}

UObject* ConstructeRemoteObject(UObject* DestinationOuter, const FRemoteObjectHeader& Header, FRemoteObjectConstructionOverrides* ConstructionOverrides)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	UClass* Class = CastChecked<UClass>(Header.Class.Get());
	UObject* Outer = Header.Outer.Get();	
	FName Name = Header.Name;

	// The object may already exist in memory (it could be a default subobject of an object we've just created)
	UObject* Object = StaticFindObjectFast(Class, Outer, Name);
	if (Object && FRemoteObjectId(Object) != Header.RemoteId)
	{
		UE_LOG(LogRemoteObject, Warning, TEXT("Received remote object %s with identical pathname (%s) as a local object %s. Remote object will be renamed."), *Header.RemoteId.ToString(), *Object->GetPathName(), *FRemoteObjectId(Object).ToString());
		Name = FName();
		Object = nullptr;
	}

	// If not or the object is marked as remote (which means we brought it back before it was GC'd) (re)construct it
	if (!Object || IsRemote(Object))
	{
		FStaticConstructObjectParameters Params(Class);
		Params.Outer = Outer;
		Params.Name = Name;
		Params.SerialNumber = Header.SerialNumber;
		Params.Template = Header.Archetype.Get();
#if UE_WITH_REMOTE_OBJECT_HANDLE
		Params.RemoteId = Header.RemoteId;
		Params.RemoteSubObjectOverrides = ConstructionOverrides;
#endif

		// Using StaticConstructObject_Internal to pass the extra parameters (RemoteId and SubobjectOverrides) which are not exposed to normal APIs
		Object = StaticConstructObject_Internal(Params);
	}

	checkf(FRemoteObjectId(Object) == Header.RemoteId, TEXT("Created an object with a different ID:%s than requested:%s"), *FRemoteObjectId(Object).ToString(), *Header.RemoteId.ToString());

	MapObject(Object);
	MarkAsLocal(Object);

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
	using namespace UE::RemoteObject::Handle;

	FRemoteObjectData* ObjectData = new FRemoteObjectData();
	TArray<UObject*> ObjectsToSerialize;
	TArray<FName> Names;
	TArray<FRemoteObjectHeader> ObjectHeaders;
	TMap<FName, int32> NameMap;
	int32 Version = 0;
	int64 HeaderOffset = 0;

	{
		FArchiveRemoteObjectWriter Ar(Object, *ObjectData, ObjectsToSerialize, OutObjects, Names, NameMap);
		ObjectsToSerialize.Add(Object);

		int64 OffsetOfHeaderOffset = 0;
		{
			FRemoteObjectWriterScope Scope(Ar, TEXT("Header"));
			Ar << Version;
			OffsetOfHeaderOffset = Ar.Tell();
			Ar << HeaderOffset;
		}

		for (int32 ObjectIndex = 0; ObjectIndex < ObjectsToSerialize.Num(); ++ObjectIndex)
		{
			UObject* ObjectToSerialize = ObjectsToSerialize[ObjectIndex];
			if (!OutObjects.Contains(ObjectToSerialize))
			{
				FRemoteObjectWriterScope Scope(Ar, ObjectToSerialize);
				OutObjects.Add(ObjectToSerialize);
				FRemoteObjectHeader& Header = ObjectHeaders.Emplace_GetRef();
				SerializeRemoteObject(ObjectToSerialize, Ar, Header);
				Ar.AddNameToNameMap(Header.Name);
			}
		}

		HeaderOffset = Ar.Tell();
		Ar.Seek(OffsetOfHeaderOffset);
		Ar << HeaderOffset;
		Ar.Seek(HeaderOffset);

		{
			FRemoteObjectWriterScope Scope(Ar, TEXT("NameMap"));
			SerializeNames(Ar, Names);
		}
		{
			FRemoteObjectWriterScope Scope(Ar, TEXT("ObjectHeaders"));
			Ar << ObjectHeaders;
		}
	}

	return ObjectData;
}

void DeserializeObjectData(FRemoteObjectData& ObjectData, UObject* DestinationOuter, TArray<UObject*>& OutObjects)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	int32 Version = 0;
	int64 HeaderOffset = 0;
	TArray<FRemoteObjectHeader> ObjectHeaders;
	TArray<FName> Names;

	FArchiveRemoteObjectReader Ar(ObjectData, Names);

	Ar << Version;
	Ar << HeaderOffset;

	const int64 ObjectDataOffset = Ar.Tell();
	Ar.Seek(HeaderOffset);

	DeserializeNames(Ar, Names);
	Ar << ObjectHeaders;	

	Ar.Seek(ObjectDataOffset);	

	if (ObjectHeaders.Num())
	{
		const FRemoteServerId LocalServerId = UE::RemoteObject::GetGlobalServerId();

		// Try to find any existing WeakObject serial numbers for the objects that are about to be constructed
		for (FRemoteObjectHeader& ObjectHeader : ObjectHeaders)
		{
			if (FRemoteObjectStub* Stub = FindRemoteObjectStub(ObjectHeader.RemoteId))
			{
				ObjectHeader.SerialNumber = Stub->SerialNumber;
				if (!Stub->Name.IsNone())
				{
					// Remote object could've been renamed when it was migrated so always make sure that it has the same name locally
					ObjectHeader.Name = Stub->Name;
				}
			}
		}

		// Construct all objects first
		FRemoteObjectConstructionOverrides ConstructionOverrides(ObjectHeaders);
		OutObjects.Reserve(ObjectHeaders.Num());
		for (int32 ObjectIndex = 0; ObjectIndex < ObjectHeaders.Num(); ++ObjectIndex)
		{
			// Only pass the destination outer to the first object, which is always the root object of the entire hierarchy that was serialized
			OutObjects.Add(ConstructeRemoteObject(ObjectIndex == 0 ? DestinationOuter : nullptr, ObjectHeaders[ObjectIndex], &ConstructionOverrides));
		}

		// Deserialize all objects
		for (UObject* Object : OutObjects)
		{
			Object->Serialize(Ar);
		}

		// Patch any unresolved remote references
		FArchiveRemoteReferencePatcher PatchAr(OutObjects);
		for (UObject* Object : OutObjects)
		{
			Object->Serialize(PatchAr);
		}
	}
}

} // namespace UE::RemoteObject::Serialization
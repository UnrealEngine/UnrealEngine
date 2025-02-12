// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteObjectSerialization.h"
#include "UObject/RemoteObject.h"
#include "UObject/RemoteObjectTransfer.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Templates/Casts.h"
#include "Async/Async.h"
#include "UObject/ObjectHandlePrivate.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"

int32 GRemoteObjectsMigrateFullHierarchy = 1;
static FAutoConsoleVariableRef CVarRemoteObjectsMigrateFullHierarchy(
	TEXT("ro.MigrateFullHierarchy"),
	GRemoteObjectsMigrateFullHierarchy,
	TEXT("Whether remote objects that are default subobjects should be always migrated with their parent objects"));

using FNameIndexType = FRemoteObjectPathName::FNameIndexType;

FArchive& operator<<(FArchive& Ar, FRemoteObjectPathName& PathName)
{
	Ar << PathName.Names;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FRemoteObjectBytes& Chunk)
{
	Ar << Chunk.Bytes;
	return Ar;
}

namespace UE::RemoteObject::Serialization::Disk
{

void SerializeNameTables(FArchive& Ar, FRemoteObjectData& InObjectData)
{
	FNameIndexType NumNames = IntCastChecked<FNameIndexType>(InObjectData.Names.Num());
	Ar << NumNames;
	for (FName& Name : InObjectData.Names)
	{
		FString NameString = Name.ToString();
		Ar << NameString;
	}
	Ar << InObjectData.PathNames;
}

void DeserializeNameTables(FArchive& Ar, FRemoteObjectData& OutObjectData)
{
	OutObjectData.Names.Reset();
	FNameIndexType NumNames = 0;
	Ar << NumNames;
	for (FNameIndexType NameIndex = 0; NameIndex < NumNames; ++NameIndex)
	{
		FString NameString;
		Ar << NameString;
		OutObjectData.Names.Add(FName(NameString, FNAME_Add));
	}
	Ar << OutObjectData.PathNames;
}

FString GenerateRemoteObjectFilename(FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId)
{
	return FPaths::Combine(*FPaths::ProjectSavedDir(), *(FString::Printf(TEXT("%s_%s.remote"), *ObjectId.ToString(), *DestinationServerId.ToString())));
}

void LoadObjectFromDisk(FRemoteTransactionId RequestId, FRemoteWorkPriority RequestPriority, FRemoteObjectId ObjectId, FRemoteServerId CurrentOwnerServerId, FRemoteServerId DestinationServerId)
{
	const FString Filename(GenerateRemoteObjectFilename(ObjectId, CurrentOwnerServerId));
	TUniquePtr<FArchive> FileReader{ IFileManager::Get().CreateFileReader(*Filename) };
	checkf(FileReader.IsValid(), TEXT("Unable to create file reader for remote object %s"), *ObjectId.ToString());
	FRemoteObjectData* ObjectData = new FRemoteObjectData();
	
	DeserializeNameTables(*FileReader, *ObjectData);
	*FileReader << ObjectData->Bytes;
	FileReader->Close();
	IFileManager::Get().Delete(*Filename, false, true, true);

	UE::RemoteObject::Transfer::OnObjectDataReceived(RequestId, FRemoteServerId(), ObjectId, CurrentOwnerServerId, ObjectData);
}

void SaveObjectToDisk(FRemoteTransactionId RequestId, FRemoteObjectId ObjectId, FRemoteServerId DestinationServerId, FRemoteServerId OwnerServerId, FRemoteObjectData& ObjectData)
{
	TUniquePtr<FArchive> FileWriter{ IFileManager::Get().CreateFileWriter(*GenerateRemoteObjectFilename(ObjectId, DestinationServerId)) };
	checkf(FileWriter.IsValid(), TEXT("Unable to create file writer for remote object %s"), *ObjectId.ToString());
	
	SerializeNameTables(*FileWriter, ObjectData);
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

template <typename T>
class TArchiveRemoteObjectBase : public T
{
protected:

	UObject* RootObject = nullptr;
	FRemoteObjectData& ObjectData;
	TArray<uint8> SerializedBytes;
	FString ArchiveName;

#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
	struct FMigratedPropertyStats
	{
		int64 Size = 0;
		int64 Count = 0;
	};

	FString SerializationScope;
	TMap<FString, TMap<FProperty*, FMigratedPropertyStats>> ObjectPropertyStats;

	FString PathNameToString(const FRemoteObjectPathName& PathName) const
	{
		TStringBuilder<256> Result;
		for (int32 PathSegment = PathName.Names.Num() - 1; PathSegment >= 0; --PathSegment)
		{
			ObjectData.Names[PathName.Names[PathSegment]].AppendString(Result);
			if (PathSegment > 0)
			{
				if (PathSegment != (PathName.Names.Num() - 2))
				{
					Result << TEXT('.');
				}
				else
				{
					// at this point the constructed path consists of /Package/Name.ObjectName so we need to use the subobject delimiter
					// see UObjectBaseUtility::GetPathName
					Result << SUBOBJECT_DELIMITER_CHAR;
				}
			}
		}
		return Result.ToString();
	}

	void DumpStatsToLog()
	{
		int64 NameTableSize = 0;
		{
			TArray<uint8> NameTableData;
			FMemoryWriter NameTableWriter(NameTableData);
			UE::RemoteObject::Serialization::Disk::SerializeNameTables(NameTableWriter, ObjectData);
			NameTableSize = NameTableData.Num();
		}

		const int64 TotalSize = NameTableSize + ObjectData.GetNumBytes();

		UE_LOG(LogRemoteObject, Log, TEXT("%s Object Data stats for %s %s (Object Data toal: %d, total: %lld):"), *GetArchiveName(), *FRemoteObjectId(RootObject).ToString(), *GetFullNameSafe(RootObject), ObjectData.GetNumBytes(), TotalSize);
		UE_LOG(LogRemoteObject, Log, TEXT("  Name Table total size: %lld (Names: %d, Paths: %d)"), NameTableSize, ObjectData.Names.Num(), ObjectData.PathNames.Num());

		TArray<FString> SortedPathNames;
		for (const FRemoteObjectPathName& PathName : ObjectData.PathNames)
		{
			SortedPathNames.Add(PathNameToString(PathName));
		}
		SortedPathNames.Sort();
		for (const FString& PathName : SortedPathNames)
		{
			UE_LOG(LogRemoteObject, Log, TEXT("    %s"), *PathName);
		}

		for (const TPair<FString, TMap<FProperty*, FMigratedPropertyStats>>& ObjectStatsPair : ObjectPropertyStats)
		{
			const FString& Obj = ObjectStatsPair.Key;
			const TMap<FProperty*, FMigratedPropertyStats>& PropStats = ObjectStatsPair.Value;

			int64 Total = 0;
			for (const TPair<FProperty*, FMigratedPropertyStats>& PropertyPair : PropStats)
			{
				const FMigratedPropertyStats& Stats = PropertyPair.Value;
				Total += Stats.Size;
			}

			UE_LOG(LogRemoteObject, Log, TEXT("  Data serialized for %s (Total: %lld):"), Obj.Len() ? *Obj : TEXT("Native Serialize"), Total);

			for (const TPair<FProperty*, FMigratedPropertyStats>& PropertyPair : PropStats)
			{
				FProperty* Prop = PropertyPair.Key;
				const FMigratedPropertyStats& Stats = PropertyPair.Value;
				UE_LOG(LogRemoteObject, Log, TEXT("    %s: size: %lld, count: %lld"), Prop ? *GetFullNameSafe(Prop) : TEXT("Native Serialize"), Stats.Size, Stats.Count);
			}
		}
	}
#endif // #if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING

public:

	TArchiveRemoteObjectBase(FRemoteObjectData& InObjectData, const TCHAR* InArchiveName)
		: T(SerializedBytes)
		, ObjectData(InObjectData)
		, ArchiveName(InArchiveName)
	{
		T::SetIsPersistent(false);
		T::SetUseUnversionedPropertySerialization(true);
		T::SetMigratingRemoteObjects(true);
		T::SetPortFlags(PPF_MigratingRemoteObjects);

		if (T::IsLoading())
		{
			int32 NumSerializedBytes = InObjectData.GetNumBytes();
			SerializedBytes.Reserve(NumSerializedBytes);
			for (const FRemoteObjectBytes& Chunk : ObjectData.Bytes)
			{
				SerializedBytes.Append(Chunk.Bytes);
			}			
		}
	}

	virtual ~TArchiveRemoteObjectBase()
	{
		if (SerializedBytes.Num() > ObjectData.GetNumBytes())
		{
			ObjectData.Bytes.Empty();

			constexpr int32 MaxChunkSize = int32(TNumericLimits<uint16>::Max()) - 1;
			const uint8* RawBytes = SerializedBytes.GetData();
			int32 NumBytes = SerializedBytes.Num();
			int32 NumChunks = (NumBytes + MaxChunkSize - 1) / MaxChunkSize;
			ObjectData.Bytes.AddDefaulted(NumChunks);

			for (FRemoteObjectBytes& Chunk : ObjectData.Bytes)
			{
				int32 ChunkSize = FMath::Min(NumBytes, MaxChunkSize);
				if (ChunkSize > 0)
				{
					Chunk.Bytes.AddZeroed(ChunkSize);
					FMemory::Memcpy(Chunk.Bytes.GetData(), RawBytes, ChunkSize);
					RawBytes += ChunkSize;
					NumBytes -= ChunkSize;
				}
			}
		}
#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
		DumpStatsToLog();
#endif
	}

	virtual FString GetArchiveName() const override
	{
		return ArchiveName;
	}

	void SetRootObject(UObject* InRoot)
	{
		RootObject = InRoot;
	}

	UObject* GetRootObject() const
	{
		return RootObject;
	}

#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
	void SetSerializationScope(const TCHAR* InScope)
	{
		SerializationScope = InScope;
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		FProperty* CurrentProperty = nullptr;
		if (const FArchiveSerializedPropertyChain* PropChain = T::GetSerializedPropertyChain())
		{
			if (PropChain->GetNumProperties())
			{
				CurrentProperty = PropChain->GetPropertyFromRoot(0);
			}
		}

		TMap<FProperty*, FMigratedPropertyStats>& ObjectStats = ObjectPropertyStats.FindOrAdd(SerializationScope);
		FMigratedPropertyStats& PropertyStats = ObjectStats.FindOrAdd(CurrentProperty);

		const int64 StartPos = T::Tell();

		T::Serialize(Data, Num);

		PropertyStats.Size += T::Tell() - StartPos;
		PropertyStats.Count++;
	}
#endif // UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
};

class FArchiveRemoteObjectWriter : public TArchiveRemoteObjectBase<FMemoryWriter>
{
	TArray<UObject*>& ObjectsToSerialize;
	const TSet<UObject*>& SerializedObjects;
	TMap<FName, FNameIndexType> NameMap;
	TMap<UObject*, FNameIndexType> PathNameMap;

	void WriteObjectReference(const FObjectPtr& ObjPtr)
	{
		using namespace UE::CoreUObject::Private;

		ERemoteReferenceType Type = ERemoteReferenceType::None;
#if UE_WITH_REMOTE_OBJECT_HANDLE
		FRemoteObjectId Id = ObjPtr.GetRemoteId();
#else
		FRemoteObjectId Id;
#endif
		UObject* Obj = nullptr;

		if (ObjPtr)
		{
			if (ObjPtr.IsResolved())
			{
				Obj = ObjPtr.Get();
				checkf(Obj, TEXT("Attempting to serialize resolved Object pointer but the pointer resolves to null (%s)"), *Id.ToString());
				Obj->SetInternalFlags(EInternalObjectFlags::RemoteReference);
				check(!UE::RemoteObject::Handle::IsRemote(Obj));

				Id = FObjectHandleUtils::GetRemoteId(Obj);

				if (Obj == RootObject || Obj->IsIn(RootObject) || (Id.GetServerId().IsValid() && Id.GetServerId() != UE::RemoteObject::GetGlobalServerId()))
				{
					Type = ERemoteReferenceType::IdOnly;
				}
				else
				{
					
					Type = ERemoteReferenceType::PathName;
				}
			}
			else
			{
				Type = ERemoteReferenceType::IdOnly;
			}
		}

		*this << Type;
		// Always serialize unique id as objects may not exist on the other server and then we may need to pull them from this server
		if (Type != ERemoteReferenceType::None)
		{
			*this << Id;
		}

		if (Type == ERemoteReferenceType::IdOnly)
		{
			// Add subobjects of the root object to the list of objects to serialize
			if (Obj && Obj->IsIn(RootObject))
			{
				ObjectsToSerialize.Add(Obj);
			}
		}
		else if (Type == ERemoteReferenceType::PathName)
		{
			FNameIndexType PathNameIndex = AddPathNameToNameMap(Obj);
			*this << PathNameIndex;
		}
	}

public:

	FArchiveRemoteObjectWriter(UObject* InRootObject, FRemoteObjectData& OutObjectData, TArray<UObject*>& OutObjectsToSerialize, const TSet<UObject*>& InSerializedObjects)
		: TArchiveRemoteObjectBase<FMemoryWriter>(OutObjectData, TEXT("RemoteObjectWriter"))
		, ObjectsToSerialize(OutObjectsToSerialize)
		, SerializedObjects(InSerializedObjects)
	{
		static_assert(sizeof(FNameIndexType) == sizeof(FRemoteObjectPathName::FNameIndexType), "Name Index type must match the type used for storing remote object path name indices");

		SetRootObject(InRootObject);
	}

	FNameIndexType AddNameToNameMap(const FName& Name)
	{
		FNameIndexType NameIndex = TNumericLimits<FNameIndexType>::Max();
		if (FNameIndexType* ExistingNameIndex = NameMap.Find(Name))
		{
			NameIndex = *ExistingNameIndex;
		}
		else
		{
			int32 NewIndex = ObjectData.Names.Add(Name);
			NameIndex = IntCastChecked<FNameIndexType>(NewIndex);
			NameMap.Add(Name, NameIndex);
		}
		return NameIndex;
	}

	FNameIndexType AddPathNameToNameMap(UObject* Object)
	{
		FNameIndexType PathNameIndex = TNumericLimits<FNameIndexType>::Max();
		if (FNameIndexType* ExistingPathNameIndex = PathNameMap.Find(Object))
		{
			PathNameIndex = *ExistingPathNameIndex;
		}
		else
		{
			int32 NewPathNameIndex = ObjectData.PathNames.AddDefaulted();
			PathNameIndex = IntCastChecked<FNameIndexType>(NewPathNameIndex);

			FRemoteObjectPathName& NewPathName = ObjectData.PathNames[PathNameIndex];
			// Store individual indices of FNames of every object in this object's outer chain
			for (UObject* OuterChain = Object; OuterChain; OuterChain = UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(OuterChain))
			{
				NewPathName.Names.Add(AddNameToNameMap(OuterChain->GetFName()));
			}
			PathNameMap.Add(Object, PathNameIndex);
		}
		return PathNameIndex;
	}

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		WriteObjectReference(FObjectPtr(Obj));
		return *this;
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		FNameIndexType NameIndex = AddNameToNameMap(Name);
		*this << NameIndex;
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FObjectPtr& Value) override 
	{ 
		WriteObjectReference(Value);
		return *this;
	}
	virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
	virtual FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		FObjectPtr Ptr;
#if UE_WITH_REMOTE_OBJECT_HANDLE
		const FRemoteObjectId WeakPtrId = Value.GetRemoteId();
		if (UE::RemoteObject::Handle::IsRemote(WeakPtrId))
		{
			Ptr = FObjectPtr(WeakPtrId);
		}
		else
#endif
		{
			Ptr = Value.Get(/** bEvenIfGarbage */ true);
		}
		WriteObjectReference(Ptr);

		return *this;
	}
};

template <typename T>
struct TRemoteObjectArchiveScope
{
	TArchiveRemoteObjectBase<T>& Ar;

	TRemoteObjectArchiveScope(TArchiveRemoteObjectBase<T>& InAr, const TCHAR* InScope)
		: Ar(InAr)
	{
#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
		Ar.SetSerializationScope(InScope);
#endif
	}
	TRemoteObjectArchiveScope(TArchiveRemoteObjectBase<T>& InAr, UObject* InObjectScope)
		: Ar(InAr)
	{
#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
		UObject* Root = Ar.GetRootObject();
		UObject* RootOuter = UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Root);
		Ar.SetSerializationScope(*InObjectScope->GetFullName(RootOuter));
#endif
	}
	~TRemoteObjectArchiveScope()
	{
#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
		Ar.SetSerializationScope(nullptr);
#endif
	}
};

using FRemoteObjectWriterScope = TRemoteObjectArchiveScope<FMemoryWriter>;
using FRemoteObjectReaderScope = TRemoteObjectArchiveScope<FMemoryReader>;

FArchive& operator<<(FArchive& Ar, FRemoteObjectHeader& Header)
{
	Ar << Header.Name;
	Ar << Header.RemoteId;
	Ar << Header.Class;
	Ar << Header.Outer;
	Ar << Header.Archetype;
	Ar << Header.InternalFlags;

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
	OutHeader.InternalFlags = (int32)(Object->GetInternalFlags() & EInternalObjectFlags::Garbage);

	Object->Serialize(Ar);
}

class FArchiveRemoteObjectReader : public TArchiveRemoteObjectBase<FMemoryReader>
{
	const TArray<FName>& Names;
	const TArray<UObject*>& ResolvedPathNameObjects;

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
				FNameIndexType PathNameIndex = TNumericLimits<FNameIndexType>::Max();
				*this << PathNameIndex;

				// Try to resolve path name immediately as we expect the object to exist in memory.
				UObject* Obj = ResolvedPathNameObjects[PathNameIndex];
				if (Obj)
				{
					Obj->SetInternalFlags(EInternalObjectFlags::RemoteReference);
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

	FArchiveRemoteObjectReader(FRemoteObjectData& InObjectData, const TArray<UObject*>& InResolvedPathNames)
		: TArchiveRemoteObjectBase<FMemoryReader>(InObjectData, TEXT("RemoteObjectReader"))
		, Names(InObjectData.Names)
		, ResolvedPathNameObjects(InResolvedPathNames)
	{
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
		FNameIndexType NameIndex = 0;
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
	virtual FArchive& operator<<(FWeakObjectPtr& Value) override 
	{
		FObjectPtr Ptr;
		ReadObjectReference(Ptr);

		if (Ptr.IsResolved())
		{
			Value = Ptr.Get();
		}
#if UE_WITH_REMOTE_OBJECT_HANDLE
		else
		{
			Value = FWeakObjectPtr(Ptr.GetRemoteId());
		}
#endif // UE_WITH_REMOTE_OBJECT_HANDLE

		return *this;
	}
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
		SetMigratingRemoteObjects(true);
		SetPortFlags(PPF_MigratingRemoteObjects);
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

UObject* ConstructRemoteObject(const FRemoteObjectHeader& Header, FRemoteObjectConstructionOverrides* ConstructionOverrides)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	UClass* Class = CastChecked<UClass>(Header.Class.Get());
	UObject* Outer = nullptr;
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (Header.Outer.IsResolved())
	{
		Outer = Header.Outer.Get();
	}
	else
	{
		Outer = StaticFindObjectFastInternal(Header.Outer.GetRemoteId());
		UE_CLOG(!Outer, LogRemoteObject, Fatal, TEXT("Failed to resolve an Outer when constructing remote object"))
	}
#endif
	FName Name = Header.Name;

	// The object may already exist in memory (it could be a default subobject of an object we've just created)
	UObject* Object = StaticFindObjectFast(Class, Outer, Name);
	if (Object)
	{
		if (FRemoteObjectId(Object) != Header.RemoteId)
		{
			UE_LOG(LogRemoteObject, Warning, TEXT("Received remote object %s with identical pathname (%s) as a local object %s. Remote object will be renamed."), *Header.RemoteId.ToString(), *Object->GetPathName(), *FRemoteObjectId(Object).ToString());
			Name = FName();
			Object = nullptr;
		}
	}
	else
	{
		Object = StaticFindObjectFastInternal(Header.RemoteId);
		if (Object)
		{
			// The object already exists on this server but has been renamed
			Name = Object->GetFName();
		}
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

		{
			// In case we're allocating on top of existing object that's marked as remote don't try to resolve any of its references since they all are going to be destroyed anyway
			FUnsafeToMigrateScope UnsafeToMigrateScope;

			// Using StaticConstructObject_Internal to pass the extra parameters (RemoteId and SubobjectOverrides) which are not exposed to normal APIs
			Object = StaticConstructObject_Internal(Params);
		}
	}

	checkf(FRemoteObjectId(Object) == Header.RemoteId, TEXT("Created an object with a different ID:%s than requested:%s"), *FRemoteObjectId(Object).ToString(), *Header.RemoteId.ToString());

	MarkAsLocal(Object);

	// Update internal flags on the migrated object. It's possible the object being migrated already existed in memory on this server and had the EInternalObjectFlags::Garbage flag set.
	// Unless the migrated version also had this flag set we need to clear it.
	// It's also possible that the local object didn't have this flag set but the migrated one has so we need to set it on this server too (it's not impossible to migrate objects marked as garbage)
	EInternalObjectFlags InternalFlags = (EInternalObjectFlags)Header.InternalFlags;
	// Clearing and setting the garbage flag needs to happen through dedicated functions
	if (!(InternalFlags & EInternalObjectFlags::Garbage))
	{
		Object->ClearGarbage();
	}
	else
	{
		Object->MarkAsGarbage();
		InternalFlags &= ~EInternalObjectFlags::Garbage;
	}
	// Any other internal flags can be set with SetInternalFlags 
	if (InternalFlags != EInternalObjectFlags::None)
	{
		Object->SetInternalFlags(InternalFlags);
	}

	return Object;
}

void ResolvePathNames(FRemoteObjectData& InObjectData, TArray<UObject*>& OutResolvedObjects)
{
	for (const FRemoteObjectPathName& PathName : InObjectData.PathNames)
	{
		UObject* Outer = nullptr;
		UObject* Object = nullptr;
		for (int32 PathNameIndex = PathName.Names.Num() - 1; PathNameIndex >= 0; --PathNameIndex)
		{
			Object = StaticFindObjectFast(UObject::StaticClass(), Outer, InObjectData.Names[PathName.Names[PathNameIndex]]);
			if (!Object)
			{
				break;
			}
			Outer = Object;
		}
		OutResolvedObjects.Add(Object);
	}
}


FRemoteObjectData* SerializeObjectData(UObject* InObject, TSet<UObject*>& OutObjects)
{
	using namespace UE::RemoteObject::Handle;

	FRemoteObjectData* ObjectData = new FRemoteObjectData();
	TArray<UObject*> ObjectsToSerialize;
	TArray<FRemoteObjectPathName> PathNames;
	TArray<FRemoteObjectHeader> ObjectHeaders;
	int32 Version = 0;
	int64 HeaderOffset = 0;
	FRemoteObjectId RequestedObjectId(InObject);
	UObject* Object = InObject;

	if (GRemoteObjectsMigrateFullHierarchy)
	{
		Object = FindCanonicalRootObjectForSerialization(Object);
	}
	
	{
		FArchiveRemoteObjectWriter Ar(Object, *ObjectData, ObjectsToSerialize, OutObjects);
		ObjectsToSerialize.Add(Object);

		int64 OffsetOfHeaderOffset = 0;
		{
			FRemoteObjectWriterScope Scope(Ar, TEXT("Header"));
			Ar << Version;
			Ar << RequestedObjectId;
			OffsetOfHeaderOffset = Ar.Tell();
			Ar << HeaderOffset;
		}

		int32 SerializedObjectIndex = 0;
		bool bSerializedRequestedObject = false;

		do
		{
			for (; SerializedObjectIndex < ObjectsToSerialize.Num(); ++SerializedObjectIndex)
			{
				UObject* ObjectToSerialize = ObjectsToSerialize[SerializedObjectIndex];
				if (!OutObjects.Contains(ObjectToSerialize))
				{
					FRemoteObjectWriterScope Scope(Ar, ObjectToSerialize);
					OutObjects.Add(ObjectToSerialize);
					FRemoteObjectHeader& Header = ObjectHeaders.Emplace_GetRef();
					SerializeRemoteObject(ObjectToSerialize, Ar, Header);
					Ar.AddNameToNameMap(Header.Name);
				}
			}

			bSerializedRequestedObject = OutObjects.Contains(InObject);
			if (!bSerializedRequestedObject)
			{
				// InObject was a default subobject (see GRemoteObjectsMigrateFullHierarchy) but when we serialized its parent 
				// it turned out that the parent had no direct reference to InObject in which case we need to manually add InObject to ObjectsToSerialize list
				ObjectsToSerialize.Add(InObject);
			}
		} while (!bSerializedRequestedObject);

		HeaderOffset = Ar.Tell();
		Ar.Seek(OffsetOfHeaderOffset);
		Ar << HeaderOffset;
		Ar.Seek(HeaderOffset);

		{
			FRemoteObjectWriterScope Scope(Ar, TEXT("ObjectHeaders"));
			Ar << ObjectHeaders;
		}
	}

	return ObjectData;
}

int32 DeserializeObjectData(FRemoteServerId OwnerServerId, FRemoteObjectData& ObjectData, TArray<FRemoteObjectId>& OutObjectRemoteIds, TArray<UObject*>& OutObjects)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	int32 Version = 0;
	FRemoteObjectId RequestedObjectId;
	int64 HeaderOffset = 0;
	TArray<FRemoteObjectHeader> ObjectHeaders;
	TArray<UObject*> ResolvedPathNameObjects;
	int32 RequestedObjectIndex = -1;

	ResolvePathNames(ObjectData, ResolvedPathNameObjects);

	FArchiveRemoteObjectReader Ar(ObjectData, ResolvedPathNameObjects);

	{
		FRemoteObjectReaderScope Scope(Ar, TEXT("Header"));
		Ar << Version;
		Ar << RequestedObjectId;
		Ar << HeaderOffset;
	}

	const int64 ObjectDataOffset = Ar.Tell();

	Ar.Seek(HeaderOffset);
	{
		FRemoteObjectReaderScope Scope(Ar, TEXT("ObjectHeaders"));
		Ar << ObjectHeaders;
	}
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
		OutObjectRemoteIds.Reserve(ObjectHeaders.Num());
		OutObjects.Reserve(ObjectHeaders.Num());
		for (int32 ObjectIndex = 0; ObjectIndex < ObjectHeaders.Num(); ++ObjectIndex)
		{
			OutObjectRemoteIds.Add(ObjectHeaders[ObjectIndex].RemoteId);
			OutObjects.Add(ConstructRemoteObject(ObjectHeaders[ObjectIndex], &ConstructionOverrides));
		}

		// ensure remote object stubs are created and ownership is assigned
		for (int32 ObjectIndex = 0; ObjectIndex < OutObjects.Num(); ++ObjectIndex)
		{
			UObject* Object = OutObjects[ObjectIndex];
			UE::RemoteObject::Private::RegisterRemoteObjectId(FRemoteObjectId(Object), LocalServerId);
			ChangeOwnerServerId(Object, OwnerServerId);
		}

		// Deserialize all objects
		Ar.SetRootObject(OutObjects.Num() ? OutObjects[0] : nullptr);
		for (int32 ObjectIndex = 0; ObjectIndex < OutObjects.Num(); ++ObjectIndex)
		{
			UObject* Object = OutObjects[ObjectIndex];
			FRemoteObjectReaderScope Scope(Ar, Object);
			Object->Serialize(Ar);
			if (RequestedObjectId == FRemoteObjectId(Object))
			{
				RequestedObjectIndex = ObjectIndex;
			}
		}

		// Patch any unresolved remote references
		FArchiveRemoteReferencePatcher PatchAr(OutObjects);
		for (UObject* Object : OutObjects)
		{
			Object->Serialize(PatchAr);
		}
	}
	checkf(RequestedObjectIndex >= 0, TEXT("Received remote object data but the requested object (%s) was not deserialized"), *RequestedObjectId.ToString());
	return RequestedObjectIndex;
}

UObject* FindCanonicalRootObjectForSerialization(UObject* Object)
{
	while (Object && Object->IsDefaultSubobject())
	{
		Object = Object->GetOuter();
	}

	// Sanity check because by definition default subobjects should always have an outer
	checkf(Object, TEXT("Attempted to migrate default subobject (%s) hierarchy but it doesn't have an outer or all outers are also default subobjects"), *GetPathNameSafe(Object));

	return Object;
}

} // namespace UE::RemoteObject::Serialization
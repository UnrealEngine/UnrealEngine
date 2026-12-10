// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/RemoteObjectSerialization.h"
#include "UObject/RemoteObject.h"
#include "UObject/RemoteObjectTransfer.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Class.h"
#include "UObject/Field.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/ObjectHandle.h"
#include "UObject/UObjectAnnotation.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectMigrationContext.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/UnrealType.h"
#include "UObject/RemoteObjectSerializationHelpers.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Templates/Casts.h"
#include "Async/Async.h"
#include "UObject/ObjectHandlePrivate.h"
#include "Containers/StringView.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "HAL/FileManager.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "AutoRTFM.h"
#include <atomic>
#include <type_traits>

int32 GRemoteObjectsMigrateFullHierarchy = 1;
static FAutoConsoleVariableRef CVarRemoteObjectsMigrateFullHierarchy(
	TEXT("ro.MigrateFullHierarchy"),
	GRemoteObjectsMigrateFullHierarchy,
	TEXT("Whether remote objects that are default subobjects should be always migrated with their parent objects"));

int32 GResetBorrowedObjects = 1;
static FAutoConsoleVariableRef CVarResetBorrowedObjects(
	TEXT("ro.ResetBorrowedObjects"),
	GResetBorrowedObjects,
	TEXT("Whether remote objects that were borrowed should be reset upon returning to their owner server instead of being reconstructed"));

int32 GUseImmutableArchetypes = 1;
static FAutoConsoleVariableRef CVarUseImmutableArchetypes(
	TEXT("ro.UseImmutableArchetypes"),
	GUseImmutableArchetypes,
	TEXT("Whether to use immutable archetypes when serializing remote object data"));

int32 GRemoteObjectsExcludeGarbageFromMigration = 1;
static FAutoConsoleVariableRef CVarRemoteObjectsExcludeGarbageFromMigration(
	TEXT("ro.ExcludeGarbageFromMigration"),
	GRemoteObjectsExcludeGarbageFromMigration,
	TEXT("When enabled, garbage subobjects are dropped from an object's migration payload; they stay on the owning server and migrate standalone on demand"));

#ifndef UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION
#define UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION DO_CHECK && !(UE_BUILD_TEST || UE_BUILD_SHIPPING)
#endif

#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING

int32 GDebugRemoteObjectSerialization = 0;
static FAutoConsoleVariableRef CVarDebugRemoteObjectSerialization(
	TEXT("ro.DebugRemoteObjectSerialization"),
	GDebugRemoteObjectSerialization,
	TEXT("Remote object serialization debug logging verbosity. Setting this cvar to 1 dumps only high level stats. 2 dumps detailed property stats."));

#endif // UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING

const UObject* FindImmutableArchetype(const UObject* InObj);

using FNameIndexType = FRemoteObjectTables::FNameIndexType;

DEFINE_LOG_CATEGORY_STATIC(LogRemoteSerialization, Log, All);

#if UE_TRACE_ENABLED && !UE_BUILD_SHIPPING
UE_TRACE_CHANNEL_DEFINE(RemoteObjectTimeChannel, "Adds per-object cpu timing events for remote object migration serialization.");
#endif

FArchive& operator<<(FArchive& Ar, FRemoteObjectBytes& Chunk)
{
	Ar << Chunk.Bytes;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FPackedRemoteObjectHeader& Header)
{
	Ar << Header.NameIndex;
	Ar << Header.IdIndex;
	Ar << Header.OuterIdIndex;
	Ar << Header.ClassIndex;
	Ar << Header.ArchetypeIndex;

	return Ar;
}

namespace UE::RemoteObject::Serialization::Private
{
	/*
	* The migration serial number is shared between 'Local' server id and 'Database'.
	* The reason for that is that we can't have a globally unique database serial number as it's stored locally
	* and effectively it's the current server that restores the object from the database.
	*/
	std::atomic<uint64> MigrationSerialNumber(1);

	FRemoteObjectId GetNextMigrationId(FRemoteServerId ServerId = FRemoteServerId::GetLocalServerId())
	{
		checkf(ServerId.IsLocal() || ServerId.IsDatabase(), TEXT("Migration id can only be generated for the Local server or Database, requested for %s"), *ServerId.ToString());
		uint64 SerialNumber = 0;
		UE_AUTORTFM_OPEN
		{
			uint64 CurrentSerialNumber = MigrationSerialNumber.load(std::memory_order_relaxed);
			do
			{
				SerialNumber = (CurrentSerialNumber <= MAX_REMOTE_OBJECT_SERIAL_NUMBER) ? CurrentSerialNumber : 1;
			} while (!MigrationSerialNumber.compare_exchange_weak(CurrentSerialNumber, SerialNumber + 1, std::memory_order_relaxed));
		};
		return FRemoteObjectId(ServerId, SerialNumber);
	}
}

namespace UE::RemoteObject::Serialization::Disk
{

enum class ERemoteObjectFileType : int32
{
	Unknown = 0,
	Data = 1,
	Redirector = 2,

	MaxPlusOne,
	Max = MaxPlusOne - 1
};

struct FRemoteObjectFileHeader
{
	ERemoteObjectFileType FileType = ERemoteObjectFileType::Unknown;
	FRemoteObjectId RootObjectId;
};

void SerializeFileHeader(FArchive& Ar, FRemoteObjectFileHeader& InHeader)
{
	int32 SerializedFileType = (int32)InHeader.FileType;
	Ar << SerializedFileType;
	Ar << InHeader.RootObjectId;
}

void DeserializeFileHeader(FArchive& Ar, FRemoteObjectFileHeader& OutHeader)
{
	int32 SerializedFileType = -1;
	Ar << SerializedFileType;
	checkf(SerializedFileType >= (int32)ERemoteObjectFileType::Data && SerializedFileType <= (int32)ERemoteObjectFileType::Max, TEXT("Unknown remote object file type %d"), SerializedFileType);
	
	OutHeader.FileType = (ERemoteObjectFileType)SerializedFileType;
	Ar << OutHeader.RootObjectId;
}

void SerializeNameTables(FArchive& Ar, const FRemoteObjectData& InObjectData)
{
	FRemoteObjectId MigrationId = InObjectData.MigrationId;
	Ar << MigrationId;
	Ar << const_cast<FRemoteObjectTables&>(InObjectData.Tables);
	Ar << const_cast<TArray<FPackedRemoteObjectHeader>&>(InObjectData.SerializedObjectHeaders);
}

void DeserializeNameTables(FArchive& Ar, FRemoteObjectData& OutObjectData)
{
	Ar << OutObjectData.MigrationId;
	Ar << OutObjectData.Tables;
	Ar << OutObjectData.SerializedObjectHeaders;
}

FString GenerateRemoteObjectFilename(FRemoteObjectId ObjectId, FRemoteServerId OwnerServerId)
{
	return FPaths::Combine(*FPaths::ProjectSavedDir(), *(FString::Printf(TEXT("%s-%s_%s.remote"), *FRemoteServerId::GetLocalServerId().ToString(), *ObjectId.ToString(ERemoteIdToStringVerbosity::Id), *OwnerServerId.ToString())));
}

void LoadObjectFromDiskInternal(const FUObjectMigrationContext& MigrationContext, FRemoteObjectId RootObjectId, FRemoteObjectData& OutData, ERemoteObjectFileType PreviousFileType)
{
	FString Filename(GenerateRemoteObjectFilename(RootObjectId, MigrationContext.OwnerServerId));
	TUniquePtr<FArchive> FileReader{ IFileManager::Get().CreateFileReader(*Filename) };
	checkf(FileReader.IsValid(), TEXT("Unable to create file reader for remote object %s"), *MigrationContext.ObjectId.ToString());

	FRemoteObjectFileHeader Header;
	DeserializeFileHeader(*FileReader, Header);

	if (Header.FileType == ERemoteObjectFileType::Redirector)
	{
		// We allow only one level of recursion: a redirector must point to an actual data file
		checkf(PreviousFileType != ERemoteObjectFileType::Redirector, TEXT("A remote object file redirector redirected to another redirector (Context Object ID: %s, RootObjectId: %s)"),
			*MigrationContext.ObjectId.ToString(), *RootObjectId.ToString());
		LoadObjectFromDiskInternal(MigrationContext, Header.RootObjectId, OutData, Header.FileType);
	}
	else
	{
		DeserializeNameTables(*FileReader, OutData);
		*FileReader << OutData.Bytes;
	}

	FileReader->Close();
	IFileManager::Get().Delete(*Filename, false, true, true);
}

void LoadObjectFromDisk(const FUObjectMigrationContext& MigrationContext)
{
	FRemoteObjectData ObjectData;
	LoadObjectFromDiskInternal(MigrationContext, MigrationContext.ObjectId, ObjectData, ERemoteObjectFileType::Unknown);

	// Loading the object from disk will restore the MigrationId the data was serialized with but to make things consistent (and not confusing as to where the data came from) 
	// we want a new migration id with the server id set to Database
	ObjectData.MigrationId = UE::RemoteObject::Serialization::Private::GetNextMigrationId(FRemoteServerId(ERemoteServerIdConstants::Database));

	FRemoteObjectId RootObjectId(ObjectData.GetRootSerializedObjectId());
	for (FRemoteObjectId SerializedObjectId : ObjectData)
	{
		if (SerializedObjectId != RootObjectId)
		{
			FString Filename(GenerateRemoteObjectFilename(SerializedObjectId, MigrationContext.OwnerServerId));
			IFileManager::Get().Delete(*Filename, false, true, true);
		}
	}

	// We have transferred ownership from the Database to the local server
	FRemoteServerId LocalServerId = FRemoteServerId::GetLocalServerId();
	const FRemoteServerId& DatabaseId = UE::RemoteObject::Transfer::DatabaseId;
	UE::RemoteObject::Transfer::OnObjectDataReceived(LocalServerId, MigrationContext.ObjectId, DatabaseId, ObjectData);
}

void SaveObjectToDisk(const UE::RemoteObject::Transfer::FMigrateSendParams& Params)
{
	checkf(Params.MigrationContext.ObjectId == Params.ObjectData.GetRootSerializedObjectId(), TEXT("Saving a subobject %s to disk. Only its root %s can be saved directly."),
		*Params.MigrationContext.ObjectId.ToString(), *Params.ObjectData.GetRootSerializedObjectId().ToString());

	{
		TUniquePtr<FArchive> RootFileWriter{ IFileManager::Get().CreateFileWriter(*GenerateRemoteObjectFilename(Params.MigrationContext.ObjectId, Params.MigrationContext.OwnerServerId)) };
		checkf(RootFileWriter.IsValid(), TEXT("Unable to create file writer for remote object %s"), *Params.MigrationContext.ObjectId.ToString());

		FRemoteObjectFileHeader RootHeader{ ERemoteObjectFileType::Data, Params.MigrationContext.ObjectId };
		SerializeFileHeader(*RootFileWriter, RootHeader);
		SerializeNameTables(*RootFileWriter, Params.ObjectData);
		*RootFileWriter << const_cast<TArray<FRemoteObjectBytes>&>(Params.ObjectData.Bytes);
		RootFileWriter->Close();
	}

	FRemoteObjectFileHeader SubobjectHeader{ ERemoteObjectFileType::Redirector, Params.MigrationContext.ObjectId };
	for (FRemoteObjectId SerializedObjectId : Params.ObjectData)
	{
		if (SerializedObjectId != Params.MigrationContext.ObjectId)
		{
			TUniquePtr<FArchive> SubobjectFileWriter{ IFileManager::Get().CreateFileWriter(*GenerateRemoteObjectFilename(SerializedObjectId, Params.MigrationContext.OwnerServerId)) };
			checkf(SubobjectFileWriter.IsValid(), TEXT("Unable to create file writer for remote object redirector %s"), *SerializedObjectId.ToString());
			SerializeFileHeader(*SubobjectFileWriter, SubobjectHeader);
			SubobjectFileWriter->Close();
		}
	}
}

} // namespace UE::RemoteObject::Serialization::Disk

namespace UE::RemoteObject::Serialization
{

UObject* FindArchetype(const UObject* InObj)
{
	using namespace UE::CoreUObject::Private;

	if (GUseImmutableArchetypes)
	{
		bool bNativeObject = true;
		// No need to get the immutable CDO for BP class instance or their subobjects as BP classes are assets themselves and although their CDOs can still technically be modified at runtime
		// they never are because they can be GC'd and reset to their original state when they're reloaded so they're not a persistent storage like the native CDOs
		for (const UObject* OuterIt = InObj; OuterIt && bNativeObject; OuterIt = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(OuterIt))
		{
			UClass* ObjectClass = OuterIt->GetClass();
			bNativeObject = !ObjectClass->HasAnyClassFlags(CLASS_CompiledFromBlueprint);
		}
		if (bNativeObject)
		{
			return const_cast<UObject*>(FindImmutableArchetype(InObj));
		}
	}
	return InObj->GetArchetype();
}

FRemoteObjectConstructionParams* FRemoteObjectConstructionOverrides::Find(FName InName, UObject* InOuter)
{
	const FRemoteObjectId OuterId(InOuter);
	// At the moment the number of serialized objects is usually pretty low (< 10) so no need for hash table lookups
	for (FRemoteObjectConstructionParams& RemoteObjectParams : Overrides)
	{
		if (RemoteObjectParams.Name == InName && RemoteObjectParams.OuterId == OuterId)
		{
			return &RemoteObjectParams;
		}
	}
	return nullptr;
}

FRemoteObjectConstructionOverridesStack& FRemoteObjectConstructionOverridesStack::Get()
{
	thread_local static FRemoteObjectConstructionOverridesStack Singleton;
	return Singleton;
}

FRemoteObjectConstructionOverridesStack::~FRemoteObjectConstructionOverridesStack()
{
	checkf(Stack.Num() == 0, TEXT("RemoteObjectConstructionOverridesStack still contains overrides"));
}

FRemoteObjectConstructionParams* FRemoteObjectConstructionOverridesStack::Find(FName InName, UObject* InOuter)
{
	FRemoteObjectConstructionParams* Result = nullptr;
	for (int32 StackIndex = Stack.Num() - 1; !Result && StackIndex >= 0; --StackIndex)
	{
		Result = Stack[StackIndex]->Find(InName, InOuter);
	}
	return Result;
}

/**
* Base archive for serializing object data for migration
* Implements serialization debugging functionality (see UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING)
*/
template <typename T>
class TArchiveRemoteObjectBase : public T
{
protected:

	UObject* RootObject = nullptr;
	FRemoteObjectData& ObjectData;
	const FUObjectMigrationContext* MigrationContext = nullptr;

	// Support for 32 and/or 64 bit writers
	using FSerializedBytesType = std::conditional_t<std::is_same_v<T, FMemoryWriter64>, TArray64<uint8>, TArray<uint8>>;
	FSerializedBytesType SerializedBytes;

	FString ArchiveName;

#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
	struct FMigratedPropertyStats
	{
		int64 Size = 0;
		int64 Count = 0;
	};

	FString SerializationScope;
	TMap<FString, TMap<FProperty*, FMigratedPropertyStats>> ObjectPropertyStats;

	void DumpStatsToLog()
	{
		if (!GDebugRemoteObjectSerialization)
		{
			return;
		}

		int64 NameTableSize = 0;
		{
			TArray<uint8> NameTableData;
			FMemoryWriter NameTableWriter(NameTableData);
			UE::RemoteObject::Serialization::Disk::SerializeNameTables(NameTableWriter, ObjectData);
			NameTableSize = NameTableData.Num();
		}

		const int64 TotalSize = NameTableSize + ObjectData.GetNumBytes();

		UE_LOGF(LogRemoteSerialization, Log, "%ls Object Data stats for %ls %ls (Object Data total: %d, total: %lld):", *GetArchiveName(), *FRemoteObjectId(RootObject).ToString(), *GetFullNameSafe(RootObject), ObjectData.GetNumBytes(), TotalSize);
		UE_LOGF(LogRemoteSerialization, Log, "  Name Table total size: %lld (Names: %d, RemoteIds: %d, Paths: %d)", NameTableSize, (int32)ObjectData.Tables.GetNumNames(), (int32)ObjectData.Tables.GetNumIds(), (int32)ObjectData.Tables.GetNumPathNames());

		if (GDebugRemoteObjectSerialization < 2)
		{
			return;
		}

		TArray<FString> SortedPathNames;
		for (const FPackedRemoteObjectPathName& PathName : ObjectData.Tables.GetPathNames())
		{
			SortedPathNames.Add(PathName.ToString(ObjectData.Tables));
		}
		SortedPathNames.Sort();
		for (const FString& PathName : SortedPathNames)
		{
			UE_LOGF(LogRemoteSerialization, Log, "    %ls", *PathName);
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

			UE_LOGF(LogRemoteSerialization, Log, "  Data serialized for %ls (Total: %lld):", Obj.Len() ? *Obj : TEXT("Native Serialize"), Total);

			for (const TPair<FProperty*, FMigratedPropertyStats>& PropertyPair : PropStats)
			{
				FProperty* Prop = PropertyPair.Key;
				const FMigratedPropertyStats& Stats = PropertyPair.Value;
				UE_LOGF(LogRemoteSerialization, Log, "    %ls: size: %lld, count: %lld", Prop ? *GetFullNameSafe(Prop) : TEXT("Native Serialize"), Stats.Size, Stats.Count);
			}
		}
	}
#endif // #if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING

public:

	TArchiveRemoteObjectBase(FRemoteObjectData& InObjectData, const FUObjectMigrationContext* InContext, const TCHAR* InArchiveName)
		: T(SerializedBytes)
		, ObjectData(InObjectData)
		, MigrationContext(InContext)
		, ArchiveName(InArchiveName)
	{
		T::SetIsPersistent(false);
		T::SetUseUnversionedPropertySerialization(true);
		T::SetPortFlags(PPF_AvoidRemoteObjectMigration|PPF_ForceTaggedSerialization);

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
#if UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
		DumpStatsToLog();
#endif
	}

	/** Grants access to the raw serialized bytes */
	FSerializedBytesType& GetSerializedBytes()
	{
		return SerializedBytes;
	}

	virtual FString GetArchiveName() const override
	{
		return ArchiveName;
	}

	virtual const FUObjectMigrationContext* GetMigrationContext() const override
	{
		return MigrationContext;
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
		if (GDebugRemoteObjectSerialization > 1)
		{
			SerializationScope = InScope;
		}
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		if (GDebugRemoteObjectSerialization < 2)
		{
			T::Serialize(Data, Num);
		}
		else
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
	}
#endif // UE_WITH_REMOTEOBJECTARCHIVE_DEBUGGING
};

UObject* FRemoteObjectTableGenerator::GetOuterNoResolve(UObject* Object)
{
	return UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object);
}

void FRemoteObjectTableGenerator::Reserve(int32 NumObjects)
{
	constexpr int32 AvgNamesPerObject = 8;
	constexpr int32 AvgIdsPerObject = 2;
	constexpr int32 AvgPathNamesPerObject = 3;

	const int32 NumNames = AvgNamesPerObject * NumObjects;
	const int32 NumRemoteIds = AvgIdsPerObject * NumObjects;
	const int32 NumPathNames = AvgPathNamesPerObject * NumObjects;

	NameMap.Reserve(NumNames);
	RemoteIdMap.Reserve(NumRemoteIds);
	PathNameMap.Reserve(NumPathNames);
	Tables.Reserve(NumNames, NumRemoteIds, NumPathNames);
}

static void PopulateObjectHeader(FRemoteObjectWriterContext& Context, UObject* Object, FRemoteObjectHeader& OutHeader)
{
	using namespace UE::RemoteObject;
	using namespace UE::RemoteObject::Private;
	using namespace UE::CoreUObject::Private;

	FRemoteObjectId RemoteId = FRemoteObjectId(Object);
	checkf(RemoteId.CanBeMigrated(), TEXT("Attempted to serialize %s. %ss can't be migrated"), 
		*RemoteId.ToString(ERemoteIdToStringVerbosity::PathName), *RemoteId.GetServerId().ToString());

	OutHeader.Name = Context.TableGenerator.AddNameToNameMap(Object->GetFName());
	OutHeader.RemoteId = Context.TableGenerator.AddRemoteIdToIdMap(RemoteId);
	OutHeader.Class = Object->GetClass();
	UObject* Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object);
	OutHeader.Outer = Outer;
	OutHeader.Archetype = Object->GetArchetype();
	OutHeader.InternalFlags = (int32)(Object->GetInternalFlags() & EInternalObjectFlags::Garbage);
}

static void CreatePackedObjectHeaders(FRemoteObjectWriterContext& Context, FRemoteObjectData& OutObjectData, const TArray<FRemoteObjectHeader>& InHeaders)
{
	checkf(OutObjectData.SerializedObjectHeaders.Num() == 0, TEXT("Packed object headers already created"));

	for (const FRemoteObjectHeader& Header : InHeaders)
	{
		FPackedRemoteObjectHeader& PackedHeader = OutObjectData.SerializedObjectHeaders.Emplace_GetRef();
		PackedHeader.NameIndex = Header.Name;
		PackedHeader.IdIndex = Header.RemoteId;
		PackedHeader.OuterIdIndex = Context.TableGenerator.AddRemoteIdToIdMap(Header.Outer.GetRemoteId());
		PackedHeader.ClassIndex = Context.TableGenerator.AddPathNameToNameMap(Header.Class);
		checkf(!Header.Archetype.GetRemoteId().CanBeMigrated(), TEXT("Migrated object's archetype can only be an asset that is present on all servers (%s's archetype is %s)"),
			*OutObjectData.GetRemoteObjectId(Header.RemoteId).ToString(ERemoteIdToStringVerbosity::PathName), *Header.Archetype.GetRemoteId().ToString(ERemoteIdToStringVerbosity::PathName));
		PackedHeader.ArchetypeIndex = Context.TableGenerator.AddPathNameToNameMap(Header.Archetype);
	}
}

class FArchiveRemoteObjectWriter : public TArchiveRemoteObjectBase<FMemoryWriter64>
{
protected:

	FRemoteObjectWriterContext& WriterContext;
protected:

	void WriteObjectReference(const FObjectPtr& ObjPtr)
	{
		using namespace UE::CoreUObject::Private;

		const FRemoteObjectId RemoteId = ObjPtr.GetRemoteId();
		FNameIndexType IdIndex = WriterContext.TableGenerator.AddRemoteIdToIdMap(RemoteId);
		*this << IdIndex;
		// Some objects (like Assets) are not migrated: serialize their path name so the receiver resolves its local copy by path instead of migrating.
		if (!RemoteId.CanBeMigrated())
		{
			checkf(ObjPtr.GetResidence() == EResidence::Local, TEXT("%s %s %s"), EnumToString(ObjPtr.GetResidence()), *RemoteId.GetServerId().ToString(), *RemoteId.ToString(ERemoteIdToStringVerbosity::PathName));

			FNameIndexType PathNameIndex = WriterContext.TableGenerator.AddPathNameToNameMap(ObjPtr.Get());
			*this << PathNameIndex;
		}
	}

	void WriteObjectPtr(const FObjectPtr& ObjPtr)
	{
		using namespace UE::CoreUObject::Private;
		using namespace UE::RemoteObject::Private;
		using namespace UE::RemoteObject::Handle;

		WriteObjectReference(ObjPtr);

		if (ObjPtr && ObjPtr.GetResidence() == EResidence::Local)
		{
			UObject* Object = ObjPtr.Get();

			// Anything can be marked as a remote reference, even assets in which case we rely on this flag to be set so that GC calls
			// StoreObjectToDatabase for any remotely referenced asset (and only for remotely referenced assets) that's about to be GC'd
			if (!IsRemoteReference(Object))
			{
				WriterContext.AddReferencedObject(Object);
			}
		}
	}

public:

	FArchiveRemoteObjectWriter(
		UObject* InRootObject,
		FRemoteObjectData& OutObjectData,
		FRemoteObjectWriterContext& InWriterContext,
		const FUObjectMigrationContext* InMigrationContext,
		const TCHAR* ArchiveName = nullptr)
		: TArchiveRemoteObjectBase<FMemoryWriter64>(OutObjectData, InMigrationContext, ArchiveName ? ArchiveName : TEXT("RemoteObjectWriter"))
		, WriterContext(InWriterContext)
	{
		SetRootObject(InRootObject);
	}

	virtual UObject* GetArchetypeFromLoader(const UObject* Obj) override
	{
		return FindArchetype(Obj);
	}

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		WriteObjectPtr(FObjectPtr(Obj));
		return *this;
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		FNameIndexType NameIndex = WriterContext.TableGenerator.AddNameToNameMap(Name);
		*this << NameIndex;
		return *this;
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FObjectPtr& Value) override 
	{ 
		WriteObjectPtr(Value);
		return *this;
	}
	virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
	virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
	virtual FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		using namespace UE::RemoteObject::Handle;
		FObjectPtr Ptr;
#if UE_WITH_REMOTE_OBJECT_HANDLE
		const FRemoteObjectId WeakPtrId = Value.GetRemoteId();
		if (GetResidence(WeakPtrId) != EResidence::Local)
		{
			Ptr = FObjectPtr(WeakPtrId);
		}
		else
#endif
		{
			Ptr = Value.Get(/** bEvenIfGarbage */ true);
		}
		WriteObjectPtr(Ptr);

		return *this;
	}

	// Pre-size the lookup tables and serialization buffer once the object count is known
	void Reserve(int32 NumObjects)
	{
		constexpr int32 AvgBytesPerObject = 256;

		SerializedBytes.Reserve(AvgBytesPerObject * NumObjects);
	}

	void SerializeRemoteObject(UObject* Object)
	{
		WriterContext.SerializedObject = Object;
		WriterContext.SerializedObjectArchetype = GetArchetypeFromLoader(Object);
		Object->Serialize(*this);
		WriterContext.SerializedObject = nullptr;
		WriterContext.SerializedObjectArchetype = nullptr;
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

using FRemoteObjectWriterScope = TRemoteObjectArchiveScope<FMemoryWriter64>;
using FRemoteObjectReaderScope = TRemoteObjectArchiveScope<FMemoryReader>;

FArchive& operator<<(FArchive& Ar, FRemoteObjectHeader& Header)
{
	Ar << Header.Name;
	Ar << Header.RemoteId;
	// Header.Class is intentionally NOT serialized. It duplicates FPackedRemoteObjectHeader::ClassIndex
	Ar << Header.Outer;
	// Header.Archetype is intentionally NOT serialized. It duplicates FPackedRemoteObjectHeader::ArchetypeIndex
	Ar << Header.InternalFlags;

	return Ar;
}

static void ResolvePathNames(FRemoteObjectData& InObjectData, TArray<TObjectPtr<UObject>>& OutResolvedObjects)
{
	using namespace UE::RemoteObject::Handle;

	OutResolvedObjects.Reset(InObjectData.Tables.GetNumPathNames());
	for (const FPackedRemoteObjectPathName& PathName : InObjectData.Tables.GetPathNames())
	{
		FString PackageName(PathName.GetPackageName(InObjectData.Tables).ToString());
		FStringView RelativePath;
		FStringView PackageRoot = FPackageName::SplitPackageNameRoot(FStringView(PackageName), &RelativePath, FPackageName::EPathFormatFlags::MountPointSlashes);

		if (FPackageName::MountPointExists(PackageRoot))
		{
			UObject* Object = PathName.Resolve(InObjectData.Tables);
			OutResolvedObjects.Add(Object);
		}
		else
		{
			using namespace UE::RemoteObject::Private;

			// The mount point isn't present locally, so this reference points at an object on a foreign cluster.
			// Note that at the moment the assumption is that a server id from a foreign cluster does NOT overlap
			// with any of the server ids from the cluster this server belongs to.
			// The stub for this reference will be created with the object id of the innermost object from the pathname.
			const FRemoteObjectId ObjectId = PathName.GetSegmentId(0, InObjectData.Tables);
			// At this point we do not have any means of verifying if the server id of this reference belongs to an external cluster
			// so at least sanity check if the server id does not overlap with the local server id.
			checkf(!ObjectId.IsLocal(), TEXT("Received a reference to an object %s whose outermost package mount point is not present on this server but the object id %s is local"),
				*PathName.ToString(InObjectData.Tables), *ObjectId.ToString(ERemoteIdToStringVerbosity::Id));
			// Add a stub and mark it as belonging to an external cluster
			FRemoteObjectStub* Stub = FindOrAddRemoteObjectStub(ObjectId);
			Stub->bExternalCluster = true;
			Stub->Name = PathName.GetSegmentName(0, InObjectData.Tables);

#if UE_WITH_REMOTE_OBJECT_HANDLE
			// Finally construct a TObjectPtr<> pointing to the remote stub
			FObjectHandle Handle(Stub);
			OutResolvedObjects.Add(TObjectPtr<UObject>(FObjectPtr(Handle)));
#endif // UE_WITH_REMOTE_OBJECT_HANDLE
		}
	}
}

FRemoteObjectReaderContext::FRemoteObjectReaderContext(FRemoteObjectData& InObjectData)
	: ObjectData(InObjectData)
{
	ResolvePathNames(ObjectData, ResolvedPathNameObjects);
}

void FRemoteObjectReaderContext::MarkObjectAsRemoteReference(const UObject* Object)
{
	UE::RemoteObject::Private::MarkAsRemoteReference(Object);
}

class FArchiveRemoteObjectReader : public TArchiveRemoteObjectBase<FMemoryReader>
{
	FRemoteObjectReaderContext& ReaderContext;

	void ReadObjectReference(FObjectPtr& Value)
	{
		using namespace UE::RemoteObject::Private;
		using namespace UE::RemoteObject::Handle;

		// See WriteObjectReference to see what gets serialized when serializing references to objects
		FObjectPtr NewValue;
		FNameIndexType IdIndex;
		*this << IdIndex;

		FRemoteObjectId ObjId = ObjectData.GetRemoteObjectId(IdIndex);
		// Objects that can't be migrated are referenced by path name (see WriteObjectReference); It's still possible there's a remote reference in the ResolvedPathNameObjects lists if it came from a different cluster
		if (!ObjId.CanBeMigrated())
		{
			FNameIndexType PathNameIndex = TNumericLimits<FNameIndexType>::Max(); // deliberatly setting to the max value to assert if something goes wrong
			*this << PathNameIndex;

			TObjectPtr<UObject> Obj = ReaderContext.GetResolvedPathNameObject(PathNameIndex);
			if (Obj)
			{
				if (Obj.GetResidence() != EResidence::Remote)
				{
					MarkAsRemoteReference(Obj);
				}
				NewValue = FObjectPtr(Obj);
			}
			else
			{
				// ResolvePathNames() should have loaded the referenced asset even if it was not present on this server so something went wrong
				UE_LOGF(LogRemoteSerialization, Warning, "Received an asset reference %ls (%ls) but it's not currently loaded.", *ObjectData.GetPathName(PathNameIndex), *ObjId.ToString(ERemoteIdToStringVerbosity::Id));
			}
		}
		else if (ObjId.IsValid())
		{
#if UE_WITH_REMOTE_OBJECT_HANDLE
			FObjectHandle Handle = FObjectHandle::FromIdNoResolve(ObjId);
			NewValue = FObjectPtr(Handle);
#endif // UE_WITH_REMOTE_OBJECT_HANDLE
		}

		SetObjectReference(Value, NewValue);
	}

protected:

	virtual void SetObjectReference(FObjectPtr& CurrentValue, FObjectPtr NewValue)
	{
		CurrentValue = NewValue;
	}

public:

	/**
	 * @param InObjectData:  The serialized object data we are should deserialize
	 * @param InResolvedPathNames:  The existing Resolved Objects that corresponds to InObjectData.PathNames
	 * @param bInAssignedOwnership:  We must take ownership of the objects we deserialize. We could already have ownership of those objects.
	 * @param InDeserializeFlags:  The flags for how we should treat references during deserialization.
	 */
	FArchiveRemoteObjectReader(FRemoteObjectReaderContext& InReaderContext, const FUObjectMigrationContext* InMigrationContext, ERemoteObjectSerializationFlags InDeserializeFlags, const TCHAR* ArchiveName = nullptr)
		: TArchiveRemoteObjectBase<FMemoryReader>(InReaderContext.ObjectData, InMigrationContext, ArchiveName ? ArchiveName : TEXT("RemoteObjectReader"))
		, ReaderContext(InReaderContext)
	{
	}

	UObject* GetResolvedPathNameObject(FNameIndexType PathNameIndex) const
	{
		return ReaderContext.ResolvedPathNameObjects[PathNameIndex];
	}

	virtual FArchive& operator<<(UObject*& Obj) override
	{
		FObjectPtr Value;
		ReadObjectReference(Value);
		check(Value.GetResidence() == EResidence::Local);
		Obj = Value.Get();
		return *this;
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		FNameIndexType NameIndex = 0;
		*this << NameIndex;
		Name = ObjectData.GetName(NameIndex);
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
		using namespace UE::RemoteObject::Handle;

		FObjectPtr Ptr;
		ReadObjectReference(Ptr);

		if (Ptr.GetResidence() == EResidence::Local)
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

	void SerializeRemoteObject(UObject* Object)
	{
		ReaderContext.SerializedObject = Object;
		Object->Serialize(*this);
		ReaderContext.SerializedObject = nullptr;
	}
};

FRemoteObjectConstructionOverrides::FRemoteObjectConstructionOverrides(const FRemoteObjectData& ObjectData, const TArray<FRemoteObjectHeader>& InObjectHeaders)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	Overrides.Reserve(InObjectHeaders.Num());
	for (const FRemoteObjectHeader& Header : InObjectHeaders)
	{
		FRemoteObjectConstructionParams& Params = Overrides.Emplace_GetRef();
		Params.Name = ObjectData.GetName(Header.Name);
#if UE_WITH_REMOTE_OBJECT_HANDLE
		Params.OuterId = ::GetRemoteObjectId(Header.Outer.GetHandle());
#endif
		Params.RemoteId = ObjectData.GetRemoteObjectId(Header.RemoteId);
		Params.SerialNumber = Header.SerialNumber;
	}
}

UObject* ConstructRemoteObject(const FRemoteObjectData& ObjectData, const FRemoteObjectHeader& Header, ERemoteObjectSerializationFlags DeserializeFlags, const FUObjectMigrationContext* MigrationContext, FRemoteObjectConstructionOverrides& Overrides)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;

	UClass* Class = CastChecked<UClass>(Header.Class.Get());
	UObject* Outer = nullptr;
#if UE_WITH_REMOTE_OBJECT_HANDLE
	// On the transactional deserialize path the Outer may not be resident yet. Resolving through the handle
	// pulls a remote Outer (the .Get() aborts so the executor requests it before retrying) and deserializes a
	// parked Outer in place. The eager path runs outside a transaction and cannot pull, so it only dereferences
	// an already-Local Outer and otherwise requires the Outer to exist in memory.
	if (AutoRTFM::IsClosed() || Header.Outer.GetResidence() == EResidence::Local)
	{
		Outer = Header.Outer.Get();
	}
	else
	{
		Outer = StaticFindObjectFastInternal(Header.Outer.GetRemoteId());
		UE_CLOGF(!Outer, LogRemoteSerialization, Fatal, "Failed to resolve an Outer when constructing remote object")
	}
#endif
	FName Name = ObjectData.GetName(Header.Name);
	FRemoteObjectId SerializedObjectId = ObjectData.GetRemoteObjectId(Header.RemoteId);

	UObject* Object = nullptr;
	bool bAlreadyConstructed = false;
	if (FRemoteObjectConstructionParams* ParamOverrides = Overrides.Find(Name, Outer))
	{
		Object = ParamOverrides->ConstructedObject;
		bAlreadyConstructed = !!Object;
	}
	// The object may already exist in memory (it could be a default subobject of an object we've just created)
	if (!Object)
	{
		Object = StaticFindObjectFast(Class, Outer, Name);
	}
	if (Object)
	{
		if (FRemoteObjectId(Object) != SerializedObjectId)
		{
			UE_CLOGF(bAlreadyConstructed, LogRemoteSerialization, Warning, "Found an existing object %ls with mismatched remote id (expected: %ls, got: %ls)",
				*GetPathNameSafe(Object), *SerializedObjectId.ToString(ERemoteIdToStringVerbosity::Id), *FRemoteObjectId(Object).ToString(ERemoteIdToStringVerbosity::Id));
			Name = FName();
			Object = nullptr;
			bAlreadyConstructed = false;
		}
	}
	else
	{
		Object = StaticFindObjectFastInternal(SerializedObjectId);
		if (Object)
		{
			// The object already exists on this server but has been renamed
			Name = Object->GetFName();
		}
	}

	// Note that although we expect all deserialized objects to be remote or to not exist, we might be deserializing a default subobject (component) created in it's owner (Outer) constructor 
	// in which case it would not be marked as remote. In this case we don't need to re-construct an object that was created in one of the previous calls to ConstructRemoteObject.
	const bool bIsRemote = (MigrationContext ? MigrationContext->GetResidence(SerializedObjectId) : GetResidence(Object)) == EResidence::Remote;
	// If not or the object is marked as remote (which means we brought it back before it was GC'd) (re)construct it.	
	// Unless we explcitly want to re-use existing (valid / not marked as garbage) objects and skip re-construction to avoid side-effects
	// Note that even then an object may not exist on this server (it could've been constructed on a different server when its owner was migrated or was simply GC'd)
	const bool bSkipConstruction = bAlreadyConstructed || (IsValid(Object) && (!bIsRemote || EnumHasAnyFlags(DeserializeFlags, ERemoteObjectSerializationFlags::UseExistingObjects)));
	if (!bSkipConstruction)
	{
		FStaticConstructObjectParameters Params(Class);
		Params.Outer = Outer;
		Params.Name = Name;
		Params.SerialNumber = Header.SerialNumber;
		Params.Template = Header.Archetype.Get();
#if UE_WITH_REMOTE_OBJECT_HANDLE
		Params.RemoteId = SerializedObjectId;
#endif

		{
			// In case we're allocating on top of existing object that's marked as remote don't try to resolve any of its references since they all are going to be destroyed anyway
			FUnsafeToMigrateScope UnsafeToMigrateScope;

			// Using StaticConstructObject_Internal to pass the extra parameters (RemoteId and SubobjectOverrides) which are not exposed to normal APIs
			Object = StaticConstructObject_Internal(Params);
		}
	}
	else if (MigrationContext && !bAlreadyConstructed)
	{
		UE_CLOGF(MigrationContext->GetObjectMigrationRecvType(SerializedObjectId) == EObjectMigrationRecvType::Borrowed,
			LogRemoteSerialization, Warning, "Received a borrowed object that was not reconstructed %ls (IsValid: %ls, Residence: %ls, UseExistingObjects: %ls)", *SerializedObjectId.ToString(),
			IsValid(Object) ? TEXT("yes") : TEXT("no"),
			EnumToString(MigrationContext->GetResidence(SerializedObjectId)),
			EnumHasAnyFlags(DeserializeFlags, ERemoteObjectSerializationFlags::UseExistingObjects) ? TEXT("yes") : TEXT("no")
		);
	}

	if (!Object)
	{
		return nullptr;
	}

	checkf(FRemoteObjectId(Object) == SerializedObjectId, TEXT("Created an object with a different ID:%s than requested:%s"), *FRemoteObjectId(Object).ToString(), *SerializedObjectId.ToString());

	if (UE::RemoteObject::Handle::FRemoteObjectStub* Stub = UE::RemoteObject::Private::FindRemoteObjectStub(SerializedObjectId))
	{
		// If we don't reset the migrated data immediatetly we will enter an infinite recursion when trying to resolve this object's inner object's outer (this Object)
		Stub->MigratedData = nullptr;
	}
	SetResidence(Object, EResidence::Local, FRemoteServerId::GetLocalServerId());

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

FORCENOINLINE void SortObjectsToSerializeByOuter(TArray<UObject*>& ObjectsToSerialize)
{
	using namespace UE::CoreUObject::Private;
	// When this function gets called we're guaranteed to have at least two objects in the array and the first object is the root
	// of the hierarchy to be serialized, see SerializeObjectData
	UObject* RootObject = ObjectsToSerialize[0];

	struct FOuterSortPredicate
	{
		TMap<UObject*, int32> OuterLevelMap;

		bool operator()(const UObject& A, const UObject& B) const
		{
			int32 OuterALevel = OuterLevelMap.FindChecked(FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(&A));
			int32 OuterBLevel = OuterLevelMap.FindChecked(FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(&B));
			return OuterALevel > OuterBLevel;
		}
	} Predicate;

	// Assign a level index to each of the Serialized Objects' Outers. Indices grow from the Innermost to the Outermost Outer
	// e.g.                     World (3)
	//                             |
	//                      PersistentLevel (2)
	//                             |
	//                          Actor (1)
	//                         /         \
	//                ComponentA (0)    ComponentB (0)
	//                    |                  |
	//                SubobjectA        SubobjectB (leaf = no index)

	for (UObject* ObjectToSerialize : ObjectsToSerialize)
	{
		int32 CurrentObjectOuterLevel = 0;
		for (UObject* Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(ObjectToSerialize); Outer; Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Outer))
		{
			int32& OuterIndex = Predicate.OuterLevelMap.FindOrAdd(Outer, CurrentObjectOuterLevel);
			if (OuterIndex < CurrentObjectOuterLevel)
			{
				OuterIndex = CurrentObjectOuterLevel;
			}
			CurrentObjectOuterLevel++;
		}
	}

	// Sort objects from the outermost to the innermost object
	if (Predicate.OuterLevelMap.Num() > 1)
	{
		ObjectsToSerialize.Sort<FOuterSortPredicate>(Predicate);
	}

#if UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION
	// Make sure the array is sorted. Build an object->index map once so this verification is O(N) instead of O(N^2).
	TMap<UObject*, int32> IndexByObject;
	IndexByObject.Reserve(ObjectsToSerialize.Num());
	for (int32 ObjectIndex = 0; ObjectIndex < ObjectsToSerialize.Num(); ++ObjectIndex)
	{
		IndexByObject.Add(ObjectsToSerialize[ObjectIndex], ObjectIndex);
	}
	for (int32 ObjectIndex = 0; ObjectIndex < ObjectsToSerialize.Num(); ++ObjectIndex)
	{
		UObject* Outer = FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(ObjectsToSerialize[ObjectIndex]);
		const int32* OuterIndexPtr = IndexByObject.Find(Outer);
		const int32 OuterIndex = OuterIndexPtr ? *OuterIndexPtr : INDEX_NONE;
		checkf(OuterIndex < ObjectIndex, TEXT("Serialized object's[%d] %s Outer[%d] %s is serialized after the object"),
			ObjectIndex, *GetPathNameSafe(ObjectsToSerialize[ObjectIndex]), OuterIndex, *GetPathNameSafe(Outer));
	}
#endif // UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION
}

/**
 * Helper struct that in its constructor writes a temp value representing the size of data to be serialized
 * and in its destructor updates the temp value with the real size of data that was serialized between the constructor and the destructor invocation.
 */
struct FRemoteObjectDataSizeScope
{
	FArchive& Ar;
	const int32 DataSizeOffset;
	int32 DataStartOffset = 0;
	int32 DataSize = 0;

	FRemoteObjectDataSizeScope(FArchive& Ar)
		: Ar(Ar)
		, DataSizeOffset(IntCastChecked<int32>(Ar.Tell()))
	{
		Ar << DataSize;
		DataStartOffset = IntCastChecked<int32>(Ar.Tell());
	}
	~FRemoteObjectDataSizeScope()
	{
		const int32 EndOffset = IntCastChecked<int32>(Ar.Tell());
		DataSize = EndOffset - DataStartOffset;
		Ar.Seek(DataSizeOffset);
		Ar << DataSize;
		Ar.Seek(EndOffset);
	}
};

/**
	* Copies bytes serialized by FArchiveRemoteObjectWriter to FRemoteObjectData container.
	* If the entire serialized data size is less than 64K, the copy becomes a move operation.
	*/
FORCENOINLINE void CopySerializedBytesToObjectData(FRemoteObjectData& OutObjectData, TArray64<uint8>& SerializedBytes)
{
	OutObjectData.Bytes.Empty();

	constexpr int32 MaxChunkSize = int32(TNumericLimits<uint16>::Max()) - 1;
	if (SerializedBytes.Num() <= MaxChunkSize)
	{
		// Common case: the whole buffer fits in a single chunk, transfer ownership instead of copying. Narrowing the
		// container hands over the allocation rather than copying it, because both use the same heap allocator
		FRemoteObjectBytes& Chunk = OutObjectData.Bytes.AddDefaulted_GetRef();
		Chunk.Bytes = TArray<uint8>(MoveTemp(SerializedBytes));
	}
	else
	{
		const uint8* RawBytes = SerializedBytes.GetData();
		int64 NumBytes = SerializedBytes.Num();
		int64 NumChunks = (NumBytes + MaxChunkSize - 1) / MaxChunkSize;
		OutObjectData.Bytes.AddDefaulted(IntCastChecked<int32>(NumChunks));

		for (FRemoteObjectBytes& Chunk : OutObjectData.Bytes)
		{
			int32 ChunkSize = int32(FMath::Min<int64>(NumBytes, MaxChunkSize));
			if (ChunkSize > 0)
			{
				Chunk.Bytes.AddUninitialized(ChunkSize);
				FMemory::Memcpy(Chunk.Bytes.GetData(), RawBytes, ChunkSize);
				RawBytes += ChunkSize;
				NumBytes -= ChunkSize;
			}
		}
	}
}

void SerializeObjectDataInternal(FRemoteObjectData& OutObjectData, TSet<UObject*>& OutReferencedObjects, TArray<UObject*>& ObjectsToSerialize, UObject* RequestedObject, const FUObjectMigrationContext* MigrationContext)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SerializeRemoteObjectDataInternal);

	using namespace UE::RemoteObject::Handle;

	OutObjectData.MigrationId = UE::RemoteObject::Serialization::Private::GetNextMigrationId();

	FRemoteObjectWriterContext WriterContext(OutObjectData, OutReferencedObjects);
	WriterContext.TableGenerator.Reserve(ObjectsToSerialize.Num());
	OutObjectData.SerializedObjectHeaders.Reserve(ObjectsToSerialize.Num());

	FArchiveRemoteObjectWriter Ar(ObjectsToSerialize[0], OutObjectData, WriterContext, MigrationContext);
	Ar.SetMigratingRemoteObjects(true);
	Ar.Reserve(ObjectsToSerialize.Num());

	FRemoteObjectId RequestedObjectId = RequestedObject->GetRemoteId();
	{
		// Remote object serialization does not require versioning. Remote objects are not serialized to a persistent archive 
		// (except when storing to database but the database does not persist between sessions) 
		FRemoteObjectWriterScope Scope(Ar, TEXT("Header"));
		Ar << RequestedObjectId;
	}

	TArray<FRemoteObjectHeader> ObjectHeaders;
	ObjectHeaders.Reserve(ObjectsToSerialize.Num());
	for (UObject* ObjectToSerialize : ObjectsToSerialize)
	{
		PopulateObjectHeader(WriterContext, ObjectToSerialize, ObjectHeaders.Emplace_GetRef());
	}
	CreatePackedObjectHeaders(WriterContext, OutObjectData, ObjectHeaders);

	{
		FRemoteObjectWriterScope Scope(Ar, TEXT("ObjectHeaders"));
		Ar << ObjectHeaders;
	}

	for (UObject* ObjectToSerialize : ObjectsToSerialize)
	{
		SCOPED_REMOTEOBJECT_TIMER_TEXT(*WriteToString<128>(GetClassTraceScope(ObjectToSerialize), TEXTVIEW("_RemoteSerialize")));
		FRemoteObjectDataSizeScope SizeScope(Ar);
		FRemoteObjectWriterScope Scope(Ar, ObjectToSerialize);
		Ar.SerializeRemoteObject(ObjectToSerialize);
	}

	checkf(ObjectsToSerialize.Num() == ObjectHeaders.Num(), TEXT("The list of objects to serialize has changed while serializing object data for %s (%d objects, %d headers)"),
		*RequestedObjectId.ToString(), ObjectsToSerialize.Num(), ObjectHeaders.Num());

	CopySerializedBytesToObjectData(OutObjectData, Ar.GetSerializedBytes());

	checkf(OutObjectData.SerializedObjectHeaders.Num(), TEXT("Serialized object data for object %s is empty"), *RequestedObject->GetRemoteId().ToString());

	OutObjectData.Tables.GlobalizePathNames();
}

void GatherObjectsToSerialize(TArray<UObject*>& OutObjectsToSerialize, UObject* InObject, const FUObjectMigrationContext* MigrationContext, ERemoteObjectSerializationFlags InFlags)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GatherRemoteObjectsToSerialize);

	UObject* RootObject = InObject;
	if (GRemoteObjectsMigrateFullHierarchy && !EnumHasAnyFlags(InFlags, ERemoteObjectSerializationFlags::SkipCanonicalRootSearch))
	{
		RootObject = FindMigrationRootForSerialization(InObject);
	}

	EGetObjectsFlags GetObjectsFlags = EGetObjectsFlags::IncludeNestedObjects;
	EObjectFlags ExclusionFlags = EObjectFlags::RF_NoFlags;

	const bool bSavingToDatabase = MigrationContext && MigrationContext->RemoteServerId.IsDatabase();

	// Prune garbage only under a live root. A garbage root migrates whole so its state rides intact; pruning it
	// would ship a partial subtree the receiver could mistake for deliberate subobject removal.
	const bool bExcludeGarbage = MigrationContext && !bSavingToDatabase && GRemoteObjectsExcludeGarbageFromMigration
		&& !RootObject->HasAnyFlags(EObjectFlags::RF_MirroredGarbage);

	if (bSavingToDatabase)
	{
		GetObjectsFlags |= EGetObjectsFlags::EvenIfUnreachable;
	}
	else if (bExcludeGarbage)
	{
		// Finished garbage (e.g. completed AbilityTasks) otherwise re-serializes on every hop of its owner. Prune
		// the whole garbage subtree from the gather; the carve-outs that must still travel are added back below.
		ExclusionFlags |= EObjectFlags::RF_MirroredGarbage;
	}

	// Root object needs to be the first object in the array (this is verified later before actually serializing all objects)
	OutObjectsToSerialize.Empty();
	OutObjectsToSerialize.Add(RootObject);
	GetObjectsWithOuter(RootObject, OutObjectsToSerialize, GetObjectsFlags, ExclusionFlags);

	// Re-add the garbage that must still travel. A Loan's garbage may stay behind (this server keeps and serves
	// it upon demand only); garbage whose ownership leaves with the migration would be stranded under a Remote root
	// (Outermost), so it rides along with the requested object itself. Include those Outer chains up to the root.
	if (bExcludeGarbage)
	{
		auto AddWithOuterChain = [&OutObjectsToSerialize, RootObject](UObject* Obj)
			{
				for (UObject* Cursor = Obj; Cursor && Cursor != RootObject; Cursor = UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Cursor))
				{
					OutObjectsToSerialize.AddUnique(Cursor);
				}
			};

		AddWithOuterChain(InObject);

		TArray<UObject*> AllSubobjects;
		GetObjectsWithOuter(RootObject, AllSubobjects, GetObjectsFlags);
		for (UObject* Sub : AllSubobjects)
		{
			// Default subobjects are reconstructed by the owner's constructor on the receiver, so re-add any to ensure
			// stable RemoteId: pruning would reconstruct with a fresh id that collides with the garbage object.
			if (Sub->HasAnyFlags(ExclusionFlags) && (Sub->IsDefaultSubobject() ||
				(MigrationContext->GetObjectMigrationSendType(Sub) != EObjectMigrationSendType::Loan)))
			{
				AddWithOuterChain(Sub);
			}
		}
	}

	// Sort objects from the outermost to the innermost so that the receiver constructs Outers before their inner objects. Skip sorting if there's just one object.
	if (OutObjectsToSerialize.Num() > 1)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SerializeRemoteObjectDataSortHeaders);
		SortObjectsToSerializeByOuter(OutObjectsToSerialize);
	}
	// Verify that none of the mutations performed on the ObjectsToSerialize array have not moved the RootObject from the beginning of the array
	checkf(RootObject == OutObjectsToSerialize[0], TEXT("Root object (%s) does not match the first object to serialize (%s)."),
		*GetPathNameSafe(RootObject), *GetPathNameSafe(OutObjectsToSerialize[0]));

	checkf(OutObjectsToSerialize.Contains(InObject), TEXT("Requested object %s will NOT be serialized"), *InObject->GetPathName());

#if UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION 
	if (bExcludeGarbage)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VerifyRemoteSubobjects);

		// When bExcludeGarbage is true GetObjectsWithOuter skips garbage subobjects (including subobjects of garbage subobjects that are not garbage themselves)
		// Whether this is what we want or not is still tbd (it's very unlikely to happen in real world scenarios though) but warn if any non-garbage subobjects have been stranded
		TArray<UObject*> StrandedSubobjects;
		GetObjectsWithOuter(RootObject, StrandedSubobjects, GetObjectsFlags);
		StrandedSubobjects.RemoveAll([&OutObjectsToSerialize](UObject* Subobject)
			{
				return Subobject->HasAnyFlags(EObjectFlags::RF_MirroredGarbage) || OutObjectsToSerialize.Contains(Subobject);
			});

		auto DescribeStrandedSubobject = [](UObject* Subobject)
			{
				UObject* GarbageOuter = Subobject;
				while (GarbageOuter && !GarbageOuter->HasAnyFlags(EObjectFlags::RF_MirroredGarbage))
				{
					GarbageOuter = UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(GarbageOuter);
				}
				return FString::Printf(TEXT("%s (%s) under garbage %s"), *GetNameSafe(Subobject),
					*FObjectPtr{ Subobject }.GetRemoteId().ToString(), *GetNameSafe(GarbageOuter));
			};

		UE_CLOGF(!StrandedSubobjects.IsEmpty(), LogRemoteSerialization, Warning,
			"Migration payload for %ls drops non-garbage subobjects stranded under pruned garbage:\n  %ls",
			*GetNameSafe(InObject), *FString::JoinBy(StrandedSubobjects, TEXT(", "), DescribeStrandedSubobject));
	}
#endif
}

void SerializeObjectData(FRemoteObjectData& OutObjectData, UObject* InObject, TArray<UObject*>& OutObjects, TSet<UObject*>& OutReferencedObjects, const FUObjectMigrationContext* MigrationContext, ERemoteObjectSerializationFlags InFlags)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SerializeRemoteObjectData);

	GatherObjectsToSerialize(OutObjects, InObject, MigrationContext, InFlags);
	SerializeObjectDataInternal(OutObjectData, OutReferencedObjects, OutObjects, InObject, MigrationContext);
}

FORCENOINLINE void ResetRemoteObjects(const TArray<UObject*>& ObjectHierarchy)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ResetRemoteObjects)

	for (UObject* ObjectToReset : ObjectHierarchy)
	{
		// This code is copying properties from the archetype to its instance (ObjectToReset) so that the instance (ObjectToReset) is identical to the archetype.
		// At the end of this operation ObjectToReset will be referencing the archetype's subobjects but that's ok because references to the instances of subobjects
		// will be restored when deserializing the migrated data from another server.
		UObject* Archetype = FindArchetype(ObjectToReset);
		UClass* ObjectToResetClass = ObjectToReset->GetClass();
		for (TFieldIterator<FProperty> It(ObjectToReset->GetClass()); It; ++It)
		{
			FProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_Deprecated))
			{
				Property->CopyCompleteValue_InContainer(ObjectToReset, Archetype);
			}
		}
	}
}

int32 DeserializeObjectDataInternal(FArchiveRemoteObjectReader& Ar,
							FRemoteObjectData& ObjectData,
							const FUObjectMigrationContext* MigrationContext,
							TArray<FRemoteObjectId>& OutObjectRemoteIds,
							TArray<UObject*>& OutObjects,
							ERemoteObjectSerializationFlags DeserializeFlags)
{
	using namespace UE::RemoteObject::Handle;
	using namespace UE::RemoteObject::Private;
	TRACE_CPUPROFILER_EVENT_SCOPE(DeserializeObjectData);

	FRemoteObjectId RequestedObjectId;
	TArray<FRemoteObjectHeader> ObjectHeaders;
	TArray<TObjectPtr<UObject>> ResolvedPathNameObjects;
	int32 RequestedObjectIndex = -1;

	{
		FRemoteObjectReaderScope Scope(Ar, TEXT("Header"));
		Ar << RequestedObjectId;
	}

	// Object headers precede the object data (see SerializeObjectDataInternal) because we attempt to construct all objects first and then deserialize them in the same order their headers were serialized
	{
		FRemoteObjectReaderScope Scope(Ar, TEXT("ObjectHeaders"));
		Ar << ObjectHeaders;
	}
	// Class and Archetype are omitted from the wire because the same info lives in ObjectData.SerializedObjectHeaders[i].ClassIndex and ArchetypeIndex.
	// Populate them now from the resolved path-name table so the rest of the pipeline can use Header.Class and Archetype directly.
	checkf(ObjectHeaders.Num() == ObjectData.SerializedObjectHeaders.Num(),
		TEXT("Header count mismatch between deserialized headers (%d) and packed headers (%d)"),
		ObjectHeaders.Num(), ObjectData.SerializedObjectHeaders.Num());
	for (int32 HeaderIndex = 0; HeaderIndex < ObjectHeaders.Num(); ++HeaderIndex)
	{
		FRemoteObjectHeader& Header = ObjectHeaders[HeaderIndex];
		const FNameIndexType ClassPathNameIndex = ObjectData.SerializedObjectHeaders[HeaderIndex].ClassIndex;
		Header.Class = CastChecked<UClass>(Ar.GetResolvedPathNameObject(ClassPathNameIndex));

		const FNameIndexType ArchetypePathNameIndex = ObjectData.SerializedObjectHeaders[HeaderIndex].ArchetypeIndex;
		Header.Archetype = Ar.GetResolvedPathNameObject(ArchetypePathNameIndex);
		checkf(Header.Archetype, TEXT("The receiving server %s could not resolve %s's archetype %s"),
			*FRemoteServerId::GetLocalServerId().ToString(),
			*ObjectData.GetRemoteObjectId(Header.RemoteId).ToString(ERemoteIdToStringVerbosity::Id),
			*ObjectData.GetPathName(ArchetypePathNameIndex));
	}

	if (ObjectHeaders.Num())
	{
		const FRemoteServerId LocalServerId = FRemoteServerId::GetLocalServerId();

		// Try to find any existing WeakObject serial numbers for the objects that are about to be constructed
		for (FRemoteObjectHeader& ObjectHeader : ObjectHeaders)
		{
			FRemoteObjectId SerializedObjectId = ObjectData.GetRemoteObjectId(ObjectHeader.RemoteId);
			if (FRemoteObjectStub* Stub = FindRemoteObjectStub(SerializedObjectId))
			{
				ObjectHeader.SerialNumber = Stub->SerialNumber;
				if (!Stub->Name.IsNone())
				{
					// Remote object could've been renamed when it was migrated so always make sure that it has the same name locally
					ObjectHeader.Name = ObjectData.Tables.AddUniqueName(Stub->Name);
				}
			}
		}

		const bool bReturningBorrowedObject = GResetBorrowedObjects && (MigrationContext && MigrationContext->IsOwned(ObjectData.GetRootSerializedObjectId()));
		if (bReturningBorrowedObject)
		{
			// Root object is owned by this server so we're receiving an object that was borrowed by another server.
			// In this case we don't need to reconstruct anything and we can re-use the objects that are already in memory.
			DeserializeFlags |= ERemoteObjectSerializationFlags::UseExistingObjects;
		}

		// Construct all objects first
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ConstructRemoteObjects);

			FRemoteObjectConstructionOverrides ConstructionOverrides(ObjectData, ObjectHeaders);
			FRemoteObjectConstructionOverridesScope OverridesScope(&ConstructionOverrides);

			OutObjectRemoteIds.Reserve(ObjectHeaders.Num());
			OutObjects.Reserve(ObjectHeaders.Num());
			for (FRemoteObjectHeader& ObjectHeader : ObjectHeaders)
			{
				FRemoteObjectId SerializedObjectId = ObjectData.GetRemoteObjectId(ObjectHeader.RemoteId);
				OutObjectRemoteIds.Add(SerializedObjectId);
				{
					// The object doesn't exist yet, so name the scope from the resolved header class rather than
					// GetClassTraceScope(). Its commandlet-only Blueprint collapsing wouldn't apply on this path.
					SCOPED_REMOTEOBJECT_TIMER_TEXT(*WriteToString<128>(ObjectHeader.Class->GetFName(), TEXTVIEW("_RemoteConstruct")));
					OutObjects.Add(ConstructRemoteObject(ObjectData, ObjectHeader, DeserializeFlags, MigrationContext, ConstructionOverrides));
				}
			}

			checkf(OutObjectRemoteIds.Num() == ObjectData.SerializedObjectHeaders.Num(), TEXT("The number of constructed object ids (%d) does not match the number of serialized object headers (%d)"), OutObjectRemoteIds.Num(), ObjectData.SerializedObjectHeaders.Num());
#if UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION
			for (int32 ObjectIndex = 0; ObjectIndex < OutObjectRemoteIds.Num(); ++ObjectIndex)
			{
				FRemoteObjectId ConstructedObjectId = OutObjectRemoteIds[ObjectIndex];
				FRemoteObjectId SerializedObjectId = ObjectData.GetSerializedObjectId(ObjectIndex);
				checkf(ConstructedObjectId == SerializedObjectId, TEXT("Constructed object id[%d] (%s) does not match the serialized object id (%s)"), ObjectIndex, *ConstructedObjectId.ToString(), *SerializedObjectId.ToString());
			}
			for (FSerializedRemoteObjectIterator It(ObjectData); It; ++It)
			{
				UObject* SerializedObject = OutObjects[It.GetIndex()];
				UClass* HeaderClass = It.GetClass();
				checkf(SerializedObject, TEXT("Failed to deserialize migrated object[%d] %s %s"), It.GetIndex(), *GetNameSafe(HeaderClass), *It.GetName().ToString());
				checkf(SerializedObject->GetClass() == HeaderClass, TEXT("Constructed object's [%d] (%s) class does not match the serialized object header class (%s)"), It.GetIndex(), *SerializedObject->GetFullName(), *HeaderClass->GetPathName());
			}
#endif
		}

		UObject* RootObject = OutObjects.Num() ? OutObjects[0] : nullptr;
		if (!ensureMsgf(RootObject, TEXT("%hs had objects to construct but could not reconstruct them"), __func__))
		{
			return RequestedObjectIndex;
		}

		// If we are being assigned ownership, we *must* take ownership of the objects.  Note: We also may already have ownership of those objects. 
		{
			TArray<UObject*> CreatedObjects;
			CreatedObjects.Reserve(OutObjects.Num());
			CreatedObjects.Add(RootObject);
			GetObjectsWithOuter(RootObject, CreatedObjects);

			// ensure remote object stubs are created (ownership will be assigned after PostMigrate)
			for (UObject* Object : CreatedObjects)
			{
				FRemoteObjectId ObjectId(Object);

				// Garbage subobjects can be excluded from a migration payload yet remain hashed under the root
				// from a prior residence, so the outer walk above re-gathers them even though they did not arrive
				// in this bundle. They are not part of this migration and we have no authoritative knowledge of
				// where they now reside, so leave their residence/ownership untouched rather than claiming them local.
				if (!OutObjectRemoteIds.Contains(ObjectId) && Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage))
				{
					continue;
				}

				// Call FindOrAddRemoteObjectStub instead of RegisterRemoteObjectId to always update the resident server id
				if (FRemoteObjectStub* Stub = FindOrAddRemoteObjectStub(ObjectId, LocalServerId))
				{
					// It's possible we created more objects than we received (maybe one of the subobjects has already been GC'd on the other side)
					// In this case make sure to assign the new object ownership to the server that owns the root object
					if (MigrationContext && !MigrationContext->TryGetOwningServerId(ObjectId).IsValid())
					{
						Stub->OwningServerId = MigrationContext->TryGetOwningServerId(OutObjectRemoteIds[0]);
					}
				}
			}

#if UE_WITH_REMOTEOBJECT_SERIALIZATION_VERIFICATION
			for (UObject* DeserializedObject : OutObjects)
			{
				checkf(!DeserializedObject || CreatedObjects.Contains(DeserializedObject), TEXT("Deserialized an object (%s) that's outside of the root object hierarchy"), *GetPathNameSafe(DeserializedObject));
			}
#endif

			if (bReturningBorrowedObject)
			{
				checkf(RootObject == OutObjects[0], TEXT("Wrong RootObject: %s, expected: %s"), *GetPathNameSafe(RootObject), *GetPathNameSafe(OutObjects[0]));
				ResetRemoteObjects(CreatedObjects);
			}
		}

		// Deserialize all objects
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(DeserializeIntoCreatedObjects);

			Ar.SetRootObject(RootObject);
			for (int32 ObjectIndex = 0; ObjectIndex < OutObjects.Num(); ++ObjectIndex)
			{
				// Read the size of data that was serialized for this object
				int32 SerializedDataSize = 0;
				Ar << SerializedDataSize;
				if (UObject* Object = OutObjects[ObjectIndex])
				{
					SCOPED_REMOTEOBJECT_TIMER_TEXT(*WriteToString<128>(GetClassTraceScope(Object), TEXTVIEW("_RemoteDeserialize")));
					FRemoteObjectReaderScope Scope(Ar, Object);
					Ar.SerializeRemoteObject(Object);
					if (RequestedObjectIndex == -1 && RequestedObjectId == FRemoteObjectId(Object))
					{
						RequestedObjectIndex = ObjectIndex;
					}
				}
				else
				{
					// In case we failed to construct the object, skip its data
					Ar.Seek(Ar.Tell() + SerializedDataSize);
				}
			}
		}
	}
	checkf(RequestedObjectIndex >= 0, TEXT("Received remote object data but the requested object (%s) was not deserialized"), *RequestedObjectId.ToString());
	return RequestedObjectIndex;
}

int32 DeserializeObjectData(FRemoteObjectData& ObjectData,
	const FUObjectMigrationContext* MigrationContext,
	TArray<FRemoteObjectId>& OutObjectRemoteIds,
	TArray<UObject*>& OutObjects,
	ERemoteObjectSerializationFlags DeserializeFlags)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DeserializeRemoteObjectData);

	FRemoteObjectReaderContext ReaderContext(ObjectData);
	FArchiveRemoteObjectReader Ar(ReaderContext, MigrationContext, DeserializeFlags);
	Ar.SetMigratingRemoteObjects(true);
	return DeserializeObjectDataInternal(Ar, ObjectData, MigrationContext, OutObjectRemoteIds, OutObjects, DeserializeFlags);
}

UObject* FindMigrationRootForSerialization(UObject* Object)
{
	// find the outermost migration root
	UObject* Cursor = Object;

	// if we walk the outer chain and don't happen to find
	// any migration roots, default to using the object itself
	UObject* Result = Object;

#if UE_WITH_REMOTE_OBJECT_HANDLE
	// walk the cursor up the entire Outer chain and update
	// Result with the outermost Outer that is a migration root
	// (this covers the case where we find a migration root
	// nested in another, we pick the outermost one)
	while (Cursor)
	{
		// We cannot serialize from a root this server does not hold, so halt before ascending into an Outer
		// that resides on another server (LocalNotReady ancestors are still walked). Residence is read before
		// the IsMigrationRoot() virtual call so a remote Outer's memory is never touched.
		if (UE::RemoteObject::Handle::GetResidence(Cursor) == EResidence::Remote)
		{
			break;
		}

		if (Cursor->IsMigrationRoot())
		{
			Result = Cursor;
		}

		Cursor = Cursor->GetOuter();
	}
#endif

	return Result;
}

} // namespace UE::RemoteObject::Serialization

namespace UE::RemoteObject::Serialization::Network
{
	// List of RPCs while borrowed per-object (Annotations are temporary data you can attach to UObjects)
	COREUOBJECT_API FUObjectAnnotationSparse<FBorrowedRpcAnnotations, /*bAutoRemove=*/true> RemoteObjects_QueuedRPCs;

	class FRemoteObjectReferenceWriter : public FMemoryWriter
	{
	public:
		FRemoteObjectReferenceWriter(TArray<uint8>& InBytes)
			: FMemoryWriter(InBytes)
		{
		}

		virtual FArchive& operator<<(UObject*& Obj) override
		{
			FRemoteObjectReference RemoteReference { FObjectPtr(Obj) };
			RemoteReference.Serialize(*this);
			return *this;
		}

		virtual FArchive& operator<<(FObjectPtr& Value) override 
		{
			FRemoteObjectReference RemoteReference(Value);
			RemoteReference.Serialize(*this);
			return *this;
		}

		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			FRemoteObjectReference RemoteReference(Value);
			RemoteReference.Serialize(*this);
			return *this;
		}

		virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
	};

	class FRemoteObjectReferenceReader : public FMemoryReader
	{
	public:
		FRemoteObjectReferenceReader(TArray<uint8>& InBytes)
			: FMemoryReader(InBytes)
		{
		}

		virtual FArchive& operator<<(UObject*& Obj) override
		{
			FRemoteObjectReference RemoteReference;
			RemoteReference.Serialize(*this);
			Obj = RemoteReference.Resolve();
			return *this;
		}

		virtual FArchive& operator<<(FObjectPtr& Value) override 
		{
			FRemoteObjectReference RemoteReference;
			RemoteReference.Serialize(*this);
			Value = RemoteReference.ToObjectPtr();
			return *this;
		}

		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			FRemoteObjectReference RemoteReference;
			RemoteReference.Serialize(*this);
			Value = RemoteReference.ToWeakPtr();
			return *this;
		}

		virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPath& Value) override { return FArchiveUObject::SerializeSoftObjectPath(*this, Value); }
	};

	void EnqueueRPC(UObject* RootObject, UObject* SubObject, UFunction* Function, void* Parameters)
	{
		// Serialize Parameters, taking into account objects need to be stored as remote object references
		TArray<uint8> SerializedParams;
		{
			FRemoteObjectReferenceWriter RemoteObjectReferenceWriter(SerializedParams);
			FStructuredArchiveFromArchive StructuredRemoteObjectReferenceArchive(RemoteObjectReferenceWriter);

			for (TFieldIterator<FProperty> PropertyIt(Function); PropertyIt && PropertyIt->HasAnyPropertyFlags(CPF_Parm); ++PropertyIt)
			{
				uint8* Param = PropertyIt->ContainerPtrToValuePtr<uint8>(Parameters);
				PropertyIt->SerializeItem(StructuredRemoteObjectReferenceArchive.GetSlot(), Param);
			}
		}

		// Append the data to the existing annotation (or create a new one)
		FBorrowedRpcAnnotations AnnotationInstance = RemoteObjects_QueuedRPCs.GetAndRemoveAnnotation(RootObject);
		FBorrowedRpcAnnotations::FBorrowedSerializedRPC& BorrowedRPC = AnnotationInstance.SerializedRPCs.Emplace_GetRef();

		// Create an entry in the annotations for this RPC
		BorrowedRPC.SubObject = SubObject;
		BorrowedRPC.FunctionName = Function->GetFName();
		BorrowedRPC.Params = MoveTemp(SerializedParams);

		// Store the modified annotation back
		RemoteObjects_QueuedRPCs.AddAnnotation(RootObject, MoveTemp(AnnotationInstance));

		UE_LOGF(LogRemoteSerialization, Verbose, "Enqueing RPC %ls on root object %ls and sub-object %ls", *Function->GetName(), *GetNameSafe(RootObject), *GetNameSafe(SubObject));
	}

	void SerializeRPCQueue(UObject* RootObject, FArchive& Ar)
	{
		// Remove if saving (or create if none exists / loading).
		FBorrowedRpcAnnotations AnnotationInstance = RemoteObjects_QueuedRPCs.GetAndRemoveAnnotation(RootObject);
		AnnotationInstance.Serialize(Ar);

		// If we're loading, add our annotation back for PostMigrate to handle it correctly
		if (Ar.IsLoading() && !AnnotationInstance.IsDefault())
		{
			RemoteObjects_QueuedRPCs.AddAnnotation(RootObject, MoveTemp(AnnotationInstance));
		}
	}

	void ProcessRPC(UObject* TargetObject, FBorrowedRpcAnnotations::FBorrowedSerializedRPC& RPC)
	{
		UFunction* Function = TargetObject->FindFunction(RPC.FunctionName);
		if (!Function)
		{
			UE_LOGF(LogRemoteSerialization, Warning, "Cannot find function %ls on object %ls", *RPC.FunctionName.ToString(), *TargetObject->GetName());
			return;
		}

		uint8* Params = static_cast<uint8*>(FMemory_Alloca(Function->ParmsSize));
		FMemory::Memzero(Params, Function->ParmsSize);

		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			It->InitializeValue_InContainer(Params);
		}

		// Deserailize RPC arguments into memory.
		FRemoteObjectReferenceReader RemoteObjectReferenceReader(RPC.Params);
		FStructuredArchiveFromArchive StructuredRemoteObjectReferenceArchive(RemoteObjectReferenceReader);

		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			uint8* PropertyMemory = It->ContainerPtrToValuePtr<uint8>(Params);
			It->SerializeItem(StructuredRemoteObjectReferenceArchive.GetSlot(), PropertyMemory);
		}

		// Call the RPC function.
		UE_LOGF(LogRemoteSerialization, Verbose, "Processing queued RPC %ls on %ls", *Function->GetName(), *TargetObject->GetName());
		ensureMsgf(UE::RemoteObject::Handle::IsOwned(TargetObject), TEXT("%hs: %s is Not Owned so we cannot process the RPC!"), __FUNCTION__, *GetNameSafe(TargetObject));
		TargetObject->ProcessEvent(Function, Params);

		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			It->DestroyValue_InContainer(Params);
		}
	}

	void ProcessRPCQueue(UObject* RootObject)
	{
		FBorrowedRpcAnnotations AnnotationInstance = RemoteObjects_QueuedRPCs.GetAndRemoveAnnotation(RootObject);

		for (FBorrowedRpcAnnotations::FBorrowedSerializedRPC& RPC : AnnotationInstance.SerializedRPCs)
		{
			UObject* SubObject = RPC.SubObject.Get();
			UObject* TargetObject = SubObject ? SubObject : RootObject;

			if (!TargetObject)
			{
				UE_LOGF(LogRemoteSerialization, Error, "Cannot find the target object for function %ls on root object %ls", *RPC.FunctionName.ToString(), *GetNameSafe(RootObject));
				continue;
			}

			ProcessRPC(TargetObject, RPC);
		}
	}
}
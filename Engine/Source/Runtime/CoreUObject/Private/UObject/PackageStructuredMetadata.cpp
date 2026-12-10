// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/PackageStructuredMetadata.h"

#include "Algo/StableSort.h"
#include "Logging/LogMacros.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/Archive.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ArchiveProxy.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/LinkerLoad.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Object.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageStructuredMetadataFormat.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY(LogPackageStructuredMetadata);

namespace UE::PackageStructuredMetadata
{

namespace Private
{
	// Two package indices, offset, size
	constexpr int64 EntrySerializedSize = sizeof(int32) + sizeof(int32) + sizeof(int64) + sizeof(int32);
	// TotalSize, Version, Count
	constexpr int64 IndexHeaderSerializedSize = sizeof(int64) + sizeof(int32) + sizeof(int32);

	static void ApplySummaryVersions(FArchive& Ar, const FPackageFileSummary* Summary)
	{
		if (Summary)
		{
			Ar.SetUEVer(Summary->GetFileVersionUE());
			Ar.SetLicenseeUEVer(Summary->GetFileVersionLicenseeUE());
			Ar.SetEngineVer(Summary->SavedByEngineVersion);
			Ar.SetCustomVersions(Summary->GetCustomVersionContainer());
		}
	}

	/** Names of a table entry and its outers, package first. */
	static bool CollectNames(const FIndex& SectionIndex, FPackageIndex Index, TArray<FName, TInlineAllocator<8>>& OutNamesOuterFirst)
	{
		const int32 MaxDepth = SectionIndex.ImportMap.Num() + SectionIndex.ExportMap.Num();
		TArray<FName, TInlineAllocator<8>> NamesInnerFirst;
		bool bRootIsExport = false;
		while (!Index.IsNull())
		{
			if (NamesInnerFirst.Num() > MaxDepth)
			{
				return false;
			}
			const FObjectResource* Resource = nullptr;
			if (Index.IsExport() && SectionIndex.ExportMap.IsValidIndex(Index.ToExport()))
			{
				Resource = &SectionIndex.ExportMap[Index.ToExport()];
			}
			else if (Index.IsImport() && SectionIndex.ImportMap.IsValidIndex(Index.ToImport()))
			{
				Resource = &SectionIndex.ImportMap[Index.ToImport()];
			}
			if (!Resource || Resource->ObjectName.IsNone())
			{
				return false;
			}
			NamesInnerFirst.Add(Resource->ObjectName);
			bRootIsExport = Index.IsExport();
			Index = Resource->OuterIndex;
		}
		if (NamesInnerFirst.IsEmpty())
		{
			return false;
		}
		// A chain ending on an export is under this package; one ending on an import starts with its package import
		if (bRootIsExport)
		{
			if (SectionIndex.PackageName.IsNone())
			{
				return false;
			}
			NamesInnerFirst.Add(SectionIndex.PackageName);
		}
		OutNamesOuterFirst.Reset(NamesInnerFirst.Num());
		for (int32 NameIndex = NamesInnerFirst.Num() - 1; NameIndex >= 0; --NameIndex)
		{
			OutNamesOuterFirst.Add(NamesInnerFirst[NameIndex]);
		}
		return true;
	}

	/** FindObject that waits out GC off the game thread. */
	static UObject* FindObjectForRead(UClass* Class, FStringView Path)
	{
		FGCScopeGuard GCGuard;
		return StaticFindObject(Class, nullptr, Path);
	}

	/** Joins names as UObject::GetPathName does; Names[0] is the package. */
	static FString JoinPathName(TConstArrayView<FName> NamesWithPackageFirst)
	{
		TStringBuilder<256> Builder;
		for (int32 NameIndex = 0; NameIndex < NamesWithPackageFirst.Num(); ++NameIndex)
		{
			if (NameIndex == 1)
			{
				Builder << TEXT('.');
			}
			else if (NameIndex == 2)
			{
				Builder << SUBOBJECT_DELIMITER_CHAR;
			}
			else if (NameIndex > 2)
			{
				Builder << TEXT('.');
			}
			Builder << NamesWithPackageFirst[NameIndex];
		}
		return Builder.ToString();
	}

	/** Writes names and references as the indices the mappings assign; records the first one they lack. */
	class FPayloadWriterArchive final : public FArchiveProxy
	{
	public:
		FPayloadWriterArchive(FArchive& InInnerArchive, FBuilder::FMapObject InMapObject, FBuilder::FMapSoftObjectPath InMapSoftObjectPath,
			FBuilder::FMapName InMapName)
			: FArchiveProxy(InInnerArchive)
			, MapObject(InMapObject)
			, MapSoftObjectPath(InMapSoftObjectPath)
			, MapName(InMapName)
		{
		}

		virtual FArchive& operator<<(FName& Value) override
		{
			int32 NameIndex = MapName(Value);
			if (NameIndex == INDEX_NONE)
			{
				SetFailure(FString::Printf(TEXT("name %s is not in the name map"), *Value.ToString()));
			}
			int32 Number = Value.GetNumber();
			InnerArchive << NameIndex << Number;
			return *this;
		}

		virtual FArchive& operator<<(UObject*& Obj) override
		{
			FPackageIndex Index = Obj ? MapObject(Obj) : FPackageIndex();
			if (Obj && Index.IsNull())
			{
				SetFailure(FString::Printf(TEXT("referenced object %s is not an import or export"), *Obj->GetPathName()));
			}
			InnerArchive << Index;
			return *this;
		}

		virtual FArchive& operator<<(FSoftObjectPath& Value) override
		{
			const FSoftObjectPath Path = FBuilder::GetSavedPath(Value);
			int32 SoftIndex = Path.IsNull() ? INDEX_NONE : MapSoftObjectPath(Path);
			if (!Path.IsNull() && SoftIndex == INDEX_NONE)
			{
				SetFailure(FString::Printf(TEXT("soft object path %s is not in the soft object path table"), *Path.ToString()));
			}
			InnerArchive << SoftIndex;
			return *this;
		}

		/** Stored as the object's soft path. */
		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			FSoftObjectPath Path = FBuilder::GetSavedPath(Value);
			return *this << Path;
		}

		virtual FArchive& operator<<(FLazyObjectPtr& Value) override
		{
			checkf(false, TEXT("Package structured metadata does not support lazy object pointers"));
			return *this;
		}

		virtual FArchive& operator<<(FObjectPtr& Value) override { return FArchiveUObject::SerializeObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }

		/** Empty if the payload can be saved. */
		const FString& GetFailure() const
		{
			return Failure;
		}

	private:
		void SetFailure(FString&& Reason)
		{
			if (Failure.IsEmpty())
			{
				Failure = MoveTemp(Reason);
			}
		}

		FBuilder::FMapObject MapObject;
		FBuilder::FMapSoftObjectPath MapSoftObjectPath;
		FBuilder::FMapName MapName;
		FString Failure;
	};

	/** Reads names and references through the index's tables without loading; an index out of range makes the payload corrupt. */
	class FPayloadReaderArchive final : public FArchiveProxy
	{
	public:
		FPayloadReaderArchive(FArchive& InInnerArchive, const FIndex& InIndex, TArray<FSoftObjectPath>* InOutUnresolvedObjectPaths)
			: FArchiveProxy(InInnerArchive)
			, Index(InIndex)
			, OutUnresolvedObjectPaths(InOutUnresolvedObjectPaths)
		{
		}

		virtual FArchive& operator<<(FName& Value) override
		{
			int32 NameIndex = INDEX_NONE;
			int32 Number = 0;
			InnerArchive << NameIndex << Number;
			if (!Index.Names.IsValidIndex(NameIndex))
			{
				Value = FName();
				SetError();
				return *this;
			}
			Value = FName::CreateFromDisplayId(Index.Names[NameIndex].GetDisplayIndex(), Number);
			return *this;
		}

		virtual FArchive& operator<<(UObject*& Obj) override
		{
			FPackageIndex PackageIndex;
			InnerArchive << PackageIndex;
			Obj = nullptr;
			if (PackageIndex.IsNull() || !Index.HasTables())
			{
				return *this;
			}

			FString Path = Index.GetObjectPathName(PackageIndex);
			if (Path.IsEmpty())
			{
				SetError();
				return *this;
			}
			Obj = FindInMemory(Path);
			return *this;
		}

		virtual FArchive& operator<<(FSoftObjectPath& Value) override
		{
			int32 SoftIndex = INDEX_NONE;
			InnerArchive << SoftIndex;
			Value.Reset();
			if (SoftIndex == INDEX_NONE || !Index.HasTables())
			{
				return *this;
			}
			if (!Index.SoftObjectPaths.IsValidIndex(SoftIndex))
			{
				SetError();
				return *this;
			}
			// Redirected like export soft paths on load; no PostLoadPath, which would record the path in the redirect collector
			Value = FBuilder::GetSavedPath(Index.SoftObjectPaths[SoftIndex]);
			return *this;
		}

		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			FSoftObjectPath Path;
			*this << Path;
			Value = Path.IsNull() ? nullptr : FindInMemory(Path.ToString());
			return *this;
		}

		virtual FArchive& operator<<(FObjectPtr& Value) override { return FArchiveUObject::SerializeObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }

	private:
		/** The object at Path, through redirectors, if in memory and accepted by the property being read; otherwise reports Path. */
		UObject* FindInMemory(const FString& Path)
		{
			UObject* Object = FindObjectForRead(UObject::StaticClass(), Path);
			// The UObjectRedirector overload: null on a cycle, where the UObject one returns the redirector
			if (const UObjectRedirector* Redirector = Cast<UObjectRedirector>(Object))
			{
				Object = UObjectRedirector::ResolveDestination(Redirector);
			}
			if (Object && !IsAcceptedBySerializedProperty(Object))
			{
				Object = nullptr;
			}
			if (!Object && OutUnresolvedObjectPaths)
			{
				OutUnresolvedObjectPaths->Emplace(Path);
			}
			return Object;
		}

		/** Whether the object property being read, if known, can hold Object. */
		bool IsAcceptedBySerializedProperty(const UObject* Object) const
		{
			const FObjectPropertyBase* Property = CastField<FObjectPropertyBase>(GetSerializedProperty());
			if (!Property)
			{
				return true;
			}
			if (Property->PropertyClass && !Object->IsA(Property->PropertyClass))
			{
				return false;
			}
			const FClassProperty* ClassProperty = CastField<FClassProperty>(Property);
			return !ClassProperty || !ClassProperty->MetaClass || CastChecked<UClass>(Object)->IsChildOf(ClassProperty->MetaClass);
		}

		const FIndex& Index;
		TArray<FSoftObjectPath>* OutUnresolvedObjectPaths;
	};

	static bool ReadPayloadInto(FArchive& Ar, const FIndex& Index, const FEntry& Entry, UScriptStruct* Struct, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths)
	{
		if (Entry.PayloadSize < 0)
		{
			return false;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(PackageStructuredMetadata::ReadPayload);

		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Entry.PayloadSize);
		Ar.Seek(Index.BlobStart + Entry.PayloadOffset);
		Ar.Serialize(Bytes.GetData(), Entry.PayloadSize);
		if (Ar.IsError())
		{
			UE_LOGF(LogPackageStructuredMetadata, Warning, "Failed to read package structured metadata payload for %ls (%ls)", *Index.GetObjectPathName(Entry.ObjectIndex), *Index.GetStructPath(Entry));
			return false;
		}

		FMemoryReader MemAr(Bytes, /*bIsPersistent*/ true);
		ApplySummaryVersions(MemAr, Index.Summary);
		FPayloadReaderArchive Proxy(MemAr, Index, OutUnresolvedObjectPaths);
		{
			// Off the game thread, GC waits until every found object is checked and stored
			FGCScopeGuard GCGuard;
			Struct->SerializeItem(Proxy, OutMemory, /*Defaults*/ nullptr);
		}
		if (MemAr.IsError() || Proxy.IsError())
		{
			UE_LOGF(LogPackageStructuredMetadata, Warning, "Corrupt package structured metadata payload for %ls (%ls)", *Index.GetObjectPathName(Entry.ObjectIndex), *Index.GetStructPath(Entry));
			return false;
		}
		return true;
	}

	/**
	 * Path of an export: package and first name below it as the asset path, the rest joined with '.' as the subpath, the names
	 * taken as saved. Unlike parsing GetObjectPathName, nothing is validated or normalized.
	 */
	static FSoftObjectPath MakeObjectPath(const FIndex& Index, FPackageIndex ExportIndex)
	{
		TArray<FName, TInlineAllocator<8>> PathNames;
		// An export's chain holds at least its package and itself
		if (!Index.HasTables() || !CollectNames(Index, ExportIndex, PathNames) || PathNames.Num() < 2)
		{
			return FSoftObjectPath();
		}
		TUtf8StringBuilder<256> SubPath;
		for (int32 NameIndex = 2; NameIndex < PathNames.Num(); ++NameIndex)
		{
			if (NameIndex > 2)
			{
				SubPath << '.';
			}
			SubPath << PathNames[NameIndex];
		}
		return FSoftObjectPath(FTopLevelAssetPath(PathNames[0], PathNames[1]), FUtf8String(SubPath.ToView()));
	}
} // namespace Private

FString FIndex::GetObjectPathName(FPackageIndex PackageIndex) const
{
	TArray<FName, TInlineAllocator<8>> PathNames;
	if (!HasTables() || !Private::CollectNames(*this, PackageIndex, PathNames))
	{
		return FString();
	}
	return Private::JoinPathName(PathNames);
}

FString FIndex::GetStructPath(const FEntry& Entry) const
{
	return GetObjectPathName(Entry.StructIndex);
}

FSoftObjectPath FBuilder::GetSavedPath(const FSoftObjectPath& Path)
{
	FSoftObjectPath Saved = Path;
	Saved.PreSavePath();
	return Saved;
}

FSoftObjectPath FBuilder::GetSavedPath(const FWeakObjectPtr& WeakObject)
{
	// A transient object has no loadable path
	const UObject* Object = WeakObject.Get(/*bEvenIfPendingKill*/ true);
	if (!Object || Object->GetPackage() == GetTransientPackage())
	{
		return FSoftObjectPath();
	}
	return GetSavedPath(FSoftObjectPath(Object));
}

bool FBuilder::Add(const UObject* Object, FConstStructView Struct)
{
	// Non-const for serialization
	UScriptStruct* ScriptStruct = const_cast<UScriptStruct*>(Struct.GetScriptStruct());
	if (!ScriptStruct || !Struct.GetMemory())
	{
		return false;
	}

	// Native, so the import never needs loading; no native Serialize, so payloads convert like exports
	if (!ensureMsgf((ScriptStruct->StructFlags & STRUCT_Native) && !(ScriptStruct->StructFlags & STRUCT_SerializeNative),
		TEXT("Package structured metadata of %s: %s must be a native struct without a native Serialize"),
		*GetPathNameSafe(Object), *ScriptStruct->GetPathName()))
	{
		return false;
	}

	// Readers find an entry by object and struct type
	const bool bAlreadyAdded = Pending.ContainsByPredicate([Object, ScriptStruct](const FPending& Entry)
	{
		return Entry.Object == Object && Entry.Struct == ScriptStruct;
	});
	if (!ensureMsgf(!bAlreadyAdded, TEXT("Package structured metadata of %s: %s is added more than once"),
		*GetPathNameSafe(Object), *ScriptStruct->GetPathName()))
	{
		return false;
	}

	FPending& Entry = Pending.AddDefaulted_GetRef();
	Entry.Object = Object;
	Entry.Struct = ScriptStruct;
	Entry.Value.InitializeAs(ScriptStruct, Struct.GetMemory());
	return true;
}

int32 FBuilder::Build(FMapObject MapObject, FMapSoftObjectPath MapSoftObjectPath, FMapName MapName,
	const FCustomVersionContainer* AllowedCustomVersions)
{
	Index.Entries.Reset();
	PayloadBuffer.Reset();
	PayloadCustomVersions.Empty();

	// Export order; an export's entries keep the order they were added in
	struct FMapped
	{
		FPending* Entry;
		FPackageIndex ObjectIndex;
		FPackageIndex StructIndex;
	};
	TArray<FMapped> Mapped;
	Mapped.Reserve(Pending.Num());
	for (FPending& Entry : Pending)
	{
		const FPackageIndex ObjectIndex = MapObject(Entry.Object);
		const FPackageIndex StructIndex = MapObject(Entry.Struct);
		if (ObjectIndex.IsExport() && StructIndex.IsImport())
		{
			Mapped.Add({ &Entry, ObjectIndex, StructIndex });
		}
		else
		{
			// Left out with a warning: in a save the object is the hook's own export and the struct a native import, so only a direct FBuilder
			// user (a test) or a code mistake gets here
			UE_LOGF(LogPackageStructuredMetadata, Warning, "Package structured metadata of %ls: %ls is left out, its %ls", *GetPathNameSafe(Entry.Object), *GetPathNameSafe(Entry.Struct), !ObjectIndex.IsExport() && !StructIndex.IsImport() ? TEXT("object is not an export of the package and its struct not an import") : ObjectIndex.IsExport() ? TEXT("struct is not an import of the package") : TEXT("object is not an export of the package"));
		}
	}
	Algo::StableSortBy(Mapped, [](const FMapped& Item) { return Item.ObjectIndex.ToExport(); });

	// One at a time, so a failing payload is dropped whole
	TArray<uint8> PayloadBytes;
	for (const FMapped& Item : Mapped)
	{
		PayloadBytes.Reset();
		FMemoryWriter PayloadAr(PayloadBytes, /*bIsPersistent*/ true);
		Private::FPayloadWriterArchive Proxy(PayloadAr, MapObject, MapSoftObjectPath, MapName);
		Item.Entry->Struct->SerializeItem(Proxy, Item.Entry->Value.GetMutableMemory(), /*Defaults*/ nullptr);

		FString Failure = Proxy.GetFailure();
		if (Failure.IsEmpty() && AllowedCustomVersions)
		{
			for (const FCustomVersion& Version : PayloadAr.GetCustomVersions().GetAllVersions())
			{
				if (!AllowedCustomVersions->GetVersion(Version.Key))
				{
					Failure = FString::Printf(TEXT("custom version %s is not in the package summary"), *Version.GetFriendlyName().ToString());
					break;
				}
			}
		}
		if (!Failure.IsEmpty())
		{
			const FString Message = FString::Printf(TEXT("Package structured metadata of %s: %s is left out, its %s"),
				*GetPathNameSafe(Item.Entry->Object), *Item.Entry->Struct->GetPathName(), *Failure);
			ensureMsgf(false, TEXT("%s"), *Message);
			UE_LOGF(LogPackageStructuredMetadata, Warning, "%ls", *Message);
			continue;
		}

		FEntry& Written = Index.Entries.AddDefaulted_GetRef();
		Written.ObjectIndex = Item.ObjectIndex;
		Written.StructIndex = Item.StructIndex;
		Written.PayloadOffset = PayloadBuffer.Num();
		Written.PayloadSize = PayloadBytes.Num();
		PayloadBuffer.Append(PayloadBytes);
		for (const FCustomVersion& Version : PayloadAr.GetCustomVersions().GetAllVersions())
		{
			PayloadCustomVersions.SetVersion(Version.Key, Version.Version, Version.GetFriendlyName());
		}
	}
	return Index.Entries.Num();
}

int64 FBuilder::WriteTo(FArchive& Ar)
{
	if (Index.Entries.IsEmpty())
	{
		return 0;
	}

	Index.TotalSize = ComputeIndexSize(Index) + PayloadBuffer.Num();

	const int64 SectionStart = Ar.Tell();
	WriteIndex(Ar, Index);
	Ar.Serialize(PayloadBuffer.GetData(), PayloadBuffer.Num());
	check(Ar.Tell() - SectionStart == Index.TotalSize);
	return SectionStart;
}

void WriteIndex(FArchive& Ar, const FIndex& Index)
{
	int64 TotalSize = Index.TotalSize;
	int32 Version = IndexVersion;
	int32 Count = Index.Entries.Num();
	Ar << TotalSize;
	Ar << Version;
	Ar << Count;
	// Copies: operator<< takes non-const references
	for (const FEntry& Entry : Index.Entries)
	{
		FPackageIndex ObjectIndex = Entry.ObjectIndex;
		FPackageIndex StructIndex = Entry.StructIndex;
		int64 PayloadOffset = Entry.PayloadOffset;
		int32 PayloadSize = Entry.PayloadSize;
		Ar << ObjectIndex;
		Ar << StructIndex;
		Ar << PayloadOffset;
		Ar << PayloadSize;
	}
}

int64 ComputeIndexSize(const FIndex& Index)
{
	return Private::IndexHeaderSerializedSize + Index.Entries.Num() * Private::EntrySerializedSize;
}

bool ReadIndexAt(FArchive& Ar, int64 SectionOffset, FIndex& OutIndex)
{
	OutIndex.TotalSize = 0;
	OutIndex.Entries.Reset();
	OutIndex.BlobStart = 0;


	const int64 ArchiveSize = Ar.TotalSize();
	if (SectionOffset <= 0 || SectionOffset >= ArchiveSize)
	{
		return false;
	}

	Ar.Seek(SectionOffset);
	int32 Version = 0;
	int32 Count = 0;
	Ar << OutIndex.TotalSize;
	Ar << Version;
	Ar << Count;
	if (Ar.IsError() || Version != IndexVersion || OutIndex.TotalSize < Private::IndexHeaderSerializedSize || Count < 0)
	{
		return false;
	}

	// Bounds are checked by subtraction so values from the file cannot overflow
	if (OutIndex.TotalSize > ArchiveSize - SectionOffset)
	{
		return false;
	}
	const int64 SectionEnd = SectionOffset + OutIndex.TotalSize;
	if (Count > (SectionEnd - Ar.Tell()) / Private::EntrySerializedSize)
	{
		return false;
	}

	OutIndex.Entries.SetNum(Count);
	for (FEntry& Entry : OutIndex.Entries)
	{
		Ar << Entry.ObjectIndex;
		Ar << Entry.StructIndex;
		Ar << Entry.PayloadOffset;
		Ar << Entry.PayloadSize;
		if (Ar.IsError() || Ar.Tell() > SectionEnd)
		{
			return false;
		}
	}

	OutIndex.BlobStart = Ar.Tell();
	const int64 BlobSize = SectionEnd - OutIndex.BlobStart;
	for (const FEntry& Entry : OutIndex.Entries)
	{
		if (!Entry.ObjectIndex.IsExport() || !Entry.StructIndex.IsImport()
			|| Entry.PayloadOffset < 0 || Entry.PayloadSize < 0
			|| Entry.PayloadSize > BlobSize || Entry.PayloadOffset > BlobSize - Entry.PayloadSize)
		{
			return false;
		}
	}
	return true;
}

bool ReadIndex(FArchive& Ar, const FPackageFileSummary& Summary, const FPackageOffsetTable& Table, FIndex& OutIndex)
{
	OutIndex = FIndex();
	OutIndex.Summary = &Summary;
	const FPackageOffsetTable::FSpan Span = Table.Find(SpotName);
	if (!Span)
	{
		return true;
	}
	return ReadIndexAt(Ar, Span.Offset, OutIndex) && OutIndex.TotalSize == Span.Size;
}

UScriptStruct* ResolveStruct(const FString& StructPath)
{
	if (StructPath.IsEmpty())
	{
		return nullptr;
	}

	// Payload structs are native: a miss means the struct no longer exists
	const FCoreRedirectObjectName RedirectedName = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Struct, FCoreRedirectObjectName(StructPath));
	return Cast<UScriptStruct>(Private::FindObjectForRead(UScriptStruct::StaticClass(), RedirectedName.ToString()));
}

bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, FInstancedStruct& OutStruct, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths)
{
	UScriptStruct* Struct = ResolveStruct(Index.GetStructPath(Entry));
	if (!Struct)
	{
		UE_LOGF(LogPackageStructuredMetadata, Verbose, "Skipping package structured metadata payload for %ls: unknown struct %ls", *Index.GetObjectPathName(Entry.ObjectIndex), *Index.GetStructPath(Entry));
		return false;
	}
	OutStruct.InitializeAs(Struct);
	return Private::ReadPayloadInto(Ar, Index, Entry, Struct, OutStruct.GetMutableMemory(), OutUnresolvedObjectPaths);
}

bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, const UScriptStruct* ExpectedStruct, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths)
{
	UScriptStruct* Struct = ResolveStruct(Index.GetStructPath(Entry));
	if (!Struct || Struct != ExpectedStruct || !OutMemory)
	{
		return false;
	}
	return Private::ReadPayloadInto(Ar, Index, Entry, Struct, OutMemory, OutUnresolvedObjectPaths);
}

FReader::FReader() = default;

FReader::~FReader() = default;

bool FReader::Open(FLinkerLoad& Linker)
{
	FPackageSource Source;
	Source.Archive = Linker.GetLoader_Unsafe();
	Source.Summary = &Linker.Summary;
	Source.OffsetTable = &Linker.OffsetTable;
	Source.ImportMap = Linker.ImportMap;
	Source.ExportMap = Linker.ExportMap;
	Source.SoftObjectPaths = Linker.SoftObjectPathList;
	Source.PackageName = Linker.LinkerRoot ? Linker.LinkerRoot->GetFName() : NAME_None;
	TArray<FName> Names;
	Names.Reserve(Linker.NameMap.Num());
	for (FNameEntryId NameEntry : Linker.NameMap)
	{
		Names.Add(FName::CreateFromDisplayId(NameEntry, 0));
	}
	Source.Names = Names;
	if (!Open(Source))
	{
		return false;
	}
	// The index views the names; moving keeps their allocation
	LinkerNames = MoveTemp(Names);
	return true;
}

bool FReader::Open(const FPackageSource& Source)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PackageStructuredMetadata::Open);

	Archive = nullptr;
	Index.Reset();
	Entries.Reset();
	EntriesByObjectPath.Reset();
	if (!Source.Archive || !Source.Summary || !Source.OffsetTable)
	{
		return false;
	}

	TUniquePtr<FIndex> NewIndex = MakeUnique<FIndex>();
	if (!ReadIndex(*Source.Archive, *Source.Summary, *Source.OffsetTable, *NewIndex))
	{
		return false;
	}
	// Without it, export paths cannot be built
	if (!NewIndex->Entries.IsEmpty() && Source.PackageName.IsNone())
	{
		UE_LOGF(LogPackageStructuredMetadata, Warning, "Cannot read package structured metadata without the package name");
		return false;
	}
	NewIndex->ImportMap = Source.ImportMap;
	NewIndex->ExportMap = Source.ExportMap;
	NewIndex->SoftObjectPaths = Source.SoftObjectPaths;
	NewIndex->Names = Source.Names;
	NewIndex->PackageName = Source.PackageName;

	// Entries share a few struct imports: each is resolved once
	struct FResolvedStruct
	{
		FTopLevelAssetPath Path;
		const UScriptStruct* Struct = nullptr;
	};
	TMap<int32, FResolvedStruct, TInlineSetAllocator<4>> StructsByImport;
	Entries.Reserve(NewIndex->Entries.Num());
	for (const FEntry& Entry : NewIndex->Entries)
	{
		const FResolvedStruct* Resolved = StructsByImport.Find(Entry.StructIndex.ToImport());
		if (!Resolved)
		{
			const FString StructPath = NewIndex->GetStructPath(Entry);
			Resolved = &StructsByImport.Add(Entry.StructIndex.ToImport(), { FTopLevelAssetPath(StructPath), ResolveStruct(StructPath) });
		}
		Entries.Add({ Private::MakeObjectPath(*NewIndex, Entry.ObjectIndex), Resolved->Path, Resolved->Struct });
	}
	Archive = Source.Archive;
	Index = MoveTemp(NewIndex);
	return true;
}

int32 FReader::FindEntryIndex(const FSoftObjectPath& ObjectPath, const UScriptStruct* Struct) const
{
	if (!Index || !Struct)
	{
		return INDEX_NONE;
	}
	// Built on demand: a reader walking GetEntries() with ReadEntry never needs it
	if (EntriesByObjectPath.IsEmpty() && !Entries.IsEmpty())
	{
		EntriesByObjectPath.Reserve(Entries.Num());
		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			EntriesByObjectPath.Add(Entries[EntryIndex].ObjectPath, EntryIndex);
		}
	}
	for (TMultiMap<FSoftObjectPath, int32>::TConstKeyIterator It = EntriesByObjectPath.CreateConstKeyIterator(ObjectPath); It; ++It)
	{
		if (Entries[It.Value()].Struct == Struct)
		{
			return It.Value();
		}
	}
	return INDEX_NONE;
}

bool FReader::ReadEntryInto(int32 EntryIndex, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths) const
{
	// Entries match the index's one to one
	return Private::ReadPayloadInto(*Archive, *Index, Index->Entries[EntryIndex], const_cast<UScriptStruct*>(Entries[EntryIndex].Struct), OutMemory, OutUnresolvedObjectPaths);
}

bool FReader::Read(const FSoftObjectPath& ObjectPath, const UScriptStruct* Struct, FInstancedStruct& OutStruct, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths) const
{
	const int32 EntryIndex = FindEntryIndex(ObjectPath, Struct);
	if (EntryIndex == INDEX_NONE)
	{
		return false;
	}
	OutStruct.InitializeAs(Struct);
	return ReadEntryInto(EntryIndex, OutStruct.GetMutableMemory(), OutUnresolvedObjectPaths);
}

bool FReader::Read(const FSoftObjectPath& ObjectPath, const UScriptStruct* Struct, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths) const
{
	const int32 EntryIndex = OutMemory ? FindEntryIndex(ObjectPath, Struct) : INDEX_NONE;
	return EntryIndex != INDEX_NONE && ReadEntryInto(EntryIndex, OutMemory, OutUnresolvedObjectPaths);
}

bool FReader::ReadEntry(int32 EntryIndex, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths) const
{
	return Index && OutMemory && Entries.IsValidIndex(EntryIndex) && Entries[EntryIndex].Struct
		&& ReadEntryInto(EntryIndex, OutMemory, OutUnresolvedObjectPaths);
}

} // namespace UE::PackageStructuredMetadata

FPackageStructuredMetadataContext::FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InOutBuilder, const FPackageStructuredMetadataSaveQueries& InSaveQueries)
	: Object(InObject)
	, Package(InPackage)
	, Builder(InOutBuilder)
	, SaveQueries(InSaveQueries)
{
	ensureMsgf(SaveQueries.IsSaved, TEXT("FPackageStructuredMetadataSaveQueries passed with IsSaved unset: it must be set"));
}

/** The answers of the constructor without save queries: there is no save to ask. */
static const FPackageStructuredMetadataSaveQueries& GetPackageStructuredMetadataQueriesWithoutSave()
{
	static const FPackageStructuredMetadataSaveQueries Queries = []()
	{
		FPackageStructuredMetadataSaveQueries Result;
		Result.IsSaved = [](const UObject*) { return ensureMsgf(false, TEXT("IsSaved asked outside a save: a context without save queries answers false")); };
		return Result;
	}();
	return Queries;
}

FPackageStructuredMetadataContext::FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InBuilder)
	: FPackageStructuredMetadataContext(InObject, InPackage, InBuilder, GetPackageStructuredMetadataQueriesWithoutSave())
{
}

bool FPackageStructuredMetadataContext::IsSaved(const UObject* InObject) const
{
	return SaveQueries.IsSaved && InObject != nullptr && SaveQueries.IsSaved(InObject);
}

bool FPackageStructuredMetadataContext::Add(FConstStructView Struct)
{
	return Builder.Add(Object, Struct);
}

bool FPackageStructuredMetadataContext::Add(const UScriptStruct* Struct, const void* Memory)
{
	return Add(FConstStructView(Struct, static_cast<const uint8*>(Memory)));
}

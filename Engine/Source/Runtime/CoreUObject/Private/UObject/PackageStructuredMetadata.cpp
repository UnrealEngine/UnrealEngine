// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/PackageStructuredMetadata.h"

#include "Algo/StableSort.h"
#include "Logging/LogMacros.h"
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
#include "UObject/Object.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageStructuredMetadataFormat.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogPackageStructuredMetadata);

namespace UE::PackageStructuredMetadata
{

namespace Private
{
	// Two FPackageIndex, int64 offset, int32 size: every entry serializes to exactly this.
	constexpr int64 EntrySerializedSize = sizeof(int32) + sizeof(int32) + sizeof(int64) + sizeof(int32);
	// TotalSize (int64), Version (int32) and Count (int32) precede the entries.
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

	/**
	 * Names of a table entry and its outers, outermost first. For an export the outermost name is the top-level export (the
	 * package is implied); for an import it is the package import. False for a null or invalid index or a broken outer chain.
	 */
	static bool CollectNames(const FIndex& SectionIndex, FPackageIndex Index, TArray<FName, TInlineAllocator<8>>& OutNamesOuterFirst)
	{
		const int32 MaxDepth = SectionIndex.ImportMap.Num() + SectionIndex.ExportMap.Num();
		TArray<FName, TInlineAllocator<8>> NamesInnerFirst;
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
			Index = Resource->OuterIndex;
		}
		if (NamesInnerFirst.IsEmpty())
		{
			return false;
		}
		OutNamesOuterFirst.Reset(NamesInnerFirst.Num());
		for (int32 NameIndex = NamesInnerFirst.Num() - 1; NameIndex >= 0; --NameIndex)
		{
			OutNamesOuterFirst.Add(NamesInnerFirst[NameIndex]);
		}
		return true;
	}

	/** Joins names the way UObject::GetPathName does: Package.TopLevel:SubObject.SubSubObject. Names[0] is the package. */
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

	/**
	 * Payload writer: names, object references and soft references as the table indices the caller's mappings assign. Records the
	 * first one the mappings do not have, for Build to drop the payload.
	 */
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

		/** Names are a name map index and an instance number, as in exports. */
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

		/** Soft references are indices into the package's soft object path table, so header patching covers them. */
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

		/** A weak reference means "resolve if loaded": it is stored as the object's soft path and needs no import or export. */
		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			FSoftObjectPath Path = FBuilder::GetSavedPath(Value);
			return *this << Path;
		}

		virtual FArchive& operator<<(FObjectPtr& Value) override { return FArchiveUObject::SerializeObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }

		/** Why the payload cannot be saved; empty if it can. */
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

	/**
	 * Payload reader: names, object references and soft references resolved through the index's tables, object references per
	 * FReadPayloadOptions. A name outside the name map makes the payload corrupt.
	 */
	class FPayloadReaderArchive final : public FArchiveProxy
	{
	public:
		FPayloadReaderArchive(FArchive& InInnerArchive, const FIndex& InIndex, const FReadPayloadOptions& InOptions)
			: FArchiveProxy(InInnerArchive)
			, Index(InIndex)
			, Options(InOptions)
		{
		}

		/** Names are a name map index and an instance number, as in exports. */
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

		/** Hard references are package indices, resolved through the index's tables. */
		virtual FArchive& operator<<(UObject*& Obj) override
		{
			FPackageIndex PackageIndex;
			InnerArchive << PackageIndex;
			Obj = nullptr;
			if (PackageIndex.IsNull())
			{
				return *this;
			}

			FString Path = Index.GetObjectPathName(PackageIndex);
			if (Path.IsEmpty())
			{
				Path = FString::Printf(TEXT("<%s package index %d>"), Index.HasTables() ? TEXT("invalid") : TEXT("unresolvable"), PackageIndex.ForDebugging());
				ReportUnresolved(MoveTemp(Path));
				return *this;
			}
			Obj = ResolvePath(MoveTemp(Path));
			return *this;
		}

		/** Soft references are indices into the package's soft object path table. */
		virtual FArchive& operator<<(FSoftObjectPath& Value) override
		{
			int32 SoftIndex = INDEX_NONE;
			InnerArchive << SoftIndex;
			Value.Reset();
			if (SoftIndex == INDEX_NONE)
			{
				return *this;
			}
			if (!Index.SoftObjectPaths.IsValidIndex(SoftIndex))
			{
				ReportUnresolved(FString::Printf(TEXT("<%s soft object path index %d>"), Index.SoftObjectPaths.IsEmpty() ? TEXT("unresolvable") : TEXT("invalid"), SoftIndex));
				return *this;
			}
			Value = Index.SoftObjectPaths[SoftIndex];
			return *this;
		}

		/** Weak references are the object's soft path (see the format header), resolved if the object is loaded. */
		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			FSoftObjectPath Path;
			*this << Path;
			Value = Path.IsNull() ? nullptr : ResolvePath(Path.ToString());
			return *this;
		}

		virtual FArchive& operator<<(FObjectPtr& Value) override { return FArchiveUObject::SerializeObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return FArchiveUObject::SerializeLazyObjectPtr(*this, Value); }
		virtual FArchive& operator<<(FSoftObjectPtr& Value) override { return FArchiveUObject::SerializeSoftObjectPtr(*this, Value); }

	private:
		/** Finds the object at Path, loading it when the options allow; reports it as unresolved otherwise. */
		UObject* ResolvePath(FString&& Path)
		{
			UObject* Object = FindObject<UObject>(nullptr, *Path);
			if (!Object && Options.bLoadReferencedObjects)
			{
				Object = LoadObject<UObject>(nullptr, *Path);
			}
			if (!Object)
			{
				ReportUnresolved(MoveTemp(Path));
			}
			return Object;
		}

		void ReportUnresolved(FString&& Path)
		{
			if (Options.OutUnresolvedObjectPaths)
			{
				Options.OutUnresolvedObjectPaths->Add(MoveTemp(Path));
			}
		}

		const FIndex& Index;
		const FReadPayloadOptions& Options;
	};

	static bool ReadPayloadInto(FArchive& Ar, const FIndex& Index, const FEntry& Entry, UScriptStruct* Struct, void* OutMemory, const FReadPayloadOptions& Options)
	{
		if (Entry.PayloadSize < 0)
		{
			return false;
		}

		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Entry.PayloadSize);
		Ar.Seek(Index.BlobStart + Entry.PayloadOffset);
		Ar.Serialize(Bytes.GetData(), Entry.PayloadSize);
		if (Ar.IsError())
		{
			UE_LOGF(LogPackageStructuredMetadata, Warning, "Failed to read package structured metadata payload for %ls (%ls)", *Index.GetObjectPathWithoutPackageName(Entry), *Index.GetStructPath(Entry));
			return false;
		}

		FMemoryReader MemAr(Bytes, /*bIsPersistent*/ true);
		ApplySummaryVersions(MemAr, Index.Summary);
		FPayloadReaderArchive Proxy(MemAr, Index, Options);
		Struct->SerializeItem(Proxy, OutMemory, /*Defaults*/ nullptr);
		if (MemAr.IsError() || Proxy.IsError())
		{
			UE_LOGF(LogPackageStructuredMetadata, Warning, "Corrupt package structured metadata payload for %ls (%ls)", *Index.GetObjectPathWithoutPackageName(Entry), *Index.GetStructPath(Entry));
			return false;
		}
		return true;
	}
} // namespace Private

FString FIndex::GetObjectPathName(FPackageIndex PackageIndex) const
{
	TArray<FName, TInlineAllocator<8>> PathNames;
	if (!HasTables() || !Private::CollectNames(*this, PackageIndex, PathNames))
	{
		return FString();
	}
	if (PackageIndex.IsExport())
	{
		PathNames.Insert(PackageName, 0);
	}
	return Private::JoinPathName(PathNames);
}

FString FIndex::GetObjectPathWithoutPackageName(const FEntry& Entry) const
{
	TArray<FName, TInlineAllocator<8>> PathNames;
	if (!HasTables() || !Private::CollectNames(*this, Entry.ObjectIndex, PathNames))
	{
		return FString();
	}
	if (Entry.ObjectIndex.IsImport())
	{
		// Not an export: the full path is the only meaningful answer
		return Private::JoinPathName(PathNames);
	}
	// Same joining rule with the implied package dropped: TopLevel:SubObject.SubSubObject
	TStringBuilder<256> Builder;
	for (int32 NameIndex = 0; NameIndex < PathNames.Num(); ++NameIndex)
	{
		if (NameIndex == 1)
		{
			Builder << SUBOBJECT_DELIMITER_CHAR;
		}
		else if (NameIndex > 1)
		{
			Builder << TEXT('.');
		}
		Builder << PathNames[NameIndex];
	}
	return Builder.ToString();
}

FString FIndex::GetStructPath(const FEntry& Entry) const
{
	return GetObjectPathName(Entry.StructIndex);
}

const FEntry* FIndex::Find(FStringView InObjectPathWithoutPackageName, const UScriptStruct* Struct) const
{
	if (!Struct || !HasTables())
	{
		return nullptr;
	}
	const FString StructPath = Struct->GetStructPathName().ToString();
	for (const FEntry& Entry : Entries)
	{
		if (GetStructPath(Entry) == StructPath && GetObjectPathWithoutPackageName(Entry) == InObjectPathWithoutPackageName)
		{
			return &Entry;
		}
	}
	return nullptr;
}

const FEntry* FIndex::Find(FPackageIndex ObjectIndex, FPackageIndex StructIndex) const
{
	for (const FEntry& Entry : Entries)
	{
		if (Entry.ObjectIndex == ObjectIndex && Entry.StructIndex == StructIndex)
		{
			return &Entry;
		}
	}
	return nullptr;
}

FSoftObjectPath FBuilder::GetSavedPath(const FSoftObjectPath& Path)
{
	FSoftObjectPath Saved = Path;
	Saved.PreSavePath();
	return Saved;
}

FSoftObjectPath FBuilder::GetSavedPath(const FWeakObjectPtr& WeakObject)
{
	// A transient object cannot be loaded from any package, and its path would add a soft reference to the transient package
	const UObject* Object = WeakObject.Get(/*bEvenIfPendingKill*/ true);
	if (!Object || Object->GetPackage() == GetTransientPackage())
	{
		return FSoftObjectPath();
	}
	return GetSavedPath(FSoftObjectPath(Object));
}

bool FBuilder::Add(const UObject* Object, FConstStructView Struct)
{
	// FArchive serialization takes non-const objects, so the struct type is stored non-const once here
	UScriptStruct* ScriptStruct = const_cast<UScriptStruct*>(Struct.GetScriptStruct());
	if (!ScriptStruct || !Struct.GetMemory())
	{
		return false;
	}

	// Payload structs are native, so their import never needs loading, and serialize as tagged properties, so they convert directly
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

	// Entries follow the export map whatever order they were added in; one export's entries keep the order they were added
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
	}
	Algo::StableSortBy(Mapped, [](const FMapped& Item) { return Item.ObjectIndex.ToExport(); });

	// Each payload is serialized on its own, so one that cannot be saved is dropped whole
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
	// FArchive::operator<< takes non-const references; copy the fields so the index stays untouched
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

	// Sizes and offsets below come from the file: every bound is checked by subtraction so a huge value cannot overflow past it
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

	// Payload structs are native and always registered, so a miss means the struct no longer exists
	const FCoreRedirectObjectName RedirectedName = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Struct, FCoreRedirectObjectName(StructPath));
	return FindObject<UScriptStruct>(nullptr, *RedirectedName.ToString());
}

bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, FInstancedStruct& OutStruct, const FReadPayloadOptions& Options)
{
	UScriptStruct* Struct = ResolveStruct(Index.GetStructPath(Entry));
	if (!Struct)
	{
		UE_LOGF(LogPackageStructuredMetadata, Verbose, "Skipping package structured metadata payload for %ls: unknown struct %ls", *Index.GetObjectPathWithoutPackageName(Entry), *Index.GetStructPath(Entry));
		return false;
	}
	OutStruct.InitializeAs(Struct);
	return Private::ReadPayloadInto(Ar, Index, Entry, Struct, OutStruct.GetMutableMemory(), Options);
}

bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, const UScriptStruct* ExpectedStruct, void* OutMemory, const FReadPayloadOptions& Options)
{
	UScriptStruct* Struct = ResolveStruct(Index.GetStructPath(Entry));
	if (!Struct || Struct != ExpectedStruct || !OutMemory)
	{
		return false;
	}
	return Private::ReadPayloadInto(Ar, Index, Entry, Struct, OutMemory, Options);
}

FReader::FReader(const FReadPayloadOptions& InOptions)
	: Options(InOptions)
{
}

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
	// The index views the names, so they move into this reader; moving a TArray keeps its allocation
	LinkerNames = MoveTemp(Names);
	return true;
}

bool FReader::Open(const FPackageSource& Source)
{
	Archive = nullptr;
	Index.Reset();
	Entries.Reset();
	if (!Source.Archive || !Source.Summary || !Source.OffsetTable)
	{
		return false;
	}

	TUniquePtr<FIndex> NewIndex = MakeUnique<FIndex>();
	if (!ReadIndex(*Source.Archive, *Source.Summary, *Source.OffsetTable, *NewIndex))
	{
		return false;
	}
	NewIndex->ImportMap = Source.ImportMap;
	NewIndex->ExportMap = Source.ExportMap;
	NewIndex->SoftObjectPaths = Source.SoftObjectPaths;
	NewIndex->Names = Source.Names;
	NewIndex->PackageName = Source.PackageName;

	Entries.Reserve(NewIndex->Entries.Num());
	for (const FEntry& Entry : NewIndex->Entries)
	{
		FString StructPath = NewIndex->GetStructPath(Entry);
		const UScriptStruct* Struct = ResolveStruct(StructPath);
		Entries.Add({ NewIndex->GetObjectPathWithoutPackageName(Entry), MoveTemp(StructPath), Struct });
	}
	Archive = Source.Archive;
	Index = MoveTemp(NewIndex);
	return true;
}

bool FReader::Read(FStringView ObjectPath, const UScriptStruct* Struct, FInstancedStruct& OutStruct) const
{
	const FEntry* Entry = Index ? Index->Find(ObjectPath, Struct) : nullptr;
	return Entry && ReadPayload(*Archive, *Index, *Entry, OutStruct, Options);
}

bool FReader::Read(FStringView ObjectPath, const UScriptStruct* Struct, void* OutMemory) const
{
	const FEntry* Entry = Index ? Index->Find(ObjectPath, Struct) : nullptr;
	return Entry && ReadPayload(*Archive, *Index, *Entry, Struct, OutMemory, Options);
}

} // namespace UE::PackageStructuredMetadata

FPackageStructuredMetadataContext::FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InBuilder)
	: Object(InObject)
	, Package(InPackage)
	, Builder(InBuilder)
{
}

bool FPackageStructuredMetadataContext::Add(FConstStructView Struct)
{
	return Builder.Add(Object, Struct);
}

bool FPackageStructuredMetadataContext::Add(const UScriptStruct* Struct, const void* Memory)
{
	return Add(FConstStructView(Struct, static_cast<const uint8*>(Memory)));
}

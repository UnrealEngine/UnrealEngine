// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The bytes of a record, both ways: struct deltas, name lists, the record's tables and the components map delta, and the checks of a
 * loaded record. Used by write, the scan, compose and the readers.
 */

#include "MetaData/Record/EntityMetaDataRecordFormat.h"
#include "MetaData/Record/EntityMetaDataRecord.h"

#if WITH_EDITORONLY_DATA

#include "Misc/StringBuilder.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "UObject/OverridableManager.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/UnrealType.h"
#include "Assets/AssetTypes.h"
#include "Memory/MemoryView.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ArchiveProxy.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/CoreRedirects.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "MetaData/Record/EntityMetaDataComponentLevelPrivate.h"
#include "MetaData/Record/EntityMetaDataRecordFormatInternal.h"
#include "MetaData/Record/EntityMetaDataRecordFormatPrivate.h"

namespace UE::EntityMetaData
{

namespace Record
{

/** Gives InError to the caller when it asked for the reason of a failure (OutError not null). */
static void SetError(FString* OutError, FString&& InError)
{
	if (OutError != nullptr)
	{
		*OutError = MoveTemp(InError);
	}
}

} // namespace Record

const FMapProperty& Record::Private::GetComponentMapProperty()
{
	return *CastFieldChecked<FMapProperty>(FEntityMetaDataSavedComponentLevelMap::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FEntityMetaDataSavedComponentLevelMap, Components)));
}

FOverriddenPropertyNodeID Record::Private::GetComponentNodeID(FName InName)
{
	return FOverriddenPropertyNodeID::FromMapKey(GetComponentMapProperty().KeyProp, &InName);
}

bool Record::PrepareLoadedRecord(FEntityMetaDataSavedRecord& InOutRecord, FString* OutError)
{
	// No other version has a read path (see FEntityMetaDataSavedRecord::CurrentFormatVersion): ignored until its package is saved again
	if (InOutRecord.FormatVersion != FEntityMetaDataSavedRecord::CurrentFormatVersion)
	{
		SetError(OutError, FString::Printf(TEXT("written in record format %d, this reader reads %d"), InOutRecord.FormatVersion, FEntityMetaDataSavedRecord::CurrentFormatVersion));
		return false;
	}

	if (InOutRecord.ClassPath.IsValid())
	{
		InOutRecord.ClassPath = FTopLevelAssetPath(RecordLoadingRules::RedirectClassPath(InOutRecord.ClassPath.ToString()));
	}
	// The two name lists are saved in the record's bytes (FEntityMetaDataSavedRecord::NameLists): an unreadable one makes the record ignored,
	// as for another version
	const FRecordTables Tables(InOutRecord.NameTable, InOutRecord.AssetPathTable);
	return DecodeRecordNameLists(InOutRecord.NameLists.Bytes, Tables, InOutRecord.Decoded.RemovedEntities, InOutRecord.Decoded.ComponentsReplacingInherited, &InOutRecord.Decoded.bOwnedEntitiesWhole, OutError);
}

bool Record::DecodeComponentsDelta(const FEntityMetaDataSavedRecord& InLevelRecord, TConstArrayView<FName> InInheritedComponentNames, FEntityMetaDataSavedComponentLevelMap& OutComponents, TMap<FName, EOverriddenPropertyOperation>& OutOperations, FString* OutError)
{
	OutComponents.Components.Reset();
	OutOperations.Reset();
	FEntityMetaDataSavedComponentLevelMap Inherited;
	for (const FName Name : InInheritedComponentNames)
	{
		Inherited.Components.Add(Name);
	}
	if (InLevelRecord.ComponentsDelta.IsEmpty())
	{
		OutComponents = MoveTemp(Inherited);
		return true;
	}

	FOverriddenPropertySet Overrides;
	const FRecordTables Tables(InLevelRecord.NameTable, InLevelRecord.AssetPathTable);
	if (!DecodeStructDelta(*FEntityMetaDataSavedComponentLevelMap::StaticStruct(), &Inherited, InLevelRecord.ComponentsDelta, Tables, &OutComponents, Overrides, OutError))
	{
		OutComponents = MoveTemp(Inherited);
		return false;
	}

	// The engine keeps an operation only on a name it applied: a removal or a modification of a name that is not inherited is dropped
	const FOverriddenPropertyNode* MapNode = Overrides.GetRootOverriddenPropertyNode().FindNode(FOverriddenPropertyNodeID(&Private::GetComponentMapProperty()));
	if (MapNode == nullptr)
	{
		return true;
	}
	// A map written whole (a Components array overridden whole, BuildEntityRecord): every name it lists was created at this level
	const bool bWholeMap = MapNode->GetOperation() == EOverriddenPropertyOperation::Replace;
	for (const TPair<FName, FEntityMetaDataSavedComponentLevel>& Pair : OutComponents.Components)
	{
		if (const FOverriddenPropertyNode* Node = MapNode->FindNode(Private::GetComponentNodeID(Pair.Key)); Node != nullptr && Node->GetOperation() != EOverriddenPropertyOperation::None)
		{
			OutOperations.Add(Pair.Key, Node->GetOperation());
		}
		else if (bWholeMap)
		{
			OutOperations.Add(Pair.Key, EOverriddenPropertyOperation::Add);
		}
	}
	for (const FName Name : InInheritedComponentNames)
	{
		if (!OutComponents.Components.Contains(Name))
		{
			OutOperations.Add(Name, EOverriddenPropertyOperation::Remove);
		}
	}
	return true;
}

bool Record::DecodeLevelComponentOperations(const FEntityMetaDataSavedRecord& InLevelRecord, TConstArrayView<FName> InInheritedComponentNames, TMap<FName, EOverriddenPropertyOperation>& Out, FString* OutError)
{
	// The decode compose runs (ComposeEntityRecordLevel): the operations need no class, so a record read without its package's classes decodes too
	FEntityMetaDataSavedComponentLevelMap Components;
	if (!DecodeComponentsDelta(InLevelRecord, InInheritedComponentNames, Components, Out, OutError))
	{
		Out.Reset();
		return false;
	}
	return true;
}

namespace Record
{

/**
 * The format byte leading the bytes of EncodeStructDelta, before the versions they were written with.
 *
 * Why: a block of another format would be misread, not just read differently. A change to our own format follows the record's
 * FormatVersion rule (FEntityMetaDataSavedRecord::CurrentFormatVersion: content regenerated while unreleased, the version bumped after).
 */
static constexpr uint8 StructDeltaFormat = 4;

/**
 * The format byte that starts the bytes of a record's name lists (EncodeRecordNameLists). After it come:
 *   - RemovedEntities;
 *   - ComponentsReplacingInherited;
 *   - whether the level's owned entities array is overridden whole (FEntityMetaDataRecordDecoded::bOwnedEntitiesWhole).
 */
static constexpr uint8 NameListsFormat = 1;

/**
 * The archive EncodeStructDelta and DecodeStructDelta serialize through, with the record's tables (FRecordTables).
 *
 * Results:
 *   - a name: an index into the record's names, always, written and read;
 *   - a soft object path: an index into the record's asset paths;
 *   - an object reference: refused;
 *   - a text (FText): refused.
 *
 * Why object references are refused: no generated or record struct holds any, and a record may only refer to what its package's tables hold.
 *
 * Edge cases:
 *   - a name index the record's names do not hold makes the bytes unreadable;
 *   - an asset path index the record's asset paths do not hold makes the bytes unreadable too (the null path index is not an index into
 *     them: it reads as an empty path).
 *
 * Errors: the archive is set in error and keeps the reason of the first one (GetErrorText); it logs nothing. The function that serializes
 * through it gives that reason to its caller, which knows the package or the component and logs it once.
 */
class FRecordBytesArchive final : public FArchiveProxy
{
public:
	/** Writing: every name and every soft object path go to InOutTables; the bytes go to InOutInnerArchive. */
	FRecordBytesArchive(FArchive& InOutInnerArchive, FRecordTables& InOutTables)
		: FArchiveProxy(InOutInnerArchive)
		, WriteTables(&InOutTables)
		, ReadTables(&InOutTables)
	{
	}

	/** Reading: the indices the bytes hold are looked up in InTables. */
	FRecordBytesArchive(FArchive& InInnerArchive, const FRecordTables& InTables)
		: FArchiveProxy(InInnerArchive)
		, ReadTables(&InTables)
	{
	}

	virtual FArchive& operator<<(FName& Value) override
	{
		int32 Index = INDEX_NONE;
		if (IsLoading())
		{
			InnerArchive << Index;
			if (!ReadTables->FindName(Index, Value))
			{
				// The first reason is kept: corrupt bytes may hold many bad indices
				Fail(FString::Printf(TEXT("bytes refer to name %d, which the record's names do not hold"), Index));
				Value = NAME_None;
			}
			return *this;
		}
		if (!CanWrite())
		{
			return *this;
		}
		Index = WriteTables->AddName(Value);
		if (Index == INDEX_NONE)
		{
			return RefuseReadTables();
		}
		InnerArchive << Index;
		return *this;
	}

	virtual FArchive& operator<<(FSoftObjectPath& Value) override
	{
		int32 Index = NullPath;
		if (IsLoading())
		{
			InnerArchive << Index;
			if (Index == NullPath)
			{
				Value.Reset();
			}
			else if (!ReadTables->FindAssetPath(Index, Value))
			{
				Fail(FString::Printf(TEXT("bytes refer to asset path %d, which the record's asset paths do not hold"), Index));
				Value.Reset();
			}
			return *this;
		}
		if (!CanWrite())
		{
			return *this;
		}
		// The path as a save writes it, redirectors followed (FSoftObjectPath::PreSavePath), like the package's own references to it
		FSoftObjectPath Saved = Value;
		Saved.PreSavePath();
		if (!Saved.IsNull())
		{
			Index = WriteTables->AddAssetPath(Saved);
			if (Index == INDEX_NONE)
			{
				return RefuseReadTables();
			}
		}
		InnerArchive << Index;
		return *this;
	}

	virtual FArchive& operator<<(FSoftObjectPtr& Value) override
	{
		FSoftObjectPath Path = Value.ToSoftObjectPath();
		*this << Path;
		if (IsLoading())
		{
			Value = FSoftObjectPtr(Path);
		}
		return *this;
	}

	virtual FArchive& operator<<(UObject*& Value) override
	{
		return RefuseObjectReference();
	}

	virtual FArchive& operator<<(FObjectPtr& Value) override
	{
		return RefuseObjectReference();
	}

	virtual FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		return RefuseObjectReference();
	}

	virtual FArchive& operator<<(FLazyObjectPtr& Value) override
	{
		return RefuseObjectReference();
	}

	/**
	 * A text is refused, written or read.
	 *
	 * Why: a text read from these bytes would not be the one loading gives.
	 *   - loading in the editor adds the package's localization namespace to a text's namespace (FTextHistory_Base::Serialize), from the
	 *     package being loaded, which these bytes are read without, so the text's identity and translation would differ;
	 *   - a string table entry names its table and reads it with FindOrLoad: reading the bytes could load the table asset, and the table is
	 *     not among the package's references;
	 *   - the display string alone would be the culture of the save, not of the read.
	 */
	virtual FArchive& operator<<(FText& Value) override
	{
		Fail(TEXT("a record's bytes cannot hold a text"));
		return *this;
	}

	/** The reason of the first error this archive was set in; empty when it is not in error. */
	const FString& GetErrorText() const
	{
		return ErrorText;
	}

private:
	/** Sets the archive in error; the first reason is kept (GetErrorText). */
	void Fail(FString&& InErrorText)
	{
		if (ErrorText.IsEmpty())
		{
			ErrorText = MoveTemp(InErrorText);
		}
		SetError();
	}

	FArchive& RefuseObjectReference()
	{
		Fail(TEXT("a record's bytes cannot hold an object reference"));
		return *this;
	}

	/** Whether this archive writes: made with the tables of a record being written (a reading archive never writes). */
	bool CanWrite()
	{
		if (WriteTables == nullptr)
		{
			Fail(TEXT("bytes written without the record's tables"));
			return false;
		}
		if (!WriteTables->IsWriting())
		{
			RefuseReadTables();
			return false;
		}
		return true;
	}

	/** The tables given to write to are those of a record being read, which take nothing. */
	FArchive& RefuseReadTables()
	{
		Fail(TEXT("bytes written into the tables of a record being read"));
		return *this;
	}

	/** No soft object path. */
	static constexpr int32 NullPath = -1;

	FRecordTables* WriteTables = nullptr;
	const FRecordTables* ReadTables = nullptr;

	/** The reason of the first error (Fail). */
	FString ErrorText;
};

/** The reason a serialization through InProxy failed: the proxy's own reason when it has one, else InOtherwise. */
static FString GetFailureText(const FRecordBytesArchive& InProxy, const TCHAR* InOtherwise)
{
	return InProxy.GetErrorText().IsEmpty() ? FString(InOtherwise) : InProxy.GetErrorText();
}

} // namespace Record

Record::FRecordTables Record::FRecordTables::ForWriting(TArray<FName>& InOutNames, TArray<FSoftObjectPath>& InOutAssetPaths)
{
	return FRecordTables(&InOutNames, &InOutAssetPaths);
}

Record::FRecordTables::FRecordTables(TArray<FName>* InOutNames, TArray<FSoftObjectPath>* InOutAssetPaths)
	: MutableNames(InOutNames)
	, MutableAssetPaths(InOutAssetPaths)
{
	for (int32 Index = 0; Index < InOutNames->Num(); ++Index)
	{
		NameIndices.Add((*InOutNames)[Index], Index);
	}
	for (int32 Index = 0; Index < InOutAssetPaths->Num(); ++Index)
	{
		AssetPathIndices.Add((*InOutAssetPaths)[Index], Index);
	}
}

Record::FRecordTables::FRecordTables(TConstArrayView<FName> InNames, TConstArrayView<FSoftObjectPath> InAssetPaths)
	: Names(InNames)
	, AssetPaths(InAssetPaths)
{
}

bool Record::FRecordTables::IsWriting() const
{
	return MutableNames != nullptr && MutableAssetPaths != nullptr;
}

int32 Record::FRecordTables::AddName(FName InName)
{
	if (MutableNames == nullptr)
	{
		return INDEX_NONE;
	}
	if (const int32* Found = NameIndices.Find(InName))
	{
		return *Found;
	}
	return NameIndices.Add(InName, MutableNames->Add(InName));
}

int32 Record::FRecordTables::AddAssetPath(const FSoftObjectPath& InPath)
{
	if (MutableAssetPaths == nullptr)
	{
		return INDEX_NONE;
	}
	if (const int32* Found = AssetPathIndices.Find(InPath))
	{
		return *Found;
	}
	return AssetPathIndices.Add(InPath, MutableAssetPaths->Add(InPath));
}

Record::FRecordTables::FTablesMark Record::FRecordTables::GetMark() const
{
	return FTablesMark{ MutableNames != nullptr ? MutableNames->Num() : 0, MutableAssetPaths != nullptr ? MutableAssetPaths->Num() : 0 };
}

void Record::FRecordTables::Truncate(const FTablesMark& InMark)
{
	if (MutableNames != nullptr)
	{
		ensureMsgf(InMark.NumNames <= MutableNames->Num(), TEXT("A mark is never above the size of the names: the tables only append (mark %d, names %d)"), InMark.NumNames, MutableNames->Num());
		for (int32 Index = InMark.NumNames; Index < MutableNames->Num(); ++Index)
		{
			NameIndices.Remove((*MutableNames)[Index]);
		}
		MutableNames->SetNum(FMath::Min(InMark.NumNames, MutableNames->Num()));
	}
	if (MutableAssetPaths != nullptr)
	{
		ensureMsgf(InMark.NumAssetPaths <= MutableAssetPaths->Num(), TEXT("A mark is never above the size of the asset paths: the tables only append (mark %d, asset paths %d)"), InMark.NumAssetPaths, MutableAssetPaths->Num());
		for (int32 Index = InMark.NumAssetPaths; Index < MutableAssetPaths->Num(); ++Index)
		{
			AssetPathIndices.Remove((*MutableAssetPaths)[Index]);
		}
		MutableAssetPaths->SetNum(FMath::Min(InMark.NumAssetPaths, MutableAssetPaths->Num()));
	}
}

bool Record::FRecordTables::FindName(int32 InIndex, FName& OutName) const
{
	const TConstArrayView<FName> View = MutableNames != nullptr ? TConstArrayView<FName>(*MutableNames) : Names;
	if (!View.IsValidIndex(InIndex))
	{
		return false;
	}
	OutName = View[InIndex];
	return true;
}

bool Record::FRecordTables::FindAssetPath(int32 InIndex, FSoftObjectPath& OutPath) const
{
	const TConstArrayView<FSoftObjectPath> View = MutableAssetPaths != nullptr ? TConstArrayView<FSoftObjectPath>(*MutableAssetPaths) : AssetPaths;
	if (!View.IsValidIndex(InIndex))
	{
		return false;
	}
	OutPath = View[InIndex];
	return true;
}

bool Record::EncodeStructDelta(const UScriptStruct& InStruct, TNotNull<void*> InData, const void* InParent, FOverriddenPropertySet& InOutOverrides, FRecordTables& InOutTables, TArray<uint8>& OutBytes, FString* OutError)
{
	OutBytes.Reset();
	TArray<uint8> Body;
	FCustomVersionContainer CustomVersions;
	bool bSerialized = false;
	FString FailureText;
	{
		FMemoryWriter Writer(Body, /*bIsPersistent*/ true);
		// Names and soft object paths as indices into the record's tables (FRecordTables)
		Record::FRecordBytesArchive Proxy(Writer, InOutTables);
		{
			// True when written as a delta.
			// False without an error: the value was written whole, without sub operations (a struct the engine cannot write as a delta
			// without an owner). Refused: levels fold field by field, and a whole value read back would replace what the parent level gives
			// the fields this level never overrode.
			FStructuredArchiveFromArchive Adapter(Proxy);
			bSerialized = FOverridableManager::SerializeStruct(Adapter.GetSlot(), &InStruct, InData, InParent, InOutOverrides);
		}
		CustomVersions = Writer.GetCustomVersions();
		if (Writer.IsError() || Proxy.IsError())
		{
			FailureText = FString::Printf(TEXT("%s cannot be written: %s"), *InStruct.GetName(), *GetFailureText(Proxy, TEXT("the archive failed")));
			bSerialized = false;
		}
		else if (!bSerialized)
		{
			FailureText = FString::Printf(TEXT("%s cannot be written as a delta (only as a whole value)"), *InStruct.GetName());
		}
	}
	if (!bSerialized)
	{
		SetError(OutError, MoveTemp(FailureText));
		return false;
	}

	FMemoryWriter Writer(OutBytes, /*bIsPersistent*/ true);
	Record::FStructDeltaHeader Header;
	Header.Format = Record::StructDeltaFormat;
	Header.FileVersionUE4 = GPackageFileUEVersion.FileVersionUE4;
	Header.FileVersionUE5 = GPackageFileUEVersion.FileVersionUE5;
	Header.LicenseeVersion = GPackageFileLicenseeUEVersion;
	Header.CustomVersions = MoveTemp(CustomVersions);
	Record::SerializeStructDeltaHeader(Writer, Header);
	Writer.Serialize(Body.GetData(), Body.Num());
	if (Writer.IsError())
	{
		SetError(OutError, FString::Printf(TEXT("the versions header of %s cannot be written"), *InStruct.GetName()));
		return false;
	}
	return true;
}

void Record::SerializeStructDeltaHeader(FArchive& InOutArchive, FStructDeltaHeader& InOutHeader)
{
	InOutArchive << InOutHeader.Format << InOutHeader.FileVersionUE4 << InOutHeader.FileVersionUE5 << InOutHeader.LicenseeVersion;
	if (InOutArchive.IsLoading())
	{
		// Corrupt bytes must fail cleanly, never size an array: the format is checked first, then the custom versions' count against the
		// bytes left (each entry is at least a 16-byte key and a 4-byte version), before the container reads them
		if (InOutHeader.Format != Record::StructDeltaFormat)
		{
			InOutArchive.SetError();
			return;
		}
		const int64 CountPosition = InOutArchive.Tell();
		int32 Count = 0;
		InOutArchive << Count;
		constexpr int64 MinCustomVersionSize = 20;
		if (InOutArchive.IsError() || Count < 0 || int64(Count) * MinCustomVersionSize > InOutArchive.TotalSize() - InOutArchive.Tell())
		{
			InOutArchive.SetError();
			return;
		}
		InOutArchive.Seek(CountPosition);
	}
	InOutHeader.CustomVersions.Serialize(InOutArchive);
}

/**
 * Reads a name list written as Proxy << TArray<FName>: its count, then one name index per name. The count is checked against the bytes left
 * (4 bytes per index) before the list is sized, so corrupt bytes fail cleanly (the reader is set in error) instead of allocating.
 */
static void ReadNameList(FArchive& InReader, FArchive& InProxy, TArray<FName>& OutNames)
{
	int32 Count = 0;
	InReader << Count;
	if (InReader.IsError() || Count < 0 || int64(Count) * int64(sizeof(int32)) > InReader.TotalSize() - InReader.Tell())
	{
		InReader.SetError();
		return;
	}
	OutNames.SetNum(Count);
	for (FName& Name : OutNames)
	{
		InProxy << Name;
		if (InProxy.IsError())
		{
			return;
		}
	}
}

bool Record::EncodeRecordNameLists(const FEntityMetaDataSavedRecord& InRecord, TArray<uint8>& OutBytes, FRecordTables& InOutTables, FString* OutError)
{
	OutBytes.Reset();
	if (InRecord.Decoded.RemovedEntities.IsEmpty() && InRecord.Decoded.ComponentsReplacingInherited.IsEmpty() && !InRecord.Decoded.bOwnedEntitiesWhole)
	{
		return true;
	}
	FMemoryWriter Writer(OutBytes, /*bIsPersistent*/ true);
	uint8 Format = Record::NameListsFormat;
	Writer << Format;
	// The names as indices into the record's names (FRecordTables)
	Record::FRecordBytesArchive Proxy(Writer, InOutTables);
	TArray<FName> RemovedEntities = InRecord.Decoded.RemovedEntities;
	TArray<FName> ComponentsReplacingInherited = InRecord.Decoded.ComponentsReplacingInherited;
	bool bOwnedEntitiesWhole = InRecord.Decoded.bOwnedEntitiesWhole;
	Proxy << RemovedEntities << ComponentsReplacingInherited << bOwnedEntitiesWhole;
	if (Writer.IsError() || Proxy.IsError())
	{
		SetError(OutError, FString::Printf(TEXT("record name lists cannot be written: %s"), *GetFailureText(Proxy, TEXT("the archive failed"))));
		OutBytes.Reset();
		return false;
	}
	return true;
}

bool Record::DecodeRecordNameLists(TConstArrayView<uint8> InBytes, const FRecordTables& InTables, TArray<FName>& OutRemovedEntities, TArray<FName>& OutComponentsReplacingInherited, bool* bOutOwnedEntitiesWhole, FString* OutError)
{
	OutRemovedEntities.Reset();
	OutComponentsReplacingInherited.Reset();
	bool bOwnedEntitiesWhole = false;
	if (bOutOwnedEntitiesWhole != nullptr)
	{
		*bOutOwnedEntitiesWhole = false;
	}
	if (InBytes.IsEmpty())
	{
		return true;
	}
	FMemoryReaderView Reader(MakeMemoryView(InBytes.GetData(), InBytes.Num()), /*bIsPersistent*/ true);
	uint8 Format = 0;
	Reader << Format;
	if (Reader.IsError() || Format != Record::NameListsFormat)
	{
		SetError(OutError, FString::Printf(TEXT("record name lists are in format %d, expected %d"), Format, Record::NameListsFormat));
		return false;
	}
	Record::FRecordBytesArchive Proxy(Reader, InTables);
	// The two lists as Proxy << TArray<FName> wrote them, each count checked against the bytes left (ReadNameList)
	ReadNameList(Reader, Proxy, OutRemovedEntities);
	if (!Reader.IsError() && !Proxy.IsError())
	{
		ReadNameList(Reader, Proxy, OutComponentsReplacingInherited);
	}
	if (!Reader.IsError() && !Proxy.IsError())
	{
		Proxy << bOwnedEntitiesWhole;
	}
	if (Reader.IsError() || Proxy.IsError() || !Reader.AtEnd())
	{
		const TCHAR* Otherwise = Reader.IsError() || Proxy.IsError() ? TEXT("a list is cut short, or its count is more than the bytes hold") : TEXT("bytes are left after the lists");
		SetError(OutError, FString::Printf(TEXT("record name lists are unreadable: %s"), *GetFailureText(Proxy, Otherwise)));
		OutRemovedEntities.Reset();
		OutComponentsReplacingInherited.Reset();
		return false;
	}
	if (bOutOwnedEntitiesWhole != nullptr)
	{
		*bOutOwnedEntitiesWhole = bOwnedEntitiesWhole;
	}
	return true;
}

bool Record::DecodeStructDelta(const UScriptStruct& InStruct, const void* InParent, TConstArrayView<uint8> InBytes, const FRecordTables& InTables, TNotNull<void*> InOutData, FOverriddenPropertySet& OutOverrides, FString* OutError)
{
	FMemoryReaderView Reader(MakeMemoryView(InBytes.GetData(), InBytes.Num()), /*bIsPersistent*/ true);
	Record::FStructDeltaHeader Header;
	Record::SerializeStructDeltaHeader(Reader, Header);
	if (Header.Format != Record::StructDeltaFormat)
	{
		SetError(OutError, FString::Printf(TEXT("%s bytes are in format %d, expected %d"), *InStruct.GetName(), Header.Format, Record::StructDeltaFormat));
		return false;
	}
	if (Reader.IsError())
	{
		SetError(OutError, FString::Printf(TEXT("%s bytes are unreadable (their versions header is cut short)"), *InStruct.GetName()));
		return false;
	}
	// Refused as FLinkerLoad refuses a package this engine cannot read:
	//   - a newer file or licensee version;
	//   - a newer, unknown or invalid custom version.
	// The UE4 file version is not checked: frozen in UE5.
	// @todo_sg_metadata drop this per-block version header and read every block with its package's versions (the package summary, already
	// checked by the package reader): saves 37 bytes per block; needs the save context to give the package's custom versions, and a record
	// field for a custom version only our bytes use (a block may use one the package's exports do not).
	if (Header.FileVersionUE5 > GPackageFileUEVersion.FileVersionUE5)
	{
		SetError(OutError, FString::Printf(TEXT("%s bytes are written by a newer engine (file version %d, this engine %d)"), *InStruct.GetName(), Header.FileVersionUE5, GPackageFileUEVersion.FileVersionUE5));
		return false;
	}
	if (Header.LicenseeVersion > int32(GPackageFileLicenseeUEVersion))
	{
		SetError(OutError, FString::Printf(TEXT("%s bytes are written with a newer licensee version (%d, this engine %d)"), *InStruct.GetName(), Header.LicenseeVersion, int32(GPackageFileLicenseeUEVersion)));
		return false;
	}
	for (const FCustomVersionDifference& Difference : FCurrentCustomVersions::Compare(Header.CustomVersions.GetAllVersions(), *InStruct.GetName()))
	{
		if (Difference.Type == ECustomVersionDifference::Older)
		{
			continue;
		}
		const TOptional<FCustomVersion> Current = FCurrentCustomVersions::Get(Difference.Version->Key);
		const TCHAR* Kind = Difference.Type == ECustomVersionDifference::Newer ? TEXT("newer than this engine's") : Difference.Type == ECustomVersionDifference::Missing ? TEXT("unknown to this engine") : TEXT("invalid");
		SetError(OutError, FString::Printf(TEXT("%s bytes use a custom version %s: %s version %d (this engine %d)"), *InStruct.GetName(), Kind, *Difference.Version->Key.ToString(), Difference.Version->Version, Current.IsSet() ? Current->Version : -1));
		return false;
	}
	Reader.SetUEVer(FPackageFileVersion(Header.FileVersionUE4, static_cast<EUnrealEngineObjectCurrentVersion>(Header.FileVersionUE5)));
	Reader.SetLicenseeUEVer(Header.LicenseeVersion);
	Reader.SetCustomVersions(Header.CustomVersions);

	// True when read and applied as a delta. EncodeStructDelta writes nothing else, so false is a failure, leaving InParent's values without
	// operations: a delta skipped because the struct changed between native and tagged serialization, or misread
	Record::FRecordBytesArchive Proxy(Reader, InTables);
	FStructuredArchiveFromArchive Adapter(Proxy);
	const bool bRead = FOverridableManager::SerializeStruct(Adapter.GetSlot(), &InStruct, InOutData, InParent, OutOverrides);
	if (Reader.IsError() || Proxy.IsError())
	{
		SetError(OutError, FString::Printf(TEXT("%s bytes are unreadable: %s"), *InStruct.GetName(), *GetFailureText(Proxy, TEXT("they are cut short or misread"))));
		return false;
	}
	if (!bRead)
	{
		SetError(OutError, FString::Printf(TEXT("%s bytes are not a delta: the struct changed between native and tagged serialization, or they are misread"), *InStruct.GetName()));
		return false;
	}
	return true;
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA

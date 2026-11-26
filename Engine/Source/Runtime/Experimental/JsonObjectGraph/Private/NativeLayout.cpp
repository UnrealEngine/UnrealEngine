// Copyright Epic Games, Inc. All Rights Reserved.

#include "JsonObjectGraph/NativeLayout.h"

#if UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

#include "Serialization/ArchiveUObject.h"
#include "UObject/Class.h"
#include "UObject/LinkerLoad.h"
#include "UObject/PackageResourceManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectThreadContext.h"

namespace UE
{

namespace Private
{

static TMap<const FLinkerLoad*, FNativeLayoutReader*>& GetReaders()
{
	static TMap<const FLinkerLoad*, FNativeLayoutReader*> Readers;
	return Readers;
}

/** Reads memory the way FLinkerLoad reads its file: a name is an index into the name table and an object is a package index. */
class FNativeLayoutArchive final : public FArchiveUObject
{
public:
	FNativeLayoutArchive(FNativeLayoutReader& InReader, TConstArrayView64<uint8> InBytes)
		: Reader(InReader)
		, Bytes(InBytes)
	{
		const FLinkerLoad& Linker = Reader.Linker;
		SetIsLoading(true);
		SetIsPersistent(true);
		SetUEVer(Linker.UEVer());
		SetLicenseeUEVer(Linker.LicenseeUEVer());
		SetEngineVer(Linker.EngineVer());
		SetCustomVersions(Linker.GetCustomVersions());
		SetFilterEditorOnly(Linker.IsFilterEditorOnly());
		// Nothing in the bytes is longer than the bytes.
		ArMaxSerializeSize = Bytes.Num();
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		if (Num < 0 || Num > Bytes.Num() - Offset)
		{
			SetError();
			return;
		}
		FMemory::Memcpy(Data, Bytes.GetData() + Offset, Num);
		Offset += Num;
	}

	virtual int64 Tell() override { return Offset; }
	virtual int64 TotalSize() override { return Bytes.Num(); }
	virtual void Seek(int64 InPos) override
	{
		if (InPos < 0 || InPos > Bytes.Num())
		{
			SetError();
			return;
		}
		Offset = InPos;
	}
	virtual FString GetArchiveName() const override { return TEXT("FNativeLayoutArchive"); }

	virtual FArchive& operator<<(FName& Name) override
	{
		int32 NameIndex = 0;
		int32 Number = 0;
		*this << NameIndex;
		*this << Number;
		FNameEntryId Entry;
		if (!IsError() && Reader.FindName(NameIndex, Entry))
		{
			Name = FName::CreateFromDisplayId(Entry, Number);
		}
		else
		{
			Name = FName();
			SetError();
		}
		return *this;
	}

	virtual FArchive& operator<<(UObject*& Object) override
	{
		FPackageIndex Index;
		*this << Index;
		Object = IsError() ? nullptr : Reader.FindObject(Index);
		if (!Object && !Index.IsNull())
		{
			SetError();
		}
		return *this;
	}

	virtual FArchive& operator<<(FObjectPtr& Value) override
	{
		UObject* Object = nullptr;
		*this << Object;
		Value = Object;
		return *this;
	}

	// A package writes a soft object path as an index into its list; no layout holds one yet.
	virtual FArchive& operator<<(FSoftObjectPath& Value) override
	{
		SetError();
		return *this;
	}

private:
	FNativeLayoutReader& Reader;
	TConstArrayView64<uint8> Bytes;
	int64 Offset = 0;
};

} // Private

FNativeLayoutReader::FNativeLayoutReader(FLinkerLoad& InLinker, TConstArrayView<FNativeLayoutDeclaration> InLayouts)
	: Linker(InLinker)
	, Layouts(InLayouts)
	, Names(InLinker.NameMap)
	, Imports(BoundImports)
	, Exports(InLinker.ExportMap)
{
	Private::GetReaders().Add(&Linker, this);
}

FNativeLayoutReader::FNativeLayoutReader(FLinkerLoad& InLinker, TConstArrayView<FNativeLayoutDeclaration> InLayouts, const FNativeLayoutTables& Tables)
	: Linker(InLinker)
	, Layouts(InLayouts)
	, Names(Tables.Names)
	, Imports(Tables.Imports)
	, Exports(Tables.Exports)
	, BytesAfterProperties(&Tables.BytesAfterProperties)
{
	Private::GetReaders().Add(&Linker, this);
}

FNativeLayoutReader::~FNativeLayoutReader()
{
	if (Private::GetReaders().FindRef(&Linker) == this)
	{
		Private::GetReaders().Remove(&Linker);
	}
}

FNativeLayoutReader* FNativeLayoutReader::Find(const FLinkerLoad* InLinker)
{
	return Private::GetReaders().FindRef(InLinker);
}

// Whether the outer of an import, or an outer of that, is an export.
static bool IsImportInsideExport(const FLinkerLoad& Linker, int32 ImportIndex)
{
	FPackageIndex Outer = Linker.ImportMap[ImportIndex].OuterIndex;
	// A chain of outers that are imports is no longer than the import map.
	for (int32 Step = 0; Step < Linker.ImportMap.Num() && Outer.IsImport() && Linker.ImportMap.IsValidIndex(Outer.ToImport()); ++Step)
	{
		Outer = Linker.ImportMap[Outer.ToImport()].OuterIndex;
	}
	return Outer.IsExport();
}

TArray<UObject*> FNativeLayoutReader::ResolveImports(FLinkerLoad& Linker)
{
	TArray<UObject*> Imports;
	Imports.Reserve(Linker.ImportMap.Num());
	for (int32 ImportIndex = 0; ImportIndex < Linker.ImportMap.Num(); ++ImportIndex)
	{
		UObject* Object = Linker.ImportMap[ImportIndex].XObject;
		if (!Object)
		{
			Object = StaticFindObject(UObject::StaticClass(), nullptr, *Linker.GetImportPathName(ImportIndex));
		}
		// An import inside an export is not created: it would be an object of the package.
		if (!Object && !IsImportInsideExport(Linker, ImportIndex))
		{
			Object = Linker.ResolveResource(FPackageIndex::FromImport(ImportIndex));
		}
		Imports.Add(Object);
	}
	return Imports;
}

void FNativeLayoutReader::BindImports()
{
	BoundImports = ResolveImports(Linker);
}

bool FNativeLayoutReader::FindName(int32 NameIndex, FNameEntryId& OutName) const
{
	if (!Names.IsValidIndex(NameIndex))
	{
		return false;
	}
	OutName = Names[NameIndex];
	return true;
}

UObject* FNativeLayoutReader::FindObject(FPackageIndex Index) const
{
	if (Index.IsExport())
	{
		return Exports.IsValidIndex(Index.ToExport()) ? Exports[Index.ToExport()].Object : nullptr;
	}
	return Index.IsImport() && Imports.IsValidIndex(Index.ToImport()) ? Imports[Index.ToImport()] : nullptr;
}

void FNativeLayoutReader::LoadExportBytes()
{
	// Not the loader of the linker, which keeps what it reads.
	const FOpenPackageResult File = IPackageResourceManager::Get().OpenReadPackage(Linker.GetPackagePath());
	if (!File.Archive || File.Archive->IsError() || File.Format != EPackageFormat::Binary)
	{
		return;
	}
	int64 Start = File.Archive->TotalSize();
	int64 End = 0;
	for (const FObjectExport& Export : Linker.ExportMap)
	{
		if (Export.SerialSize > 0)
		{
			Start = FMath::Min(Start, Export.SerialOffset);
			End = FMath::Max(End, Export.SerialOffset + Export.SerialSize);
		}
	}
	if (Start < 0 || End > File.Archive->TotalSize() || End <= Start)
	{
		return;
	}
	ExportBytes.SetNumUninitialized(End - Start);
	File.Archive->Seek(Start);
	File.Archive->Serialize(ExportBytes.GetData(), ExportBytes.Num());
	if (File.Archive->IsError())
	{
		ExportBytes.Empty();
		return;
	}
	ExportBytesOffset = Start;
}

bool FNativeLayoutReader::GetExportBytes(const UObject* Object, TConstArrayView64<uint8>& OutBeforeProperties, TConstArrayView64<uint8>& OutAfterProperties)
{
	const int32 ExportIndex = Object->GetLinkerIndex();
	if (Object->GetLinker() != &Linker || !Linker.ExportMap.IsValidIndex(ExportIndex) || Linker.ExportMap[ExportIndex].Object != Object)
	{
		return false;
	}
	if (ExportBytesOffset == INDEX_NONE)
	{
		// Set first: a file that cannot be read is not opened again, and no export is in bytes that are empty.
		ExportBytesOffset = 0;
		LoadExportBytes();
	}
	const FObjectExport& Export = Linker.ExportMap[ExportIndex];
	const int64 TaggedStart = Export.ScriptSerializationStartOffset;
	const int64 TaggedEnd = FMath::Max(TaggedStart, Export.ScriptSerializationEndOffset);
	const int64 Offset = Export.SerialOffset - ExportBytesOffset;
	if (TaggedStart < 0 || TaggedEnd > Export.SerialSize || Offset < 0 || Offset + Export.SerialSize > ExportBytes.Num())
	{
		return false;
	}
	OutBeforeProperties = TConstArrayView64<uint8>(ExportBytes.GetData() + Offset, TaggedStart);
	OutAfterProperties = TConstArrayView64<uint8>(ExportBytes.GetData() + Offset + TaggedEnd, Export.SerialSize - TaggedEnd);
	if (const TArray64<uint8>* Replaced = BytesAfterProperties ? BytesAfterProperties->Find(ExportIndex) : nullptr)
	{
		OutAfterProperties = *Replaced;
	}
	return true;
}

static bool HasProperty(const UObject* Object, FName Property)
{
	// The tagged properties of an object whose class this process does not have are those of its instance data object.
	const UObject* InstanceDataObject = FPropertyBagRepository::Get().FindInstanceDataObject(Object);
	return (InstanceDataObject ? InstanceDataObject : Object)->GetClass()->FindPropertyByName(Property) != nullptr;
}

bool FNativeLayoutReader::ReadExport(TConstArrayView64<uint8> Bytes, UObject* Export, FStructOnScope& OutInstance)
{
	TGuardValue<UObject*> SerializedObjectScope(FUObjectThreadContext::Get().GetSerializeContext()->SerializedObject, Export);
	bool bRead = false;
	for (const FNativeLayoutDeclaration& Declaration : Layouts)
	{
		if (!Declaration.OuterProperty.IsNone() && !HasProperty(Export->GetOuter(), Declaration.OuterProperty))
		{
			continue;
		}
		UScriptStruct::ICppStructOps* Ops = Declaration.Layout->GetCppStructOps();
		if (!Ops || !Ops->HasSerializer())
		{
			continue;
		}
		FStructOnScope Instance(Declaration.Layout);
		Private::FNativeLayoutArchive Ar(*this, Bytes);
		if (!Ops->Serialize(Ar, Instance.GetStructMemory(), const_cast<UScriptStruct*>(Declaration.Layout), nullptr) || Ar.IsError() || Ar.Tell() != Bytes.Num())
		{
			continue;
		}
		if (bRead)
		{
			// Two layouts read the same bytes: neither is known to be the one that wrote them.
			OutInstance.Reset();
			return false;
		}
		OutInstance = MoveTemp(Instance);
		bRead = true;
	}
	return bRead;
}

} // UE

#endif // UE_INTERNAL_UNIVERSAL_PLACEHOLDERS

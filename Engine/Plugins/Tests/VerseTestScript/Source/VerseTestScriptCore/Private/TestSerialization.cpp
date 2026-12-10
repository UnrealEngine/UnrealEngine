// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestSerialization.h"

#include "AutoRTFM.h"
#include "Serialization/Formatters/BinaryArchiveFormatter.h"
#include "Serialization/Formatters/JsonArchiveInputFormatter.h"
#include "Serialization/Formatters/JsonArchiveOutputFormatter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/NonNullSubclassOf.h"
#include "ULangUEUtils.h"
#include "UObject/ObjectVersion.h"
#include "VerseRuntimeType.h"
#include "VerseString.h"
#include "VerseTestScriptCmd.custom_serialization_version.gen.ipp"
#include "VerseTestScriptCore.gen.h"
#include "VerseTestScriptCmd.guid.gen.ipp"
#include "VerseTestScriptCmd.serializable_class.gen.h"
#include "VerseTestScriptCmd.serializable_class.gen.ipp"
#include "VerseTestScriptCmd.serialization_mode.gen.ipp"
#include "VerseTestScriptCmd.serialization_version.gen.ipp"
#include "VerseTestScriptCmd.serialized_data.gen.ipp"
#include "VerseTuple.h"
#include "VerseVM/VVMPtrVariant.h"
#include "uLang/Common/Text/UTF8StringView.h"
#if !WITH_VERSE_BPVM || defined(__INTELLISENSE__)
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMValuePrinting.h"
#endif
#include <cinttypes>

namespace Verse {
struct VCell;
}

namespace {
uint32 CheckedCoerceToU32(int64 I64)
{
    check(I64 >= 0 && I64 <= UINT32_MAX);
    return static_cast<uint32>(I64);
}

int32 CheckedCoerceToI32(int64 I64)
{
    check(I64 >= INT32_MIN && I64 <= INT32_MAX);
    return static_cast<int32>(I64);
}
}

namespace verse {
FGuid guid::ToFGuid() const
{
    return FGuid(CheckedCoerceToU32(A), CheckedCoerceToU32(B), CheckedCoerceToU32(C), CheckedCoerceToU32(D));
}
}

namespace {
struct AUTORTFM_DISABLE_IF(WITH_VERSE_VM) FTestSerializationBatch
{
    // TODO: Objects and cells use overlapping index ranges for simplicity. To test cross-VM
    // deserialization, they should be separated like they are in the real package format.

    TMap<TObjectPtr<UObject>, FPackageIndex> ObjectToIndex;
    TMap<Verse::VCell*, FPackageIndex> CellToIndex;

    TArray<UObject*> ObjectImportMap;
    TArray<Verse::VCell*> CellImportMap;

    TArray<UObject*> ObjectExportMap;
    TArray<Verse::VCell*> CellExportMap;

    FPackageIndex Root;

    FTestSerializationBatch(TArrayView<const FVerseValue> Imports)
    {
        for (const FVerseValue& ImportValue : Imports)
        {
            if (UObject* ImportObject = ImportValue.ExtractUObject())
            {
                ObjectToIndex.Add(ImportObject, FPackageIndex::FromImport(ObjectImportMap.Num()));
                ObjectImportMap.Add(ImportObject);
            }
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
            else if (Verse::VCell* ImportCell = ImportValue.ExtractCell())
            {
                CellToIndex.Add(ImportCell, FPackageIndex::FromImport(CellImportMap.Num()));
                CellImportMap.Add(ImportCell);
            }
#endif
        }
    }

    void Serialize(verse::FExecutionContext ExecContext, FStructuredArchiveRecord Record, UClass* Class)
    {
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
        Verse::FRunningContext Context = ExecContext.GetContext();
#endif

        Record.EnterField(TEXT("Root")) << Root;

        int32 NumObjects = ObjectExportMap.Num();
        Record.EnterField(TEXT("NumObjects")) << NumObjects;
        if (Record.GetUnderlyingArchive().IsLoading())
        {
            for (int32 ExportIndex = 0; ExportIndex < NumObjects; ExportIndex++)
            {
                ObjectExportMap.Add(NewObject<UObject>(GetTransientPackage(), Class));
            }
        }

        int32 NumCells = CellExportMap.Num();
        Record.EnterField(TEXT("NumCells")) << NumCells;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
        if (Record.GetUnderlyingArchive().IsLoading())
        {
            CellExportMap.SetNum(NumCells);
        }
        {
            FStructuredArchiveStream Stream = Record.EnterStream(TEXT("CellLayouts"));
            for (Verse::VCell*& Cell : CellExportMap)
            {
                FStructuredArchiveRecord StreamRecord = Stream.EnterElement().EnterRecord();

                const Verse::VCppClassInfo* CppClassInfo = nullptr;
                FString TypeName;
                if (StreamRecord.GetUnderlyingArchive().IsLoading())
                {
                    StreamRecord.EnterField(TEXT("CellType")) << TypeName;
                    CppClassInfo = Verse::VCppClassInfoRegistry::GetCppClassInfo(TypeName);
                }
                else
                {
                    CppClassInfo = Cell->GetCppClassInfo();
                    TypeName = CppClassInfo->Name;
                    StreamRecord.EnterField(TEXT("CellType")) << TypeName;
                }
                Verse::FStructuredArchiveVisitor Visitor(Context, StreamRecord);
                CppClassInfo->SerializeLayout(Context, Cell, Visitor);
            }
        }
#endif

        {
            FStructuredArchiveStream Stream = Record.EnterStream(TEXT("Objects"));
            for (UObject* Object : ObjectExportMap)
            {
                Object->Serialize(Stream.EnterElement().EnterRecord());
            }
        }

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
        {
            FStructuredArchiveStream Stream = Record.EnterStream(TEXT("Cells"));
            for (Verse::VCell* Cell : CellExportMap)
            {
                Verse::FStructuredArchiveVisitor Visitor(Context, Stream.EnterElement().EnterRecord());
                Cell->Serialize(Context, Visitor);
            }
        }
#endif
    }
};

struct FTestSerializationHarvester : FArchive
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    Verse::FRunningContext Context;
#endif

    FTestSerializationBatch* Batch;

    using FNode = Verse::TPtrVariant<UObject*, Verse::VCell*>;
    struct FStackEntry
    {
        FNode Source;
        FNode Target;
        int32 Preorder;
        int32 Component;
    };
    TArray<FStackEntry> Stack;
    TMap<FNode, int32> Roots;
    TArray<FNode> Components;
    FNode Source = static_cast<UObject*>(nullptr);

    FTestSerializationHarvester(verse::FExecutionContext ExecContext, FTestSerializationBatch& InBatch)
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
        : Context(ExecContext.GetContext())
#endif
    {
        Batch = &InBatch;
        SetIsSaving(true);
    }

    // Export objects and cells in postorder so non-cyclic values can inspect their children when loaded.
    // Report cycles with an iterative implementation of Tarjan's SCC algorithm.
    //
    // TODO: This can detect cycles that mix UObjects and VCells, but the two are still serialized separately.
    //       To test those cycles, the batch format must allow for deserialization to alternate between the two.
    AUTORTFM_DISABLE_IF(WITH_VERSE_VM) void Harvest(UObject* Root)
    {
        int32 Index = 0;
        Stack.Emplace(Source, Root, 0, 0);
        while (Stack.Num() > 0)
        {
            FStackEntry& Entry = Stack.Top();
            int32& TargetRoot = Roots.FindOrAdd(Entry.Target, 0);

            // 1) When pushed for the first time, assign preorder number and push children.
            if (Entry.Preorder == 0 && TargetRoot == 0)
            {
                Entry.Preorder = TargetRoot = ++Index;
                Entry.Component = Components.Num();

                TGuardValue<FNode> GuardSource(Source, Entry.Target);
                if (Entry.Target.Is<UObject*>())
                {
                    Entry.Target.As<UObject*>()->Serialize(*this);
                }
                else if (Entry.Target.Is<Verse::VCell*>())
                {
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
                    FStructuredArchiveFromArchive StructuredArchive(*this);
                    Verse::FStructuredArchiveVisitor Visitor(Context, StructuredArchive.GetSlot().EnterRecord());
                    Verse::VCell* Target = Entry.Target.As<Verse::VCell*>();
                    Target->GetCppClassInfo()->SerializeLayout(Context, Target, Visitor);
                    Target->Serialize(Context, Visitor);
#endif
                }

                continue;
            }

            // 2) After popping children pushed in (1), add to the current component.
            if (Entry.Preorder > 0)
            {
                Components.Push(Entry.Target);
                if (TargetRoot == Entry.Preorder)
                {
                    TArrayView<FNode> Component = MakeArrayView(Components).RightChop(Entry.Component);
                    for (FNode Node : Component)
                    {
                        // Further incoming edges to this component are forward/cross edges, not back edges.
                        Roots[Node] = INT32_MAX;
                    }
                    ReportComponent(Component);
                    Components.SetNumUninitialized(Entry.Component, EAllowShrinking::No);
                }
            }

            // 3) Remember the lowest preorder number reachable by back edges.
            if (Entry.Source != static_cast<UObject*>(nullptr))
            {
                int32& SourceRoot = Roots[Entry.Source];
                if (TargetRoot < SourceRoot)
                {
                    SourceRoot = TargetRoot;
                }
            }

            Stack.Pop(EAllowShrinking::No);
        }

        Batch->Root = Batch->ObjectToIndex[Root];
    }

    FArchive& operator<<(UObject*& Target) override
    {
        if (!Target)
        {
            return *this;
        }
        if (FPackageIndex* PackageIndex = Batch->ObjectToIndex.Find(Target))
        {
            if (PackageIndex->IsImport())
            {
                return *this;
            }
        }

        Stack.Emplace(Source, Target, 0, 0);
        return *this;
    }

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    FArchive& operator<<(Verse::VCell*& Target) override
    {
        if (!Target)
        {
            return *this;
        }
        if (FPackageIndex* PackageIndex = Batch->CellToIndex.Find(Target))
        {
            if (PackageIndex->IsImport())
            {
                return *this;
            }
        }
        if (Target->IsA<Verse::VClass>() || Target->IsA<Verse::VUniqueString>())
        {
            Batch->CellToIndex.Add(Target, FPackageIndex::FromImport(Batch->CellImportMap.Num()));
            Batch->CellImportMap.Add(Target);
            return *this;
        }

        Stack.Emplace(Source, Target, 0, 0);
        return *this;
    }
#endif

    void ReportComponent(TArrayView<FNode> Component)
    {
        for (FNode Node : Component)
        {
            if (Node.Is<UObject*>())
            {
                UObject* Object = Node.As<UObject*>();
                Batch->ObjectToIndex.Add(Object, FPackageIndex::FromExport(Batch->ObjectExportMap.Num()));
                Batch->ObjectExportMap.Emplace(Object);
            }
            else if (Node.Is<Verse::VCell*>())
            {
                Verse::VCell* Cell = Node.As<Verse::VCell*>();
                Batch->CellToIndex.Add(Cell, FPackageIndex::FromExport(Batch->CellExportMap.Num()));
                Batch->CellExportMap.Emplace(Cell);
            }
        }
    }
};

struct FTestSerializationArchive : FArchiveProxy
{
    FTestSerializationBatch* Batch;

    FTestSerializationArchive(FArchive& Ar,
                              FTestSerializationBatch& InBatch,
                              Eserialization_mode Mode,
                              const verse::serialization_version& Version,
                              bool bEnableDeltaSerialization)
        : FArchiveProxy(Ar), Batch(&InBatch)
    {
        SetIsTextFormat(Mode == Eserialization_mode::Text);
        SetUseUnversionedPropertySerialization(Mode == Eserialization_mode::UnversionedBinary);

        SetUEVer(FPackageFileVersion(VER_UE4_AUTOMATIC_VERSION,
                                     static_cast<EUnrealEngineObjectUE5Version>(Version.UEVersion)));
        for (const verse::custom_serialization_version& CustomVersion : Version.CustomSerializationVersions)
        {
            SetCustomVersion(CustomVersion.GUID.ToFGuid(),
                             CheckedCoerceToI32(CustomVersion.Version),
                             FName(CustomVersion.FriendlyName));
        }
        SetShouldSkipUpdateCustomVersion(true);

        ArNoDelta = !bEnableDeltaSerialization;
    }

    verse::serialization_version GetVersion() const
    {
        verse::serialization_version Result;
        Result.UEVersion = UEVer().ToValue();
        Result.CustomSerializationVersions.Reset();
        for (const FCustomVersion& CustomVersion : GetCustomVersions().GetAllVersions())
        {
            auto FriendlyName = WriteToUtf8String<FName::StringBufferSize>(CustomVersion.GetFriendlyName());
            Result.CustomSerializationVersions.Add(
                verse::custom_serialization_version{verse::guid::FromFGuid(CustomVersion.Key),
                                                    verse::string(FriendlyName.ToView()),
                                                    CustomVersion.Version});
        }
        return Result;
    }

    virtual FArchive& operator<<(FName& Value) override
    {
        check(!IsTextFormat());

        // Serialize names as strings.
        FString String;
        if (IsLoading())
        {
            *this << String;
            Value = FName(String);
        }
        else
        {
            String = Value.ToString();
            *this << String;
        }
        return *this;
    }

    virtual FArchive& operator<<(UObject*& Value) override
    {
        check(!IsTextFormat());

        FPackageIndex PackageIndex;
        if (IsLoading())
        {
            *this << PackageIndex;
            if (PackageIndex.IsNull())
            {
                Value = nullptr;
            }
            else if (PackageIndex.IsImport())
            {
                Value = Batch->ObjectImportMap[PackageIndex.ToImport()];
            }
            else
            {
                Value = Batch->ObjectExportMap[PackageIndex.ToExport()];
            }
        }
        else
        {
            PackageIndex = Batch->ObjectToIndex[Value];
            *this << PackageIndex;
        }
        return *this;
    }

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    virtual FArchive& operator<<(Verse::VCell*& Value) override
    {
        check(!IsTextFormat());

        FPackageIndex PackageIndex;
        if (IsLoading())
        {
            *this << PackageIndex;
            if (PackageIndex.IsNull())
            {
                Value = nullptr;
            }
            else if (PackageIndex.IsImport())
            {
                Value = Batch->CellImportMap[PackageIndex.ToImport()];
            }
            else
            {
                Value = Batch->CellExportMap[PackageIndex.ToExport()];
            }
        }
        else
        {
            PackageIndex = Batch->CellToIndex[Value];
            *this << PackageIndex;
        }
        return *this;
    }
#endif

    virtual FArchive& operator<<(FObjectPtr& Value) override
    {
        return FArchiveUObject::SerializeObjectPtr(*this, Value);
    }
    virtual FArchive& operator<<(FLazyObjectPtr& Value) override
    {
        return FArchiveUObject::SerializeLazyObjectPtr(*this, Value);
    }
    virtual FArchive& operator<<(FSoftObjectPtr& Value) override
    {
        return FArchiveUObject::SerializeSoftObjectPtr(*this, Value);
    }
    virtual FArchive& operator<<(FSoftObjectPath& Value) override
    {
        return FArchiveUObject::SerializeSoftObjectPath(*this, Value);
    }
    virtual FArchive& operator<<(FWeakObjectPtr& Value) override
    {
        return FArchiveUObject::SerializeWeakObjectPtr(*this, Value);
    }
};

verse::serialization_version MakeDefaultSerializationVersion()
{
    verse::serialization_version Result;
    Result.UEVersion = static_cast<int64>(EUnrealEngineObjectUE5Version::AUTOMATIC_VERSION);
    return Result;
}
}

void verse::VerseTestScriptCmd::MakeDefaultSerializationVersion(verse::serialization_version& Version)
{
    Version = ::MakeDefaultSerializationVersion();
}

void verse::VerseTestScriptCmd::Serialize(TNonNullPtr<verse::serializable_class> Instance,
                                          TOptional<TArray<FVerseValue>> const& MaybeImports,
                                          TOptional<verse::serialization_version> const& MaybeVersion,
                                          TOptional<Eserialization_mode> const& MaybeMode,
                                          TOptional<bool> const& MaybeEnableDeltaSerialization,
                                          verse::serialized_data& Result)
{
#if WITH_VERSE_VM
    AutoRTFM::UnreachableIfClosed(".native.verse definition is annotated with @autortfm_always_open");
#endif

    verse::FExecutionContext ExecContext = verse::FExecutionContext::GetActiveContext();

    TArray<FVerseValue> Imports = MaybeImports.IsSet() ? *MaybeImports : TArray<FVerseValue>{};
    verse::serialization_version Version = MaybeVersion.IsSet() ? *MaybeVersion : ::MakeDefaultSerializationVersion();
    Eserialization_mode Mode = MaybeMode.IsSet() ? *MaybeMode : Eserialization_mode::VersionedBinary;
    const bool bEnableDeltaSerialization =
        MaybeEnableDeltaSerialization.IsSet() ? *MaybeEnableDeltaSerialization : false;

    FTestSerializationBatch Batch(Imports);

    FTestSerializationHarvester Harvester(ExecContext, Batch);
    Harvester.Harvest(Instance.Get());

    TArray<uint8> SerializedBytes;
    FMemoryWriter WriterAr(SerializedBytes, true);
    FTestSerializationArchive TestSerializationArchive(WriterAr, Batch, Mode, Version, bEnableDeltaSerialization);

#if WITH_TEXT_ARCHIVE_SUPPORT
    if (Mode == Eserialization_mode::Text)
    {
        FJsonArchiveOutputFormatter JsonArchiveFormatter(TestSerializationArchive);
        FStructuredArchive StructuredArchive(JsonArchiveFormatter);
        JsonArchiveFormatter.SetObjectIndicesMap(&Batch.ObjectToIndex);
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
        JsonArchiveFormatter.SetCellIndicesMap(&Batch.CellToIndex);
#endif

        Batch.Serialize(ExecContext, StructuredArchive.Open().EnterRecord(), Instance->GetClass());
    }
    else
#else
    checkf(Mode != Eserialization_mode::Text, TEXT("Text serialization mode needs WITH_TEXT_ARCHIVE_SUPPORT"));
#endif
    {
        FBinaryArchiveFormatter BinaryArchiveFormatter(TestSerializationArchive);
        FStructuredArchive StructuredArchive(BinaryArchiveFormatter);

        Batch.Serialize(ExecContext, StructuredArchive.Open().EnterRecord(), Instance->GetClass());
    }

    Result.Mode = Mode;
    Result.Version = TestSerializationArchive.GetVersion();
    for (UObject* ImportObject : Batch.ObjectImportMap)
    {
        Result.Imports.Emplace(TNonNullPtr<UObject>(ImportObject));
    }
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    for (Verse::VCell* ImportCell : Batch.CellImportMap)
    {
        Result.Imports.Emplace(Verse::VValue(*ImportCell));
    }
#endif
    Result.Data = verse::string(
        FUtf8StringView(reinterpret_cast<verse::char8*>(SerializedBytes.GetData()), SerializedBytes.Num()));
}

TNonNullPtr<verse::serializable_class>
verse::VerseTestScriptCmd::Deserialize(verse::serialized_data const& SerializedData,
                                       verse::subtype<verse::serializable_class> deserialize_as_class)
{
#if WITH_VERSE_VM
    AutoRTFM::UnreachableIfClosed(".native.verse definition is annotated with @autortfm_always_open");
#endif

    verse::FExecutionContext ExecContext = verse::FExecutionContext::GetActiveContext();

    FTestSerializationBatch Batch(SerializedData.Imports);

    TArray<uint8> SerializedBytes(reinterpret_cast<const uint8*>(GetData(SerializedData.Data)),
                                  GetNum(SerializedData.Data));
    FMemoryReader ReaderAr(SerializedBytes, true);
    FTestSerializationArchive TestSerializationArchiveProxy(
        ReaderAr, Batch, SerializedData.Mode, SerializedData.Version, SerializedData.EnableDeltaSerialization);

#if WITH_TEXT_ARCHIVE_SUPPORT
    if (SerializedData.Mode == Eserialization_mode::Text)
    {
        FJsonArchiveInputFormatter JsonArchiveFormatter(TestSerializationArchiveProxy,
                                                        [&Batch](FPackageIndex Index) -> UObject* {
                                                            if (Index.IsNull())
                                                            {
                                                                return nullptr;
                                                            }
                                                            else if (Index.IsImport())
                                                            {
                                                                return Batch.ObjectImportMap[Index.ToImport()];
                                                            }
                                                            else
                                                            {
                                                                return Batch.ObjectExportMap[Index.ToExport()];
                                                            }
                                                        });
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
        JsonArchiveFormatter.SetResolveCell([&Batch](FPackageIndex Index) -> Verse::VCell* {
            if (Index.IsNull())
            {
                return nullptr;
            }
            else if (Index.IsImport())
            {
                return Batch.CellImportMap[Index.ToImport()];
            }
            else
            {
                return Batch.CellExportMap[Index.ToExport()];
            }
        });
#endif
        FStructuredArchive StructuredArchive(JsonArchiveFormatter);

        Batch.Serialize(ExecContext, StructuredArchive.Open().EnterRecord(), deserialize_as_class.AsUEClassChecked());
    }
    else
#else
    checkf(SerializedData.Mode != Eserialization_mode::Text, TEXT("Text serialization mode needs WITH_TEXT_ARCHIVE_SUPPORT"));
#endif
    {
        FBinaryArchiveFormatter BinaryArchiveFormatter(TestSerializationArchiveProxy);
        FStructuredArchive StructuredArchive(BinaryArchiveFormatter);

        Batch.Serialize(ExecContext, StructuredArchive.Open().EnterRecord(), deserialize_as_class.AsUEClassChecked());
    }

    return CastChecked<verse::serializable_class>(Batch.ObjectExportMap[Batch.Root.ToExport()]);
}

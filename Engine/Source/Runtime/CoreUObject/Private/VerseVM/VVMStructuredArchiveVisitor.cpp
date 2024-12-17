// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "Serialization/StructuredArchiveFormatter.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMOverloaded.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMPlaceholder.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMValue.h"

namespace Verse
{

namespace
{
const static TCHAR* TypeElementName = TEXT("_type");
const static TCHAR* CellTypeElementName = TEXT("_cellType");
const static TCHAR* CellIdName = TEXT("_cellid");
const static TCHAR* LayoutsName = TEXT("_layouts");
const static TCHAR* CellsName = TEXT("_cells");
const static TCHAR* BatchSizeName = TEXT("_batchSize");
} // namespace

void FStructuredArchiveVisitor::Serialize(FStructuredArchiveSlot InSlot, TWriteBarrier<VValue>& InOutValue)
{
	FRunningContext Context = FRunningContextPromise{};

	VValue Value = InOutValue.Get();
	FStructuredArchiveVisitor::Serialize(Context, InSlot, Value);
	if (InSlot.GetUnderlyingArchive().IsLoading())
	{
		InOutValue.Set(Context, Value);
	}
}

void FStructuredArchiveVisitor::Serialize(FAllocationContext Context, FStructuredArchiveSlot InSlot, VValue& InOutValue)
{
	FStructuredArchiveVisitor Visitor(Context, InSlot);
	FStructuredArchiveRecord Record = Visitor.Slot(TEXT("")).EnterRecord();

	if (Visitor.IsLoading())
	{
		EEncodedType EncodedType = Visitor.ReadElementType(Record);
		InOutValue = Visitor.ReadValueBody(Record, EncodedType, true);
	}
	else
	{
		Visitor.WriteValueBody(Record, InOutValue, true);
	}
}

void FStructuredArchiveVisitor::Serialize(FAllocationContext Context, FStructuredArchiveSlot InSlot, VCell*& InOutCell)
{
	FStructuredArchiveVisitor Visitor(Context, InSlot);
	FStructuredArchiveRecord Record = Visitor.Slot(TEXT("")).EnterRecord();

	if (Visitor.IsLoading())
	{
		EEncodedType EncodedType = Visitor.ReadElementType(Record);
		InOutCell = Visitor.ReadCellBody(Record, EncodedType, true);
	}
	else
	{
		Visitor.WriteCellBody(Record, InOutCell, true);
	}
}

void FStructuredArchiveVisitor::Visit(VCell*& Value, const TCHAR* ElementName)
{
	FStructuredArchiveRecord Record = Slot(ElementName).EnterRecord();

	if (IsLoading())
	{
		EEncodedType EncodedType = ReadElementType(Record);
		Value = ReadCellBody(Record, EncodedType);
	}
	else
	{
		WriteCellBody(Record, Value);
	}
}

void FStructuredArchiveVisitor::Visit(UObject*& Value, const TCHAR* ElementName)
{
}

void FStructuredArchiveVisitor::Visit(VValue& Value, const TCHAR* ElementName)
{
	FStructuredArchiveRecord Record = Slot(ElementName).EnterRecord();

	if (IsLoading())
	{
		EEncodedType EncodedType = ReadElementType(Record);
		Value = ReadValueBody(Record, EncodedType);
	}
	else
	{
		WriteValueBody(Record, Value);
	}
}

void FStructuredArchiveVisitor::Visit(VInt& Value, const TCHAR* ElementName)
{
	Visit(static_cast<VValue&>(Value), ElementName);
}

void FStructuredArchiveVisitor::Visit(uint8& Value, const TCHAR* ElementName)
{
	Slot(ElementName) << Value;
}

void FStructuredArchiveVisitor::Visit(int32& Value, const TCHAR* ElementName)
{
	Slot(ElementName) << Value;
}

void FStructuredArchiveVisitor::Visit(uint32& Value, const TCHAR* ElementName)
{
	Slot(ElementName) << Value;
}

void FStructuredArchiveVisitor::Visit(FUtf8String& Value, const TCHAR* ElementName)
{
	Slot(ElementName) << Value;
}

void FStructuredArchiveVisitor::VisitBulkData(void* Data, uint64 DataSize, const TCHAR* ElementName)
{
	Slot(ElementName).Serialize(Data, DataSize);
}

const TArray<FName, TFixedAllocator<uint32(FStructuredArchiveVisitor::EEncodedType::Count)>>& FStructuredArchiveVisitor::EncodedTypeNames()
{
	static TArray<FName, TFixedAllocator<uint32(EEncodedType::Count)>> Names{
		FName("VNone"),
		FName("VNull"),
		FName("VTrue"),
		FName("VFalse"),
		FName("VInt"),
		FName("VFloat"),
		FName("VChar"),
		FName("VChar32"),
		FName("Batch"),
		FName("Cell"),
	};
	return Names;
}

void FStructuredArchiveVisitor::WriteElementType(FStructuredArchiveRecord Record, EEncodedType EncodedType)
{
	if (Archive.IsTextFormat())
	{
		FName TypeName = EncodedTypeNames()[uint32(EncodedType)];
		Record.EnterField(TypeElementName) << TypeName;
	}
	else
	{
		uint8 ScratchType = static_cast<uint8>(EncodedType);
		Record.EnterField(TypeElementName) << ScratchType;
	}
}

FStructuredArchiveVisitor::EEncodedType FStructuredArchiveVisitor::ReadElementType(FStructuredArchiveRecord Record)
{
	EEncodedType EncodedType = EEncodedType::None;
	if (Archive.IsTextFormat())
	{
		FName TypeName;
		Record.EnterField(TypeElementName) << TypeName;

		EncodedType = EEncodedType(EncodedTypeNames().Find(TypeName));
	}
	else
	{
		uint8 ScratchType;
		Record.EnterField(TypeElementName) << ScratchType;

		EncodedType = EEncodedType(ScratchType);
	}
	return EncodedType;
}

struct FVCellSerializeContext
{
	// Used while saving.
	TMap<VCell*, FPackageIndex> CellToPackageIndex;

	// Used while saving or loading.
	TArray<VCell*> ExportMap;

	void BuildBatch(VCell* Root);
};

void FStructuredArchiveVisitor::WriteCellBody(FStructuredArchiveRecord Record, VCell* InCell, bool bAllowBatch)
{
	if (InCell == nullptr)
	{
		WriteElementType(Record, EEncodedType::Null);
	}
	else if (VValue Logic(*InCell); Logic.IsLogic())
	{
		WriteElementType(Record, Logic.AsBool() ? EEncodedType::True : EEncodedType::False);
	}
	else if (bAllowBatch)
	{
		WriteElementType(Record, EEncodedType::Batch);
		WriteBatch(Record, InCell);
	}
	else
	{
		WriteElementType(Record, EEncodedType::Cell);
		Record.EnterField(CellIdName) << SerializeContext->CellToPackageIndex.FindChecked(InCell);
	}
}

void FStructuredArchiveVisitor::WriteBatch(FStructuredArchiveRecord Record, VCell* InCell)
{
	FVCellSerializeContext BatchContext;
	BatchContext.BuildBatch(InCell);

	FPackageIndex RootCell = BatchContext.CellToPackageIndex.FindChecked(InCell);
	Record.EnterField(CellIdName) << RootCell;

	int32 BatchSize = BatchContext.ExportMap.Num();
	Record.EnterField(BatchSizeName) << BatchSize;

	{
		FStructuredArchiveStream Stream = Record.EnterStream(LayoutsName);
		for (int32 Export = 0; Export < BatchSize; ++Export)
		{
			VCell* Cell = BatchContext.ExportMap[Export];
			const VCppClassInfo* CppClassInfo = Cell->GetCppClassInfo();

			FStructuredArchiveRecord StreamRecord = Stream.EnterElement().EnterRecord();

			FName TypeName(CppClassInfo->Name);
			StreamRecord.EnterField(CellTypeElementName) << TypeName;

			WithSlot(StreamRecord, [this, &Cell, CppClassInfo] {
				CppClassInfo->SerializeLayout(Context, Cell, *this);
			});
		}
	}

	{
		TGuardValue<FVCellSerializeContext*> GuardSerializeContext(SerializeContext, &BatchContext);

		FStructuredArchiveStream Stream = Record.EnterStream(CellsName);
		for (int32 Export = 0; Export < BatchSize; ++Export)
		{
			VCell* Cell = BatchContext.ExportMap[Export];

			FStructuredArchiveRecord StreamRecord = Stream.EnterElement().EnterRecord();

			WithSlot(StreamRecord, [this, Cell] {
				Cell->Serialize(Context, *this);
			});
		}
	}
}

VCell* FStructuredArchiveVisitor::ReadCellBody(FStructuredArchiveRecord Record, EEncodedType EncodedType, bool bAllowBatch)
{
	switch (EncodedType)
	{
		case EEncodedType::Null:
			return nullptr;

		case EEncodedType::False:
			return GlobalFalsePtr.Get();

		case EEncodedType::True:
			return GlobalTruePtr.Get();

		case EEncodedType::Cell:
		{
			FPackageIndex PackageIndex;
			Record.EnterField(CellIdName) << PackageIndex;

			return SerializeContext->ExportMap[PackageIndex.ToExport()];
		}

		case EEncodedType::Batch:
			if (bAllowBatch)
			{
				return ReadBatch(Record);
			}
			[[fallthrough]];

		case EEncodedType::None:
		case EEncodedType::Int:
		case EEncodedType::Float:
		case EEncodedType::Char:
		case EEncodedType::Char32:
		default:
			V_DIE("Unexpected encoded type");
	}
}

VCell* FStructuredArchiveVisitor::ReadBatch(FStructuredArchiveRecord Record)
{
	FVCellSerializeContext BatchContext;

	FPackageIndex RootCell;
	Record.EnterField(CellIdName) << RootCell;

	int32 BatchSize;
	Record.EnterField(BatchSizeName) << BatchSize;

	BatchContext.ExportMap.SetNum(BatchSize);

	{
		FStructuredArchiveStream Stream = Record.EnterStream(LayoutsName);
		for (int32 Export = 0; Export < BatchSize; ++Export)
		{
			FStructuredArchiveRecord StreamRecord = Stream.EnterElement().EnterRecord();

			FName TypeName;
			StreamRecord.EnterField(CellTypeElementName) << TypeName;

			VCell*& Cell = BatchContext.ExportMap[Export];
			VCppClassInfo* CppClassInfo = VCppClassInfoRegistry::GetCppClassInfo(*TypeName.ToString());
			V_DIE_UNLESS_MSG(CppClassInfo != nullptr, "Unable to find class information %s", *TypeName.ToString());

			WithSlot(StreamRecord, [this, CppClassInfo, &Cell] {
				CppClassInfo->SerializeLayout(Context, Cell, *this);
			});
		}
	}

	{
		TGuardValue<FVCellSerializeContext*> GuardSerializeContext(SerializeContext, &BatchContext);

		FStructuredArchiveStream Stream = Record.EnterStream(CellsName);
		for (int Export = 0; Export < BatchSize; ++Export)
		{
			FStructuredArchiveRecord StreamRecord = Stream.EnterElement().EnterRecord();

			VCell* Cell = BatchContext.ExportMap[Export];
			WithSlot(StreamRecord, [this, &Cell] {
				Cell->Serialize(Context, *this);
			});
		}
	}

	// Return the referenced cell
	return BatchContext.ExportMap[RootCell.ToExport()];
}

void FStructuredArchiveVisitor::WriteValueBody(FStructuredArchiveRecord Record, VValue InValue, bool bAllowBatch)
{
	InValue = InValue.Follow();
	V_DIE_IF_MSG(InValue.IsPlaceholder(), "Unfollowable placeholder: 0x%" PRIxPTR, InValue.GetEncodedBits());

	// NOTE: This IsCell should handle Logic values.
	if (InValue.IsCell())
	{
		WriteCellBody(Record, &InValue.AsCell(), bAllowBatch);
	}
	else if (InValue.IsInt())
	{
		VInt Int = InValue.AsInt();
		if (Int.IsInt64())
		{
			WriteElementType(Record, EEncodedType::Int);
			int64 Int64 = Int.AsInt64();
			Record.EnterField(TEXT("Value")) << Int64;
		}
		else
		{
			V_DIE("Arbitrary-precision integers are handled above in IsCell.");
		}
	}
	else if (InValue.IsFloat())
	{
		WriteElementType(Record, EEncodedType::Float);
		double DoubleValue = InValue.AsFloat().AsDouble();
		Record.EnterField(TEXT("Value")) << DoubleValue;
	}
	else if (InValue.IsChar())
	{
		WriteElementType(Record, EEncodedType::Char);
		uint8 Char = InValue.AsChar();
		Record.EnterField(TEXT("Value")) << Char;
	}
	else if (InValue.IsChar32())
	{
		WriteElementType(Record, EEncodedType::Char32);
		uint32 Char32 = InValue.AsChar32();
		Record.EnterField(TEXT("Value")) << Char32;
	}
	else if (InValue.IsUninitialized())
	{
		WriteElementType(Record, EEncodedType::None);
	}
	else
	{
		V_DIE("Unhandled Verse value encoding: 0x%" PRIxPTR, InValue.GetEncodedBits());
	}
}

VValue FStructuredArchiveVisitor::ReadValueBody(FStructuredArchiveRecord Record, EEncodedType EncodedType, bool bAllowBatch)
{
	switch (EncodedType)
	{
		case EEncodedType::None:
			return VValue();

		case EEncodedType::Int:
		{
			int64 Int64;
			Record.EnterField(TEXT("Value")) << Int64;
			return VValue(VInt(Context, Int64));
		}

		case EEncodedType::Float:
		{
			double DoubleValue;
			Record.EnterField(TEXT("Value")) << DoubleValue;
			return VValue(VFloat(DoubleValue));
		}

		case EEncodedType::Char:
		{
			uint8 Char;
			Record.EnterField(TEXT("Value")) << Char;
			return VValue::Char(Char);
		}

		case EEncodedType::Char32:
		{
			uint32 Char32;
			Record.EnterField(TEXT("Value")) << Char32;
			return VValue::Char32(Char32);
		}

		case EEncodedType::False:
		case EEncodedType::True:
		case EEncodedType::Cell:
		case EEncodedType::Batch:
			return VValue(*ReadCellBody(Record, EncodedType, bAllowBatch));

		case EEncodedType::Null:
		default:
			V_DIE("Unexpected encoded type %u", static_cast<uint8>(EncodedType));
	}
}

FStructuredArchiveSlot FStructuredArchiveVisitor::Slot(const TCHAR* ElementName)
{
	return ::Visit(
		FOverloaded{
			[this](FStructuredArchiveSlot& Slot) {
				return Slot;
			},
			[this, ElementName](FStructuredArchiveRecord& Slot) {
				return Slot.EnterField(ElementName);
			},
			[this](FStructuredArchiveStream& Slot) {
				return Slot.EnterElement();
			}},
		CurrentSlot);
}

struct FVCellSerializeContextBatchBuilder : FAbstractVisitor
{
	struct FStackEntry
	{
		VCell* Source;
		VCell* Target;
		int32 Preorder;
		int32 ComponentStart;
	};
	TArray<FStackEntry> Stack;

	TMap<VCell*, int32> Roots;
	TArray<VCell*> ComponentStack;

	// Export cells in postorder so non-cyclic values can inspect their children when loaded.
	// Report cycle errors with an iterative implementation of Tarjan's SCC algorithm.
	// TODO: Handle these cycles using placeholders.
	void BuildBatch(FVCellSerializeContext& SerializeContext, VCell* RootCell)
	{
		int32 Index = 0;
		Stack.Emplace(nullptr, RootCell, 0, 0);
		while (Stack.Num() > 0)
		{
			FStackEntry& Entry = Stack.Top();
			int32& TargetRoot = Roots.FindOrAdd(Entry.Target, 0);

			// 1) When pushed for the first time, assign preorder number and push children.
			if (Entry.Preorder == 0 && TargetRoot == 0)
			{
				Entry.Preorder = TargetRoot = ++Index;
				Entry.ComponentStart = ComponentStack.Num();
				Entry.Target->VisitReferences(*this);
				continue;
			}

			// 2) After popping children pushed in (1), add to the current component.
			if (Entry.Preorder > 0)
			{
				ComponentStack.Push(Entry.Target);
				if (Roots[Entry.Target] == Entry.Preorder)
				{
					TArrayView<VCell*> Component = MakeArrayView(ComponentStack).RightChop(Entry.ComponentStart);
					for (VCell* Cell : Component)
					{
						// Further incoming edges to this component are forward/cross edges, not back edges.
						Roots[Cell] = INT32_MAX;
					}

					ReportComponent(SerializeContext, Component);

					ComponentStack.SetNum(Entry.ComponentStart, EAllowShrinking::No);
				}
			}

			// 3) Remember the lowest preorder number reachable by back edges.
			if (Entry.Source != nullptr)
			{
				int32& SourceRoot = Roots[Entry.Source];
				if (TargetRoot < SourceRoot)
				{
					SourceRoot = TargetRoot;
				}
			}

			Stack.Pop(EAllowShrinking::No);
		}
	}

	void VisitNonNull(VCell* Target, const TCHAR* ElementName) override
	{
		if (Target->IsA<Verse::VEmergentType>() || Target->IsA<Verse::VPackage>() || Target == GlobalFalsePtr.Get() || Target == GlobalTruePtr.Get())
		{
			return;
		}

		VCell* Source = GetContext()->GetReferrer().AsVerseCell();
		Stack.Emplace(Source, Target, 0, 0);
	}

	void ReportComponent(FVCellSerializeContext& SerializeContext, TArrayView<VCell*> Component)
	{
		for (VCell* Cell : Component)
		{
			if (Component.Num() > 1)
			{
				V_DIE_UNLESS(Cell->GetEmergentType()->CppClassInfo->SerializeCycles);
			}

			FPackageIndex PackageIndex = FPackageIndex::FromExport(SerializeContext.ExportMap.Num());
			SerializeContext.CellToPackageIndex.Add(Cell, PackageIndex);
			SerializeContext.ExportMap.Emplace(Cell);
		}
	}
};

void FVCellSerializeContext::BuildBatch(VCell* Root)
{
	FVCellSerializeContextBatchBuilder Builder;
	Builder.BuildBatch(*this, Root);
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

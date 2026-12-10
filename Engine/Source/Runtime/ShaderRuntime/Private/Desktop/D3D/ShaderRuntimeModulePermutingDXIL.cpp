// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderRuntimeModulePermutingDXIL.h"
#include "GPUReshape/LLVM/LLVMBlock.h"
#include "GPUReshape/LLVM/LLVMHeader.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"
#include "D3D/Materialization/LLVMTableHandler.h"
#include "D3D/Materialization/LLVMUtils.h"

inline constexpr uint32 GPermuteMetadataKindRecord = 6;
inline constexpr uint32 GPermuteMetadataStringRecord = 1;
inline constexpr uint32 GPermuteMetadataNameRecord = 4;
inline constexpr uint32 GPermuteMetadataNamedNodeRecord = 10;
inline constexpr uint32 GPermuteSymtabEntryRecord = 1;
inline constexpr uint32 GPermuteSymtabBasicBlockRecord = 2;
inline constexpr uint32 GPermuteGlobalVarSimpleOperands = 6;
inline constexpr uint32 GPermuteFunctionPrologueOperand = 10;
inline constexpr uint32 GPermuteFunctionPrefixOperand = 13;
inline constexpr uint32 GPermuteFunctionPersonalityOperand = 14;

static FORCEINLINE bool IsValueOperand(EPermuteOperand Kind)
{
	return Kind == EPermuteOperand::Value || Kind == EPermuteOperand::ValueNoType || Kind == EPermuteOperand::SignedValue || Kind == EPermuteOperand::AbsoluteValue;
}

struct FPermuteType
{
	/** Operands in the record, type references in current ids */
	TArrayView<uint64_t> Ops;

	/** Struct name characters in the name record */
	TArrayView<uint64_t> Name;

	/** Type record id */
	uint32 Id = 0;

	/** Record index in the type block, none until written when synthesized */
	int32 Record = INDEX_NONE;

	/** Record index of the struct name, none when unnamed */
	int32 NameRecord = INDEX_NONE;
};

struct FPermuteConstant
{
	/** Operands in the record, value and type references in current ids */
	TArrayView<uint64_t> Ops;

	/** Type in current ids */
	uint32 Type = 0;

	/** Constant record id */
	uint32 Id = 0;

	/** Record index in the module constant block */
	int32 Record = INDEX_NONE;

	/** Operands that are values, by index */
	uint64 ValueMask = 0;

	/** Operands that are types, by index */
	uint64 TypeMask = 0;

	/** Whether every operand is a value */
	bool bAllValues = false;
};

struct FPermuteFunction
{
	/** Function block */
	LLVMBlock* Block = nullptr;

	/** Module value id of the function */
	uint32 ValueId = 0;

	/** Parameter count */
	uint32 ArgCount = 0;

	/** Instructions in order, inside the sidecar */
	TArrayView<FPermuteInstruction> Instructions;

	/** Operand pool of the sidecar */
	const FPermuteOperand* Operands = nullptr;

	/** Nested blocks other than the constant block, in element order */
	TPermuteArray<LLVMBlock*> OtherBlocks;

	/** Record index of the first instruction, one past the declare blocks record */
	int32 FirstRecord = 0;

	/** Record index of the declare blocks record, none when absent */
	int32 DeclareBlocks = INDEX_NONE;

	/** Types of the arguments and instruction results, by local value index */
	TPermuteArray<uint32> LocalTypes;
};

static FORCEINLINE TArrayView<const FPermuteOperand> OperandsOf(const FPermuteFunction& Body, const FPermuteInstruction& Instruction)
{
	return MakeArrayView(Body.Operands + Instruction.OperandOffset, static_cast<int32>(Instruction.OperandCount));
}

struct FPermuteMetadata
{
	/** Operands in the record, node references as id plus one, value records as type and value */
	TArrayView<uint64_t> Ops;

	/** Metadata record id */
	uint32 Id = 0;

	/** Record index in the metadata block */
	int32 Record = INDEX_NONE;
};

struct FPermuteNamedMetadata
{
	/** Record index of the name */
	int32 NameRecord = INDEX_NONE;

	/** Record index of the node list */
	int32 NodeRecord = INDEX_NONE;

	/** Operand metadata ids in the node record */
	TArrayView<uint64_t> Nodes;
};

struct FPermuteModule
{
	/** Root block */
	LLVMBlock* Root = nullptr;

	/** Arena the new records are allocated from */
	FBitcodeArena* Arena = nullptr;

	/** Module records that stay in place, in order */
	LLVMRecord* Version = nullptr;
	LLVMRecord* Triple = nullptr;
	LLVMRecord* DataLayout = nullptr;
	TPermuteArray<LLVMRecord*> Globals;
	TPermuteArray<LLVMRecord*> Functions;
	TPermuteArray<LLVMRecord*> Aliases;
	TPermuteArray<LLVMRecord*> OtherRecords;

	/** Blocks that stay as they are */
	LLVMBlock* Info = nullptr;
	LLVMBlock* ParamAttrGroups = nullptr;
	LLVMBlock* ParamAttrs = nullptr;
	LLVMBlock* TypeBlock = nullptr;
	LLVMBlock* ConstantBlock = nullptr;
	LLVMBlock* MetadataBlock = nullptr;
	LLVMBlock* KindBlock = nullptr;
	LLVMBlock* SymtabBlock = nullptr;
	TPermuteArray<LLVMBlock*> OtherBlocks;

	/** Types in current ids */
	TPermuteArray<FPermuteType> Types;

	/** Pointee type -> address space zero pointer type plus one */
	TPermuteArray<uint32> PointerTypes;

	/** Return type plus one per function type, filled on first use */
	TPermuteArray<uint32> FunctionReturns;

	/** Whether a type is an integer or a vector of integers */
	TPermuteArray<uint8> TypeIntegerLike;

	/** Bool type id */
	uint32 BoolType = ~0u;

	/** Module constants in current value order */
	TPermuteArray<FPermuteConstant> Constants;

	/** Type of every module constant, kept apart for the hot lookups */
	TPermuteArray<uint32> ConstantTypes;

	/** Function bodies in order */
	TPermuteArray<FPermuteFunction> Bodies;

	/** Metadata in current ids */
	TPermuteArray<FPermuteMetadata> Metadata;

	/** Named metadata in order */
	TPermuteArray<FPermuteNamedMetadata> Named;

	/** Kind records as found */
	TPermuteArray<LLVMRecord> Kinds;

	/** Void type id */
	uint32 VoidType = 0;

	/** Label type id */
	uint32 LabelType = ~0u;

	/** Module values before the constants */
	uint32 ModuleValueCount = 0;
};

struct FPermuteValueKey
{
	/** Module value or constant index */
	uint32 Index = 0;

	/** Whether the key names a constant */
	bool bConstant = false;

	bool operator==(const FPermuteValueKey& Other) const
	{
		return Index == Other.Index && bConstant == Other.bConstant;
	}
};

inline uint32 GetTypeHash(const FPermuteValueKey& Key)
{
	return HashCombine(Key.Index, Key.bConstant);
}

struct FPermuteValueEntry
{
	/** Value key */
	FPermuteValueKey Key;

	/** Use count */
	uint32 Count = 1;
};

struct FPermuteEnumerator
{
	/** Module */
	const FPermuteModule* Module = nullptr;

	/** Current type id -> new id plus one, max for named structs in flight */
	TPermuteArray<uint32> TypeMap;

	/** Types in new order, current ids */
	TPermuteArray<uint32> TypeOrder;

	/** Flat value key -> index in Values plus one */
	TPermuteArray<uint32> ValueMap;

	/** Values in new order */
	TPermuteArray<FPermuteValueEntry> Values;

	/** Metadata id -> new id plus one */
	TPermuteArray<uint32> MetadataMap;

	/** Metadata in new order, current ids */
	TPermuteArray<uint32> MetadataOrder;

	/** Whether any string metadata exists */
	bool bHasString = false;

	/** Constants whose operand types the walk already visited */
	TPermuteArray<uint8> ConstantTypesDone;

	/** Flat value key -> body index plus one that collected it last */
	TPermuteArray<uint32> CollectStamp;

	/** Flat value key -> use count within the stamped body */
	TPermuteArray<uint32> CollectCount;

	/** Function constants of every body in first-use order, operands first */
	TPermuteArray<FPermuteValueEntry> Collected;

	/** First entry of each body in Collected */
	TPermuteArray<int32> CollectStart;
};

static bool IsChar6(uint64 Ch)
{
	return (Ch >= 'a' && Ch <= 'z') || (Ch >= 'A' && Ch <= 'Z') || (Ch >= '0' && Ch <= '9') || Ch == '.' || Ch == '_';
}

static LLVMRecord AllocateRecord(FBitcodeArena& Arena, uint32 Id, int32 Count)
{
	LLVMRecord Record;
	Record.id = Id;
	Record.opCount = Count;
	Record.ops = reinterpret_cast<uint64_t*>(Arena.Allocate(sizeof(uint64_t) * FMath::Max(1, Count), alignof(uint64_t)));

	return Record;
}

static LLVMRecord MakeRecord(FBitcodeArena& Arena, uint32 Id, TConstArrayView<uint64_t> Ops)
{
	LLVMRecord Record;
	Record.id = Id;
	Record.opCount = Ops.Num();
	Record.ops = reinterpret_cast<uint64_t*>(Arena.Allocate(sizeof(uint64_t) * FMath::Max(1, Ops.Num()), alignof(uint64_t)));
	FMemory::Memcpy(Record.ops, Ops.GetData(), sizeof(uint64_t) * Ops.Num());

	return Record;
}

static void SetLocalAbbreviation(LLVMRecord& Record, int32 Index)
{
	Record.abbreviation.type = Index == INDEX_NONE ? LLVMRecordAbbreviationType::None : LLVMRecordAbbreviationType::BlockLocal;
	Record.abbreviation.abbreviationId = Index == INDEX_NONE ? ~0u : static_cast<uint32>(Index);
}

static void SetInfoAbbreviation(LLVMRecord& Record, int32 Index)
{
	Record.abbreviation.type = Index == INDEX_NONE ? LLVMRecordAbbreviationType::None : LLVMRecordAbbreviationType::BlockMetadata;
	Record.abbreviation.abbreviationId = Index == INDEX_NONE ? ~0u : static_cast<uint32>(Index);
}

static void AddAbbreviation(LLVMBlock& Block, std::initializer_list<LLVMAbbreviationParameter> Parameters)
{
	LLVMAbbreviation& Abbreviation = Block.abbreviations.AddDefaulted_GetRef();
	for (const LLVMAbbreviationParameter& Parameter : Parameters)
	{
		Abbreviation.parameters.Add(Parameter);
	}

	Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Abbreviation, Block.abbreviations.Num() - 1));
}

static LLVMAbbreviationParameter Literal(uint64 Value)
{
	return LLVMAbbreviationParameter{ LLVMAbbreviationEncoding::Literal, Value };
}

static LLVMAbbreviationParameter Fixed(uint64 Bits)
{
	return LLVMAbbreviationParameter{ LLVMAbbreviationEncoding::Fixed, Bits };
}

static LLVMAbbreviationParameter VBR(uint64 Bits)
{
	return LLVMAbbreviationParameter{ LLVMAbbreviationEncoding::VBR, Bits };
}

static LLVMAbbreviationParameter Array()
{
	return LLVMAbbreviationParameter{ LLVMAbbreviationEncoding::Array, 0 };
}

static LLVMAbbreviationParameter Char6()
{
	return LLVMAbbreviationParameter{ LLVMAbbreviationEncoding::Char6, 0 };
}

static void ResetBlock(LLVMBlock& Block)
{
	Block.elements.Reset();
	Block.records.Reset();
	Block.abbreviations.Reset();
}

static void AddRecord(LLVMBlock& Block, const LLVMRecord& Record)
{
	Block.AddRecord(Record);
}

static void AddBlock(LLVMBlock& Block, LLVMBlock* Child)
{
	Block.AddBlock(Child);
}

static void AddBlockIf(LLVMBlock& Block, LLVMBlock* Child)
{
	if (Child)
	{
		Block.AddBlock(Child);
	}
}

static void AddBlockIfAny(LLVMBlock& Block, LLVMBlock* Child)
{
	if (Child && Child->elements.Num() > 0)
	{
		Block.AddBlock(Child);
	}
}

static void AddUnabbreviated(LLVMBlock& Block, LLVMRecord Record)
{
	Record.abbreviation.type = LLVMRecordAbbreviationType::None;
	Record.abbreviation.abbreviationId = ~0u;
	Block.AddRecord(Record);
}

static void CopyRecords(const TPermuteArray<LLVMRecord*>& Pointers, TPermuteArray<LLVMRecord>& Out)
{
	for (const LLVMRecord* Record : Pointers)
	{
		Out.Add(*Record);
	}
}

// Collect the module records and blocks the permutation works from
static bool DecodeModule(LLVMBlock& Root, FPermuteModule& Module)
{
	Module.Root = &Root;

	int32 MetadataBlocks = 0;
	for (const LLVMBlockElement& Element : Root.elements)
	{
		if (Element.Is(LLVMBlockElementType::Block))
		{
			LLVMBlock* Block = Root.blocks[Element.id];
			switch (static_cast<LLVMReservedBlock>(Block->id))
			{
				case LLVMReservedBlock::Info: Module.Info = Block; break;
				case LLVMReservedBlock::ParameterGroup: Module.ParamAttrGroups = Block; break;
				case LLVMReservedBlock::Parameter: Module.ParamAttrs = Block; break;
				case LLVMReservedBlock::Type: Module.TypeBlock = Block; break;
				case LLVMReservedBlock::Constants: Module.ConstantBlock = Block; break;
				case LLVMReservedBlock::ValueSymTab: Module.SymtabBlock = Block; break;
				case LLVMReservedBlock::Metadata:
					if (MetadataBlocks++ == 0)
					{
						Module.MetadataBlock = Block;
					}
					else
					{
						Module.KindBlock = Block;
					}
					break;
				case LLVMReservedBlock::Function:
				{
					FPermuteFunction& Body = Module.Bodies.AddDefaulted_GetRef();
					Body.Block = Block;
					break;
				}
				default:
					Module.OtherBlocks.Add(Block);
					break;
			}
		}
		else if (Element.Is(LLVMBlockElementType::Record))
		{
			LLVMRecord* Record = &Root.records[Element.id];
			switch (static_cast<LLVMModuleRecord>(Record->id))
			{
				case LLVMModuleRecord::Version: Module.Version = Record; break;
				case LLVMModuleRecord::Triple: Module.Triple = Record; break;
				case LLVMModuleRecord::DataLayout: Module.DataLayout = Record; break;
				case LLVMModuleRecord::GlobalVar: Module.Globals.Add(Record); break;
				case LLVMModuleRecord::Function: Module.Functions.Add(Record); break;
				case LLVMModuleRecord::Alias: Module.Aliases.Add(Record); break;
				default: Module.OtherRecords.Add(Record); break;
			}
		}
	}

	if (!Module.TypeBlock || !Module.ConstantBlock || !Module.Version)
	{
		return false;
	}

	Module.ModuleValueCount = Module.Globals.Num() + Module.Functions.Num() + Module.Aliases.Num();

	return true;
}

static void DecodeTypes(FPermuteModule& Module)
{
	int32 PendingName = INDEX_NONE;
	Module.Types.Reserve(Module.TypeBlock->records.Num());
	for (const LLVMBlockElement& Element : Module.TypeBlock->elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}

		const LLVMRecord& Record = Module.TypeBlock->records[Element.id];
		switch (static_cast<LLVMTypeRecord>(Record.id))
		{
			case LLVMTypeRecord::NumEntry:
				break;
			case LLVMTypeRecord::StructName:
				PendingName = Element.id;
				break;
			default:
			{
				FPermuteType& Type = Module.Types.AddDefaulted_GetRef();
				Type.Id = Record.id;
				Type.Ops = MakeArrayView(Record.ops, Record.opCount);
				Type.Record = Element.id;
				Type.NameRecord = PendingName;
				if (PendingName != INDEX_NONE)
				{
					const LLVMRecord& NameRecord = Module.TypeBlock->records[PendingName];
					Type.Name = MakeArrayView(NameRecord.ops, NameRecord.opCount);
				}

				PendingName = INDEX_NONE;
				break;
			}
		}
	}
}

struct FPermuteMaskBit
{
	void operator()(uint32 Index) const
	{
		if (Index < static_cast<uint32>(GPermuteMaskOps))
		{
			Mask |= 1ull << Index;
		}
	}

	/** Mask receiving the bits */
	uint64& Mask;
};

static void ClassifyConstantOperands(FPermuteConstant& Constant)
{
	const LLVMConstantRecord Id = static_cast<LLVMConstantRecord>(Constant.Id);
	Constant.bAllValues = Id == LLVMConstantRecord::Aggregate;
	if (!Constant.bAllValues)
	{
		Table::ConstantRecord(Id, Constant.Ops.Num(), FPermuteMaskBit{ Constant.ValueMask }, FPermuteMaskBit{ Constant.TypeMask }, Table::NoHandler);
	}
}

static void DecodeConstants(const LLVMBlock& Block, FPermuteModule& Module)
{
	uint32 CurrentType = 0;
	Module.Constants.Reserve(Block.records.Num());
	Module.ConstantTypes.Reserve(Block.records.Num());
	for (const LLVMBlockElement& Element : Block.elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}

		const LLVMRecord& Record = Block.records[Element.id];
		if (Record.Is(LLVMConstantRecord::SetType))
		{
			CurrentType = static_cast<uint32>(Record.ops[0]);
			continue;
		}

		FPermuteConstant& Constant = Module.Constants.AddDefaulted_GetRef();
		Constant.Type = CurrentType;
		Module.ConstantTypes.Add(CurrentType);
		Constant.Id = Record.id;
		Constant.Ops = MakeArrayView(Record.ops, Record.opCount);
		Constant.Record = Element.id;
		ClassifyConstantOperands(Constant);
	}
}

static void DecodeMetadata(FPermuteModule& Module)
{
	if (!Module.MetadataBlock)
	{
		return;
	}

	int32 PendingName = INDEX_NONE;
	Module.Metadata.Reserve(Module.MetadataBlock->records.Num());
	for (const LLVMBlockElement& Element : Module.MetadataBlock->elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}

		const LLVMRecord& Record = Module.MetadataBlock->records[Element.id];
		switch (Record.id)
		{
			case GPermuteMetadataNameRecord:
				PendingName = Element.id;
				break;
			case GPermuteMetadataNamedNodeRecord:
			{
				FPermuteNamedMetadata& Named = Module.Named.AddDefaulted_GetRef();
				Named.NameRecord = PendingName;
				Named.NodeRecord = Element.id;
				Named.Nodes = MakeArrayView(Record.ops, Record.opCount);
				PendingName = INDEX_NONE;
				break;
			}
			case GPermuteMetadataKindRecord:
				Module.Kinds.Add(Record);
				break;
			default:
			{
				FPermuteMetadata& Metadata = Module.Metadata.AddDefaulted_GetRef();
				Metadata.Id = Record.id;
				Metadata.Ops = MakeArrayView(Record.ops, Record.opCount);
				Metadata.Record = Element.id;
				break;
			}
		}
	}

	if (Module.KindBlock)
	{
		for (const LLVMBlockElement& Element : Module.KindBlock->elements)
		{
			if (Element.Is(LLVMBlockElementType::Record) && Module.KindBlock->records[Element.id].id == GPermuteMetadataKindRecord)
			{
				Module.Kinds.Add(Module.KindBlock->records[Element.id]);
			}
		}
	}
}

static bool TypeIsIntegerLike(const FPermuteModule& Module, uint32 TypeId)
{
	if (!Module.Types.IsValidIndex(TypeId))
	{
		return false;
	}

	const FPermuteType& Type = Module.Types[TypeId];
	if (Type.Id == static_cast<uint32>(LLVMTypeRecord::Integer))
	{
		return true;
	}

	return Type.Id == static_cast<uint32>(LLVMTypeRecord::Vector) && Type.Ops.Num() > 1 && TypeIsIntegerLike(Module, static_cast<uint32>(Type.Ops[1]));
}

static uint32 FunctionTypeReturn(const FPermuteModule& Module, uint32 TypeId)
{
	return Module.Types.IsValidIndex(TypeId) && Module.Types[TypeId].Ops.Num() > 1 ? static_cast<uint32>(Module.Types[TypeId].Ops[1]) : 0;
}

static uint32 FunctionTypeParams(const FPermuteModule& Module, uint32 TypeId)
{
	return Module.Types.IsValidIndex(TypeId) && Module.Types[TypeId].Ops.Num() >= 2 ? Module.Types[TypeId].Ops.Num() - 2 : 0;
}

static bool IsUnnamedType(const FPermuteType& Type)
{
	return Type.Name.Num() == 0 && Type.Id != static_cast<uint32>(LLVMTypeRecord::StructNamed) && Type.Id != static_cast<uint32>(LLVMTypeRecord::Opaque);
}

static void RecordPointerType(FPermuteModule& Module, uint32 TypeId)
{
	const FPermuteType& Type = Module.Types[TypeId];
	if (Type.Id != static_cast<uint32>(LLVMTypeRecord::Pointer) || Type.Ops.Num() < 2 || Type.Ops[1] != 0)
	{
		return;
	}

	const uint32 Pointee = static_cast<uint32>(Type.Ops[0]);
	if (static_cast<int32>(Pointee) >= Module.PointerTypes.Num())
	{
		Module.PointerTypes.SetNumZeroed(FMath::Max<int32>(Pointee + 1, Module.Types.Num()));
	}

	Module.PointerTypes[Pointee] = TypeId + 1;
}

// Linear search, kept for the handful of types the walk synthesizes outside the pointer cache
static uint32 AddType(FPermuteModule& Module, uint32 Id, TConstArrayView<uint64_t> Ops)
{
	FPermuteType& Type = Module.Types.AddDefaulted_GetRef();
	Type.Id = Id;
	Type.Ops = MakeArrayView(reinterpret_cast<uint64_t*>(Module.Arena->Allocate(sizeof(uint64_t) * FMath::Max(1, Ops.Num()), alignof(uint64_t))), Ops.Num());
	FMemory::Memcpy(Type.Ops.GetData(), Ops.GetData(), sizeof(uint64_t) * Ops.Num());
	RecordPointerType(Module, Module.Types.Num() - 1);

	return Module.Types.Num() - 1;
}

static uint32 FindOrAddType(FPermuteModule& Module, uint32 Id, TConstArrayView<uint64_t> Ops)
{
	for (int32 i = 0; i < Module.Types.Num(); i++)
	{
		const FPermuteType& Type = Module.Types[i];
		if (Type.Id == Id && Type.Ops.Num() == Ops.Num() && IsUnnamedType(Type) && FMemory::Memcmp(Type.Ops.GetData(), Ops.GetData(), sizeof(uint64_t) * Ops.Num()) == 0)
		{
			return i;
		}
	}

	return AddType(Module, Id, Ops);
}

static uint32 PointerTypeOf(FPermuteModule& Module, uint32 Pointee, uint32 AddressSpace)
{
	const uint64_t Ops[2] = { Pointee, AddressSpace };
	if (AddressSpace != 0)
	{
		return FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Pointer), Ops);
	}

	// The cache is complete for address space zero
	if (Module.PointerTypes.IsValidIndex(Pointee) && Module.PointerTypes[Pointee] != 0)
	{
		return Module.PointerTypes[Pointee] - 1;
	}

	return AddType(Module, static_cast<uint32>(LLVMTypeRecord::Pointer), Ops);
}

static uint32 BoolTypeOf(FPermuteModule& Module, uint32 OperandType)
{
	if (Module.BoolType == ~0u)
	{
		const uint64_t One = 1;
		Module.BoolType = FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Integer), MakeArrayView(&One, 1));
	}

	const uint32 Bool = Module.BoolType;
	if (Module.Types.IsValidIndex(OperandType) && Module.Types[OperandType].Id == static_cast<uint32>(LLVMTypeRecord::Vector))
	{
		const uint64_t Ops[2] = { Module.Types[OperandType].Ops[0], Bool };
		return FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Vector), Ops);
	}

	return Bool;
}

static uint32 ElementTypeOf(const FPermuteModule& Module, uint32 TypeId)
{
	if (!Module.Types.IsValidIndex(TypeId))
	{
		return 0;
	}

	const FPermuteType& Type = Module.Types[TypeId];
	switch (static_cast<LLVMTypeRecord>(Type.Id))
	{
		case LLVMTypeRecord::Pointer: return static_cast<uint32>(Type.Ops[0]);
		case LLVMTypeRecord::Array:
		case LLVMTypeRecord::Vector: return static_cast<uint32>(Type.Ops[1]);
		default: return TypeId;
	}
}

static uint32 AddressSpaceOf(const FPermuteModule& Module, uint32 TypeId)
{
	return Module.Types.IsValidIndex(TypeId) && Module.Types[TypeId].Id == static_cast<uint32>(LLVMTypeRecord::Pointer) ? static_cast<uint32>(Module.Types[TypeId].Ops[1]) : 0;
}

static int64 ConstantIntegerValue(const FPermuteModule& Module, uint32 ValueId)
{
	if (ValueId < Module.ModuleValueCount || ValueId >= Module.ModuleValueCount + static_cast<uint32>(Module.Constants.Num()))
	{
		return 0;
	}

	const FPermuteConstant& Constant = Module.Constants[ValueId - Module.ModuleValueCount];
	return Constant.Id == static_cast<uint32>(LLVMConstantRecord::Integer) && Constant.Ops.Num() > 0 ? DecodeSigned(Constant.Ops[0]) : 0;
}

// Type of an aggregate member after one index step
static uint32 IndexedTypeOf(const FPermuteModule& Module, uint32 TypeId, uint64 Index)
{
	if (!Module.Types.IsValidIndex(TypeId))
	{
		return 0;
	}

	const FPermuteType& Type = Module.Types[TypeId];
	switch (static_cast<LLVMTypeRecord>(Type.Id))
	{
		case LLVMTypeRecord::StructAnon:
		case LLVMTypeRecord::StructNamed:
			return Type.Ops.IsValidIndex(static_cast<int32>(Index) + 1) ? static_cast<uint32>(Type.Ops[Index + 1]) : 0;
		case LLVMTypeRecord::Array:
		case LLVMTypeRecord::Vector:
			return static_cast<uint32>(Type.Ops[1]);
		default:
			return TypeId;
	}
}

static FORCEINLINE uint32 ValueTypeOf(const FPermuteModule& Module, const FPermuteFunction& Body, const TPermuteArray<uint32>& ModuleValueTypes, uint32 ValueId)
{
	const uint32 ConstantEnd = Module.ModuleValueCount + Module.Constants.Num();
	if (ValueId >= ConstantEnd)
	{
		return Body.LocalTypes.IsValidIndex(ValueId - ConstantEnd) ? Body.LocalTypes[ValueId - ConstantEnd] : 0;
	}

	if (ValueId < Module.ModuleValueCount)
	{
		return ModuleValueTypes[ValueId];
	}

	return Module.ConstantTypes[ValueId - Module.ModuleValueCount];
}

static uint32 OperandValueType(const FPermuteModule& Module, const FPermuteFunction& Body, const TPermuteArray<uint32>& ModuleValueTypes, const FPermuteInstruction& Instruction, int32 OpIndex)
{
	if (OpIndex == INDEX_NONE)
	{
		return 0;
	}

	const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);
	const FPermuteOperand& Op = Operands[OpIndex];
	if (Op.bForward && Operands.IsValidIndex(OpIndex + 1) && Operands[OpIndex + 1].Kind == EPermuteOperand::Type)
	{
		return static_cast<uint32>(Operands[OpIndex + 1].Value);
	}

	return ValueTypeOf(Module, Body, ModuleValueTypes, static_cast<uint32>(Op.Value));
}

static int32 NthValueOperand(const FPermuteFunction& Body, const FPermuteInstruction& Instruction, int32 N)
{
	const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);
	for (int32 i = 0; i < Operands.Num(); i++)
	{
		const EPermuteOperand Kind = Operands[i].Kind;
		if (Kind == EPermuteOperand::Value || Kind == EPermuteOperand::ValueNoType || Kind == EPermuteOperand::SignedValue)
		{
			if (N-- == 0)
			{
				return i;
			}
		}
	}

	return INDEX_NONE;
}

// Instruction result types as the IR has them, synthesizing types the record stream never names
static uint32 InferResultType(FPermuteModule& Module, const FPermuteFunction& Body, const TPermuteArray<uint32>& ModuleValueTypes, const FPermuteInstruction& Instruction, int32 InstIndex)
{
	const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);
	switch (static_cast<LLVMFunctionRecord>(Instruction.Id))
	{
		case LLVMFunctionRecord::InstBinOp:
		case LLVMFunctionRecord::InstInsertVal:
		case LLVMFunctionRecord::InstInsertELT:
		case LLVMFunctionRecord::InstAtomicRW:
		case LLVMFunctionRecord::InstVSelect:
			return OperandValueType(Module, Body, ModuleValueTypes, Instruction, 0);
		case LLVMFunctionRecord::InstCast:
		case LLVMFunctionRecord::InstLoad:
		case LLVMFunctionRecord::InstPhi:
			return Instruction.ResultType;
		case LLVMFunctionRecord::InstAlloca:
			return PointerTypeOf(Module, static_cast<uint32>(Operands[0].Value), 0);
		case LLVMFunctionRecord::InstCmp:
		case LLVMFunctionRecord::InstCmp2:
			return BoolTypeOf(Module, OperandValueType(Module, Body, ModuleValueTypes, Instruction, 0));
		case LLVMFunctionRecord::InstExtractELT:
			return ElementTypeOf(Module, OperandValueType(Module, Body, ModuleValueTypes, Instruction, 0));
		case LLVMFunctionRecord::InstShuffleVec:
		{
			const uint32 Vector = OperandValueType(Module, Body, ModuleValueTypes, Instruction, 0);
			const uint32 MaskType = OperandValueType(Module, Body, ModuleValueTypes, Instruction, NthValueOperand(Body, Instruction, 2));
			const uint64_t Ops[2] = { Module.Types.IsValidIndex(MaskType) && Module.Types[MaskType].Ops.Num() > 0 ? Module.Types[MaskType].Ops[0] : 0, ElementTypeOf(Module, Vector) };
			return FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Vector), Ops);
		}
		case LLVMFunctionRecord::InstExtractVal:
		{
			const int32 First = 0;
			uint32 Type = OperandValueType(Module, Body, ModuleValueTypes, Instruction, First);
			const uint64_t* SourceOps = Body.Block->records[Body.FirstRecord + InstIndex].ops;
			for (int32 i = First + 1; i < Operands.Num(); i++)
			{
				if (Operands[i].Kind == EPermuteOperand::Literal)
				{
					Type = IndexedTypeOf(Module, Type, SourceOps[i]);
				}
			}
			return Type;
		}
		case LLVMFunctionRecord::InstGEP:
		{
			const uint32 Source = static_cast<uint32>(Operands[1].Value);
			const uint32 PointerType = OperandValueType(Module, Body, ModuleValueTypes, Instruction, 2);
			uint32 Type = Source;
			int32 Index = 0;
			for (int32 i = 0; i < Operands.Num(); i++)
			{
				const EPermuteOperand Kind = Operands[i].Kind;
				if (Kind != EPermuteOperand::Value && Kind != EPermuteOperand::ValueNoType)
				{
					continue;
				}

				// The pointer, then the first index steps over it, later ones descend
				if (Index >= 2)
				{
					Type = IndexedTypeOf(Module, Type, static_cast<uint64>(ConstantIntegerValue(Module, static_cast<uint32>(Operands[i].Value))));
				}

				Index++;
			}

			return PointerTypeOf(Module, Type, AddressSpaceOf(Module, PointerType));
		}
		case LLVMFunctionRecord::InstCmpXchg:
		{
			const uint64_t One = 1;
			const uint64_t Ops[3] = { 0, OperandValueType(Module, Body, ModuleValueTypes, Instruction, NthValueOperand(Body, Instruction, 1)), FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Integer), MakeArrayView(&One, 1)) };
			return FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::StructAnon), Ops);
		}
		case LLVMFunctionRecord::InstCall:
		case LLVMFunctionRecord::InstCall2:
		{
			uint32& Memo = Module.FunctionReturns[Operands[2].Value];
			if (Memo == 0)
			{
				Memo = FunctionTypeReturn(Module, Operands[2].Value) + 1;
			}

			return Memo - 1;
		}
		default:
			return 0;
	}
}

static bool DecodeFunctions(FPermuteModule& Module, const TPermuteArray<uint32>& ModuleValueTypes, FPermuteSidecar& Sidecar)
{
	Sidecar.BodyStart.Add(Sidecar.InstructionCount);

	int32 BodyIndex = 0;
	for (int32 FunctionIndex = 0; FunctionIndex < Module.Functions.Num(); FunctionIndex++)
	{
		const LLVMRecord& Record = *Module.Functions[FunctionIndex];
		const bool bDeclaration = Record.opCount > 2 && Record.ops[2] != 0;
		if (bDeclaration)
		{
			continue;
		}

		if (!Module.Bodies.IsValidIndex(BodyIndex) || !Sidecar.BodyStart.IsValidIndex(BodyIndex + 1))
		{
			return false;
		}

		FPermuteFunction& Body = Module.Bodies[BodyIndex];
		Body.ValueId = Module.Globals.Num() + FunctionIndex;
		Body.ArgCount = FunctionTypeParams(Module, static_cast<uint32>(Record.ops[0]));
		Body.Instructions = MakeArrayView(Sidecar.Instructions.GetData() + Sidecar.BodyStart[BodyIndex], Sidecar.BodyStart[BodyIndex + 1] - Sidecar.BodyStart[BodyIndex]);
		Body.Operands = Sidecar.Operands.GetData();
		BodyIndex++;

		for (uint32 i = 0; i < Body.ArgCount; i++)
		{
			Body.LocalTypes.Add(static_cast<uint32>(Module.Types[static_cast<uint32>(Record.ops[0])].Ops[2 + i]));
		}

		Body.LocalTypes.Reserve(Body.Instructions.Num() + Body.ArgCount);

		// The sidecar numbers the instructions by position, the declare blocks record is the only other record and comes first
		if (Body.Block->records.Num() != Body.Instructions.Num() + (Body.Block->records.Num() > 0 && Body.Block->records[0].Is(LLVMFunctionRecord::DeclareBlocks) ? 1 : 0))
		{
			return false;
		}

		for (const LLVMBlockElement& Element : Body.Block->elements)
		{
			if (Element.Is(LLVMBlockElementType::Block))
			{
				LLVMBlock* Child = Body.Block->blocks[Element.id];
				if (Child->id != static_cast<uint32>(LLVMReservedBlock::Constants))
				{
					Body.OtherBlocks.Add(Child);
				}
			}
			else if (Element.Is(LLVMBlockElementType::Record) && Body.Block->records[Element.id].Is(LLVMFunctionRecord::DeclareBlocks))
			{
				Body.DeclareBlocks = Element.id;
				Body.FirstRecord = Element.id + 1;
			}
		}

	}

	return BodyIndex == Module.Bodies.Num();
}

static FORCEINLINE bool ConstantValueOperand(const FPermuteConstant& Constant, int32 OpIndex)
{
	return Constant.bAllValues || (OpIndex < GPermuteMaskOps && (Constant.ValueMask & (1ull << OpIndex)) != 0);
}

static FORCEINLINE bool ConstantTypeOperand(const FPermuteConstant& Constant, int32 OpIndex)
{
	return OpIndex < GPermuteMaskOps && (Constant.TypeMask & (1ull << OpIndex)) != 0;
}

static void EnumerateType(FPermuteEnumerator& Enumerator, uint32 TypeId);

struct FPermuteSubtypeVisit
{
	void operator()(uint32 Index) const
	{
		EnumerateType(Enumerator, static_cast<uint32>(Type.Ops[Index]));
	}

	/** Enumerator receiving the subtypes */
	FPermuteEnumerator& Enumerator;

	/** Type whose operands are visited */
	const FPermuteType& Type;
};

static void EnumerateSubtypes(FPermuteEnumerator& Enumerator, const FPermuteType& Type)
{
	Table::TypeRecord(static_cast<LLVMTypeRecord>(Type.Id), Type.Ops.Num(), FPermuteSubtypeVisit{ Enumerator, Type }, Table::NoHandler);
}

static void EnumerateType(FPermuteEnumerator& Enumerator, uint32 TypeId)
{
	if (!Enumerator.Module->Types.IsValidIndex(TypeId) || Enumerator.TypeMap[TypeId] != 0)
	{
		return;
	}

	const FPermuteType& Type = Enumerator.Module->Types[TypeId];

	// Named structs are claimed before their elements so cycles stop
	const bool bNamed = Type.Id == static_cast<uint32>(LLVMTypeRecord::StructNamed) || Type.Id == static_cast<uint32>(LLVMTypeRecord::Opaque);
	if (bNamed)
	{
		Enumerator.TypeMap[TypeId] = ~0u;
	}

	EnumerateSubtypes(Enumerator, Type);

	if (Enumerator.TypeMap[TypeId] != 0 && Enumerator.TypeMap[TypeId] != ~0u)
	{
		return;
	}

	Enumerator.TypeOrder.Add(TypeId);
	Enumerator.TypeMap[TypeId] = Enumerator.TypeOrder.Num();
}

static FORCEINLINE uint32 FlatKey(const FPermuteModule& Module, const FPermuteValueKey& Key)
{
	return Key.bConstant ? Module.ModuleValueCount + Key.Index : Key.Index;
}

static FORCEINLINE uint32 ValueType(const FPermuteModule& Module, const FPermuteValueKey& Key, const TPermuteArray<uint32>& ModuleValueTypes)
{
	return Key.bConstant ? Module.ConstantTypes[Key.Index] : ModuleValueTypes[Key.Index];
}

static void EnumerateValue(FPermuteEnumerator& Enumerator, const FPermuteValueKey& Key, const TPermuteArray<uint32>& ModuleValueTypes)
{
	const uint32 Flat = FlatKey(*Enumerator.Module, Key);
	if (Enumerator.ValueMap[Flat] != 0)
	{
		Enumerator.Values[Enumerator.ValueMap[Flat] - 1].Count++;
		return;
	}

	EnumerateType(Enumerator, ValueType(*Enumerator.Module, Key, ModuleValueTypes));

	if (Key.bConstant)
	{
		const FPermuteConstant& Constant = Enumerator.Module->Constants[Key.Index];
		for (int32 i = 0; i < Constant.Ops.Num(); i++)
		{
			if (ConstantValueOperand(Constant, i))
			{
				const uint32 ValueId = static_cast<uint32>(Constant.Ops[i]);
				const FPermuteValueKey Operand{ ValueId < Enumerator.Module->ModuleValueCount ? ValueId : ValueId - Enumerator.Module->ModuleValueCount, ValueId >= Enumerator.Module->ModuleValueCount };
				EnumerateValue(Enumerator, Operand, ModuleValueTypes);
			}
		}
	}

	Enumerator.Values.Add(FPermuteValueEntry{ Key, 1 });
	Enumerator.ValueMap[Flat] = Enumerator.Values.Num();
}

static void EnumerateOperandType(FPermuteEnumerator& Enumerator, const FPermuteValueKey& Key, const TPermuteArray<uint32>& ModuleValueTypes)
{
	// A second visit finds every reachable type enumerated already
	if (Key.bConstant && Enumerator.ConstantTypesDone[Key.Index] != 0)
	{
		return;
	}

	EnumerateType(Enumerator, ValueType(*Enumerator.Module, Key, ModuleValueTypes));
	if (!Key.bConstant)
	{
		return;
	}

	Enumerator.ConstantTypesDone[Key.Index] = 1;
	if (Enumerator.ValueMap[FlatKey(*Enumerator.Module, Key)] != 0)
	{
		return;
	}


	const FPermuteConstant& Constant = Enumerator.Module->Constants[Key.Index];
	for (int32 i = 0; i < Constant.Ops.Num(); i++)
	{
		if (ConstantValueOperand(Constant, i))
		{
			const uint32 ValueId = static_cast<uint32>(Constant.Ops[i]);
			const FPermuteValueKey Operand{ ValueId < Enumerator.Module->ModuleValueCount ? ValueId : ValueId - Enumerator.Module->ModuleValueCount, ValueId >= Enumerator.Module->ModuleValueCount };
			EnumerateOperandType(Enumerator, Operand, ModuleValueTypes);
		}
	}
}

static FORCEINLINE FPermuteValueKey KeyOf(const FPermuteModule& Module, uint32 ValueId)
{
	return FPermuteValueKey{ ValueId < Module.ModuleValueCount ? ValueId : ValueId - Module.ModuleValueCount, ValueId >= Module.ModuleValueCount };
}

static void EnumerateMetadata(FPermuteEnumerator& Enumerator, uint32 MetadataId, const TPermuteArray<uint32>& ModuleValueTypes);

struct FPermuteMetadataOperandVisit
{
	void operator()(uint32 Index, bool bNullable = true) const
	{
		const uint64 Op = Metadata.Ops[Index];
		if (!bNullable)
		{
			EnumerateMetadata(Enumerator, static_cast<uint32>(Op), ModuleValueTypes);
		}
		else if (Op != 0)
		{
			EnumerateMetadata(Enumerator, static_cast<uint32>(Op - 1), ModuleValueTypes);
		}
	}

	/** Enumerator receiving the operands */
	FPermuteEnumerator& Enumerator;

	/** Node whose operands are visited */
	const FPermuteMetadata& Metadata;

	/** Types of the module values */
	const TPermuteArray<uint32>& ModuleValueTypes;
};

struct FPermuteMetadataValueVisit
{
	void operator()(uint32 Index) const
	{
		EnumerateValue(Enumerator, KeyOf(*Enumerator.Module, static_cast<uint32>(Metadata.Ops[Index])), ModuleValueTypes);
	}

	/** Enumerator receiving the value */
	FPermuteEnumerator& Enumerator;

	/** Record whose value is visited */
	const FPermuteMetadata& Metadata;

	/** Types of the module values */
	const TPermuteArray<uint32>& ModuleValueTypes;
};

static void EnumerateMetadata(FPermuteEnumerator& Enumerator, uint32 MetadataId, const TPermuteArray<uint32>& ModuleValueTypes)
{
	if (!Enumerator.Module->Metadata.IsValidIndex(MetadataId) || Enumerator.MetadataMap[MetadataId] != 0)
	{
		return;
	}

	// Claimed before the operands, like MDValueMap insert
	Enumerator.MetadataMap[MetadataId] = ~0u;

	const FPermuteMetadata& Metadata = Enumerator.Module->Metadata[MetadataId];
	Enumerator.bHasString = Enumerator.bHasString || Metadata.Id == GPermuteMetadataStringRecord;
	Table::MetadataRecord(static_cast<LLVMMetadataRecord>(Metadata.Id), Metadata.Ops.Num(), FPermuteMetadataOperandVisit{ Enumerator, Metadata, ModuleValueTypes }, Table::NoHandler, FPermuteMetadataValueVisit{ Enumerator, Metadata, ModuleValueTypes }, Table::NoHandler);

	Enumerator.MetadataOrder.Add(MetadataId);
	Enumerator.MetadataMap[MetadataId] = Enumerator.MetadataOrder.Num();
}

struct FPermuteConstantOrder
{
	/** Type plane then descending use count */
	uint64 Key = 0;

	/** Position before the sort */
	int32 Index = 0;

	bool operator<(const FPermuteConstantOrder& Other) const
	{
		return Key != Other.Key ? Key < Other.Key : Index < Other.Index;
	}
};

static bool IsIntegerEntry(const FPermuteEnumerator& Enumerator, const FPermuteValueEntry& Entry, const TPermuteArray<uint32>& ModuleValueTypes)
{
	return Enumerator.Module->TypeIntegerLike[ValueType(*Enumerator.Module, Entry.Key, ModuleValueTypes)] != 0;
}

// ValueEnumerator::OptimizeConstants: stable sort by type plane then frequency, then the MSVC partition that brings integers first
static void OptimizeConstants(const FPermuteEnumerator& Enumerator, TArrayView<FPermuteValueEntry> Range, const TPermuteArray<uint32>& ModuleValueTypes)
{
	if (Range.Num() < 2)
	{
		return;
	}

	// Stable sort by (type plane, count descending) through precomputed keys
	TArray<FPermuteConstantOrder, TInlineAllocator<128>> Order;
	Order.Reserve(Range.Num());
	for (int32 i = 0; i < Range.Num(); i++)
	{
		const uint64 Plane = Enumerator.TypeMap[ValueType(*Enumerator.Module, Range[i].Key, ModuleValueTypes)];
		Order.Add(FPermuteConstantOrder{ (Plane << 32) | (MAX_uint32 - Range[i].Count), i });
	}

	Order.Sort();
	TArray<FPermuteValueEntry, TInlineAllocator<128>> Sorted;
	Sorted.Reserve(Range.Num());
	for (const FPermuteConstantOrder& Entry : Order)
	{
		Sorted.Add(Range[Entry.Index]);
	}

	for (int32 i = 0; i < Range.Num(); i++)
	{
		Range[i] = Sorted[i];
	}

	// The bidirectional partition MSVC runs, integer planes first
	int32 First = 0;
	int32 Last = Range.Num();
	while (First != Last)
	{
		if (IsIntegerEntry(Enumerator, Range[First], ModuleValueTypes))
		{
			First++;
			continue;
		}

		Last--;
		while (First != Last && !IsIntegerEntry(Enumerator, Range[Last], ModuleValueTypes))
		{
			Last--;
		}

		if (First != Last)
		{
			Swap(Range[First], Range[Last]);
			First++;
		}
	}
}

struct FPermuteFunctionLayout
{
	/** Function local constants in new order, keys into the module constant pool */
	TPermuteArray<FPermuteValueKey> Constants;
};

// What the module did not claim stays with the body, sorted like OptimizeConstants
static void LayoutFunctionConstants(FPermuteEnumerator& Enumerator, int32 Start, int32 End, const TPermuteArray<uint32>& ModuleValueTypes, FPermuteFunctionLayout& Layout)
{
	// Compacted in place, the collected list has no other reader left
	int32 Owned = Start;
	for (int32 i = Start; i < End; i++)
	{
		const FPermuteValueEntry& Entry = Enumerator.Collected[i];
		if (Enumerator.ValueMap[FlatKey(*Enumerator.Module, Entry.Key)] == 0)
		{
			Enumerator.Collected[Owned++] = Entry;
		}
	}

	const TArrayView<FPermuteValueEntry> Range(Enumerator.Collected.GetData() + Start, Owned - Start);
	OptimizeConstants(Enumerator, Range, ModuleValueTypes);
	Layout.Constants.Reserve(Range.Num());
	for (const FPermuteValueEntry& Entry : Range)
	{
		Layout.Constants.Add(Entry.Key);
	}
}

// EnumerateValue as incorporateFunction runs it, into the body's own list; module ownership is settled afterwards
static void CollectValue(FPermuteEnumerator& Enumerator, const FPermuteValueKey& Key, uint32 Flat, uint32 Stamp)
{
	if (Enumerator.CollectStamp[Flat] == Stamp)
	{
		Enumerator.CollectCount[Flat]++;
		return;
	}

	if (Key.bConstant)
	{
		const FPermuteConstant& Constant = Enumerator.Module->Constants[Key.Index];
		for (int32 i = 0; i < Constant.Ops.Num(); i++)
		{
			if (ConstantValueOperand(Constant, i))
			{
				CollectValue(Enumerator, KeyOf(*Enumerator.Module, static_cast<uint32>(Constant.Ops[i])), static_cast<uint32>(Constant.Ops[i]), Stamp);
			}
		}
	}

	Enumerator.CollectStamp[Flat] = Stamp;
	Enumerator.CollectCount[Flat] = 1;
	Enumerator.Collected.Add(FPermuteValueEntry{ Key, 1 });
}

// The counts of the body just walked move into its entries before the next body reuses the counters
static void FoldCollectedCounts(FPermuteEnumerator& Enumerator)
{
	const int32 Start = Enumerator.CollectStart.Num() > 0 ? Enumerator.CollectStart.Last() : 0;
	for (int32 i = Start; i < Enumerator.Collected.Num(); i++)
	{
		FPermuteValueEntry& Entry = Enumerator.Collected[i];
		Entry.Count = Enumerator.CollectCount[FlatKey(*Enumerator.Module, Entry.Key)];
	}
}

static void CollectInstructionConstants(FPermuteEnumerator& Enumerator, const FPermuteFunction& Body, const FPermuteInstruction& Instruction, uint32 Stamp)
{
	const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);
	if (Instruction.bWideOps)
	{
		const uint32 ConstantBegin = Enumerator.Module->ModuleValueCount;
		const uint32 ConstantEnd = ConstantBegin + static_cast<uint32>(Enumerator.Module->Constants.Num());
		for (const FPermuteOperand& Op : Operands)
		{
			if (IsValueOperand(Op.Kind) && Op.Value >= ConstantBegin && Op.Value < ConstantEnd)
			{
				CollectValue(Enumerator, KeyOf(*Enumerator.Module, Op.Value), Op.Value, Stamp);
			}
		}

		return;
	}

	uint32 Mask = Instruction.ConstantMask;
	while (Mask != 0)
	{
		const int32 OpIndex = static_cast<int32>(FMath::CountTrailingZeros(Mask));
		Mask &= Mask - 1;
		CollectValue(Enumerator, KeyOf(*Enumerator.Module, Operands[OpIndex].Value), Operands[OpIndex].Value, Stamp);
	}
}

static FORCEINLINE void EnumerateOperandTypeAt(FPermuteEnumerator& Enumerator, const FPermuteModule& Module, const FPermuteFunction& Body, const TPermuteArray<uint32>& ModuleValueTypes, const FPermuteInstruction& Instruction, int32 OpIndex)
{
	const uint32 ValueId = OperandsOf(Body, Instruction)[OpIndex].Value;
	if (ValueId < Module.ModuleValueCount + static_cast<uint32>(Module.Constants.Num()))
	{
		EnumerateOperandType(Enumerator, KeyOf(Module, ValueId), ModuleValueTypes);
	}
	else
	{
		EnumerateType(Enumerator, ValueTypeOf(Module, Body, ModuleValueTypes, ValueId));
	}
}

// The constructor walk over one instruction in IR operand order, every operand looked at
static void EnumerateInstructionTypesOrdered(FPermuteEnumerator& Enumerator, const FPermuteModule& Module, const FPermuteFunction& Body, const TPermuteArray<uint32>& ModuleValueTypes, const FPermuteInstruction& Instruction)
{
	const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);
	// Records store some operands in another order than the IR: the moved operand goes first or last
	int32 First = INDEX_NONE;
	int32 Last = INDEX_NONE;
	bool bBranch = false;
	switch (static_cast<LLVMFunctionRecord>(Instruction.Id))
	{
		case LLVMFunctionRecord::InstBr:
			First = Operands.Num() > 1 ? 2 : INDEX_NONE;
			bBranch = true;
			break;
		case LLVMFunctionRecord::InstSwitch:
			First = 1;
			bBranch = true;
			break;
		case LLVMFunctionRecord::InstStore:
			First = NthValueOperand(Body, Instruction, 1);
			break;
		case LLVMFunctionRecord::InstVSelect:
			First = NthValueOperand(Body, Instruction, 2);
			break;
		case LLVMFunctionRecord::InstCall:
		case LLVMFunctionRecord::InstCall2:
			Last = 3;
			break;
		default:
			break;
	}

	if (First != INDEX_NONE)
	{
		EnumerateOperandTypeAt(Enumerator, Module, Body, ModuleValueTypes, Instruction, First);
	}

	// The condition comes first, then the target labels, then the case values
	if (bBranch)
	{
		EnumerateType(Enumerator, Module.LabelType);
	}

	for (int32 i = 0; i < Operands.Num(); i++)
	{
		if (i != First && i != Last && IsValueOperand(Operands[i].Kind))
		{
			EnumerateOperandTypeAt(Enumerator, Module, Body, ModuleValueTypes, Instruction, i);
		}
	}

	if (Last != INDEX_NONE)
	{
		EnumerateOperandTypeAt(Enumerator, Module, Body, ModuleValueTypes, Instruction, Last);
	}

	EnumerateType(Enumerator, Instruction.ResultType);
}

// Only constants and forward references can bring a type the walk has not seen, module values and earlier results already did
static void EnumerateInstructionTypes(FPermuteEnumerator& Enumerator, const FPermuteModule& Module, const FPermuteFunction& Body, const TPermuteArray<uint32>& ModuleValueTypes, const FPermuteInstruction& Instruction, uint32 Stamp)
{
	const LLVMFunctionRecord Id = static_cast<LLVMFunctionRecord>(Instruction.Id);
	const bool bBranch = Id == LLVMFunctionRecord::InstBr || Id == LLVMFunctionRecord::InstSwitch;
	if (Instruction.bWideOps || (bBranch && Enumerator.TypeMap[Module.LabelType] == 0))
	{
		EnumerateInstructionTypesOrdered(Enumerator, Module, Body, ModuleValueTypes, Instruction);
		CollectInstructionConstants(Enumerator, Body, Instruction, Stamp);
		return;
	}

	uint64 Mask = Instruction.ConstantMask | Instruction.ForwardMask;
	if (Mask != 0)
	{
		// The operand the record moved goes first or last
		int32 First = INDEX_NONE;
		int32 Last = INDEX_NONE;
		switch (Id)
		{
			case LLVMFunctionRecord::InstBr:
				First = 2;
				break;
			case LLVMFunctionRecord::InstVSelect:
				First = NthValueOperand(Body, Instruction, 2);
				break;
			case LLVMFunctionRecord::InstStore:
				First = NthValueOperand(Body, Instruction, 1);
				break;
			case LLVMFunctionRecord::InstCall:
			case LLVMFunctionRecord::InstCall2:
				Last = 3;
				break;
			default:
				break;
		}

		const bool bFirst = First != INDEX_NONE && (Mask & (1ull << First)) != 0;
		const bool bLast = Last != INDEX_NONE && (Mask & (1ull << Last)) != 0;
		if (!bFirst && !bLast)
		{
			// Record order, the operand types and the body constants in one pass
			const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);
			const uint32 ConstantEnd = Module.ModuleValueCount + static_cast<uint32>(Module.Constants.Num());
			while (Mask != 0)
			{
				const int32 OpIndex = static_cast<int32>(FMath::CountTrailingZeros64(Mask));
				Mask &= Mask - 1;
				const uint32 ValueId = Operands[OpIndex].Value;
				if (ValueId >= ConstantEnd)
				{
					EnumerateType(Enumerator, ValueTypeOf(Module, Body, ModuleValueTypes, ValueId));
					continue;
				}

				const FPermuteValueKey Key = KeyOf(Module, ValueId);
				EnumerateOperandType(Enumerator, Key, ModuleValueTypes);
				if ((Instruction.ConstantMask & (1u << OpIndex)) != 0)
				{
					CollectValue(Enumerator, Key, ValueId, Stamp);
				}
			}

			EnumerateType(Enumerator, Instruction.ResultType);
			return;
		}

		if (bFirst)
		{
			EnumerateOperandTypeAt(Enumerator, Module, Body, ModuleValueTypes, Instruction, First);
			Mask &= ~(1ull << First);
		}

		if (bLast)
		{
			Mask &= ~(1ull << Last);
		}

		while (Mask != 0)
		{
			const int32 OpIndex = static_cast<int32>(FMath::CountTrailingZeros64(Mask));
			Mask &= Mask - 1;
			EnumerateOperandTypeAt(Enumerator, Module, Body, ModuleValueTypes, Instruction, OpIndex);
		}

		if (bLast)
		{
			EnumerateOperandTypeAt(Enumerator, Module, Body, ModuleValueTypes, Instruction, Last);
		}

		CollectInstructionConstants(Enumerator, Body, Instruction, Stamp);
	}

	EnumerateType(Enumerator, Instruction.ResultType);
}

// The module walk of ValueEnumerator's constructor over our record model
static void EnumerateModule(FPermuteEnumerator& Enumerator, FPermuteModule& Module, const TPermuteArray<uint32>& ModuleValueTypes, TPermuteArray<FPermuteFunctionLayout>& Layouts)
{
	const int32 ValueCount = Module.ModuleValueCount;
	for (int32 i = 0; i < ValueCount; i++)
	{
		EnumerateValue(Enumerator, FPermuteValueKey{ static_cast<uint32>(i), false }, ModuleValueTypes);
	}

	const int32 FirstConstant = Enumerator.Values.Num();

	for (const LLVMRecord* Global : Module.Globals)
	{
		if (Global->opCount > 2 && Global->ops[2] != 0)
		{
			EnumerateValue(Enumerator, KeyOf(Module, static_cast<uint32>(Global->ops[2] - 1)), ModuleValueTypes);
		}
	}

	for (const LLVMRecord* Alias : Module.Aliases)
	{
		if (Alias->opCount > 1)
		{
			EnumerateValue(Enumerator, KeyOf(Module, static_cast<uint32>(Alias->ops[1])), ModuleValueTypes);
		}
	}

	const uint32 FunctionDataOperands[3] = { GPermuteFunctionPrefixOperand, GPermuteFunctionPrologueOperand, GPermuteFunctionPersonalityOperand };
	for (uint32 Operand : FunctionDataOperands)
	{
		for (const LLVMRecord* Function : Module.Functions)
		{
			if (Function->opCount > Operand && Function->ops[Operand] != 0)
			{
				EnumerateValue(Enumerator, KeyOf(Module, static_cast<uint32>(Function->ops[Operand] - 1)), ModuleValueTypes);
			}
		}
	}

	// The metadata type
	for (int32 i = 0; i < Module.Types.Num(); i++)
	{
		if (Module.Types[i].Id == static_cast<uint32>(LLVMTypeRecord::MetaData))
		{
			EnumerateType(Enumerator, i);
			break;
		}
	}

	// Named metadata, operands first
	for (const FPermuteNamedMetadata& Named : Module.Named)
	{
		for (uint64 Node : Named.Nodes)
		{
			EnumerateMetadata(Enumerator, static_cast<uint32>(Node), ModuleValueTypes);
		}
	}

	// Functions: argument types, operand types, result types, attached metadata
	int32 BodyIndex = 0;
	for (int32 FunctionIndex = 0; FunctionIndex < Module.Functions.Num(); FunctionIndex++)
	{
		const LLVMRecord& Record = *Module.Functions[FunctionIndex];
		const uint32 FunctionType = static_cast<uint32>(Record.ops[0]);
		if (Module.Types.IsValidIndex(FunctionType))
		{
			for (int32 i = 2; i < Module.Types[FunctionType].Ops.Num(); i++)
			{
				EnumerateType(Enumerator, static_cast<uint32>(Module.Types[FunctionType].Ops[i]));
			}
		}

		const bool bDeclaration = Record.opCount > 2 && Record.ops[2] != 0;
		if (bDeclaration || !Module.Bodies.IsValidIndex(BodyIndex))
		{
			continue;
		}

		FPermuteFunction& Body = Module.Bodies[BodyIndex++];
		FoldCollectedCounts(Enumerator);
		Enumerator.CollectStart.Add(Enumerator.Collected.Num());
		const LLVMBlock* Attachments = nullptr;
		for (const LLVMBlock* Child : Body.OtherBlocks)
		{
			if (Child->id == static_cast<uint32>(LLVMReservedBlock::MetadataAttachment))
			{
				Attachments = Child;
			}
		}

		// Attached metadata follows the types of the instruction it hangs on
		int32 AttachmentIndex = 0;
		for (int32 InstIndex = 0; InstIndex < Body.Instructions.Num(); InstIndex++)
		{
			FPermuteInstruction& Instruction = Body.Instructions[InstIndex];
			Instruction.ResultType = Instruction.bHasValue ? InferResultType(Module, Body, ModuleValueTypes, Instruction, InstIndex) : Module.VoidType;
			if (Instruction.bHasValue)
			{
				Body.LocalTypes.Add(Instruction.ResultType);
			}

			// Branch targets are the only operands of label type, inference may have added types as well
			const bool bBranch = Instruction.Id == static_cast<uint32>(LLVMFunctionRecord::InstBr) || Instruction.Id == static_cast<uint32>(LLVMFunctionRecord::InstSwitch);
			if (bBranch && Module.LabelType == ~0u)
			{
				Module.LabelType = FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Label), TConstArrayView<uint64_t>());
			}

			if (Enumerator.TypeMap.Num() < Module.Types.Num())
			{
				Enumerator.TypeMap.SetNumZeroed(Module.Types.Num());
			}

			if (!bBranch && !Instruction.bWideOps && (Instruction.ConstantMask | Instruction.ForwardMask) == 0)
			{
				EnumerateType(Enumerator, Instruction.ResultType);
			}
			else
			{
				EnumerateInstructionTypes(Enumerator, Module, Body, ModuleValueTypes, Instruction, static_cast<uint32>(BodyIndex));
			}
			while (Attachments && AttachmentIndex < Attachments->records.Num())
			{
				const LLVMRecord& Attachment = Attachments->records[AttachmentIndex];
				if ((Attachment.opCount % 2) == 0 || Attachment.ops[0] != static_cast<uint64>(InstIndex))
				{
					break;
				}

				for (uint32 i = 2; i < Attachment.opCount; i += 2)
				{
					EnumerateMetadata(Enumerator, static_cast<uint32>(Attachment.ops[i]), ModuleValueTypes);
				}

				AttachmentIndex++;
			}
		}
	}

	// Every type the sorts can meet exists now
	Module.TypeIntegerLike.SetNumUninitialized(Module.Types.Num());
	for (int32 i = 0; i < Module.Types.Num(); i++)
	{
		Module.TypeIntegerLike[i] = TypeIsIntegerLike(Module, i) ? 1 : 0;
	}

	OptimizeConstants(Enumerator, MakeArrayView(Enumerator.Values.GetData() + FirstConstant, Enumerator.Values.Num() - FirstConstant), ModuleValueTypes);
	for (int32 i = FirstConstant; i < Enumerator.Values.Num(); i++)
	{
		Enumerator.ValueMap[FlatKey(Module, Enumerator.Values[i].Key)] = i + 1;
	}

	FoldCollectedCounts(Enumerator);
	Enumerator.CollectStart.Add(Enumerator.Collected.Num());
	Layouts.SetNum(Module.Bodies.Num());
	for (int32 i = 0; i < Module.Bodies.Num(); i++)
	{
		LayoutFunctionConstants(Enumerator, Enumerator.CollectStart[i], Enumerator.CollectStart[i + 1], ModuleValueTypes, Layouts[i]);
	}
}

// Types of module values as DXC sees them: pointers for globals and functions, the alias type for aliases
static void BuildModuleValueTypes(FPermuteModule& Module, TPermuteArray<uint32>& Out)
{
	for (const LLVMRecord* Global : Module.Globals)
	{
		const uint32 AddressSpace = Global->opCount > 1 ? static_cast<uint32>(Global->ops[1] >> 2) : 0;
		Out.Add(PointerTypeOf(Module, static_cast<uint32>(Global->ops[0]), AddressSpace));
	}

	for (const LLVMRecord* Function : Module.Functions)
	{
		Out.Add(PointerTypeOf(Module, static_cast<uint32>(Function->ops[0]), 0));
	}

	for (const LLVMRecord* Alias : Module.Aliases)
	{
		Out.Add(static_cast<uint32>(Alias->ops[0]));
	}

	FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::MetaData), TConstArrayView<uint64_t>());
	Module.VoidType = FindOrAddType(Module, static_cast<uint32>(LLVMTypeRecord::Void), TConstArrayView<uint64_t>());
}

struct FPermuteLocalMap
{
	/** Old value id -> new value id for the module values, overlaid with the function constants while a body is written */
	TPermuteArray<uint32> Values;

	/** First argument id before the permutation */
	uint32 OldArgBase = ~0u;

	/** First argument id after the permutation */
	uint32 NewArgBase = 0;

	/** First instruction id before the permutation */
	uint32 OldInstBase = ~0u;

	/** First instruction id after the permutation */
	uint32 NewInstBase = 0;
};

struct FPermuteRemap
{
	/** Current type id -> new type id */
	TPermuteArray<uint32> Types;

	/** Current module value id -> new module value id, constants that left the module stay max */
	TPermuteArray<uint32> Values;

	/** Current metadata id -> new metadata id */
	TPermuteArray<uint32> Metadata;

	/** New module value count including module constants */
	uint32 ModuleValueEnd = 0;
};

static uint32 TypeBits(const FPermuteEnumerator& Enumerator)
{
	return FMath::CeilLogTwo(static_cast<uint32>(Enumerator.TypeOrder.Num() + 1));
}

static void AddInfoAbbreviation(LLVMBlock& Info, std::initializer_list<LLVMAbbreviationParameter> Parameters)
{
	LLVMAbbreviation& Abbreviation = Info.abbreviations.AddDefaulted_GetRef();
	for (const LLVMAbbreviationParameter& Parameter : Parameters)
	{
		Abbreviation.parameters.Add(Parameter);
	}
}

// WriteBlockInfo: the symbol table, constant and function abbreviations every block of that kind shares
static void WriteBlockInfo(FPermuteModule& Module, uint32 Bits)
{
	if (!Module.Info)
	{
		return;
	}

	for (LLVMBlock* Info : Module.Info->blocks)
	{
		Info->abbreviations.Reset();
		switch (static_cast<LLVMReservedBlock>(Info->id))
		{
			case LLVMReservedBlock::ValueSymTab:
				AddInfoAbbreviation(*Info, { Fixed(3), VBR(8), Array(), Fixed(8) });
				AddInfoAbbreviation(*Info, { Literal(GPermuteSymtabEntryRecord), VBR(8), Array(), Fixed(7) });
				AddInfoAbbreviation(*Info, { Literal(GPermuteSymtabEntryRecord), VBR(8), Array(), Char6() });
				AddInfoAbbreviation(*Info, { Literal(GPermuteSymtabBasicBlockRecord), VBR(8), Array(), Char6() });
				break;
			case LLVMReservedBlock::Constants:
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMConstantRecord::SetType)), Fixed(Bits) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMConstantRecord::Integer)), VBR(8) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMConstantRecord::Cast)), Fixed(4), Fixed(Bits), VBR(8) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMConstantRecord::Null)) });
				break;
			case LLVMReservedBlock::Function:
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstLoad)), VBR(6), Fixed(Bits), VBR(4), Fixed(1) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstBinOp)), VBR(6), VBR(6), Fixed(4) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstBinOp)), VBR(6), VBR(6), Fixed(4), Fixed(7) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstCast)), VBR(6), Fixed(Bits), Fixed(4) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstRet)) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstRet)), VBR(6) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstUnreachable)) });
				AddInfoAbbreviation(*Info, { Literal(static_cast<uint64>(LLVMFunctionRecord::InstGEP)), Fixed(1), Fixed(Bits), Array(), VBR(6) });
				break;
			default:
				break;
		}
	}
}

static void WriteTypeBlock(FPermuteModule& Module, const FPermuteEnumerator& Enumerator, const FPermuteRemap& Remap)
{
	LLVMBlock& Block = *Module.TypeBlock;
	Block.elements.Reset();
	Block.abbreviations.Reset();

	const uint32 Bits = TypeBits(Enumerator);
	AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMTypeRecord::Pointer)), Fixed(Bits), Literal(0) });
	AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMTypeRecord::Function)), Fixed(1), Array(), Fixed(Bits) });
	AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMTypeRecord::StructAnon)), Fixed(1), Array(), Fixed(Bits) });
	AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMTypeRecord::StructName)), Array(), Char6() });
	AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMTypeRecord::StructNamed)), Fixed(1), Array(), Fixed(Bits) });
	AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMTypeRecord::Array)), VBR(8), Fixed(Bits) });

	const uint64_t Count = Enumerator.TypeOrder.Num();
	AddRecord(Block, MakeRecord(*Module.Arena, static_cast<uint32>(LLVMTypeRecord::NumEntry), MakeArrayView(&Count, 1)));

	for (uint32 TypeId : Enumerator.TypeOrder)
	{
		FPermuteType& Type = Module.Types[TypeId];
		if (Type.Record == INDEX_NONE)
		{
			LLVMRecord Record;
			Record.id = Type.Id;
			Record.opCount = Type.Ops.Num();
			Record.ops = Type.Ops.GetData();
			Type.Record = Block.records.Add(Record);
		}

		uint64_t* Ops = Type.Ops.GetData();
		int32 Abbreviation = INDEX_NONE;
		switch (static_cast<LLVMTypeRecord>(Type.Id))
		{
			case LLVMTypeRecord::Pointer:
				Ops[0] = Remap.Types[Ops[0]];
				Abbreviation = Ops[1] == 0 ? 0 : INDEX_NONE;
				break;
			case LLVMTypeRecord::Function:
				for (int32 i = 1; i < Type.Ops.Num(); i++)
				{
					Ops[i] = Remap.Types[Ops[i]];
				}
				Abbreviation = 1;
				break;
			case LLVMTypeRecord::StructAnon:
				for (int32 i = 1; i < Type.Ops.Num(); i++)
				{
					Ops[i] = Remap.Types[Ops[i]];
				}
				Abbreviation = 2;
				break;
			case LLVMTypeRecord::StructNamed:
				for (int32 i = 1; i < Type.Ops.Num(); i++)
				{
					Ops[i] = Remap.Types[Ops[i]];
				}
				Abbreviation = 4;
				break;
			case LLVMTypeRecord::Array:
			case LLVMTypeRecord::Vector:
				Ops[1] = Remap.Types[Ops[1]];
				Abbreviation = Type.Id == static_cast<uint32>(LLVMTypeRecord::Array) ? 5 : INDEX_NONE;
				break;
			default:
				break;
		}

		if (Type.NameRecord != INDEX_NONE)
		{
			bool bChar6 = true;
			for (uint64 Ch : Type.Name)
			{
				bChar6 = bChar6 && IsChar6(Ch);
			}

			SetLocalAbbreviation(Block.records[Type.NameRecord], bChar6 ? 3 : INDEX_NONE);
			Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Type.NameRecord)));
		}

		SetLocalAbbreviation(Block.records[Type.Record], Abbreviation);
		Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Type.Record)));
	}
}

static FORCEINLINE uint32 MapValue(const FPermuteRemap& Remap, const FPermuteLocalMap& Locals, uint32 ValueId)
{
	if (ValueId >= Locals.OldInstBase)
	{
		return Locals.NewInstBase + (ValueId - Locals.OldInstBase);
	}

	if (ValueId >= Locals.OldArgBase)
	{
		return Locals.NewArgBase + (ValueId - Locals.OldArgBase);
	}

	return Locals.Values[ValueId];
}

static void RemapConstantOperands(const FPermuteConstant& Constant, const FPermuteRemap& Remap, const FPermuteLocalMap& Locals, uint64_t* Ops)
{
	for (int32 i = 0; i < Constant.Ops.Num(); i++)
	{
		const uint64 Op = Constant.Ops[i];
		if (ConstantTypeOperand(Constant, i))
		{
			Ops[i] = Remap.Types[Op];
		}
		else if (ConstantValueOperand(Constant, i))
		{
			Ops[i] = MapValue(Remap, Locals, static_cast<uint32>(Op));
		}
		else
		{
			Ops[i] = Op;
		}
	}
}

// WriteConstants over a value range: SETTYPE runs, block info abbreviations, the module block adds its own four
static void WriteConstantBlock(const FPermuteModule& Module, LLVMBlock& Block, TConstArrayView<FPermuteValueKey> Keys, const FPermuteRemap& Remap, const FPermuteLocalMap& Locals, bool bModule, uint32 LastValue)
{
	// The module block keeps its records, a function block takes copies
	Block.elements.Reset();
	Block.abbreviations.Reset();
	if (!bModule)
	{
		Block.records.Reset();
	}

	if (bModule)
	{
		AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMConstantRecord::Aggregate)), Array(), Fixed(FMath::CeilLogTwo(LastValue + 1)) });
		AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMConstantRecord::String)), Array(), Fixed(8) });
		AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMConstantRecord::CString)), Array(), Fixed(7) });
		AddAbbreviation(Block, { Literal(static_cast<uint64>(LLVMConstantRecord::CString)), Array(), Char6() });
	}

	uint32 LastType = ~0u;
	for (const FPermuteValueKey& Key : Keys)
	{
		const FPermuteConstant& Constant = Module.Constants[Key.Index];
		const uint32 NewType = Remap.Types[Constant.Type];
		if (NewType != LastType)
		{
			const uint64_t TypeOp = NewType;
			LLVMRecord SetType = MakeRecord(*Module.Arena, static_cast<uint32>(LLVMConstantRecord::SetType), MakeArrayView(&TypeOp, 1));
			SetInfoAbbreviation(SetType, 0);
			AddRecord(Block, SetType);
			LastType = NewType;
		}

		int32 Index = Constant.Record;
		if (bModule)
		{
			RemapConstantOperands(Constant, Remap, Locals, Constant.Ops.GetData());
		}
		else
		{
			LLVMRecord Copy = AllocateRecord(*Module.Arena, Constant.Id, Constant.Ops.Num());
			RemapConstantOperands(Constant, Remap, Locals, Copy.ops);
			Index = Block.records.Add(Copy);
		}

		LLVMRecord& Record = Block.records[Index];
		switch (static_cast<LLVMConstantRecord>(Constant.Id))
		{
			case LLVMConstantRecord::Integer:
				SetInfoAbbreviation(Record, 1);
				break;
			case LLVMConstantRecord::Cast:
				SetInfoAbbreviation(Record, 2);
				break;
			case LLVMConstantRecord::Aggregate:
				SetLocalAbbreviation(Record, bModule ? 0 : INDEX_NONE);
				break;
			case LLVMConstantRecord::String:
				SetLocalAbbreviation(Record, bModule ? 1 : INDEX_NONE);
				break;
			case LLVMConstantRecord::CString:
			{
				bool bChar6 = true;
				bool bSevenBit = true;
				for (uint32 i = 0; i < Record.opCount; i++)
				{
					const uint64 Ch = Record.ops[i];
					bChar6 = bChar6 && IsChar6(Ch);
					bSevenBit = bSevenBit && (Ch & 0x80) == 0;
				}

				SetLocalAbbreviation(Record, !bModule ? INDEX_NONE : bChar6 ? 3 : bSevenBit ? 2 : INDEX_NONE);
				break;
			}
			default:
				SetLocalAbbreviation(Record, INDEX_NONE);
				break;
		}

		Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Index)));
	}
}

struct FPermuteMetadataOperandRemap
{
	void operator()(uint32 Index, bool bNullable = true) const
	{
		if (!bNullable)
		{
			Ops[Index] = Remap.Metadata[Ops[Index]];
		}
		else if (Ops[Index] != 0)
		{
			Ops[Index] = Remap.Metadata[Ops[Index] - 1] + 1;
		}
	}

	/** New ids */
	const FPermuteRemap& Remap;

	/** Operands rewritten in place */
	uint64_t* Ops;
};

struct FPermuteTypeOperandRemap
{
	void operator()(uint32 Index) const
	{
		Ops[Index] = Remap.Types[Ops[Index]];
	}

	/** New ids */
	const FPermuteRemap& Remap;

	/** Operands rewritten in place */
	uint64_t* Ops;
};

struct FPermuteValueOperandRemap
{
	void operator()(uint32 Index) const
	{
		Ops[Index] = Remap.Values[Ops[Index]];
	}

	/** New ids */
	const FPermuteRemap& Remap;

	/** Operands rewritten in place */
	uint64_t* Ops;
};

static void WriteMetadataBlock(FPermuteModule& Module, const FPermuteEnumerator& Enumerator, const FPermuteRemap& Remap)
{
	if (!Module.MetadataBlock)
	{
		return;
	}

	LLVMBlock& Block = *Module.MetadataBlock;
	Block.elements.Reset();
	Block.abbreviations.Reset();

	int32 StringAbbreviation = INDEX_NONE;
	if (Enumerator.bHasString)
	{
		AddAbbreviation(Block, { Literal(GPermuteMetadataStringRecord), Array(), Fixed(8) });
		StringAbbreviation = Block.abbreviations.Num() - 1;
	}

	int32 NameAbbreviation = INDEX_NONE;
	if (Module.Named.Num() > 0)
	{
		AddAbbreviation(Block, { Literal(GPermuteMetadataNameRecord), Array(), Fixed(8) });
		NameAbbreviation = Block.abbreviations.Num() - 1;
	}

	for (uint32 MetadataId : Enumerator.MetadataOrder)
	{
		const FPermuteMetadata& Metadata = Module.Metadata[MetadataId];
		uint64_t* Ops = Metadata.Ops.GetData();
		Table::MetadataRecord(static_cast<LLVMMetadataRecord>(Metadata.Id), Metadata.Ops.Num(), FPermuteMetadataOperandRemap{ Remap, Ops }, FPermuteTypeOperandRemap{ Remap, Ops }, FPermuteValueOperandRemap{ Remap, Ops }, Table::NoHandler);
		SetLocalAbbreviation(Block.records[Metadata.Record], Metadata.Id == GPermuteMetadataStringRecord ? StringAbbreviation : INDEX_NONE);
		Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Metadata.Record)));
	}

	for (const FPermuteNamedMetadata& Named : Module.Named)
	{
		if (Named.NameRecord != INDEX_NONE)
		{
			SetLocalAbbreviation(Block.records[Named.NameRecord], NameAbbreviation);
			Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Named.NameRecord)));
		}

		for (uint64_t& Node : Named.Nodes)
		{
			Node = Remap.Metadata[Node];
		}

		SetLocalAbbreviation(Block.records[Named.NodeRecord], INDEX_NONE);
		Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Named.NodeRecord)));
	}
}

static void WriteKindBlock(FPermuteModule& Module)
{
	if (!Module.KindBlock)
	{
		return;
	}

	LLVMBlock& Block = *Module.KindBlock;
	ResetBlock(Block);
	for (const LLVMRecord& Kind : Module.Kinds)
	{
		LLVMRecord Record = Kind;
		Record.abbreviation.type = LLVMRecordAbbreviationType::None;
		AddRecord(Block, Record);
	}
}

static void WriteSymtab(const FPermuteModule& Module, LLVMBlock& Block, const FPermuteRemap& Remap, const FPermuteLocalMap& Locals)
{
	for (LLVMRecord& Record : Block.records)
	{
		if (Record.opCount == 0)
		{
			continue;
		}

		bool bChar6 = true;
		bool bSevenBit = true;
		for (uint32 i = 1; i < Record.opCount; i++)
		{
			bChar6 = bChar6 && IsChar6(Record.ops[i]);
			bSevenBit = bSevenBit && (Record.ops[i] & 0x80) == 0;
		}

		switch (Record.id)
		{
			case GPermuteSymtabEntryRecord:
				Record.ops[0] = MapValue(Remap, Locals, static_cast<uint32>(Record.ops[0]));
				SetInfoAbbreviation(Record, bChar6 ? 2 : bSevenBit ? 1 : 0);
				break;
			case GPermuteSymtabBasicBlockRecord:
				SetInfoAbbreviation(Record, bChar6 ? 3 : 0);
				break;
			default:
				break;
		}
	}
}

static FORCEINLINE void RewriteOperand(const FPermuteOperand& Op, int32 Index, uint32 InstId, const FPermuteRemap& Remap, const FPermuteLocalMap& Locals, LLVMRecord& Record)
{
	switch (Op.Kind)
	{
		case EPermuteOperand::Literal:
			break;
		case EPermuteOperand::Type:
			Record.ops[Index] = Remap.Types[Op.Value];
			break;
		case EPermuteOperand::AbsoluteValue:
			Record.ops[Index] = MapValue(Remap, Locals, Op.Value);
			break;
		case EPermuteOperand::Value:
		case EPermuteOperand::ValueNoType:
			if (Op.Value < Locals.OldInstBase)
			{
				Record.ops[Index] = static_cast<uint32>(InstId - MapValue(Remap, Locals, Op.Value));
			}
			break;
		case EPermuteOperand::SignedValue:
			if (Op.Value < Locals.OldInstBase)
			{
				Record.ops[Index] = EncodeSigned(static_cast<int64>(static_cast<int32>(InstId)) - static_cast<int64>(static_cast<int32>(MapValue(Remap, Locals, Op.Value))));
			}
			break;
	}
}

// Renumber one instruction in place and pick the DXC abbreviation
static void WriteInstruction(const FPermuteFunction& Body, const FPermuteInstruction& Instruction, uint32 InstId, const FPermuteRemap& Remap, const FPermuteLocalMap& Locals, LLVMRecord& Record)
{
	const TArrayView<const FPermuteOperand> Operands = OperandsOf(Body, Instruction);

	// The abbreviations that care about forward references all put the value first
	const bool bFirstValueForward = Operands.Num() > 0 && IsValueOperand(Operands[0].Kind) && Operands[0].bForward;

	// Instruction to instruction distances survive the permutation, only the operands the stitch flagged are rewritten
	if (Instruction.bWideRewrite)
	{
		for (int32 i = 0; i < Operands.Num(); i++)
		{
			RewriteOperand(Operands[i], i, InstId, Remap, Locals, Record);
		}
	}
	else
	{
		uint32 Mask = Instruction.RewriteMask;
		while (Mask != 0)
		{
			const int32 i = static_cast<int32>(FMath::CountTrailingZeros(Mask));
			Mask &= Mask - 1;
			RewriteOperand(Operands[i], i, InstId, Remap, Locals, Record);
		}
	}

	int32 Abbreviation = INDEX_NONE;
	const int32 OpCount = Operands.Num();
	switch (static_cast<LLVMFunctionRecord>(Instruction.Id))
	{
		case LLVMFunctionRecord::InstLoad:
			Abbreviation = bFirstValueForward ? INDEX_NONE : 0;
			break;
		case LLVMFunctionRecord::InstBinOp:
			Abbreviation = bFirstValueForward ? INDEX_NONE : OpCount > 3 ? 2 : 1;
			break;
		case LLVMFunctionRecord::InstCast:
			Abbreviation = bFirstValueForward ? INDEX_NONE : 3;
			break;
		case LLVMFunctionRecord::InstRet:
			Abbreviation = OpCount == 0 ? 4 : OpCount == 1 && !bFirstValueForward ? 5 : INDEX_NONE;
			break;
		case LLVMFunctionRecord::InstUnreachable:
			Abbreviation = 6;
			break;
		case LLVMFunctionRecord::InstGEP:
			Abbreviation = 7;
			break;
		default:
			break;
	}

	SetInfoAbbreviation(Record, Abbreviation);
}

static void WriteFunctionBlock(const FPermuteModule& Module, FPermuteFunction& Body, const FPermuteFunctionLayout& Layout, const FPermuteRemap& Remap, FPermuteLocalMap& Locals)
{
	LLVMBlock& Block = *Body.Block;

	// Local numbering: arguments, local constants, then instruction results
	Locals.OldArgBase = Module.ModuleValueCount + Module.Constants.Num();
	Locals.NewArgBase = Remap.ModuleValueEnd;
	Locals.OldInstBase = Locals.OldArgBase + Body.ArgCount;
	Locals.NewInstBase = Locals.NewArgBase + Body.ArgCount + Layout.Constants.Num();
	for (int32 i = 0; i < Layout.Constants.Num(); i++)
	{
		Locals.Values[FlatKey(Module, Layout.Constants[i])] = Locals.NewArgBase + Body.ArgCount + i;
	}

	LLVMBlock* ConstantBlock = nullptr;
	for (LLVMBlock* Child : Block.blocks)
	{
		if (Child->id == static_cast<uint32>(LLVMReservedBlock::Constants))
		{
			ConstantBlock = Child;
		}
	}

	// Rebuild the element order over the records in place: declare blocks, constants, instructions, the remaining nested blocks
	TPermuteArray<LLVMBlock*> Others = Body.OtherBlocks;
	Block.elements.Reset();
	Block.abbreviations.Reset();
	Block.blocks.Reset();
	Block.elements.Reserve(Body.Instructions.Num() + Others.Num() + 2);

	if (Body.DeclareBlocks != INDEX_NONE)
	{
		SetInfoAbbreviation(Block.records[Body.DeclareBlocks], INDEX_NONE);
		Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(Body.DeclareBlocks)));
	}

	if (ConstantBlock && Layout.Constants.Num() > 0)
	{
		WriteConstantBlock(Module, *ConstantBlock, Layout.Constants, Remap, Locals, false, 0);
		AddBlock(Block, ConstantBlock);
	}

	uint32 InstId = Locals.NewInstBase;
	int32 InstIndex = 0;
	for (const FPermuteInstruction& Instruction : Body.Instructions)
	{
		const int32 RecordIndex = Body.FirstRecord + InstIndex++;
		Block.elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32>(RecordIndex)));
		WriteInstruction(Body, Instruction, InstId, Remap, Locals, Block.records[RecordIndex]);
		InstId += Instruction.bHasValue;
	}

	for (LLVMBlock* Other : Others)
	{
		if (Other->id == static_cast<uint32>(LLVMReservedBlock::MetadataAttachment))
		{
			for (LLVMRecord& Attachment : Other->records)
			{
				const uint32 First = (Attachment.opCount % 2) == 1 ? 1 : 0;
				for (uint32 i = First + 1; i < Attachment.opCount; i += 2)
				{
					Attachment.ops[i] = Remap.Metadata[Attachment.ops[i]];
				}
			}
		}

		if (Other->id == static_cast<uint32>(LLVMReservedBlock::ValueSymTab))
		{
			WriteSymtab(Module, *Other, Remap, Locals);
		}

		AddBlock(Block, Other);
	}

	// Back to the module numbering for the next body
	for (const FPermuteValueKey& Key : Layout.Constants)
	{
		Locals.Values[FlatKey(Module, Key)] = Remap.Values[FlatKey(Module, Key)];
	}
}

static void WriteModuleRecords(FPermuteModule& Module, const FPermuteRemap& Remap)
{
	LLVMBlock& Root = *Module.Root;

	// Remap module record references in place
	for (LLVMRecord* Global : Module.Globals)
	{
		Global->ops[0] = Remap.Types[Global->ops[0]];
		if (Global->opCount > 2 && Global->ops[2] != 0)
		{
			Global->ops[2] = Remap.Values[Global->ops[2] - 1] + 1;
		}
	}

	for (LLVMRecord* Function : Module.Functions)
	{
		Function->ops[0] = Remap.Types[Function->ops[0]];
		const uint32 FunctionDataOperands[3] = { GPermuteFunctionPrologueOperand, GPermuteFunctionPrefixOperand, GPermuteFunctionPersonalityOperand };
		for (uint32 Operand : FunctionDataOperands)
		{
			if (Function->opCount > Operand && Function->ops[Operand] != 0)
			{
				Function->ops[Operand] = Remap.Values[Function->ops[Operand] - 1] + 1;
			}
		}
	}

	for (LLVMRecord* Alias : Module.Aliases)
	{
		Alias->ops[0] = Remap.Types[Alias->ops[0]];
		Alias->ops[1] = Remap.Values[Alias->ops[1]];
	}

	// Simple global variable abbreviation as WriteModuleInfo builds it
	uint32 MaxAlignment = 0;
	uint32 MaxGlobalType = 0;
	for (const LLVMRecord* Global : Module.Globals)
	{
		MaxGlobalType = FMath::Max(MaxGlobalType, static_cast<uint32>(Global->ops[0]));
		if (Global->opCount > 4 && Global->ops[4] != 0)
		{
			MaxAlignment = FMath::Max(MaxAlignment, 1u << (static_cast<uint32>(Global->ops[4]) - 1));
		}
	}

	for (const LLVMRecord* Function : Module.Functions)
	{
		if (Function->opCount > 5 && Function->ops[5] != 0)
		{
			MaxAlignment = FMath::Max(MaxAlignment, 1u << (static_cast<uint32>(Function->ops[5]) - 1));
		}
	}

	// The root records are copied out before the root is rebuilt
	TPermuteArray<LLVMRecord> Globals;
	TPermuteArray<LLVMRecord> Functions;
	TPermuteArray<LLVMRecord> Aliases;
	TPermuteArray<LLVMRecord> Others;
	CopyRecords(Module.Globals, Globals);
	CopyRecords(Module.Functions, Functions);
	CopyRecords(Module.Aliases, Aliases);
	CopyRecords(Module.OtherRecords, Others);
	const LLVMRecord Version = *Module.Version;
	const LLVMRecord Triple = Module.Triple ? *Module.Triple : LLVMRecord();
	const LLVMRecord DataLayout = Module.DataLayout ? *Module.DataLayout : LLVMRecord();

	Root.elements.Reset();
	Root.records.Reset();
	Root.abbreviations.Reset();
	Root.blocks.Reset();

	// Version, info and attributes, types, triple and layout
	AddRecord(Root, Version);
	AddBlockIf(Root, Module.Info);
	AddBlockIf(Root, Module.ParamAttrGroups);
	AddBlockIf(Root, Module.ParamAttrs);
	AddBlock(Root, Module.TypeBlock);
	if (Module.Triple)
	{
		AddUnabbreviated(Root, Triple);
	}

	if (Module.DataLayout)
	{
		AddUnabbreviated(Root, DataLayout);
	}

	for (const LLVMRecord& Record : Others)
	{
		AddUnabbreviated(Root, Record);
	}

	if (Globals.Num() > 0)
	{
		const uint32 AlignmentBits = MaxAlignment == 0 ? 0 : FMath::CeilLogTwo(FMath::FloorLog2(MaxAlignment) + 2);
		LLVMAbbreviation& Abbreviation = Root.abbreviations.AddDefaulted_GetRef();
		Abbreviation.parameters.Add(Literal(static_cast<uint64>(LLVMModuleRecord::GlobalVar)));
		Abbreviation.parameters.Add(Fixed(FMath::CeilLogTwo(MaxGlobalType + 1)));
		Abbreviation.parameters.Add(VBR(6));
		Abbreviation.parameters.Add(VBR(6));
		Abbreviation.parameters.Add(Fixed(5));
		Abbreviation.parameters.Add(MaxAlignment == 0 ? Literal(0) : Fixed(AlignmentBits));
		Abbreviation.parameters.Add(Literal(0));
		Root.elements.Add(LLVMBlockElement(LLVMBlockElementType::Abbreviation, Root.abbreviations.Num() - 1));
	}

	for (LLVMRecord& Record : Globals)
	{
		SetLocalAbbreviation(Record, Record.opCount == GPermuteGlobalVarSimpleOperands ? 0 : INDEX_NONE);
		AddRecord(Root, Record);
	}

	for (const LLVMRecord& Record : Functions)
	{
		AddUnabbreviated(Root, Record);
	}

	for (const LLVMRecord& Record : Aliases)
	{
		AddUnabbreviated(Root, Record);
	}

	// Constants, metadata, kinds and symbols only when they have anything, then the bodies
	AddBlockIfAny(Root, Module.ConstantBlock);
	AddBlockIfAny(Root, Module.MetadataBlock);
	AddBlockIfAny(Root, Module.KindBlock);
	AddBlockIfAny(Root, Module.SymtabBlock);
	for (FPermuteFunction& Body : Module.Bodies)
	{
		AddBlock(Root, Body.Block);
	}

	for (LLVMBlock* Other : Module.OtherBlocks)
	{
		AddBlock(Root, Other);
	}
}

bool FShaderRuntimeModulePermutingDXIL::Permute(LLVMBlock& Root, FPermuteSidecar& Sidecar)
{
	FPermuteModule Module;
	Module.Arena = &FBitcodeArena::Get();
	if (!DecodeModule(Root, Module))
	{
		return false;
	}

	DecodeTypes(Module);
	for (int32 i = 0; i < Module.Types.Num(); i++)
	{
		RecordPointerType(Module, i);
	}

	Module.FunctionReturns.SetNumZeroed(Module.Types.Num());

	DecodeConstants(*Module.ConstantBlock, Module);
	DecodeMetadata(Module);

	TPermuteArray<uint32> ModuleValueTypes;
	BuildModuleValueTypes(Module, ModuleValueTypes);
	if (!DecodeFunctions(Module, ModuleValueTypes, Sidecar))
	{
		return false;
	}

	FPermuteEnumerator Enumerator;
	Enumerator.Module = &Module;
	Enumerator.TypeMap.SetNumZeroed(Module.Types.Num());
	Enumerator.ValueMap.SetNumZeroed(Module.ModuleValueCount + Module.Constants.Num());
	Enumerator.ConstantTypesDone.SetNumZeroed(Module.Constants.Num());
	Enumerator.CollectStamp.SetNumZeroed(Module.ModuleValueCount + Module.Constants.Num());
	Enumerator.CollectCount.SetNumUninitialized(Module.ModuleValueCount + Module.Constants.Num());
	Enumerator.CollectStart.Reserve(Module.Bodies.Num() + 1);
	Enumerator.MetadataMap.SetNumZeroed(Module.Metadata.Num());

	TPermuteArray<FPermuteFunctionLayout> Layouts;
	EnumerateModule(Enumerator, Module, ModuleValueTypes, Layouts);

	// Types that nothing enumerated still need a slot, keep them in their old order at the end
	for (int32 i = 0; i < Module.Types.Num(); i++)
	{
		if (Enumerator.TypeMap[i] == 0 || Enumerator.TypeMap[i] == ~0u)
		{
			Enumerator.TypeOrder.Add(i);
			Enumerator.TypeMap[i] = Enumerator.TypeOrder.Num();
		}
	}

	FPermuteRemap Remap;
	Remap.Types.SetNumUninitialized(Module.Types.Num());
	for (int32 i = 0; i < Enumerator.TypeOrder.Num(); i++)
	{
		Remap.Types[Enumerator.TypeOrder[i]] = i;
	}

	// Module values: globals, functions, aliases keep their ids, module constants follow in enumeration order
	Remap.Values.Init(~0u, Module.ModuleValueCount + Module.Constants.Num());
	TPermuteArray<FPermuteValueKey> ModuleConstants;
	for (int32 i = 0; i < Enumerator.Values.Num(); i++)
	{
		const FPermuteValueKey& Key = Enumerator.Values[i].Key;
		Remap.Values[Key.bConstant ? Module.ModuleValueCount + Key.Index : Key.Index] = i;
		if (Key.bConstant)
		{
			ModuleConstants.Add(Key);
		}
	}

	Remap.ModuleValueEnd = Enumerator.Values.Num();

	// Metadata that nothing enumerated keeps its old order at the end
	for (int32 i = 0; i < Module.Metadata.Num(); i++)
	{
		if (Enumerator.MetadataMap[i] == 0 || Enumerator.MetadataMap[i] == ~0u)
		{
			Enumerator.MetadataOrder.Add(i);
			Enumerator.MetadataMap[i] = Enumerator.MetadataOrder.Num();
		}
	}

	Remap.Metadata.SetNumUninitialized(Module.Metadata.Num());
	for (int32 i = 0; i < Enumerator.MetadataOrder.Num(); i++)
	{
		Remap.Metadata[Enumerator.MetadataOrder[i]] = i;
	}

	FPermuteLocalMap Locals;
	Locals.Values = Remap.Values;
	WriteBlockInfo(Module, TypeBits(Enumerator));
	WriteTypeBlock(Module, Enumerator, Remap);
	WriteConstantBlock(Module, *Module.ConstantBlock, ModuleConstants, Remap, Locals, true, Remap.ModuleValueEnd);
	WriteMetadataBlock(Module, Enumerator, Remap);
	WriteKindBlock(Module);
	if (Module.SymtabBlock)
	{
		WriteSymtab(Module, *Module.SymtabBlock, Remap, Locals);
	}

	for (int32 i = 0; i < Module.Bodies.Num(); i++)
	{
		WriteFunctionBlock(Module, Module.Bodies[i], Layouts[i], Remap, Locals);
	}

	WriteModuleRecords(Module, Remap);

	return true;
}

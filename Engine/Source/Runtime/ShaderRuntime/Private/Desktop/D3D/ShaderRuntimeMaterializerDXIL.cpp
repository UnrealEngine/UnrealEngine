// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "D3D/ShaderRuntimeMaterializerDXIL.h"
#include "DXBCShaderFormatHelper.h"
#include "GPUReshape/DXILPhysicalBlockScan.h"
#include "GPUReshape/DXBC/DXBCHeader.h"
#include "GPUReshape/DXBC/DXBCPhysicalBlockScan.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"
#include "ShaderRuntimeCommon.h"
#include "Compression/OodleDataCompression.h"
#include "HAL/IConsoleManager.h"
#include "GPUReshape/LLVM/LLVMBitStreamReader.h"
#include "GPUReshape/LLVM/LLVMBlockMetadata.h"
#include "GPUReshape/LLVM/LLVMRecordReader.h"
#include "D3D/Materialization/LLVMTableHandler.h"
#include "D3D/Materialization/LLVMUtils.h"
#include "ShaderRuntimeMaterializerDXILInternal.h"
#include "ShaderRuntimeClusteringDXIL.h"
#include "ShaderRuntimeColumnsDXIL.h"
#include "ShaderRuntimeColumnGroup.h"
#include "ShaderRuntimeStats.h"
#include "ShaderRuntimeModulePermutingDXIL.h"
#include "Hash/xxhash.h" 

/**
 * LLVM-DXIL Module De-Materialization through Canonicalization
 * 
 * LLVM-IR is functionally an interop format, which, by definition, needs to re-contextualize operations, typing, etc.
 * at code boundaries. While standard, it unfortunately means that we functionally duplicate the near-exact same context
 * across a multitude of shaders for no real good reason. So, the basic idea is to extract (de-materialize) this information
 * and share (canonicalize) it across a wealth of shaders. Each shader should only store what it itself does uniquely,
 * the rest can be inferred.
 *	  
 *   ? De-Materialization saves between 20-30% of typical shader byte-sizes, with a mean re-materialization cost of ~0.264ms. 
 * 
 * The idea itself is rather simple. Find all records that are likely to be summarized, move their contents to a shared table,
 * canonicalize their indices, and patch remaining references. Done!
 * 
 *   ... But, as usual, practice is always a bit more difficult, though doable.
 *
 * The single most important implementation detail is that we rely on LLVMs *implicit* references to said canonicalized records,
 * i.e., any particular type record, value record, etc. may not exist alone, nor do they carry semantic weight by themselves. But instead
 * they are referenced by function instructions, root metadata nodes, etc. i.e., if we keep the top-most references, the rest of the 
 * acyclic graph can be pulled in. With this, we can de-materialize most blocks and completely throw away any form of ordering information.
 *
 * Now, the downside to this is that the reconstructed module is not a 1:1 representation. Semantically they are identical by definition,
 * but the bit-code may be re-ordered slightly as the DAG references may not follow the same order. The memory wins are so good that this
 * is a no-brainer. Modules are instead validated by identical (DXIL, not BC) dissasembly.
 * 
 * The rest is mechanical, but important nonetheless:
 *
 *   1. Symmetric Canonical-Bias VBR Encoding
 *   
 *      The single most important thing is how we differentiate implicit references, i.e., is this index a canonical index? or something
 *      already in the module? And, the way we differentiate this has to be careful to not affect the variable bit rate encoding by too much.
 *      
 *      If we just encode a high bit somewhere it would result in excessive VBR chunking and waste considerable space. So, naturally, the best place
 *      to put such indices is right after the smallest possible numeric window. i.e.,
 *         0 | Reserved Value Space | Canonical Value Space | N
 *                                  ^
 *                                  - Canonical Bias
 *                                  
 *      The great thing is that we can determine what the smallest possible value space is, just iterate whichever block we are in,
 *      collect the value allocations, and there we go. We refer to this reserved space offset as the canonical bias. This bias
 *      is in fact serialized with the de-materialized module for safety.
 *      
 *      One very important bit is that this is efficient for another reason. Any canonical value index would logically appear before the
 *      block that is referencing it (* unless inlined), especially in case the of function references. As function local references are
 *      relative value indices, by putting such indices *after* the reserved range they are in practice symmetric in terms of overall VBR-chunk
 *      "overhead". This is assuming that the function block is uniformly referencing canonicals, which is likely true. But key point is, this
 *      indexing mechanism keeps the modified VBR operand overhead manageable.
 * 
 *   2. Two-pass materialization
 *   
 *      When a LLVM module is materialized, we of course need to patch the value indexing mechanisms to the *new* module. Within a
 *      single pass this is rather non-trivial, so we instead opt for a two-pass approach.
 *       - The first pass uses absolute indexing for materialized constructs, and leaves the existing *inline* indices intact
 *       - The second pass allocates the new indexing, properly accounting for the mix of old records and newly inserted records
 *       
 *      By carefully managing the indexing spaces (two in practice) instead of typical pointer chasing, we keep materialization fast.
 *
 *   3. Parallelism
 *   
 *		To enable parallelism typical canonical table building actually duplicate tables per-worker, with each de-materializing a unique
 *      set. Later, all tables are merged, each canonical form is merged by their structural type identity instead of any kind of indexing.
 *      
 *   4. Budgeting and Pruning
 *   
 *      Each canonical table is allowed a certain budget in MBs. After the canonical table has been built, it's pruned by selecting the most
 *      impactful records (i.e., how much they save in practice), te rest are thrown out.
 *      With this, we need to apply dematerialization once more to account for the *actual* accepted canonical forms. This is trivial.
 *
 * Pending items:
 *   - TODO: Canonical RID is huge, reduce it
 *   - TODO: Redundant canonical bias header emitting
 *   - TODO: Remove dead blocks?
 *   - TODO: Pre-stitch pass during archival?
 *   - TODO: Wasteful SetType handling
 *   - TODO: Do a pass on preallocations
 *   - TODO: Actual ordinality
 */

static TAutoConsoleVariable<float> CVarDXILMaterializerBudgetMB(
	TEXT("r.ShaderRuntime.Materializer.DXIL.BudgetMB"),
	1.0f,
	TEXT("Memory budget in MB for the canonical materialization table. ")
	TEXT("Entries that don't fit within the budget are left inline per-shader."),
	ECVF_Default
);

static TAutoConsoleVariable<bool> CVarDXILMaterializerClusteringVerify(
	TEXT("r.ShaderRuntime.Materializer.DXIL.ClusteringVerify"),
	false,
	TEXT("Expand every clustered function block on dematerialization and compare it with the original records"),
	ECVF_Default
);

static TAutoConsoleVariable<float> CVarDXILMaterializerShapeBudgetMB(
	TEXT("r.ShaderRuntime.Materializer.DXIL.ShapeBudgetMB"),
	4.0f,
	TEXT("Budget in MB for the clustering shape table"),
	ECVF_Default
);

static TAutoConsoleVariable<float> CVarDXILMaterializerShapeMinGain(
	TEXT("r.ShaderRuntime.Materializer.DXIL.ShapeMinGain"),
	4.0f,
	TEXT("Bytes a shape must save over the sample per resident table byte to be admitted"),
	ECVF_Default
);

static TAutoConsoleVariable<float> CVarDXILMaterializerPartsBudgetMB(
	TEXT("r.ShaderRuntime.Materializer.DXIL.PartsBudgetMB"),
	4.0f,
	TEXT("Budget in MB for the deduplicated DXBC container parts table"),
	ECVF_Default
);

/** Standard DXIL Triple */
constexpr const char* LLVMDXILTargetTriple = "dxil-ms-dx";

/** Metadata record operand self-reference */
static constexpr uint32 MetadataRecordSelfReference = UINT32_MAX;

/** Intermediate non-canonical bit allocation */
static constexpr uint32 ValueRecordNonCanonicalBit = 1u << 31;

/** Unique identifiers for canonical header records */
static constexpr uint32 CanonicalKindHeaderRecordId    = 318373;
static constexpr uint32 CanonicalKindListRecordId      = 318374;

/** Separates kind names inside a kind list symbol */
static constexpr ANSICHAR KindListSeparator = '\n';

/** TODO: Why is this separate from the above? */
static constexpr uint64_t OperandCanonicalBit = 1ull << 63;
static constexpr uint64_t OperandCanonicalMask = ~OperandCanonicalBit;

/** To differentiate between inline symbols, we append a VBR6-friendly terminator */
static constexpr uint32 SymbolInlineTerminator = 1;

struct FDematerializationValueHeads
{
	/** Local head of the inline values, i.e., not de-materialized */
	uint32 LinearDematerializedValueAllocator = 0;
	
	/** The current bias used to differentiate local value indexing from canonical value indexing */
	uint32 CanonicalBias = 0;
};

struct FDematerializationTableContext
{
	/** Assigned block for emitting */
	LLVMBlock* Block = nullptr;
	
	/** All linearly allocated values */
	TArray<FMaterializationValue> Values;
	
	/** All operands pending resolving */
	TArray<FMaterializationUnresolvedOperand> UnresolvedOperands;
	
	/** All heads used for indexing */
	FDematerializationValueHeads ValueHeads;
};

struct FDematerializationTypeTableContext : FDematerializationTableContext
{
	/** Name pending assignment */
	FAnsiString PendingName;
	
	/** Mask representing which types that "value carry", i.e., whose dependent records will conditionally allocate a value from */
	TBitArray<> TypeValueCarryMask;

	/** Parameter count per type */
	TArray<uint32> TypeParameterCounts;
};

struct FDematerializationMetaTableContext : FDematerializationTableContext
{
	/** Name pending assignment */
	FAnsiString PendingName;
};

struct FModuleDematerializationContext
{
	/** Canonical table being de-materialized to */
	FShaderRuntimeMaterializerDXIL::FCanonicalTable* Table = nullptr;
    
	/** Shared allocator for records */
	LinearBlockAllocator<sizeof(uint64_t) * 1024u> RecordAllocator{FBitcodeArena::Get()};
	
	/** Child tables */
	FDematerializationTypeTableContext TypeTable;
	FDematerializationTableContext     ValueTable;
	FDematerializationMetaTableContext MetaTable;
	FDematerializationTableContext     KindTable;

	/** Parameter count per function body */
	TArray<uint32> FunctionBodyParameterCounts;

	/** Function bodies dematerialized so far */
	int32 DematerializedFunctionBodies = 0;

	/** Values of the migrated constants per function body */
	TMap<LLVMBlock*, TArray<FMaterializationValue>> FunctionConstantValues;
};

template<typename T, typename A>
static void ResizeDefaultPOD(TArray<T, A>& Array, int32 Size, const T& Default)
{
	int32 Before = Array.Num();
	Array.SetNumUninitialized(Size);
	
	if (Size > Before)
	{
		std::fill_n(Array.GetData() + Before, Size - Before, Default);
	}
}

static void PackOperandRange(TConstArrayView<uint64_t> Operands, TArray<uint8>& BitRange)
{
	DXStream Stream;
	LLVMBitStreamWriter Writer(Stream);
	
	Writer.VBR<uint32>(Operands.Num(), 4);
	
	for (uint64_t Operand : Operands)
	{
		Writer.VBR<uint64_t>(Operand, 6);
	}
	
	BitRange.Append(Stream.GetMutableData(), Stream.GetByteSize());
}

static uint32 GetOperandRangeCount(TConstArrayView<uint8> BitRange)
{
	LLVMBitStreamReader Reader(BitRange.GetData(), BitRange.Num());
	return Reader.VBR<uint32>(4);
}

namespace Indexing
{
	static uint64_t EncodeCanonicalValue(FDematerializationTableContext& Table, uint64_t Index)
	{
		// All canonical indices are effectively just v+bias, this results in roughly symmetric VBRs
		// See summary for details
		return Index + Table.ValueHeads.CanonicalBias;
	}

	static uint32_t EncodeValue(FDematerializationTableContext& Table, const FMaterializationValue& Value)
	{
		// If runtime, use the inline value index
		if (Value.Type == EMaterializationValueType::Runtime)
		{
			return Value.ValueIndex;
		}
	
		// Otherwise we need to encode it
		return EncodeCanonicalValue(Table, Value.ValueIndex);
	}

	static uint32_t EncodeValue(FDematerializationTableContext& Table, uint32_t ValueIndex)
	{
		FMaterializationValue& Value = Table.Values[ValueIndex];
		return EncodeValue(Table, Value);
	}

	static LLVMRecord CreateRecord(FModuleDematerializationContext& Context)
	{
		// Store all the canonical biases for local value indexing
		LLVMRecord HeaderRecord;
		HeaderRecord.id = CanonicalGenericHeaderRecordId;
		HeaderRecord.opCount = 3;
		HeaderRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(HeaderRecord.opCount);
		HeaderRecord.ops[0] = Context.TypeTable.ValueHeads.CanonicalBias;
		HeaderRecord.ops[1] = Context.ValueTable.ValueHeads.CanonicalBias;
		HeaderRecord.ops[2] = Context.MetaTable.ValueHeads.CanonicalBias;
		return HeaderRecord;
	}

	static void HandleRecord(FModuleMaterializationContext& Context, const LLVMRecord& Record)
	{
		// Read back the biases
		Context.TypeTable.ValueHeads.CanonicalBias  = Record.ops[0];
		Context.ValueTable.ValueHeads.CanonicalBias = Record.ops[1];
		Context.MetaTable.ValueHeads.CanonicalBias  = Record.ops[2];
	}
}

static uint16 NarrowCanonicalRecordId(uint32 Id)
{
	check(Id <= MAX_uint16);
	return static_cast<uint16>(Id);
}

static void DecodeCanonicalOperands(TConstArrayView<uint8> BitRange, TArray<uint64_t>& Operands, uint32& OutOffset, uint32& OutCount)
{
	OutOffset = static_cast<uint32>(Operands.Num());
	OutCount = GetOperandRangeCount(BitRange);

	int32 First = Operands.AddUninitialized(static_cast<int32>(OutCount));
	UnpackOperandRange(BitRange, Operands.GetData() + First);
}

static void DecodeCanonicalName(const FAnsiString& Name, TArray<ANSICHAR>& Names, uint32& OutOffset, uint16& OutLength)
{
	check(Name.Len() <= MAX_uint16);
	OutOffset = static_cast<uint32>(Names.Num());
	OutLength = static_cast<uint16>(Name.Len());
	Names.Append(*Name, Name.Len());
}

static void WidenCanonicalName(const ANSICHAR* Name, uint32 Length, uint64_t* Out)
{
	for (uint32 i = 0; i < Length; i++)
	{
		Out[i] = static_cast<uint64_t>(Name[i]);
	}
}

static void DecodeCanonicalRecord(const FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedRecord& Record, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalFunctionRecord>& Bucket, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalFunctionRecord& Decoded)
{
	DecodeCanonicalOperands(Record.BitRange, Bucket.Operands, Decoded.OperandOffset, Decoded.OperandCount);
}

static void DecodeCanonicalRecord(const FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedTypeRecord& Record, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalNamedRecord>& Bucket, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalNamedRecord& Decoded)
{
	Decoded.Id = NarrowCanonicalRecordId(Record.Id);
	DecodeCanonicalOperands(Record.BitRange, Bucket.Operands, Decoded.OperandOffset, Decoded.OperandCount);
	DecodeCanonicalName(Record.OptionalName, Bucket.Names, Decoded.NameOffset, Decoded.NameLength);
}

static void DecodeCanonicalRecord(const FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedConstantRecord& Record, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalConstantRecord>& Bucket, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalConstantRecord& Decoded)
{
	Decoded.Id = NarrowCanonicalRecordId(Record.Id);
	Decoded.CanonicalType = Record.CanonicalType;
	DecodeCanonicalOperands(Record.BitRange, Bucket.Operands, Decoded.OperandOffset, Decoded.OperandCount);
}

static void DecodeCanonicalRecord(const FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedMetadataRecord& Record, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalNamedRecord>& Bucket, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalNamedRecord& Decoded)
{
	Decoded.Id = NarrowCanonicalRecordId(Record.Id);
	DecodeCanonicalOperands(Record.BitRange, Bucket.Operands, Decoded.OperandOffset, Decoded.OperandCount);
	DecodeCanonicalName(Record.OptionalName, Bucket.Names, Decoded.NameOffset, Decoded.NameLength);
}

static void DecodeCanonicalRecord(const FShaderRuntimeMaterializerDXIL::LLVMCanonicalSymbol& Record, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalSymbolRecord>& Bucket, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalSymbolRecord& Decoded)
{
	DecodeCanonicalName(Record.Name, Bucket.Names, Decoded.NameOffset, Decoded.NameLength);
}

template<typename TCanonical, typename TDecoded>
static void DecodeCanonicalBucket(const FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedBucket<TCanonical>& Bucket, FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<TDecoded>& Decoded)
{
	Decoded.Reset();
	Decoded.Records.SetNum(Bucket.Records.Num());

	for (int32 i = 0; i < Bucket.Records.Num(); i++)
	{
		DecodeCanonicalRecord(Bucket.Records[i], Decoded, Decoded.Records[i]);
	}

	Decoded.Operands.Shrink();
	Decoded.Names.Shrink();
}

template<typename TDecoded>
static void AccumulateDecodedBucket(const FShaderRuntimeMaterializerDXIL::LLVMDecodedCanonicalBucket<TDecoded>& Bucket, int32& RecordCount, int32& OperandCount, int32& NameCount, uint64& AllocatedBytes)
{
	RecordCount += Bucket.Records.Num();
	OperandCount += Bucket.Operands.Num();
	NameCount += Bucket.Names.Num();
	AllocatedBytes += Bucket.Records.GetAllocatedSize() + Bucket.Operands.GetAllocatedSize() + Bucket.Names.GetAllocatedSize();
}

static void BuildDecodedCanonicalView(FShaderRuntimeMaterializerDXIL::FCanonicalTable* Table)
{
	DecodeCanonicalBucket(Table->CanonicalType, Table->DecodedType);
	DecodeCanonicalBucket(Table->CanonicalConstant, Table->DecodedConstant);
	DecodeCanonicalBucket(Table->CanonicalMetadata, Table->DecodedMetadata);
	DecodeCanonicalBucket(Table->CanonicalModuleFunctions, Table->DecodedModuleFunctions);
	DecodeCanonicalBucket(Table->CanonicalSymbols, Table->DecodedSymbols);

	int32 RecordCount = 0;
	int32 OperandCount = 0;
	int32 NameCount = 0;
	uint64 AllocatedBytes = 0;
	AccumulateDecodedBucket(Table->DecodedType, RecordCount, OperandCount, NameCount, AllocatedBytes);
	AccumulateDecodedBucket(Table->DecodedConstant, RecordCount, OperandCount, NameCount, AllocatedBytes);
	AccumulateDecodedBucket(Table->DecodedMetadata, RecordCount, OperandCount, NameCount, AllocatedBytes);
	AccumulateDecodedBucket(Table->DecodedModuleFunctions, RecordCount, OperandCount, NameCount, AllocatedBytes);
	AccumulateDecodedBucket(Table->DecodedSymbols, RecordCount, OperandCount, NameCount, AllocatedBytes);

	UE_LOGF(LogShaderRuntime, Display, "Decoded canonical view: %d records, %d operands, %d name characters, %.2f MiB", RecordCount, OperandCount, NameCount, static_cast<double>(AllocatedBytes) / (1024.0 * 1024.0));
}

namespace Dematerialize
{
	/** Standard type, absolute indexed */
	static void TypeHandler(FModuleDematerializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset)
	{
		uint32 Value = Indexing::EncodeValue(Ctx.TypeTable, Record.Op32(RecordOffset));
		Record.ops[RecordOffset] = Value;
		RecordOffset++;
	}
	
	/** Standard relative (non-signed) value, with forward reference support */
	static void RelativeValueHandler(FModuleDematerializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, uint32 AnchorDemat, bool bWithForwardType)
	{
		uint32_t Ref = Record.Op32(RecordOffset);
	
		// Resolved?
		if (Ref <= Anchor)
		{
			uint32 AbsoluteIndex = Anchor - Ref;
		
			FMaterializationValue& Value = Ctx.ValueTable.Values[AbsoluteIndex];
			switch (Value.Type)
			{
			case EMaterializationValueType::Canonical:
				// Encode the canonical index
				Record.ops[RecordOffset] = Indexing::EncodeCanonicalValue(Ctx.ValueTable, Value.ValueIndex);
				break;
			case EMaterializationValueType::Runtime:
				// Keep the index as is, but in demat space
				Record.ops[RecordOffset] = AnchorDemat - Value.ValueIndex;
				checkSlow(AnchorDemat >= Value.ValueIndex);
				break;
			}
		
			RecordOffset++;
		}
		else
		{
			// Unresolved may only reference *forward* function locals, so keep it as is
			Record.ops[RecordOffset] = Ref;
			RecordOffset++;
		
			// Unresolved always followed by a type
			if (bWithForwardType)
			{
				TypeHandler(Ctx, Record, RecordOffset);
			}
		}
	}
	
	/** Standard absolute value */
	static void AbsoluteValueHandler(FModuleDematerializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, uint32 AnchorDemat)
	{
		uint32_t AbsoluteIndex = Record.Op32(RecordOffset);
	
		// Resolved?
		if (AbsoluteIndex <= Anchor)
		{
			FMaterializationValue& Value = Ctx.ValueTable.Values[AbsoluteIndex];
			switch (Value.Type)
			{
			case EMaterializationValueType::Canonical:
				// Encode the canonical index
				Record.ops[RecordOffset] = Indexing::EncodeCanonicalValue(Ctx.ValueTable, Value.ValueIndex);
				break;
			case EMaterializationValueType::Runtime:
				// Keep the index as is, but in demat space
				Record.ops[RecordOffset] = Value.ValueIndex;
				break;
			}
		
			RecordOffset++;
		}
		else
		{
			// Unresolved may only reference *forward* function locals, so keep it as is in demat-space
			uint32_t Offset = AbsoluteIndex - Anchor;
			Record.ops[RecordOffset] = AnchorDemat + Offset;
			RecordOffset++;
		}
	}

	/** Standard signed (implicitly relative) value */
	static void SignedValueHandler(FModuleDematerializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, uint32 AnchorDemat)
	{
		int64 RefSigned = DecodeSigned(Record.Op32(RecordOffset));
	
		// Always rotated from the current anchor
		uint32 AbsoluteIndex;
		if (RefSigned < 0) {
			AbsoluteIndex = Anchor + static_cast<uint32_t>(-RefSigned);
		} else {
			AbsoluteIndex = Anchor - static_cast<uint32_t>(RefSigned);
		}
	
		FMaterializationValue& Value = Ctx.ValueTable.Values[AbsoluteIndex];
		switch (Value.Type)
		{
		case EMaterializationValueType::Canonical:
			// Encode the canonical index
			// TODO: This is a bit hacky no?
			Record.ops[RecordOffset] = Indexing::EncodeCanonicalValue(Ctx.ValueTable, Value.ValueIndex) << 1;
			break;
		case EMaterializationValueType::Runtime:
			// Keep the index as is, but in demat space
			Record.ops[RecordOffset] = EncodeSigned(static_cast<int64_t>(AnchorDemat) - static_cast<int64_t>(Value.ValueIndex));
			break;
		}
	
		RecordOffset++;
	}
}

namespace Materialize
{
	/** Standard type, absolute indexed */
	static void TypeHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, auto&& MaterializeType)
	{
		uint32 Ref = Record.Op32(RecordOffset);
	
		// If canonical, pull it in
		if (Indexing::IsCanonical(Ctx.TypeTable, Ref))
		{
			uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Ctx.TypeTable, Ref);
			uint32 Absolute = MaterializeType(CanonicalIndex);
			Record.ops[RecordOffset] = Absolute;
		}
		else
		{
			// Stitching handles this
			Record.ops[RecordOffset] |= ValueRecordNonCanonicalBit;
		}
	
		RecordOffset++;
	}
	
	/** Standard relative (non-signed) value, with forward reference support */
	static void RelativeValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, bool bForwardType, auto&& MaterializeConstant, auto&& MaterializeType)
	{
		uint32_t Ref = Record.Op32(RecordOffset);
	
		// If canonical, pull it in
		if (Indexing::IsCanonical(Ctx.ValueTable, Ref))
		{
			uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Ctx.ValueTable, Ref);
			uint32 Absolute = MaterializeConstant(CanonicalIndex);
			Record.ops[RecordOffset] = Absolute | OperandCanonicalBit;
			RecordOffset++;
		}
		else
		{
			// Unresolved?
			if (Ref <= Anchor)
			{
				// Handled by stitching
				RecordOffset++;
			}
			else
			{
				// Handled by stitching
				RecordOffset++;
		
				// Unresolved always followed by a type
				if (bForwardType)
				{
					TypeHandler(Ctx, Record, RecordOffset, MaterializeType);
				}
			}
		}
	}

	/** Standard absolute value */
	static void AbsoluteValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, auto&& MaterializeConstant)
	{
		uint32_t Ref = Record.Op32(RecordOffset);
	
		// If canonical, pull it in
		if (Indexing::IsCanonical(Ctx.ValueTable, Ref))
		{
			uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Ctx.ValueTable, Ref);
			uint32 Absolute = MaterializeConstant(CanonicalIndex);
			Record.ops[RecordOffset] = Absolute | OperandCanonicalBit;
			RecordOffset++;
		}
		else
		{
			// Handled by stitching
			RecordOffset++;
		}
	}

	/** Standard signed (implicitly relative) value */
	static void SignedValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, auto&& MaterializeConstant)
	{
		uint32_t Ref = Record.Op32(RecordOffset);
	
		// If canonical, pull it in
		if (Indexing::IsCanonical(Ctx.ValueTable, Ref >> 1))
		{
			uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Ctx.ValueTable, Ref >> 1);
			uint32 Absolute = MaterializeConstant(CanonicalIndex);
			Record.ops[RecordOffset] = Absolute | OperandCanonicalBit;
			RecordOffset++;
		}
		else
		{
			// Handled by stitching
			RecordOffset++;
		}
	}
}

namespace Stitch
{
	/** Records one operand for the exact layout */
	static FORCEINLINE void SidecarMark(FModuleMaterializationContext& Ctx, FPermuteInstruction& Instruction, uint32 Operand, EPermuteOperand Kind, uint32 Value, bool bForward)
	{
		FPermuteSidecar& Sidecar = *Ctx.Sidecar;
		Sidecar.Operands[Instruction.OperandOffset + Operand] = MakePermuteOperand(Value, Kind, bForward);
		if (Kind == EPermuteOperand::Type || Kind == EPermuteOperand::AbsoluteValue || Value < Ctx.SidecarInstructionBase)
		{
			if (Operand >= static_cast<uint32>(GPermuteMaskOps))
			{
				Instruction.bWideRewrite = 1;
			}
			else
			{
				Instruction.RewriteMask |= 1u << Operand;
			}
		}

		if (Kind == EPermuteOperand::Type)
		{
			// The last type operand of these kinds is the result type
			switch (static_cast<LLVMFunctionRecord>(Instruction.Id))
			{
				case LLVMFunctionRecord::InstCast:
				case LLVMFunctionRecord::InstLoad:
				case LLVMFunctionRecord::InstPhi:
					Instruction.ResultType = Value;
					break;
				default:
					break;
			}

			return;
		}

		if (Operand >= static_cast<uint32>(GPermuteMaskOps))
		{
			Instruction.bWideOps = true;
		}
		else if (Value >= Sidecar.ModuleValueCount && Value < Sidecar.ConstantEnd)
		{
			Instruction.ConstantMask |= 1u << Operand;
		}
		else if (Value >= Sidecar.ConstantEnd && bForward)
		{
			Instruction.ForwardMask |= 1u << Operand;
		}
	}

	/** Standard type, absolute indexed */
	static void TypeHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset)
	{
		uint32 Ref = Record.ops[RecordOffset];

		// Pass to the appropriate remap
		if (Ref & ValueRecordNonCanonicalBit)
		{
			Record.ops[RecordOffset] = Ctx.TypeTable.ValueRemap[Ref & ~ValueRecordNonCanonicalBit];
		}
		else
		{
			Record.ops[RecordOffset] = Ctx.TypeTable.CanonicalRemap[Ref];
		}

		if (Ctx.SidecarCurrent)
		{
			SidecarMark(Ctx, *Ctx.SidecarCurrent, RecordOffset, EPermuteOperand::Type, static_cast<uint32>(Record.ops[RecordOffset]), false);
		}

		RecordOffset++;
	}

	/** Standard metadata, absolute indexed */
	static void MetadataHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset)
	{
		uint32 Ref = Record.ops[RecordOffset];

		// Pass to the appropriate remap
		if (Ref & ValueRecordNonCanonicalBit)
		{
			Record.ops[RecordOffset] = Ctx.MetaTable.ValueRemap[Ref & ~ValueRecordNonCanonicalBit];
		}
		else
		{
			Record.ops[RecordOffset] = Ctx.MetaTable.CanonicalRemap[Ref];
		}

		RecordOffset++;
	}

	/** Standard kind, absolute indexed */
	static void KindHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset)
	{
		uint32 Ref = Record.ops[RecordOffset];

		// Pass to the appropriate remap
		if (Ref & ValueRecordNonCanonicalBit)
		{
			Record.ops[RecordOffset] = Ctx.KindTable.ValueRemap[Ref & ~ValueRecordNonCanonicalBit];
		}
		else
		{
			Record.ops[RecordOffset] = Ctx.KindTable.CanonicalRemap[Ref];
		}

		RecordOffset++;
	}

	/** Standard relative (non-signed) value, with forward reference support */
	static void RelativeValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, uint32 AnchorDemat, bool bWithForwardType)
	{
		uint64_t Ref = Record.ops[RecordOffset];
		const EPermuteOperand Kind = bWithForwardType ? EPermuteOperand::Value : EPermuteOperand::ValueNoType;

		// Pass to the appropriate remap
		if (Ref & OperandCanonicalBit)
		{
			uint32 CanonicalIndex = Ref & OperandCanonicalMask;
			const uint32 Absolute = Ctx.ValueTable.CanonicalRemap[CanonicalIndex];
			Record.ops[RecordOffset] = Anchor - Absolute;
			if (Ctx.SidecarCurrent)
			{
				SidecarMark(Ctx, *Ctx.SidecarCurrent, RecordOffset, Kind, Absolute, false);
			}

			RecordOffset++;
		}
		else
		{
			// If resolved, remap it immediately
			if (Ref <= AnchorDemat)
			{
				uint32 Absolute = AnchorDemat - Ref;
				Absolute = Ctx.ValueTable.ValueRemap[Absolute];

				// Stitch operand
				Record.ops[RecordOffset] = Anchor - Absolute;
				if (Ctx.SidecarCurrent)
				{
					SidecarMark(Ctx, *Ctx.SidecarCurrent, RecordOffset, Kind, Absolute, Absolute >= Anchor);
				}

				RecordOffset++;
			}
			else
			{
				// Otherwise, this is a forward reference
				uint32_t Absolute = AnchorDemat + DecodeForward(Ref);
				Record.ops[RecordOffset] = Absolute;

				// Map the absolute index to the relative reference later
				Ctx.ValueTable.UnresolvedOperands.Add({
					.Record = &Record,
					.RecordOffset = RecordOffset,
					.Anchor = Anchor,
					.AnchorDemat = AnchorDemat,
					.bIsSigned = false,
					.bWithType = bWithForwardType,
					.SidecarInstruction = Ctx.SidecarInstruction
				});
				RecordOffset++;

				// Unresolved always followed by a type
				if (bWithForwardType)
				{
					TypeHandler(Ctx, Record, RecordOffset);
				}
			}
		}
	}

	/** Standard signed (implicitly relative) value */
	static void SignedValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, uint32 AnchorDemat)
	{
		uint64_t Ref = Record.ops[RecordOffset];

		// Pass to the appropriate remap
		if (Ref & OperandCanonicalBit)
		{
			uint32 Absolute = Ctx.ValueTable.CanonicalRemap[Ref & OperandCanonicalMask];
			Record.ops[RecordOffset] = EncodeSigned(static_cast<int64_t>(Anchor) - static_cast<int64_t>(Absolute));
			if (Ctx.SidecarCurrent)
			{
				SidecarMark(Ctx, *Ctx.SidecarCurrent, RecordOffset, EPermuteOperand::SignedValue, Absolute, false);
			}

			RecordOffset++;
		}
		else
		{
			int64_t RefSigned = DecodeSigned(Ref);

			// Always rotated from the current anchor
			uint32_t Absolute;
			if (RefSigned < 0) {
				Absolute = AnchorDemat + static_cast<uint32_t>(-RefSigned);
			} else {
				Absolute = AnchorDemat - static_cast<uint32_t>(RefSigned);
			}

			// This is out of convenience, store it absolute and resolve it later
			// This is just used for Phi instructions, which are usually unresolved anyway
			// TODO: Could mirror the above, check if it's resolved?
			Record.ops[RecordOffset] = Absolute;
			Ctx.ValueTable.UnresolvedOperands.Add({
				.Record = &Record,
				.RecordOffset = RecordOffset,
				.Anchor = Anchor,
				.AnchorDemat = AnchorDemat,
				.bIsSigned = true,
				.SidecarInstruction = Ctx.SidecarInstruction
			});
			RecordOffset++;
		}
	}

	/** Standard absolute value */
	static void AbsoluteValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset, uint32_t Anchor, uint32 AnchorDemat)
	{
		uint64_t Ref = Record.ops[RecordOffset];

		// Pass to the appropriate remap
		if (Ref & OperandCanonicalBit)
		{
			uint32 Absolute = Ctx.ValueTable.CanonicalRemap[Ref & OperandCanonicalMask];
			Record.ops[RecordOffset] = Absolute;
			if (Ctx.SidecarCurrent)
			{
				SidecarMark(Ctx, *Ctx.SidecarCurrent, RecordOffset, EPermuteOperand::AbsoluteValue, Absolute, false);
			}

			RecordOffset++;
		}
		else
		{
			// This is out of convenience, store it absolute and resolve it later
			// TODO: Could mirror the above, check if it's resolved?
			Ctx.ValueTable.UnresolvedAbsoluteOperands.Add({
				.Record = &Record,
				.RecordOffset = RecordOffset,
				.Anchor = Anchor,
				.AnchorDemat = AnchorDemat,
				.SidecarInstruction = Ctx.SidecarInstruction
			});
			RecordOffset++;
		}
	}

	namespace Resolve
	{
		/** Resolve absolute to relative indices */
		static void RelativeValueHandler(FModuleMaterializationContext& Ctx, const FMaterializationUnresolvedOperand& Unresolved)
		{
			LLVMRecord& Record = *Unresolved.Record;
			uint32_t Absolute = Record.Op32(Unresolved.RecordOffset);
			Absolute = Ctx.ValueTable.ValueRemap[Absolute];
			Record.ops[Unresolved.RecordOffset] = Unresolved.Anchor - Absolute;
			if (Unresolved.SidecarInstruction != INDEX_NONE)
			{
				SidecarMark(Ctx, Ctx.Sidecar->Instructions[Unresolved.SidecarInstruction], Unresolved.RecordOffset, Unresolved.bWithType ? EPermuteOperand::Value : EPermuteOperand::ValueNoType, Absolute, Absolute >= Unresolved.Anchor);
			}
		}

		/** Resolve absolute indices */
		static void AbsoluteValueHandler(FModuleMaterializationContext& Ctx, const FMaterializationUnresolvedOperand& Unresolved)
		{
			LLVMRecord& Record = *Unresolved.Record;
			uint32_t Absolute = Record.Op32(Unresolved.RecordOffset);
			Absolute = Ctx.ValueTable.ValueRemap[Absolute];
			Record.ops[Unresolved.RecordOffset] = Absolute;
			if (Unresolved.SidecarInstruction != INDEX_NONE)
			{
				SidecarMark(Ctx, Ctx.Sidecar->Instructions[Unresolved.SidecarInstruction], Unresolved.RecordOffset, EPermuteOperand::AbsoluteValue, Absolute, false);
			}
		}

		/** Resolve absolute to rotated/signed indices */
		static void SignedValueHandler(FModuleMaterializationContext& Ctx, const FMaterializationUnresolvedOperand& Unresolved)
		{
			LLVMRecord& Record = *Unresolved.Record;
			uint64_t Absolute = Record.ops[Unresolved.RecordOffset];
			Absolute = Ctx.ValueTable.ValueRemap[Absolute];
			Record.ops[Unresolved.RecordOffset] = EncodeSigned(static_cast<int64_t>(Unresolved.Anchor) - static_cast<int64_t>(Absolute));
			if (Unresolved.SidecarInstruction != INDEX_NONE)
			{
				SidecarMark(Ctx, Ctx.Sidecar->Instructions[Unresolved.SidecarInstruction], Unresolved.RecordOffset, EPermuteOperand::SignedValue, static_cast<uint32>(Absolute), Absolute >= Unresolved.Anchor);
			}
		}

		/** Resolve canonical absolute indices */
		static void CanonicalAbsoluteValueHandler(FModuleMaterializationContext& Ctx, LLVMRecord& Record, uint32_t& RecordOffset)
		{
			uint32 ValueIndex = Ctx.ValueTable.CanonicalRemap[Record.ops[RecordOffset]];
			Record.ops[RecordOffset] = ValueIndex;
			RecordOffset++;
		}
	}
}

FShaderRuntimeMaterializerDXIL::FShaderRuntimeMaterializerDXIL()
{
	
}

FShaderRuntimeMaterializerDXIL::~FShaderRuntimeMaterializerDXIL()
{
	
}

FShaderRuntimeMaterializerDXIL::FCanonicalTable::FCanonicalTable()
	: Cluster(MakeUnique<FLLVMClusterTable>())
{
}

void FShaderRuntimeMaterializerDXIL::FCanonicalTable::Clear()
{
	CanonicalType.Records.Empty();
	CanonicalType.Ids.Empty();

	CanonicalConstant.Records.Empty();
	CanonicalConstant.Ids.Empty();

	CanonicalMetadata.Records.Empty();
	CanonicalMetadata.Ids.Empty();

	CanonicalSymbols.Records.Empty();
	CanonicalSymbols.Ids.Empty();

	CanonicalModuleFunctions.Records.Empty();
	CanonicalModuleFunctions.Ids.Empty();

	CanonicalModuleFunctions.Records.Empty();
	CanonicalModuleFunctions.Ids.Empty();

	DecodedType.Reset();
	DecodedConstant.Reset();
	DecodedMetadata.Reset();
	DecodedModuleFunctions.Reset();
	DecodedSymbols.Reset();

	Cluster->Reset();
}

FShaderRuntimeCanonicalTable* FShaderRuntimeMaterializerDXIL::CreateCanonicalTable()
{
	auto* Table = new FCanonicalTable();
	LiveTables.Add(Table);
	return Table;
}

void FShaderRuntimeMaterializerDXIL::Merge(FShaderRuntimeCanonicalTable* Dest, TConstArrayView<FShaderRuntimeCanonicalTable*> Tables)
{
	FBitcodeArenaMark Mark(FBitcodeArena::Get());
	
	/**
	 * Merge a set of canonical tables by their identities, and re-write the referencing within
	 */
	UE_LOGF(LogShaderRuntime, Display, "Merging %u canonical tables", Tables.Num());
	
	// Just merge them serially
	for (int32 i = 0; i < Tables.Num(); i++)
	{
		// Diagnostic
		if (!(i % FMath::Max(1, Tables.Num() / 10)))
		{
			UE_LOGF(LogShaderRuntime, Display, "\tMerging %u/%u", i, Tables.Num());
		}
		
		Merge(
			static_cast<FCanonicalTable*>(Dest),
			static_cast<FCanonicalTable*>(Tables[i])
		);
	}
}

void FShaderRuntimeMaterializerDXIL::Discard(FShaderRuntimeCanonicalTable* Table)
{
	LiveTables.Remove(static_cast<FCanonicalTable*>(Table));
	delete Table;
}

inline constexpr SIZE_T GMaterializationHintUnitBytes = 64 * 1024;
inline constexpr uint32 GMaterializationHintOutputShift = 16;
inline constexpr uint32 GMaterializationHintUnitMask = 0xFFFF;
inline constexpr int32 GMaterializationGroupStreamReserveBytes = 64 * 1024;
inline constexpr float GMaterializationStreamReserveRatio = 2.0f;

static std::atomic<bool> GMaterializationHintClampLogged{false};

static uint32 PackMaterializationHint(SIZE_T ArenaBytes, SIZE_T OutputBytes)
{
	// Output units high, arena units low, rounded up and saturated; a nonzero output half marks the word as a hint
	const uint64 ArenaUnits = FMath::Min<uint64>((ArenaBytes + GMaterializationHintUnitBytes - 1) / GMaterializationHintUnitBytes, GMaterializationHintUnitMask);
	const uint64 OutputUnits = FMath::Clamp<uint64>((OutputBytes + GMaterializationHintUnitBytes - 1) / GMaterializationHintUnitBytes, 1, GMaterializationHintUnitMask);

	return static_cast<uint32>((OutputUnits << GMaterializationHintOutputShift) | ArenaUnits);
}

static bool UnpackMaterializationHint(uint32 Word, SIZE_T& OutArenaBytes, SIZE_T& OutOutputBytes)
{
	constexpr SIZE_T ClampBytes = 64 * 1024 * 1024;

	// The plain container version has an empty output half
	const uint32 OutputUnits = Word >> GMaterializationHintOutputShift;
	if (OutputUnits == 0)
	{
		return false;
	}

	OutArenaBytes = static_cast<SIZE_T>(Word & GMaterializationHintUnitMask) * GMaterializationHintUnitBytes;
	OutOutputBytes = static_cast<SIZE_T>(OutputUnits) * GMaterializationHintUnitBytes;

	// Corrupt hint?
	if (OutArenaBytes > ClampBytes || OutOutputBytes > ClampBytes)
	{
		if (!GMaterializationHintClampLogged.exchange(true))
		{
			UE_LOGF(LogShaderRuntime, Warning, "Materialization size hint of %llu arena and %llu output bytes clamped to %llu", static_cast<uint64>(OutArenaBytes), static_cast<uint64>(OutOutputBytes), static_cast<uint64>(ClampBytes));
		}

		OutArenaBytes = FMath::Min(OutArenaBytes, ClampBytes);
		OutOutputBytes = FMath::Min(OutOutputBytes, ClampBytes);
	}

	return true;
}

bool FShaderRuntimeMaterializerDXIL::Dematerialize(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* OpaqueTable, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out)
{
	return DematerializeModule(ShaderCode, static_cast<FCanonicalTable*>(OpaqueTable), Info, Out, nullptr);
}

bool FShaderRuntimeMaterializerDXIL::SurveyShapes(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* CommittedTable, FShaderRuntimeCanonicalTable* WorkerTable, const FShaderRuntimeMaterializationInfo& Info)
{
#if WITH_EDITORONLY_DATA
	// Each worker owns a census
	auto* Worker = static_cast<FCanonicalTable*>(WorkerTable);
	if (!Worker->Cluster->Census)
	{
		Worker->Cluster->Census = MakeUnique<FLLVMClusterCensus>();
	}

	// Surveying never writes the module back
	TArray<uint8> Unused;

	return DematerializeModule(ShaderCode, static_cast<FCanonicalTable*>(CommittedTable), Info, Unused, Worker);
#else
	return false;
#endif
}

bool FShaderRuntimeMaterializerDXIL::HasShapeTable(FShaderRuntimeCanonicalTable* OpaqueTable)
{
	const FCanonicalTable* Table = static_cast<const FCanonicalTable*>(OpaqueTable);

	return Table->Cluster->bCommitted && !Table->Cluster->Shapes.IsEmpty();
}

static bool FindCanonicalTypeBias(const LLVMBlock& Root, uint32& OutTypeBias)
{
	// The type table header carries the bias every function block numbers its types against
	for (const LLVMBlock* Block : Root.blocks)
	{
		if (!Block->Is(LLVMReservedBlock::Type))
		{
			continue;
		}

		for (const LLVMRecord& Record : Block->records)
		{
			if (Record.id == CanonicalGenericHeaderRecordId && Record.opCount >= 1)
			{
				OutTypeBias = static_cast<uint32>(Record.ops[0]);
				return true;
			}
		}
	}

	return false;
}

static void CollectInlineTypes(const LLVMBlock& Root, TArray<const LLVMRecord*, TArenaAllocator<>>& OutInlineTypes)
{
	// Inline type ids count the value carrying records of the dematerialized type table in order
	for (const LLVMBlock* Block : Root.blocks)
	{
		if (!Block->Is(LLVMReservedBlock::Type))
		{
			continue;
		}

		for (const LLVMRecord& Record : Block->records)
		{
			switch (Record.id)
			{
				case CanonicalGenericHeaderRecordId:
				case static_cast<uint32>(LLVMTypeRecord::StructName):
				case static_cast<uint32>(LLVMTypeRecord::NumEntry):
					break;
				default:
					OutInlineTypes.Add(&Record);
					break;
			}
		}
	}
}

static bool TypeRefIsVoid(const FShaderRuntimeMaterializerDXIL::FCanonicalTable& Table, const TArray<const LLVMRecord*, TArenaAllocator<>>& InlineTypes, uint32 TypeBias, uint32 TypeRef)
{
	// Type references in the dematerialized type table use the same bias split as the function blocks
	if (TypeRef >= TypeBias && TypeRef < UINT32_MAX / 2)
	{
		const int32 CanonicalIndex = static_cast<int32>(TypeRef - TypeBias);

		return Table.CanonicalType.Records.IsValidIndex(CanonicalIndex) && Table.CanonicalType.Records[CanonicalIndex].Id == static_cast<uint32>(LLVMTypeRecord::Void);
	}

	return InlineTypes.IsValidIndex(static_cast<int32>(TypeRef)) && InlineTypes[static_cast<int32>(TypeRef)]->id == static_cast<uint32>(LLVMTypeRecord::Void);
}

static bool InlineTypeHasValue(const FShaderRuntimeMaterializerDXIL::FCanonicalTable& Table, const TArray<const LLVMRecord*, TArenaAllocator<>>& InlineTypes, uint32 TypeBias, uint32 InlineId)
{
	if (!InlineTypes.IsValidIndex(static_cast<int32>(InlineId)))
	{
		return false;
	}

	// Non function types carry a value unless void, a function type carries its return type's
	const LLVMRecord& Type = *InlineTypes[static_cast<int32>(InlineId)];
	if (Type.id != static_cast<uint32>(LLVMTypeRecord::Function))
	{
		return Type.id != static_cast<uint32>(LLVMTypeRecord::Void);
	}

	if (Type.opCount < 2)
	{
		return false;
	}

	return !TypeRefIsVoid(Table, InlineTypes, TypeBias, Type.Op32(1));
}

static void ResolveCallValues(LLVMBlock& Function, const FShaderRuntimeMaterializerDXIL::FCanonicalTable& Table, const TArray<const LLVMRecord*, TArenaAllocator<>>& InlineTypes, uint32 TypeBias)
{
	// The scan does not know which calls return a value, answer like the materializer will
	for (LLVMRecord& Record : Function.records)
	{
		if (Record.id != static_cast<uint32>(LLVMFunctionRecord::InstCall) && Record.id != static_cast<uint32>(LLVMFunctionRecord::InstCall2))
		{
			continue;
		}

		if (Record.opCount <= GClusterCallFunctionTypeOperand)
		{
			continue;
		}

		// Canonical function types answer from the table, inline ones from the type block
		const uint32 TypeRef = Record.Op32(GClusterCallFunctionTypeOperand);
		if (TypeRef >= TypeBias && TypeRef < UINT32_MAX / 2)
		{
			const uint32 CanonicalIndex = TypeRef - TypeBias;
			Record.hasValue = Table.Cluster->FunctionTypeHasValue.IsValidIndex(static_cast<int32>(CanonicalIndex)) && Table.Cluster->FunctionTypeHasValue[static_cast<int32>(CanonicalIndex)];
		}
		else
		{
			Record.hasValue = InlineTypeHasValue(Table, InlineTypes, TypeBias, TypeRef);
		}
	}
}

bool FShaderRuntimeMaterializerDXIL::Cluster(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* OpaqueTable, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out)
{
	auto* Table = static_cast<FCanonicalTable*>(OpaqueTable);

	// Clustering needs a sealed shape table
	if (!Table->Cluster->bCommitted || !IsShaderRuntimeClusteringEnabled())
	{
		return false;
	}

	FBitcodeArena& Arena = FBitcodeArena::Get();
	FBitcodeArenaMark Mark(Arena);

	// Get the standard chunks
	FShaderFormatChunksDXBC Chunks;
	DecomposeShaderChunksDXBC(ShaderCode, Info.Frequency, Chunks);

	// Scan the DXBC container
	DXBCPhysicalBlockScan DXBCScan(Arena);
	if (!DXBCScan.Scan(Chunks.ShaderChunk.GetData(), Chunks.ShaderChunk.Num()))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to cluster, malformed DXBC chunks");
		return false;
	}

	// Must have a DXIL block
	DXBCPhysicalBlock* DXILBlock = DXBCScan.GetPhysicalBlock(DXBCPhysicalBlockType::DXIL);
	if (!DXILBlock)
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to cluster, no DXIL block");
		return false;
	}

	// Scan the dematerialized module
	DXILPhysicalBlockScan Scan(Arena);
	Scan.SetRecordByteAlignment(Info.bSourceByteAlignedRecords);
	if (!Scan.Scan(DXILBlock->ptr, DXILBlock->length))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to cluster, malformed LLVM module");
		return false;
	}

	LLVMBlock& Root = Scan.GetRoot();

	// Numbering the writer and reader share
	uint32 TypeBias = 0;
	if (!FindCanonicalTypeBias(Root, TypeBias))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to cluster, no dematerialized type table header");
		return false;
	}

	TArray<const LLVMRecord*, TArenaAllocator<>> InlineTypes;
	CollectInlineTypes(Root, InlineTypes);

	const bool bVerify = CVarDXILMaterializerClusteringVerify.GetValueOnAnyThread();

	// Cluster every function block
	for (LLVMBlock* Block : Root.blocks)
	{
		if (!Block->Is(LLVMReservedBlock::Function) || Block->records.IsEmpty())
		{
			continue;
		}

		ResolveCallValues(*Block, *Table, InlineTypes, TypeBias);

		// The function header is the last record and carries the value bias
		const LLVMRecord& Header = Block->records.Last();
		if (Header.id != CanonicalGenericHeaderRecordId || Header.opCount < 1)
		{
			UE_LOGF(LogShaderRuntime, Error, "Failed to cluster, function block without a dematerialized header");
			return false;
		}

		const FClusterNumbering Numbering{ TypeBias, static_cast<uint32>(Header.ops[0]) };
		if (!bVerify)
		{
			FShaderRuntimeClusteringDXIL::ClusterFunctionBlock(*Block, *Table->Cluster, Numbering, Info.bDestByteAlignedRecords);
			continue;
		}

		// Snapshot the plain records, cluster, then expand a copy and compare
		TArray<LLVMRecord, TArenaAllocator<>> OriginalRecords = Block->records;
		TArray<LLVMBlockElement, TArenaAllocator<>> OriginalElements = Block->elements;
		if (FShaderRuntimeClusteringDXIL::ClusterFunctionBlock(*Block, *Table->Cluster, Numbering, Info.bDestByteAlignedRecords))
		{
			FShaderRuntimeClusteringDXIL::VerifyFunctionBlock(OriginalRecords, OriginalElements, *Block, *Table->Cluster, TypeBias);
		}
	}

	// Container parts the table knows become tokens
	FShaderRuntimeClusteringDXIL::DedupeParts(DXBCScan, *Table->Cluster);

	// Stitch back into the DXIL block
	Scan.SetRecordByteAlignment(Info.bDestByteAlignedRecords);
	Scan.Stitch(DXILBlock->stream);

	DXStream Stream;
	Stream.Reserve(ShaderCode.Num());

	// Stitch the clustered module, signing is irrelevant here
	if (!DXBCScan.Stitch(Stream, false))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to cluster, malformed DXBC container");
		return false;
	}

	Out.Empty();

	// Re-compose the shader chunks
	Chunks.ShaderChunk = TConstArrayView<uint8>(Stream.GetData(), Stream.GetByteSize());
	ComposeShaderChunksDXBC(Chunks, Info.Frequency, Out);

	return true;
}

bool FShaderRuntimeMaterializerDXIL::DematerializeModule(const TConstArrayView<uint8>& ShaderCode, FCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out, FCanonicalTable* SurveyTable)
{
	FBitcodeArena& Arena = FBitcodeArena::Get();
	FBitcodeArenaMark Mark(Arena);

	// Get the standard chunks
	FShaderFormatChunksDXBC Chunks;
	DecomposeShaderChunksDXBC(ShaderCode, Info.Frequency, Chunks);

	// Setup shared context
	FModuleDematerializationContext Context;
	Context.Table = Table;

	// Try to scan the DXBC container
	DXBCPhysicalBlockScan DXBCScan(Arena);
	if (!DXBCScan.Scan(Chunks.ShaderChunk.GetData(), Chunks.ShaderChunk.Num()))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to dematerialize, malformed DXBC chunks");
		return false;
	}

	// Must have a DXIL block
	DXBCPhysicalBlock* DXILBlock = DXBCScan.GetPhysicalBlock(DXBCPhysicalBlockType::DXIL);
	if (!DXILBlock)
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to dematerialize, no DXIL block");
		return false;
	}

	// Scan the DXIL-LLVM module in its entirety
	DXILPhysicalBlockScan Scan(Arena);
	Scan.SetRecordByteAlignment(Info.bSourceByteAlignedRecords);
	if (!Scan.Scan(DXILBlock->ptr, DXILBlock->length))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to dematerialize, malformed LLVM module");
		return false;
	}

	LLVMBlock& Root = Scan.GetRoot();
	
	// Dematerialize types and sym-tabs up front for out-of-order resolves
	for (LLVMBlock* Block : Root.blocks)
	{
		switch (static_cast<LLVMReservedBlock>(Block->id))
		{
		default:
			break;
		case LLVMReservedBlock::Type:
			DematerializeTypeTableBlock(Context, Block);
			break;
		case LLVMReservedBlock::ValueSymTab:
			DematerializeSymbolTableBlock(Context, Block);
			break;
		}
	} 
	
	// Dematerialize in declaration order
	// We do this to maintain the LLVM value allocation ordering
	for (const LLVMBlockElement& Element : Root.elements)
	{
		if (Element.Is(LLVMBlockElementType::Block))
		{
			LLVMBlock* Block = Root.blocks[Element.id];
			
			switch (static_cast<LLVMReservedBlock>(Block->id))
			{
				default:
				{
					break;
				}
				case LLVMReservedBlock::Metadata:
				{
					DematerializeMetaTableBlock(Context, Block);
					break;
				}
				case LLVMReservedBlock::Function:
				{
					// Constants of all bodies migrate ahead of the first, in emission order
					if (Context.DematerializedFunctionBodies == 0)
					{
						DematerializeFunctionConstants(Context, Root);
					}

					DematerializeFunctionTableReferences(Context, Block);

#if WITH_EDITORONLY_DATA
					if (SurveyTable)
					{
						// Surveying sees the dematerialized function in place
						const FClusterNumbering Numbering{ Context.TypeTable.ValueHeads.CanonicalBias, Context.ValueTable.ValueHeads.CanonicalBias };
						FShaderRuntimeShapeCensusDXIL::SurveyFunction(*Block, *Table->Cluster, *SurveyTable->Cluster->Census, Numbering, Info.bDestByteAlignedRecords);
					}
#endif
					break;
				}
				case LLVMReservedBlock::Constants:
				{
					DematerializeConstantTableBlock(Context, Block);
					break;
				}
			}
		}
		else
		{
			LLVMRecord& Record = Root.records[Element.id];
			
			switch (static_cast<LLVMModuleRecord>(Record.id))
			{
				default:
				{
					break;
				}
				case LLVMModuleRecord::Function:
				{
					DematerializeModuleFunctionRecord(Context, Record);
					break;
				}
				case LLVMModuleRecord::GlobalVar:
				case LLVMModuleRecord::Alias:
				{
					// TODO: To avoid the log2 fixed encoding, just use the same repair mechanism
					Record.abbreviation.type = LLVMRecordAbbreviationType::None;
				
					// Add allocation
					Context.ValueTable.Values.Add(FMaterializationValue {
						EMaterializationValueType::Runtime,
						Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
					});
					
					uint32 RecordOffset = 0;
					Dematerialize::TypeHandler(Context, Record, RecordOffset);
					break;
				}
				case LLVMModuleRecord::DataLayout:
				{
					// TODO: To avoid the log2 fixed encoding, just use the same repair mechanism
					Record.abbreviation.type = LLVMRecordAbbreviationType::None;

					// Convert to canonical
					if (int32 CanonicalIndex = CanonicalizeSymbol(Context, RecordToAnsi(Record, 0)); CanonicalIndex != INDEX_NONE)
					{
						// No implicit reference, set as explicit
						Record.opCount = 1;
						Record.ops[0] = CanonicalIndex;
					}
					else
					{
						TerminateInlineSymbol(Context, Record);
					}
					break;
				}
			}
		}
	}
	
	// Remove the triple element, it will be re-added during materialization
	{
		int32 TripleIdx = Root.FindRecordElement(LLVMModuleRecord::Triple);
		checkf(TripleIdx != INDEX_NONE, TEXT("Missing target triple record"));

		const LLVMRecord& TripleRecord = Root.records[Root.elements[TripleIdx].id];
		checkf(RecordToAnsi(TripleRecord, 0) == LLVMDXILTargetTriple, TEXT("Unexpected target triple"));

		Root.elements.RemoveAt(TripleIdx);
	}
	
	// Deferred de-materialize globals
	for (LLVMRecord& Record : Root.records)
	{
		// Initializers are optional
		if (Record.Is(LLVMModuleRecord::GlobalVar) && Record.ops[2])
		{
			Record.ops[2] = Indexing::EncodeValue(Context.ValueTable, Record.Op32(2) - 1) + 1;
		}
	}
	
#if WITH_EDITORONLY_DATA
	// Surveying only observes, the part census runs before parts are selected
	if (SurveyTable)
	{
		SurveyTable->Cluster->Census->ModuleCount++;
		if (!Table->Cluster->bSelected)
		{
			FShaderRuntimeShapeCensusDXIL::SurveyParts(DXBCScan, *SurveyTable->Cluster->Census);
		}

		return true;
	}
#endif

	// Stitch back into the DXIL block
	Scan.SetRecordByteAlignment(Info.bDestByteAlignedRecords);
	Scan.Stitch(DXILBlock->stream);

	DXStream Stream;
	Stream.Reserve(ShaderCode.Num());

	// Stitch the de-materialized module
	// Signing is irrelevant here
	if (!DXBCScan.Stitch(Stream, false))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to dematerialize, malformed DXBC container");
		return false;
	}

	Out.Empty();
	
	// Re-compose the shader chunks
	// TODO: I wonder if we can somehow stitch in place?
	Chunks.ShaderChunk = TConstArrayView<uint8>(Stream.GetData(), Stream.GetByteSize());
	ComposeShaderChunksDXBC(Chunks, Info.Frequency, Out);
	
	// Stats
	Stats.ShaderByteCount += ShaderCode.Num();
	Stats.DematerializedShaderByteCount += Out.Num();

	return true;
}

bool FShaderRuntimeMaterializerDXIL::Materialize(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* OpaqueTable, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out)
{
	FBitcodeArena& Arena = FBitcodeArena::Get();
	FBitcodeArenaMark Mark(Arena);

	// Get the standard chunks
	FShaderFormatChunksDXBC Chunks;
	DecomposeShaderChunksDXBC(ShaderCode, Info.Frequency, Chunks);

	// The cook wrote the arena and output sizes into the container version field
	SIZE_T HintArenaBytes = 0;
	SIZE_T HintOutputBytes = 0;
	if (Chunks.ShaderChunk.Num() >= static_cast<int32>(sizeof(DXBCHeader)) && UnpackMaterializationHint(reinterpret_cast<const DXBCHeader*>(Chunks.ShaderChunk.GetData())->reserved, HintArenaBytes, HintOutputBytes))
	{
		Arena.Reserve(HintArenaBytes);
		Out.Reserve(static_cast<int32>(HintOutputBytes));
	}

	// Setup the shared context
	FModuleMaterializationContext Context;
	Context.Table = static_cast<FCanonicalTable*>(OpaqueTable);
	
	// Scan the DXBC-container
	DXBCPhysicalBlockScan DXBCScan(Arena);
	if (!DXBCScan.Scan(Chunks.ShaderChunk.GetData(), Chunks.ShaderChunk.Num()))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, malformed DXBC chunks");
		return false;
	}

	// Must have a DXIL block
	DXBCPhysicalBlock* DXILBlock = DXBCScan.GetPhysicalBlock(DXBCPhysicalBlockType::DXIL);
	if (!DXILBlock)
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, no DXIL block");
		return false;
	}

	// TODO: You could ignore some blocks

	// Scan the DXIL-LLVM module in its entirety
	DXILPhysicalBlockScan Scan(Arena);
	Scan.SetRecordByteAlignment(Info.bSourceByteAlignedRecords);
	if (!Scan.Scan(DXILBlock->ptr, DXILBlock->length))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, malformed LLVM module");
		return false;
	}

	DXStream Stream;
	if (!MaterializeScanned(Context, DXBCScan, Scan, Info, static_cast<int32>(ShaderCode.Num() * GMaterializationStreamReserveRatio), Stream))
	{
		return false;
	}

	Out.Reset();
	
	// Re-compose the shader chunks
	// TODO: I wonder if we can somehow stitch in place?
	Chunks.ShaderChunk = TConstArrayView<uint8>(Stream.GetData(), Stream.GetByteSize());
	ComposeShaderChunksDXBC(Chunks, Info.Frequency, Out);

	return true;
}

bool FShaderRuntimeMaterializerDXIL::MaterializeScanned(FModuleMaterializationContext& Context, DXBCPhysicalBlockScan& DXBCScan, DXILPhysicalBlockScan& Scan, const FShaderRuntimeMaterializationInfo& Info, int32 StreamReserveBytes, DXStream& Stream)
{
	SCOPE_CYCLE_COUNTER(STAT_ShaderRuntime_Materialize);
	TRACE_CPUPROFILER_EVENT_SCOPE(ShaderMaterialize);
	INC_DWORD_STAT(STAT_ShaderRuntime_ShadersMaterialized);
	constexpr uint32 ContainerVersion = 1;

	// Must have a DXIL block
	DXBCPhysicalBlock* DXILBlock = DXBCScan.GetPhysicalBlock(DXBCPhysicalBlockType::DXIL);
	if (!DXILBlock)
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, no DXIL block");
		return false;
	}

	// Tokens back into container parts
	FShaderRuntimeClusteringDXIL::RestoreParts(DXBCScan, *Context.Table->Cluster);

	// The materialized container carries the plain version again
	DXBCScan.header.reserved = ContainerVersion;

	LLVMBlock& Root = Scan.GetRoot();

	// Set the materialization emitter blocks
	Context.TypeTable.EmitterBlock  = Root.GetBlock(LLVMReservedBlock::Type);
	Context.ValueTable.EmitterBlock = Root.GetBlock(LLVMReservedBlock::Constants);
	Context.MetaTable.EmitterBlock  = Root.GetBlock(LLVMReservedBlock::Metadata);
	Context.KindTable.EmitterBlock  = Root.GetBlock(LLVMReservedBlock::Metadata);
	
	// First pass, materializes with absolute value indexing for new de-canonicalized records
	{
		// Parse in declaration order
		for (const LLVMBlockElement& Element : Root.elements)
		{
			if (Element.Is(LLVMBlockElementType::Block))
			{
				LLVMBlock* Block = Root.blocks[Element.id];
	
				switch (static_cast<LLVMReservedBlock>(Block->id))
				{
					default:
					{
						break;
					}
					case LLVMReservedBlock::Function:
					{
						// Clustered blocks expand before their records are materialized
						const FClusterExpandContext Expand{ Context.TypeTable.ValueHeads.CanonicalBias, &Context };
						if (FShaderRuntimeClusteringDXIL::IsClustered(*Block) && !FShaderRuntimeClusteringDXIL::ExpandFunctionBlock(*Block, *Context.Table->Cluster, Expand))
						{
							UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, malformed clustered function block");
							return false;
						}

						MaterializeFunctionTableReferences(Context, &Root, Block);
						break;
					}
					case LLVMReservedBlock::Metadata:
					{
						MaterializeMetadataTableReferences(Context, &Root, Block);
						break;
}
					case LLVMReservedBlock::Type:
					{
						MaterializeTypeTableReferences(Context, &Root, Block);
						break;
					}
					case LLVMReservedBlock::Constants:
					{
						MaterializeConstantTableReferences(Context, &Root, Block);
						break;
					}
					case LLVMReservedBlock::ValueSymTab:
					{
						MaterializeSymbolTableBlock(Context, &Root, Block);
						break;
					}
				}
			}
			else
			{
				LLVMRecord& Record = Root.records[Element.id];
				
				switch (static_cast<LLVMModuleRecord>(Record.id))
				{
					default:
					{
						break;
					}
					case LLVMModuleRecord::Function:
					{
						MaterializeModuleFunctionRecord(Context, Record);
						break;
					}
					case LLVMModuleRecord::GlobalVar:
					case LLVMModuleRecord::Alias:
					{
						uint32 RecordOffset = 0;
						Materialize::TypeHandler(
							Context, Record, RecordOffset,
							[&](uint32 CanonicalIndex)
							{
								return MaterializeType(Context, CanonicalIndex);
							}
						);
						
						Record.sourceAnchor = Context.ValueTable.ValueHeads.DematerializedValueAllocator++;
						break;
					}
					case LLVMModuleRecord::DataLayout:
					{
						// Canonicalized?
						if (Record.opCount == 1)
						{
							LLVMCanonicalSymbol& Symbol = Context.Table->CanonicalSymbols.Records[Record.ops[0]];
							Record.opCount = Symbol.Name.Len();
							Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(Record.opCount);
							AnsiToRecord(Record, 0, Symbol.Name);
						}
						else
						{
							// Remove terminator
							Record.opCount--;
						}
						break;
					}
				}
			}
		}

		// Deferred materialize globals
		for (LLVMRecord& Record : Root.records)
		{
			// Initializers are optional
			if (Record.Is(LLVMModuleRecord::GlobalVar) && Record.ops[2])
			{
				uint32 Ref = Record.Op32(2) - 1;
				
				// If canonical, pull it in
				// TODO: Share this above?
				if (Indexing::IsCanonical(Context.ValueTable, Ref))
				{
					uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Context.ValueTable, Ref);
					uint32 Absolute = MaterializeConstant(Context, CanonicalIndex);
					Record.ops[2] = Absolute + 1;
				}
				else
				{
					// Reference is in demat space, stitching handles this
					Record.ops[2] |= ValueRecordNonCanonicalBit;
				}
			}
		}
	}
		
	// The exact layout reads the operand classification the stitch produces
	FPermuteSidecar Sidecar;
	const bool bBitExact = IsShaderRuntimeBitExactEnabled();
	if (bBitExact)
	{
		int32 InstructionTotal = 0;
		int32 OperandTotal = 0;
		for (const LLVMBlock* Block : Root.blocks)
		{
			if (Block->Is(LLVMReservedBlock::Function))
			{
				InstructionTotal += Block->records.Num();
				for (const LLVMRecord& Record : Block->records)
				{
					OperandTotal += Record.opCount;
				}
			}
		}

		Sidecar.Instructions.SetNumUninitialized(InstructionTotal);
		Sidecar.Operands.SetNumZeroed(OperandTotal);
		Context.Sidecar = &Sidecar;
	}

	// Second pass, translates absolute canonical indices to relative LLVM indices
	{
		// Default-init value remapping tables
		ResizeDefaultPOD(Context.ValueTable.ValueRemap, Context.ValueTable.ValueHeads.MaxDematerializedValueAllocator, UINT32_MAX);
		ResizeDefaultPOD(Context.TypeTable.ValueRemap,  Context.TypeTable.ValueHeads.MaxDematerializedValueAllocator,  UINT32_MAX);
		ResizeDefaultPOD(Context.MetaTable.ValueRemap,  Context.MetaTable.ValueHeads.MaxDematerializedValueAllocator,  UINT32_MAX);
		ResizeDefaultPOD(Context.KindTable.ValueRemap,  Context.KindTable.ValueHeads.MaxDematerializedValueAllocator,  UINT32_MAX);
		
		// Default-init canonical remapping tables
		ResizeDefaultPOD(Context.ValueTable.CanonicalRemap, Context.ValueTable.ValueHeads.LinearCanonicalAllocator, UINT32_MAX);
		ResizeDefaultPOD(Context.TypeTable.CanonicalRemap,  Context.TypeTable.ValueHeads.LinearCanonicalAllocator,  UINT32_MAX);
		ResizeDefaultPOD(Context.MetaTable.CanonicalRemap,  Context.MetaTable.ValueHeads.LinearCanonicalAllocator,  UINT32_MAX);
		ResizeDefaultPOD(Context.KindTable.CanonicalRemap,  Context.KindTable.ValueHeads.LinearCanonicalAllocator,  UINT32_MAX);
		
		// Parse in declaration order
		for (const LLVMBlockElement& Element : Root.elements)
		{
			if (Element.Is(LLVMBlockElementType::Block))
			{
				LLVMBlock* Block = Root.blocks[Element.id];
	
				switch (static_cast<LLVMReservedBlock>(Block->id))
				{
					default:
					{
						break;
					}
					case LLVMReservedBlock::Function:
					{
						StitchFunctionTable(Context, Block);
						break;
					}
					case LLVMReservedBlock::Metadata:
					{
						StitchMetadataTable(Context, Block);
						break;
					}
					case LLVMReservedBlock::Constants:
					{
						if (Context.Sidecar)
						{
							Context.Sidecar->ModuleValueCount = Context.ValueTable.ValueHeads.LinearValueAllocator;
						}

						StitchConstantTable(Context, Block);
						break;
					}
					case LLVMReservedBlock::Type:
					{
						StitchTypeTable(Context, Block);
						break;
					}
				}
			}
			else
			{
				LLVMRecord& Record = Root.records[Element.id];
	
				switch (static_cast<LLVMModuleRecord>(Record.id))
				{
					default:
					{
						break;
					}
					case LLVMModuleRecord::Function:
					{
						uint32 RecordOffset = 0;
						Stitch::TypeHandler(Context, Record, RecordOffset);
							
						// Allocate value
						Context.ValueTable.ValueRemap[Record.sourceAnchor] = Context.ValueTable.ValueHeads.LinearValueAllocator++;
						break;
					}
					case LLVMModuleRecord::GlobalVar:
					case LLVMModuleRecord::Alias:
					{
						uint32 RecordOffset = 0;
						Stitch::TypeHandler(Context, Record, RecordOffset);
							
						// If initializer, handle that later
						if (Record.ops[2])
						{
							Context.UnresolvedGlobals.Add(FMaterializationUnresolvedOperand {
								.Record =  &Record,
								.RecordOffset = 2
							});
						}
							
						// Allocate value
						Context.ValueTable.ValueRemap[Record.sourceAnchor] = Context.ValueTable.ValueHeads.LinearValueAllocator++;
						break;
					}
				}
			}
		}
		
		// Stitch the unresolved globals
		for (const FMaterializationUnresolvedOperand& UnresolvedGlobal : Context.UnresolvedGlobals)
		{
			uint32 Ref = UnresolvedGlobal.Record->Op32(2) - 1;

			// TODO: Share thisa bove?
			if (Ref & ValueRecordNonCanonicalBit)
			{
				uint32_t Absolute = Ref & ~ValueRecordNonCanonicalBit;
				Absolute = Context.ValueTable.ValueRemap[Absolute];
				UnresolvedGlobal.Record->ops[2] = Absolute + 1;
			}
			else
			{
				uint32 CanonicalIndex = Ref;
				uint32 Absolute = Context.ValueTable.CanonicalRemap[CanonicalIndex];
				UnresolvedGlobal.Record->ops[2] = Absolute + 1;
			}
		}
	}
	
	// TODO: REFAC - Add operand allocator
		
	// Add back the type entry count record
	{
		LLVMRecord NumRecord;
		NumRecord.id = static_cast<uint32_t>(LLVMTypeRecord::NumEntry);
		NumRecord.opCount = 1;
		NumRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(NumRecord.opCount);
		NumRecord.ops[0] = Context.TypeTable.ValueHeads.LinearCanonicalAllocator;
		
		int32 Index = Context.TypeTable.EmitterBlock->records.Add(NumRecord);
		Context.TypeTable.EmitterBlock->elements.Insert(LLVMBlockElement(LLVMBlockElementType::Record, Index), 0);
	}

	// Add back the target triple as the first record
	{
		LLVMRecord TripleRecord(LLVMModuleRecord::Triple);
		TripleRecord.opCount = std::strlen(LLVMDXILTargetTriple);
		TripleRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(TripleRecord.opCount);
		AnsiToRecord(TripleRecord, 0, LLVMDXILTargetTriple);

		int32 Index = Root.records.Add(TripleRecord);
		Root.elements.Insert(LLVMBlockElement(LLVMBlockElementType::Record, Index), 0);
	}

	DXILBlock->stream.Reserve(StreamReserveBytes);

	// Permute into the compiler's layout when bit exactness is required
	if (bBitExact && !FShaderRuntimeModulePermutingDXIL::Permute(Root, Sidecar))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, the module declined the permutation");
		return false;
	}

	// Stitch the re-materialized module into the same DXIL block
	Scan.SetRecordByteAlignment(Info.bDestByteAlignedRecords);
	Scan.Stitch(DXILBlock->stream);
	
	uint32 ContainerByteCount = sizeof(DXBCHeader) + DXBCScan.GetSectionCount() * (sizeof(DXBCChunkEntryHeader) + sizeof(DXBCChunkHeader));

	for (uint32 SectionIndex = 0; SectionIndex < DXBCScan.GetSectionCount(); SectionIndex++)
	{
		DXBCPhysicalBlock& Section = DXBCScan.GetPhysicalBlock(SectionIndex);
		ContainerByteCount += Section.stream.GetByteSize() ? Section.stream.GetByteSize() : Section.length;
	}

	Stream.Reserve(ContainerByteCount);
	
	// Stitch the DXBC container, sign it requested
	if (!DXBCScan.Stitch(Stream, Info.bSign))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, malformed DXBC container");
		return false;
	}

	return true;
}

bool FShaderRuntimeMaterializerDXIL::LayoutColumnShader(const FShaderRuntimeGroupShader& Shader, const FShaderRuntimeMaterializationInfo& Info, FShaderColumnWriter& Writer)
{
	return FShaderRuntimeColumnsDXIL::LayoutShader(Shader, Info.bSourceByteAlignedRecords, Writer);
}

bool FShaderRuntimeMaterializerDXIL::SkipColumnShader(FShaderColumnCursors& Cursors, FShaderColumnGroupState& State)
{
	FColumnDecoderDXIL Decoder(Cursors, FShaderRuntimeColumnsDXIL::FormatCache(State, Cursors), nullptr);
	return Decoder.Skip();
}

bool FShaderRuntimeMaterializerDXIL::BuildColumnShader(FShaderColumnCursors& Cursors, FShaderColumnGroupState& State, FShaderRuntimeCanonicalTable* OpaqueTable, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out)
{
	// Covers the arena release too
	SCOPE_CYCLE_COUNTER(STAT_ShaderRuntime_ColumnRebuild);
	FBitcodeArena& Arena = FBitcodeArena::Get();
	FBitcodeArenaMark Mark(Arena);

	FModuleMaterializationContext Context;
	Context.Table = static_cast<FCanonicalTable*>(OpaqueTable);

	// Container parts straight from the columns
	FColumnDecoderDXIL Decoder(Cursors, FShaderRuntimeColumnsDXIL::FormatCache(State, Cursors), &Arena);
	DXBCPhysicalBlockScan DXBCScan(Arena);
	FColumnShaderView View;
	if (!Decoder.ReadContainer(DXBCScan, View))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, malformed column container");
		return false;
	}

	// The cook wrote the arena and output sizes into the container version field
	SIZE_T HintArenaBytes = 0;
	SIZE_T HintOutputBytes = 0;
	int32 StreamReserveBytes = GMaterializationGroupStreamReserveBytes;
	if (UnpackMaterializationHint(DXBCScan.header.reserved, HintArenaBytes, HintOutputBytes))
	{
		Arena.Reserve(HintArenaBytes);
		Out.Reserve(static_cast<int32>(HintOutputBytes));
		StreamReserveBytes = static_cast<int32>(HintOutputBytes);
	}

	// The module tree straight from the columns
	DXILPhysicalBlockScan Scan(Arena);
	if (!Decoder.ReadModule(Scan))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to materialize, malformed column module");
		return false;
	}

	DXStream Stream;
	if (!MaterializeScanned(Context, DXBCScan, Scan, Info, StreamReserveBytes, Stream))
	{
		return false;
	}

	Out.Reset();
	Out.Append(View.Prefix.GetData(), View.Prefix.Num());
	Out.Append(Stream.GetData(), Stream.GetByteSize());
	Out.Append(View.Suffix.GetData(), View.Suffix.Num());

	return true;
}

bool FShaderRuntimeMaterializerDXIL::PrecomputeContainerHash(TArrayView<uint8> ShaderCode, FShaderRuntimeCanonicalTable* OpaqueTable, const FShaderRuntimeMaterializationInfo& Info)
{
	// Enable signing
	FShaderRuntimeMaterializationInfo SignedInfo = Info;
	SignedInfo.bSign = true;

	// Materialize with MD5 signing
	TArray<uint8> Reference;
	if (!Materialize(ShaderCode, OpaqueTable, SignedInfo, Reference))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to precompute the container hash, materialization failed");
		return false;
	}

	// Get the destination chunks
	FShaderFormatChunksDXBC DestChunks;
	DecomposeShaderChunksDXBC(ShaderCode, Info.Frequency, DestChunks);

	// Get the signed chunks
	FShaderFormatChunksDXBC SignedChunks;
	DecomposeShaderChunksDXBC(Reference, Info.Frequency, SignedChunks);

	// Health check
	if (DestChunks.ShaderChunk.Num() < sizeof(DXBCHeader) || SignedChunks.ShaderChunk.Num() < sizeof(DXBCHeader))
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to precompute the container hash, malformed DXBC container");
		return false;
	}

	const DXBCHeader* SignedHeader = reinterpret_cast<const DXBCHeader*>(SignedChunks.ShaderChunk.GetData());
	
	DXBCHeader* DestHeader = reinterpret_cast<DXBCHeader*>(ShaderCode.GetData() + (DestChunks.ShaderChunk.GetData() - ShaderCode.GetData()));
	if (DestHeader->identifier != SignedHeader->identifier)
	{
		UE_LOGF(LogShaderRuntime, Error, "Failed to precompute the container hash, malformed DXBC container headers");
		return false;
	}

	// Just copy over the final checksum
	FMemory::Memcpy(DestHeader->privateChecksum, SignedHeader->privateChecksum, sizeof(DestHeader->privateChecksum));

	// Arena bytes the materialization just peaked at and the bytes it produced, for the runtime to preallocate
	DestHeader->reserved = PackMaterializationHint(FBitcodeArena::Get().GetLastScopePeakBytes(), static_cast<SIZE_T>(Reference.Num()));
	return true;
}

void FShaderRuntimeMaterializerDXIL::Serialize(FShaderRuntimeCanonicalTable* OpaqueTable, FArchive& ArCompressed)
{
	auto* Table = static_cast<FCanonicalTable*>(OpaqueTable);
	
	// Separated for compression
	if (ArCompressed.IsLoading())
	{
		uint64 DecompressedSize;
		ArCompressed << DecompressedSize;
	
		TArray<uint8> Compressed;
		ArCompressed << Compressed;

		// Truncated?
		if (ArCompressed.IsError())
		{
			Table->Clear();
			return;
		}

		TArray<uint8> Data;
		Data.SetNum(DecompressedSize);

		const bool bDecompressed = FOodleDataCompression::Decompress(
			Data.GetData(),
			DecompressedSize,
			Compressed.GetData(),
			Compressed.Num()
		);

		// Corrupt?
		if (!bDecompressed)
		{
			ArCompressed.SetError();
			Table->Clear();
			return;
		}

		// Serialize the compressed table
		FMemoryReader Ar(Data);
		Ar << *Table;

		// The caller only sees the outer archive
		if (Ar.IsError())
		{
			ArCompressed.SetError();
			return;
		}

		// Decode for materialization
		BuildDecodedCanonicalView(Table);
		BuildSymbolIdentities(Table);
	}
	else
	{
		// Serialize the uncompressed table
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Ar << *Table;
	
		int32 CompressedSize = FOodleDataCompression::CompressedBufferSizeNeeded(Data.NumBytes());
	
		TArray<uint8> Compressed;
		Compressed.AddUninitialized(CompressedSize);
	
		CompressedSize = FOodleDataCompression::Compress(
			Compressed.GetData(),
			CompressedSize, 
			Data.GetData(),
			Data.Num(),
			FOodleDataCompression::ECompressor::Mermaid,
			FOodleDataCompression::ECompressionLevel::Normal
		);
	
		Compressed.SetNum(CompressedSize);
	
		uint64 DecompressedSize = Data.Num();
		ArCompressed << DecompressedSize;
		ArCompressed << Compressed;
	
		UE_LOGF(LogShaderRuntime, Display, "Materialization map compressed from %ub to %ub", Data.Num(), CompressedSize);
	}
}

void FShaderRuntimeMaterializerDXIL::FCanonicalTable::Serialize(FArchive& Ar)
{
	constexpr uint32 GShaderRuntimeCanonicalTableMagic   = 0x544E4143;
	constexpr uint32 GShaderRuntimeCanonicalTableVersion = 1;
	
	uint32 Magic = GShaderRuntimeCanonicalTableMagic;
	uint32 Version = GShaderRuntimeCanonicalTableVersion;
	Ar << Magic;
	Ar << Version;

	// Older tables carry no header and must be recaptured
	if (Magic != GShaderRuntimeCanonicalTableMagic || Version != GShaderRuntimeCanonicalTableVersion)
	{
		UE_LOGF(LogShaderRuntime, Error, "Canonical table version mismatch (magic 0x%08X version %u, expected 0x%08X version %u), regenerate the table", Magic, Version, GShaderRuntimeCanonicalTableMagic, GShaderRuntimeCanonicalTableVersion);
		Ar.SetError();
		Clear();
		return;
	}

	// Sections, the shape section last
	Ar << bCommitted;

	Ar << CanonicalType;
	Ar << CanonicalConstant;
	Ar << CanonicalMetadata;
	Ar << CanonicalSymbols;
	Ar << CanonicalModuleFunctions;
	Ar << *Cluster;

	// Lookups are derived, never stored
	if (Ar.IsLoading())
	{
		BuildClusterLookups();
	}
}

void FShaderRuntimeMaterializerDXIL::Dump(FShaderRuntimeCanonicalTable* OpaqueTable, bool bVerbose)
{
auto* Table = static_cast<FCanonicalTable*>(OpaqueTable);
	
	TStringBuilder<1024> Builder;
	Builder << "Canonical Table " << FString::Printf(TEXT("0x%p"), Table) << "\n";
	
	Builder << "\tCanonicalized Type Table: ";
	{
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Ar << Table->CanonicalType;
		Builder << FString::Printf(TEXT("%ub (%u types)\n"), Data.Num(), Table->CanonicalType.Records.Num());
		
		if (bVerbose)
		{
			DumpTypeTable(Table, Builder);
		}
	}
	
	Builder << "\tCanonicalized Constant Table: ";
	{
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Ar << Table->CanonicalConstant;
		Builder << FString::Printf(TEXT("%ub (%u constants)\n"), Data.Num(), Table->CanonicalConstant.Records.Num());

		if (bVerbose)
		{
			DumpConstantTable(Table, Builder);
		}
	}
	
	Builder << "\tCanonicalized Meta Table: ";
	{
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Ar << Table->CanonicalMetadata;
		Builder << FString::Printf(TEXT("%ub (%u metas)\n"), Data.Num(), Table->CanonicalMetadata.Records.Num());
		
		if (bVerbose)
		{
			DumpMetaTable(Table, Builder);
		}
	}
	
	Builder << "\tCanonicalized SymTab Table: ";
	{
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Ar << Table->CanonicalSymbols;
		Builder << FString::Printf(TEXT("%ub (%u symtabs)\n"), Data.Num(), Table->CanonicalSymbols.Records.Num());
		
		if (bVerbose)
		{
			DumpSymbolTable(Table, Builder);
		}
	}
	
	Builder << "\tCanonicalized Module Function Table: ";
	{
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Ar << Table->CanonicalModuleFunctions;
		Builder << FString::Printf(TEXT("%ub (%u mod-functions)\n"), Data.Num(), Table->CanonicalModuleFunctions.Records.Num());
	}
	
#if WITH_EDITORONLY_DATA
	FShaderRuntimeShapeCensusDXIL::Describe(*Table->Cluster, Builder);
#endif

	Builder << "\tTotal Size: ";
	{
		TArray<uint8> Data;
		FMemoryWriter Ar(Data);
		Serialize(Table, Ar);
		Builder << FString::Printf(TEXT("%ub\n"), Data.Num());
	}

	Builder << "\tStats: \n";
	{
		Builder << FString::Printf(TEXT("\t\tShader Bytes: %llub\n"), Stats.ShaderByteCount.load());
		Builder << FString::Printf(TEXT("\t\tDemat  Bytes: %llub\n"), Stats.DematerializedShaderByteCount.load());
		Builder << FString::Printf(TEXT("\t\t           %%: %f\n"), 100.0f * static_cast<float>(Stats.DematerializedShaderByteCount) / Stats.ShaderByteCount);
		
		if (Stats.MaterializationCount > 0)
		{
			Builder << FString::Printf(TEXT("\t\t     Avg(ms): %f\n"), FPlatformTime::ToMilliseconds64(Stats.MaterializationCycleCount / Stats.MaterializationCount));
		}

	}

	UE_LOGF(LogShaderRuntime, Display, "\tMaterialization Details:\n%ls", Builder.ToString());
}

void FShaderRuntimeMaterializerDXIL::Dump(bool bVerbose)
{
	// Just dump all live tables
	for (FCanonicalTable* LiveTable : LiveTables)
	{
		Dump(LiveTable, bVerbose);
	}
}

void FShaderRuntimeMaterializerDXIL::Clear()
{
	Stats.ShaderByteCount = 0;
	Stats.DematerializedShaderByteCount = 0;
	Stats.MaterializationCycleCount = 0;
	Stats.MaterializationCount = 0;
}

struct FMaterializationPruneEntry
{
	/** Owning block */
	LLVMReservedBlock Block{};
	
	/** Record being considered */
	const FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedHitRecord& Record;
	
	/** Originating canonical index */
	uint32 CanonicalIndex = UINT32_MAX;
	
	/** The cost to *host* this record in the table */
	int32 ResidentCost = 0;
	
	/** The benefit to having this record in the table */
	int64 Score = 0;
};

void FShaderRuntimeMaterializerDXIL::Prune(FShaderRuntimeCanonicalTable* DestOpaque, FShaderRuntimeCanonicalTable* SourceOpaque)
{
	FBitcodeArenaMark Mark(FBitcodeArena::Get());
	
	// TODO: We forgot to account for the dependent byte size, original impl. had it, but got lazy
	
	auto* Dest   = static_cast<FCanonicalTable*>(DestOpaque);
	auto* Source = static_cast<FCanonicalTable*>(SourceOpaque);
	
	// The requested budget
	const float BudgetMB = CVarDXILMaterializerBudgetMB.GetValueOnAnyThread();
	const int64 BudgetBytes = static_cast<int64>(BudgetMB * 1024.0f * 1024.0f);
	
	// Bytes we're requested
	int64 UsedBytes = 0;
	
	struct
	{
		int64 InlinedBytes  = 0;
		int32 AcceptedCount = 0;
		int32 EvictedCount  = 0;
		int64 SavedBytes    = 0;
	} LocalStats;
	
	// Gather helper
	auto Gather = [](LLVMReservedBlock Block, auto& Bucket, TArray<FMaterializationPruneEntry>& OutEntries)
	{
		for (int32 CanonicalIndex = 0; CanonicalIndex < Bucket.Records.Num(); CanonicalIndex++)
		{
			const auto& Record = Bucket.Records[CanonicalIndex];
			
			// Determine the cost
			int32 Cost;
			if constexpr (std::is_same_v<std::remove_cv_t<std::remove_reference_t<decltype(Record)>>, LLVMCanonicalSymbol>)
			{
				Cost = Record.Name.Len();
			}
			else
			{
				Cost = Record.BitRange.Num();
			}
	
			// Determine the benefits and costs
			const int64 Score = static_cast<int64>(FMath::Max(0, static_cast<int32>(Record.HitCount) - 1)) * Cost;

			OutEntries.Add(FMaterializationPruneEntry{
				.Block = Block,
				.Record = Record,
				.CanonicalIndex = static_cast<uint32>(CanonicalIndex),
				.ResidentCost = Cost,
				.Score = Score
			});
		}
	};

	// Gather all canonicals
	TArray<FMaterializationPruneEntry> Entries;
	Gather(LLVMReservedBlock::Type, Source->CanonicalType, Entries);
	Gather(LLVMReservedBlock::Constants, Source->CanonicalConstant, Entries);
	Gather(LLVMReservedBlock::Metadata, Source->CanonicalMetadata, Entries);
	Gather(LLVMReservedBlock::ValueSymTab, Source->CanonicalSymbols, Entries);
	Gather(LLVMReservedBlock::Function, Source->CanonicalModuleFunctions, Entries);

	// Sort by score, we want to keep accommodating for the most impactful canonicals
	Entries.Sort([](const FMaterializationPruneEntry& A, const FMaterializationPruneEntry& B)
	{
		return A.Score > B.Score;
	});
	
	// Pruning loop, pulls in all entries deemed useful
	for (const FMaterializationPruneEntry& Entry : Entries)
	{
		bool bRequiresResidency = false;
		
		// If not, check if a good candidate to prune
		if (!bRequiresResidency)
		{
			// Single-user canonicals are useless, in fact, we typically require more canonical data for it, so it's a net negative
			if (Entry.Score <= 0)
			{
				LocalStats.EvictedCount++;
				LocalStats.InlinedBytes += static_cast<int64>(Entry.ResidentCost) * Entry.Record.HitCount;
				continue;
			}

			// May be useful, but do we have space?
			if (UsedBytes + Entry.ResidentCost > BudgetBytes)
			{
				LocalStats.EvictedCount++;
				LocalStats.InlinedBytes += static_cast<int64>(Entry.ResidentCost) * Entry.Record.HitCount;
				continue;
			}
		}
		
		// TODO: We need to accumulate dependent stats!
		switch (Entry.Block)
		{
			default:
			{
				checkNoEntry();
				break;
			}
			case LLVMReservedBlock::Type:
			{
				MergeTypeIdentity(Dest, Source, static_cast<const LLVMCanonicalizedTypeRecord&>(Entry.Record), Entry.CanonicalIndex, true);
				break;
			}
			case LLVMReservedBlock::Constants:
			{
				MergeConstantIdentity(Dest, Source, static_cast<const LLVMCanonicalizedConstantRecord&>(Entry.Record), Entry.CanonicalIndex, true);
				break;
			}
			case LLVMReservedBlock::Metadata:
			{
				MergeMetadataIdentity(Dest, Source, static_cast<const LLVMCanonicalizedMetadataRecord&>(Entry.Record), Entry.CanonicalIndex, true);
				break;
			}
			case LLVMReservedBlock::ValueSymTab:
			{
				MergeSymbolIdentity(Dest, Source, static_cast<const LLVMCanonicalSymbol&>(Entry.Record), true);
				break;
			}
			case LLVMReservedBlock::Function:
			{
				MergeModuleFunctionIdentity(Dest, Source, static_cast<const LLVMCanonicalizedRecord&>(Entry.Record), true);
				break;
			}
		}

		// Book-keeping
		UsedBytes += Entry.ResidentCost;
		LocalStats.SavedBytes += Entry.Score;
		LocalStats.AcceptedCount++;
	}

	UE_LOGF(
		LogShaderRuntime, Display,
		"Prune: budget %.1fMB, accepted %d entries (%.1fKB), evicted %d entries, %.2fMB inlined back, %.2fMB saved",
		BudgetMB, LocalStats.AcceptedCount, UsedBytes / 1024.0f, LocalStats.EvictedCount, LocalStats.InlinedBytes / (1024.0f * 1024.0f), LocalStats.SavedBytes / (1024.0f * 1024.0f)
	);

#if WITH_EDITORONLY_DATA
	// Shape and part selection under their own budgets
	if (Source->Cluster->Census)
	{
		const int64 ShapeBudgetBytes = static_cast<int64>(CVarDXILMaterializerShapeBudgetMB.GetValueOnAnyThread() * 1024.0f * 1024.0f);
		const int64 PartsBudgetBytes = static_cast<int64>(CVarDXILMaterializerPartsBudgetMB.GetValueOnAnyThread() * 1024.0f * 1024.0f);
		FShaderRuntimeShapeCensusDXIL::Select(*Dest->Cluster, *Source->Cluster->Census, ShapeBudgetBytes, PartsBudgetBytes, CVarDXILMaterializerShapeMinGain.GetValueOnAnyThread());
	}
#endif
}

void FShaderRuntimeMaterializerDXIL::Commit(FShaderRuntimeCanonicalTable* OpaqueTable)
{
	UE_LOGF(LogShaderRuntime, Display, "Committing canonical table");
	
	// Mark as committed
	auto* Table = static_cast<FCanonicalTable*>(OpaqueTable);
	Table->bCommitted = true;

	// Decode for materialization
	BuildDecodedCanonicalView(Table);

#if WITH_EDITORONLY_DATA
	// Seal the shape section too
	FShaderRuntimeShapeCensusDXIL::Commit(*Table->Cluster, static_cast<int64>(CVarDXILMaterializerShapeBudgetMB.GetValueOnAnyThread() * 1024.0f * 1024.0f));
#endif

	Table->BuildClusterLookups();
}

void FShaderRuntimeMaterializerDXIL::BuildDematerializationTree(FShaderRuntimeCanonicalTable* OpaqueTable)
{
	UE_LOGF(LogShaderRuntime, Display, "Building canonical dematerialization tree");
	auto* Table = static_cast<FCanonicalTable*>(OpaqueTable);

	// Build helper
	auto Build = [this, Table](LLVMReservedBlock Block, auto& Bucket)
	{
		Bucket.Ids.Empty(Bucket.Records.Num());
		Bucket.MemoizedHashes.Empty(Bucket.Records.Num());

		for (int32 CanonicalIndex = 0; CanonicalIndex < Bucket.Records.Num(); CanonicalIndex++)
		{
			FStructuralIdentityHash Hash = GetIdentityHash(Table, Block, Bucket.Records[CanonicalIndex], CanonicalIndex);
			Bucket.Ids.Add(Hash, static_cast<uint32>(CanonicalIndex));
		}
	};

	// Build standard buckets
	Build(LLVMReservedBlock::Type,      Table->CanonicalType);
	Build(LLVMReservedBlock::Constants, Table->CanonicalConstant);
	Build(LLVMReservedBlock::Metadata,  Table->CanonicalMetadata);

	BuildSymbolIdentities(Table);

	// Build mod-functions
	{
		Table->CanonicalModuleFunctions.Ids.Empty(Table->CanonicalModuleFunctions.Records.Num());

		for (int32 CanonicalIndex = 0; CanonicalIndex < Table->CanonicalModuleFunctions.Records.Num(); CanonicalIndex++)
		{
			FStructuralIdentityHash Hash = GetFunctionIdentityHash(Table, Table->CanonicalModuleFunctions.Records[CanonicalIndex]);
			Table->CanonicalModuleFunctions.Ids.Add(Hash, static_cast<uint32>(CanonicalIndex));
		}
	}

	Table->BuildClusterLookups();
}

void FShaderRuntimeMaterializerDXIL::BuildSymbolIdentities(FCanonicalTable* Table)
{
	Table->CanonicalSymbols.Ids.Empty(Table->CanonicalSymbols.Records.Num());
	for (int32 CanonicalIndex = 0; CanonicalIndex < Table->CanonicalSymbols.Records.Num(); CanonicalIndex++)
	{
		FStructuralIdentityHash Hash = GetSymbolIdentityHash(Table, Table->CanonicalSymbols.Records[CanonicalIndex]);
		Table->CanonicalSymbols.Ids.Add(Hash, static_cast<uint32>(CanonicalIndex));
	}
}

void FShaderRuntimeMaterializerDXIL::DumpConstantTable(FCanonicalTable* Table, FStringBuilderBase& Builder)
{
	for (int32_t i = 0; i < Table->CanonicalConstant.Records.Num(); i++)
	{
		const LLVMCanonicalizedConstantRecord& Record = Table->CanonicalConstant.Records[i];
		Builder << "\t\t%" << i << " ";

		TArray<uint64_t, TInlineAllocator<64>> Operands;
		UnpackOperandRange(Record.BitRange, Operands);

		if (Record.CanonicalType != UINT32_MAX)
		{
			Builder << "(ty:%" << Record.CanonicalType << ") ";
		}

		switch (static_cast<LLVMConstantRecord>(Record.Id))
		{
		default:
			checkNoEntry();
		case LLVMConstantRecord::SetType:
			Builder << "SetType %" << Operands[0];
			break;
		case LLVMConstantRecord::Null:
			Builder << "Null";
			break;
		case LLVMConstantRecord::Undef:
			Builder << "Undef";
			break;
		case LLVMConstantRecord::Integer:
			Builder << "Integer " << static_cast<int64>(DecodeSigned(Operands[0]));
			break;
		case LLVMConstantRecord::WideInteger:
			Builder << "WideInteger";
			for (int32 OpIndex = 0; OpIndex < Operands.Num(); OpIndex++)
			{
				Builder << " " << Operands[OpIndex];
			}
			break;
		case LLVMConstantRecord::Float:
			Builder << "Float " << Operands[0];
			break;
		case LLVMConstantRecord::Aggregate:
			Builder << "Aggregate";
			for (int32 OpIndex = 0; OpIndex < Operands.Num(); OpIndex++)
			{
				Builder << " %" << Operands[OpIndex];
			}
			break;
		case LLVMConstantRecord::String:
			Builder << "String";
			break;
		case LLVMConstantRecord::CString:
			Builder << "CString";
			break;
		case LLVMConstantRecord::BinOp:
			Builder << "BinOp op:" << Operands[0] << " %" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::Cast:
			Builder << "Cast op:" << Operands[0] << " ty:%" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::GEP:
			Builder << "GEP";
			for (int32 OpIndex = 1; OpIndex < Operands.Num(); OpIndex += 2)
			{
				Builder << " %" << Operands[OpIndex];
			}
			break;
		case LLVMConstantRecord::Select:
			Builder << "Select %" << Operands[0] << " %" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::ExtractELT:
			Builder << "ExtractELT %" << Operands[0] << " %" << Operands[1];
			break;
		case LLVMConstantRecord::InsertELT:
			Builder << "InsertELT %" << Operands[0] << " %" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::ShuffleVec:
			Builder << "ShuffleVec %" << Operands[0] << " %" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::Cmp:
			Builder << "Cmp pred:" << Operands[0] << " %" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::InlineASM:
			Builder << "InlineASM";
			break;
		case LLVMConstantRecord::ShuffleVecEX:
			Builder << "ShuffleVecEX %" << Operands[0] << " %" << Operands[1] << " %" << Operands[2];
			break;
		case LLVMConstantRecord::InBoundsGEP:
			Builder << "InBoundsGEP ty:%" << Operands[0];
			for (int32 OpIndex = 1; OpIndex < Operands.Num(); OpIndex += 2)
			{
				Builder << " ty:%" << Operands[OpIndex] << " %" << Operands[OpIndex + 1];
			}
			break;
		case LLVMConstantRecord::BlockAddress:
			Builder << "BlockAddress %" << Operands[0] << " %" << Operands[1];
			break;
		case LLVMConstantRecord::Data:
			Builder << "Data";
			for (int32 OpIndex = 0; OpIndex < Operands.Num(); OpIndex++)
			{
				Builder << " " << Operands[OpIndex];
			}
			break;
		}

		Builder << "\n";
	}
}

void FShaderRuntimeMaterializerDXIL::DumpTypeTable(FCanonicalTable* Table, FStringBuilderBase& Builder)
{
	for (int32_t i = 0; i < Table->CanonicalType.Records.Num(); i++)
	{
		const LLVMCanonicalizedTypeRecord& Record = Table->CanonicalType.Records[i];
		Builder << "\t\t%" << i << " ";
		
		TArray<uint64_t, TInlineAllocator<64>> Operands;
		UnpackOperandRange(Record.BitRange, Operands);
		
		switch (static_cast<LLVMTypeRecord>(Record.Id))
		{
		default:
			checkNoEntry();
			break;
		case LLVMTypeRecord::NumEntry:
			Builder << "NumEntry";
			break;
		case LLVMTypeRecord::Void:
			Builder << "Void";
			break;
		case LLVMTypeRecord::Half:
			Builder << "Half";
			break;
		case LLVMTypeRecord::Float:
			Builder << "Float";
			break;
		case LLVMTypeRecord::Double:
			Builder << "Double";
			break;
		case LLVMTypeRecord::Label:
			Builder << "Label";
			break;
		case LLVMTypeRecord::Opaque:
			Builder << "Opaque";
			break;
		case LLVMTypeRecord::Integer:
			Builder << "Integer " << Operands[0];
			break;
		case LLVMTypeRecord::Pointer:
			Builder << "Pointer %" << Operands[0];
			break;
		case LLVMTypeRecord::Array:
			Builder << "Array %" << Operands[1] << " [" << Operands[0] << "]";
			break;
		case LLVMTypeRecord::Vector:
			Builder << "Vector %" << Operands[1] << " [" << Operands[0] << "]";
			break;
		case LLVMTypeRecord::MetaData:
			Builder << "MetaData";
			break;
		case LLVMTypeRecord::StructName:
			[[fallthrough]];
		case LLVMTypeRecord::StructNamed:
		case LLVMTypeRecord::StructAnon:
			Builder << "Struct";
			
			if (!Record.OptionalName.IsEmpty())
			{
				Builder << " '" << Record.OptionalName << "'";
			}
			
			for (int32 MemberIndex = 1; MemberIndex < Operands.Num(); MemberIndex++)
			{
				Builder << " %" << Operands[MemberIndex];
			}
			break;
		case LLVMTypeRecord::Function:
			Builder << "Function";
			Builder << " ret:%" << Operands[1];
			Builder << " params:";
			for (int32 ParamIndex = 2; ParamIndex < Operands.Num(); ParamIndex++)
			{
				Builder << " %" << Operands[ParamIndex];
			}
			break;
		}
		
		Builder << "\n";
	}
}

void FShaderRuntimeMaterializerDXIL::DumpMetaTable(FCanonicalTable* Table, FStringBuilderBase& Builder)
{
	for (int32_t i = 0; i < Table->CanonicalMetadata.Records.Num(); i++)
	{
		const LLVMCanonicalizedMetadataRecord& Record = Table->CanonicalMetadata.Records[i];
		Builder << "\t\t!" << i << " ";

		TArray<uint64_t, TInlineAllocator<64>> Operands;
		UnpackOperandRange(Record.BitRange, Operands);

		const TCHAR* Name = nullptr;
		switch (static_cast<LLVMMetadataRecord>(Record.Id))
		{
		default: Name = TEXT("Unknown");
			break;
		case LLVMMetadataRecord::StringOld: 
			Name = TEXT("StringOld");
			break;
		case LLVMMetadataRecord::Value: 
			Name = TEXT("Value");
			break;
		case LLVMMetadataRecord::Node: 
			Name = TEXT("Node");
			break;
		case LLVMMetadataRecord::Name:
			Name = TEXT("Name");
			break;
		case LLVMMetadataRecord::DistinctNode: 
			Name = TEXT("DistinctNode");
			break;
		case LLVMMetadataRecord::Kind: 
			Name = TEXT("Kind");
			break;
		case LLVMMetadataRecord::Location:
			Name = TEXT("Location");
			break;
		case LLVMMetadataRecord::NamedNode: 
			Name = TEXT("NamedNode");
			break;
		case LLVMMetadataRecord::Attachment: 
			Name = TEXT("Attachment");
			break;
		case LLVMMetadataRecord::GenericDebug: 
			Name = TEXT("GenericDebug");
			break;
		case LLVMMetadataRecord::SubRange: 
			Name = TEXT("SubRange");
			break;
		case LLVMMetadataRecord::Enumerator: 
			Name = TEXT("Enumerator");
			break;
		case LLVMMetadataRecord::BasicType: 
			Name = TEXT("BasicType");
			break;
		case LLVMMetadataRecord::File: 
			Name = TEXT("File");
			break;
		case LLVMMetadataRecord::DerivedType:
			Name = TEXT("DerivedType");
			break;
		case LLVMMetadataRecord::CompositeType:
			Name = TEXT("CompositeType");
			break;
		case LLVMMetadataRecord::SubroutineType: 
			Name = TEXT("SubroutineType");
			break;
		case LLVMMetadataRecord::CompileUnit: 
			Name = TEXT("CompileUnit");
			break;
		case LLVMMetadataRecord::SubProgram: 
			Name = TEXT("SubProgram");
			break;
		case LLVMMetadataRecord::LexicalBlock:
			Name = TEXT("LexicalBlock");
			break;
		case LLVMMetadataRecord::LexicalBlockFile: 
			Name = TEXT("LexicalBlockFile");
			break;
		case LLVMMetadataRecord::Namespace: 
			Name = TEXT("Namespace");
			break;
		case LLVMMetadataRecord::TemplateType:
			Name = TEXT("TemplateType");
			break;
		case LLVMMetadataRecord::TemplateValue: 
			Name = TEXT("TemplateValue");
			break;
		case LLVMMetadataRecord::GlobalVar: 
			Name = TEXT("GlobalVar");
			break;
		case LLVMMetadataRecord::LocalVar: 
			Name = TEXT("LocalVar");
			break;
		case LLVMMetadataRecord::Expression: 
			Name = TEXT("Expression");
			break;
		case LLVMMetadataRecord::ObjProperty: 
			Name = TEXT("ObjProperty");
			break;
		case LLVMMetadataRecord::ImportedEntity:
			Name = TEXT("ImportedEntity");
			break;
		case LLVMMetadataRecord::Module:
			Name = TEXT("Module");
			break;
		}

		Builder << Name;

		if (!Record.OptionalName.IsEmpty())
		{
			Builder << " '" << Record.OptionalName << "'";
		}

		for (int32 j = 0; j < Operands.Num(); j++)
		{
			if (j > 0)
			{
				Builder << ", ";
			}
			
			Builder << Operands[j];
		}
	}
}

void FShaderRuntimeMaterializerDXIL::DumpSymbolTable(FCanonicalTable* Table, FStringBuilderBase& Builder)
{	
	for (int32_t i = 0; i < Table->CanonicalSymbols.Records.Num(); i++)
	{
		const LLVMCanonicalSymbol& Symbol = Table->CanonicalSymbols.Records[i];
		Builder << "\t\t%" << i << " " << Symbol.Name << "\n";
	}
}

template<typename T>
void FShaderRuntimeMaterializerDXIL::DematerializeCanonicalTableBlock(
	FModuleDematerializationContext& Context, FDematerializationTableContext& TableContext, LLVMCanonicalizedBucket<T>& Bucket, LLVMBlock* Block,
	auto&& CanonicalizeFunctor,
	auto&& InlineStitchFunctor,
	auto&& Allocate)
{
	/**
	 * This is the meat of the canonicalization process.
	 * Iterative all the records and then have the caller decide if this particular record is deemed worthy of canonicalizing.
	 *   - If so, stitch it and create the allocation.
	 *   - Otherwise, treat it as an inline record.
	 */
	
	// Record indices we decided to keep
	TArray<TTuple<LLVMIntermediateRecord, uint32>, TArenaAllocator<>> InlineIndices;
	
	// Early out
	if (Block->records.IsEmpty())
	{
		return;
	}
	
	// Inlined records always go to a global block
	if (!TableContext.Block)
	{
		TableContext.Block = Block;
	}
	
	// Canonical biases are scoped, conservative estimation of its value range
	TableContext.ValueHeads.CanonicalBias = TableContext.ValueHeads.LinearDematerializedValueAllocator + Block->records.Num();
	
	// Create the header record that represent the biases from the point of de-materialization
	LLVMRecord HeaderRecord = Indexing::CreateRecord(Context);
	
	// Actual canonicalization loop
	for (int32 i = 0; i < Block->records.Num(); i++)
	{
		const LLVMRecord& Record = Block->records[i];
		
		// Intermediate state
		LLVMIntermediateRecord Intermediate{};
		Intermediate.Id = Record.id;
		Intermediate.Operands.Append(Record.ops, Record.opCount);

		// Canonicalize the intermediate record
		EMaterializationResult Result = CanonicalizeFunctor(
			Intermediate,
			Record
		);
		
		// For whatever reason, the entire record was skipped
		if (EnumHasAnyFlags(Result, EMaterializationResult::Skip))
		{
			continue;
		}
		
		// Valid record, move over to canonical container
		T Canonical(Intermediate);
		PackOperandRange(Intermediate.Operands, Canonical.BitRange);
		
		// Hash
		FStructuralIdentityHash Hash;
		
		// If the record isn't inlined, we need to get the identity hash
		if (!EnumHasAnyFlags(Result, EMaterializationResult::Inline))
		{
			// Bring it to identity form before hashing anything
			T IdentityCanonical = Canonical;
			ToIdentity(Context, IdentityCanonical);
			
			Hash = GetIdentityHash(Context.Table, static_cast<LLVMReservedBlock>(Block->id), IdentityCanonical, UINT32_MAX);
		}
		
		// If inlined or rejected as a not-useful canonical form, reject it
		if (EnumHasAnyFlags(Result, EMaterializationResult::Inline) || !ShouldCanonicalize(Context, Bucket, Hash))
		{
			// First, allocate the value
			Allocate(Canonical, UINT32_MAX, EnumHasAnyFlags(Result, EMaterializationResult::Value), true);
			
			// Add to inlined indices, handle later
			InlineIndices.Emplace(Intermediate, i);
			continue;
		}
		
		// Canonical was accepted, make sure it's in identity form
		ToIdentity(Context, Canonical);
		
		// New canonical?
		if (!Bucket.Ids.Contains(Hash))
		{
			checkf(!Context.Table->bCommitted, TEXT("Missing canonical record"));

			// Add it and its lookup
			uint32 CanonicalIndex = Bucket.Records.Num();
			Bucket.Records.Add(Canonical);
			Bucket.Ids.Add(Hash, CanonicalIndex);
		}
		
		// Get the index
		int32 CanonicalIndex = Bucket.Ids.FindChecked(Hash);
		if (!Context.Table->bCommitted)
		{
			Bucket.Records[CanonicalIndex].HitCount++;
		}
		
		// Identity validation
		checkf(
			Hash == GetIdentityHash(Context.Table, static_cast<LLVMReservedBlock>(Block->id), Bucket.Records[CanonicalIndex], CanonicalIndex),
			TEXT("Canonical hash collision")
		);
		
		// Allocate the value
		Allocate(Canonical, CanonicalIndex, EnumHasAnyFlags(Result, EMaterializationResult::Value), false);
	}
	
	// Remove all element addressing, but keep the records
	Block->elements.Empty();

	// Inlining
	{
		// Append bias header
		TableContext.Block->AddRecord(HeaderRecord);

		// Keep relevant indices around
		for (auto&& [Intermediate, InlineIndex] : InlineIndices)
		{
			// Copy due to TArray address check
			LLVMRecord Record = Block->records[InlineIndex];
			Record.abbreviation.type = LLVMRecordAbbreviationType::None;
	
			// As we're keeping a sub-set, we need to update the value indexing
			InlineStitchFunctor(Intermediate, Record);
	
			// Add to remote block
			TableContext.Block->AddRecord(Record);
		}
	}
}

void FShaderRuntimeMaterializerDXIL::DematerializeModuleFunctionRecord(FModuleDematerializationContext& Context, LLVMRecord& Record)
{
	uint32 TypeOperand = Record.Op32(0);

	// Bodies follow the defined functions in order
	if (!Record.Op32(2))
	{
		Context.FunctionBodyParameterCounts.Add(Context.TypeTable.TypeParameterCounts[TypeOperand]);
	}

	// If the referenced type is inline, so is this
	FMaterializationValue& Value = Context.TypeTable.Values[TypeOperand];
	if (Value.Type == EMaterializationValueType::Runtime)
	{
		uint32 RecordOffset = 0;
		Dematerialize::TypeHandler(Context, Record, RecordOffset);
		
		// Allocate value
		Context.ValueTable.Values.Add(FMaterializationValue {
			EMaterializationValueType::Runtime,
			Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
		});
		
		return;
	}
	
	// Dematerialize the type
	const FMaterializationValue& TypeValue = Context.TypeTable.Values[TypeOperand];
	Record.ops[0] = TypeValue.ValueIndex;
	
	// At this point the function is pure literals or canonical indices, so just pack it down
	LLVMCanonicalizedRecord Canonical{};
	PackOperandRange(TConstArrayView<uint64_t>(Record.ops, Record.opCount), Canonical.BitRange);
	
	// Get identity hash
	FStructuralIdentityHash Hash = GetFunctionIdentityHash(Context.Table, Canonical);
	
	// New identity?
	if (!Context.Table->CanonicalModuleFunctions.Ids.Contains(Hash))
	{
		// If committed, this entry was not accepted
		// The record stays, with its potentially patched type
		if (Context.Table->bCommitted)
		{
			Record.ops[0] = TypeOperand;
			
			// Dematerialize the type
			uint32 RecordOffset = 0;
			Dematerialize::TypeHandler(Context, Record, RecordOffset);
			
			// Allocate value
			Context.ValueTable.Values.Add(FMaterializationValue {
				EMaterializationValueType::Runtime,
				Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
			});
			
			return;
		}

		// Add it
		uint32 CanonicalIndex = Context.Table->CanonicalModuleFunctions.Records.Num();
		Context.Table->CanonicalModuleFunctions.Records.Add(Canonical);
		Context.Table->CanonicalModuleFunctions.Ids.Add(Hash, CanonicalIndex);
	}
	
	// Get canonical index
	int32 CanonicalIndex = Context.Table->CanonicalModuleFunctions.Ids.FindChecked(Hash);
	if (!Context.Table->bCommitted)
	{
		Context.Table->CanonicalModuleFunctions.Records[CanonicalIndex].HitCount++;
	}
	
	// Identity check
	checkf(
		Hash == GetFunctionIdentityHash(Context.Table, Context.Table->CanonicalModuleFunctions.Records[CanonicalIndex]),
		TEXT("Canonical hash collision")
	);
	
	// Nothing technically implicitly references function records, so keep the reference inline in the record
	Record.opCount = 1;
	Record.ops[0] = CanonicalIndex;
						
	// Allocate value
	Context.ValueTable.Values.Add(FMaterializationValue {
		EMaterializationValueType::Runtime,
		Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
	});
}

void FShaderRuntimeMaterializerDXIL::MaterializeModuleFunctionRecord(FModuleMaterializationContext& Context, LLVMRecord& Record)
{
	if (Record.opCount == 1)
	{
		// Function canonical
		const LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalFunctionRecord>& DecodedBucket = Context.Table->DecodedModuleFunctions;
		check(DecodedBucket.Records.Num() == Context.Table->CanonicalModuleFunctions.Records.Num());
	
		const LLVMDecodedCanonicalFunctionRecord& CanonicalRecord = DecodedBucket.Records[Record.Op32(0)];
		const uint64_t* CanonicalOperands = DecodedBucket.Operands.GetData() + CanonicalRecord.OperandOffset;
		
		// Setup record
		Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(CanonicalRecord.OperandCount);
		Record.opCount = CanonicalRecord.OperandCount;
		FMemory::Memcpy(Record.ops, CanonicalOperands, CanonicalRecord.OperandCount * sizeof(uint64_t));
	
		// Materialize the function type
		Record.ops[0] = MaterializeType(Context, Record.ops[0]);
	}
	else
	{
		uint32 RecordOffset = 0;
		Materialize::TypeHandler(
			Context, Record, RecordOffset,
			[&](uint32 CanonicalIndex)
			{
				return MaterializeType(Context, CanonicalIndex);
			}
		);
	}
	
	// Bodies follow the defined functions in order
	if (!Record.Op32(2))
	{
		uint32 TypeIndex = Record.Op32(0);
		if (TypeIndex & ValueRecordNonCanonicalBit)
		{
			TypeIndex = Context.TypeTable.InlineToLocalIds[TypeIndex & ~ValueRecordNonCanonicalBit];
		}

		Context.FunctionBodyParameterCounts.Add(Context.TypeTable.TypeParameterCounts[TypeIndex]);
	}

	// Allocate value
	Record.sourceAnchor = Context.ValueTable.ValueHeads.DematerializedValueAllocator++;
}

void FShaderRuntimeMaterializerDXIL::DematerializeFunctionConstants(FModuleDematerializationContext& Context, LLVMBlock& Root)
{
	int32 BodyIndex = 0;
	for (const LLVMBlockElement& Element : Root.elements)
	{
		if (!Element.Is(LLVMBlockElementType::Block) || Root.blocks[Element.id]->id != static_cast<uint32>(LLVMReservedBlock::Function))
		{
			continue;
		}

		LLVMBlock* Block = Root.blocks[Element.id];

		// Parameters precede the constants, constants never reference them
		const int32 ModuleBase = Context.ValueTable.Values.Num();
		const int32 ConstantBase = ModuleBase + static_cast<int32>(Context.FunctionBodyParameterCounts[BodyIndex++]);
		Context.ValueTable.Values.SetNum(ConstantBase);

		for (LLVMBlock* ChildBlock : Block->blocks)
		{
			if (ChildBlock->id == static_cast<uint32>(LLVMReservedBlock::Constants))
			{
				DematerializeConstantTableBlock(Context, ChildBlock);
			}
		}

		Context.FunctionConstantValues.Add(Block, TArray<FMaterializationValue>(Context.ValueTable.Values.GetData() + ConstantBase, Context.ValueTable.Values.Num() - ConstantBase));
		Context.ValueTable.Values.SetNum(ModuleBase);
	}
}

void FShaderRuntimeMaterializerDXIL::DematerializeFunctionTableReferences(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	// Dematerialize nested blocks
	for (LLVMBlock* ChildBlock : Block->blocks)
	{
		switch (static_cast<LLVMReservedBlock>(ChildBlock->id))
		{
			default:
			{
				break;
			}
			case LLVMReservedBlock::MetadataAttachment:
			{
				DematerializeAttachmentTableReferences(Context, ChildBlock);
				break;
			}
		}
	}

	// Function locals restart at the module value count
	const int32 ModuleBase = Context.ValueTable.Values.Num();
	const uint32 ModuleDematBase = Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator;

	// Parameters, then the constants migrated up front
	const uint32 NumParameters = Context.FunctionBodyParameterCounts[Context.DematerializedFunctionBodies++];
	for (uint32 i = 0; i < NumParameters; i++)
	{
		Context.ValueTable.Values.Add(FMaterializationValue {
			EMaterializationValueType::Runtime,
			Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
		});
	}

	Context.ValueTable.Values.Append(Context.FunctionConstantValues.FindChecked(Block));

	// Set the current canonical bias base
	uint32_t AnchorBase = Context.ValueTable.Values.Num();
	Context.ValueTable.ValueHeads.CanonicalBias = AnchorBase;
	
	// Do a pre-pass that determines the actual biase
	// This is better than just assumes all records have values, to not inflate the VBRs too much
	for (LLVMRecord& Record : Block->records)
	{
		// Dummy visitor
		EMaterializationResult Result = Table::FunctionRecord(
			static_cast<LLVMFunctionRecord>(Record.id),
			Record,
			[&](uint32_t& RecordOffset) { RecordOffset++; },
			[&](uint32_t& RecordOffset, bool bWithValueSemantics) { RecordOffset++; },
			[&](uint32_t& RecordOffset) { RecordOffset++; }
		);
		
		// Assumed value?
		bool bHasValue = EnumHasAnyFlags(Result, EMaterializationResult::Value);
		
		// If function, check the carry mask
		if (static_cast<LLVMFunctionRecord>(Record.id) == LLVMFunctionRecord::InstCall ||
			static_cast<LLVMFunctionRecord>(Record.id) == LLVMFunctionRecord::InstCall2)
		{
			bHasValue = Context.TypeTable.TypeValueCarryMask[Record.Op32(2)];
			Record.hasValue = bHasValue;
		}
		
		Context.ValueTable.ValueHeads.CanonicalBias += bHasValue;
	}
	
	// Actual dematerialization pass
	for (LLVMRecord& Record : Block->records)
	{
		// We maintain two value heads, the forward scan anchor, and the dematerialization anchor
		uint32_t Anchor      = Context.ValueTable.Values.Num();
		uint32_t AnchorDemat = Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator;
		
		EMaterializationResult Result = Table::FunctionRecord(
			static_cast<LLVMFunctionRecord>(Record.id),
			Record,
			[&](uint32_t& RecordOffset)
			{
				Dematerialize::TypeHandler(Context, Record, RecordOffset);
			},
			[&](uint32_t& RecordOffset, bool bWithValueSemantics)
			{
				// Different records have slightly different sign handling
				switch (static_cast<LLVMFunctionRecord>(Record.id))
				{
					case LLVMFunctionRecord::InstPhi:
					{
						Context.ValueTable.UnresolvedOperands.Add(FMaterializationUnresolvedOperand {
							.Record = &Record,
							.RecordOffset = RecordOffset,
							.Anchor = Anchor,
							.AnchorDemat = AnchorDemat,
							.bIsSigned = true
						});
					
						RecordOffset++;
						break;
					}
					default:
					{
						Dematerialize::RelativeValueHandler(Context, Record, RecordOffset, Anchor, AnchorDemat, bWithValueSemantics);
						break;
					}
				}
			},
			[&](uint32_t& RecordOffset)
			{
				Dematerialize::AbsoluteValueHandler(Context, Record, RecordOffset, Anchor, AnchorDemat);
			}
		);
		
		// Allocate if need be
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value) || Record.hasValue)
		{
			Context.ValueTable.Values.Add({
				EMaterializationValueType::Runtime,
				Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
			});
		}
	}
	
	// Resolve pending operands
	for (FMaterializationUnresolvedOperand& UnresolvedOperand : Context.ValueTable.UnresolvedOperands)
	{
		Dematerialize::SignedValueHandler(
			Context, 
			*UnresolvedOperand.Record, UnresolvedOperand.RecordOffset,
			UnresolvedOperand.Anchor, UnresolvedOperand.AnchorDemat
		);
	}
	
	// Cleanup
	Context.ValueTable.UnresolvedOperands.Empty();
	
	// Post-fix header record, the trailing flags are set by clustering
	LLVMRecord HeaderRecord;
	HeaderRecord.id = CanonicalGenericHeaderRecordId;
	HeaderRecord.opCount = 2;
	HeaderRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(HeaderRecord.opCount);
	HeaderRecord.ops[0] = Context.ValueTable.ValueHeads.CanonicalBias;
	HeaderRecord.ops[1] = 0;
	Block->AddRecord(HeaderRecord);

	// Local symbols name values of this body, keep them in dematerialized space
	for (LLVMBlock* ChildBlock : Block->blocks)
	{
		if (ChildBlock->id != static_cast<uint32>(LLVMReservedBlock::ValueSymTab))
		{
			continue;
		}

		for (LLVMRecord& Record : ChildBlock->records)
		{
			if (Record.Is(LLVMSymTabRecord::Entry))
			{
				const FMaterializationValue& Value = Context.ValueTable.Values[Record.Op32(0)];
				checkSlow(Value.Type == EMaterializationValueType::Runtime);
				Record.ops[0] = Value.ValueIndex;
			}
		}
	}

	// Reset the value indexing for modules with multiple functions
	Context.ValueTable.Values.SetNum(ModuleBase);
	Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator = ModuleDematBase;
	
	// Make sure that existing literal and fixed abbreviation operands can accomodate
	InflateAbbreviations(Block);
}

void FShaderRuntimeMaterializerDXIL::MaterializeFunctionTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block)
{
	// Base dematerialized anchor
	uint32_t AnchorBase = Context.ValueTable.ValueHeads.DematerializedValueAllocator;

	// Parameters take the first values of the body
	Context.FunctionBodyParameterBases.Add(AnchorBase);
	Context.ValueTable.ValueHeads.DematerializedValueAllocator += Context.FunctionBodyParameterCounts[Context.FunctionBodyParameterBases.Num() - 1];

	// Materialize nested blocks
	for (LLVMBlock* SubBlock : Block->blocks)
	{
		// Note: We do not re-materialize nested constant blocks, as those have been migrated
		switch (static_cast<LLVMReservedBlock>(SubBlock->id))
		{
			default:
			{
				break;
			}
			case LLVMReservedBlock::MetadataAttachment:
			{
				MaterializeAttachmentTableReferences(Context, SubBlock);
				break;
			}
		}
	} 
	
	// Pop header record for canonical bias
	{
		LLVMRecord HeaderRecord =  Block->records.Last();
		check(HeaderRecord.id == CanonicalGenericHeaderRecordId);
		Context.ValueTable.ValueHeads.CanonicalBias = HeaderRecord.ops[0];
		
		// Remove from addressing
		Block->records.Pop();
		Block->elements.Pop();
	}
	
	// Materialization loop
	for (LLVMRecord& Record : Block->records)
	{
		// Current dematerialized anchor
		uint32_t Anchor = Context.ValueTable.ValueHeads.DematerializedValueAllocator;
	
		EMaterializationResult Result = Table::FunctionRecord(
			static_cast<LLVMFunctionRecord>(Record.id),
			Record,
			[&](uint32_t& RecordOffset)
			{
				Materialize::TypeHandler(
					Context, Record, RecordOffset,
					[&](uint32 CanonicalIndex)
					{
						return MaterializeType(Context, CanonicalIndex);
					}
				);
			},
			[&](uint32_t& RecordOffset, bool bWithValueSemantics)
			{
				// Different records have slightly different sign handling
				switch (static_cast<LLVMFunctionRecord>(Record.id))
				{
					case LLVMFunctionRecord::InstPhi:
					{
						Context.ValueTable.UnresolvedOperands.Add(FMaterializationUnresolvedOperand {
							.Record = &Record,
							.RecordOffset = RecordOffset,
							.bIsSigned = true
						});
						
						RecordOffset++;
						break;
					}
					default:
					{
						Materialize::RelativeValueHandler(
							Context, Record, RecordOffset, Anchor, 
							bWithValueSemantics,
							[&](uint32 CanonicalIndex)
							{
								return MaterializeConstant(Context, CanonicalIndex);
							},
							[&](uint32 CanonicalIndex)
							{
								return MaterializeType(Context, CanonicalIndex);
							}
						);
						break;
					}
				}
			},
			[&](uint32_t& RecordOffset)
			{
				Materialize::AbsoluteValueHandler(
					Context, Record, RecordOffset,
					[&](uint32 CanonicalIndex)
					{
						return MaterializeConstant(Context, CanonicalIndex);
					}
				);
			}
		);
		
		// If function, check the carry mask
		if (static_cast<LLVMFunctionRecord>(Record.id) == LLVMFunctionRecord::InstCall ||
			static_cast<LLVMFunctionRecord>(Record.id) == LLVMFunctionRecord::InstCall2)
		{
			uint32 Index = Record.Op32(2);
			
			// Type may be runtime
			if (Index & ValueRecordNonCanonicalBit)
			{
				Index = Context.TypeTable.InlineToLocalIds[Index & ~ValueRecordNonCanonicalBit];
			}
			
			Record.hasValue = Context.TypeTable.TypeValueCarryMask[Index];
		}

		// Keep the anchor around
		Record.sourceAnchor = Context.ValueTable.ValueHeads.DematerializedValueAllocator;
		
		// Allocate if it has a value
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value) || Record.hasValue)
		{
			Context.ValueTable.ValueHeads.DematerializedValueAllocator++;
		}
	}
	
	// Resolve pending operands
	for (FMaterializationUnresolvedOperand& UnresolvedOperand : Context.ValueTable.UnresolvedOperands)
	{
		Materialize::SignedValueHandler(
			Context, 
			*UnresolvedOperand.Record, UnresolvedOperand.RecordOffset,
			[&](uint32 CanonicalIndex)
			{
				return MaterializeConstant(Context, CanonicalIndex);
			}
		);
	}
	
	// Cleanup
	Context.ValueTable.UnresolvedOperands.Reset();

	// Reset the value anchor
	Context.ValueTable.ValueHeads.MaxDematerializedValueAllocator = FMath::Max(Context.ValueTable.ValueHeads.DematerializedValueAllocator, Context.ValueTable.ValueHeads.MaxDematerializedValueAllocator);
	Context.ValueTable.ValueHeads.DematerializedValueAllocator = AnchorBase;
}

void FShaderRuntimeMaterializerDXIL::MaterializeTypeTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block)
{
	// Number of inlined records
	uint32 NumSourceRecords = Block->records.Num();
	
	// Upper bound on inline ids, avoids growth during the loop below
	Context.TypeTable.InlineToLocalIds.Reserve(NumSourceRecords);
	
	// Last name record waiting to be assigned
	uint32 LastNameRecord = UINT32_MAX;
	
	// Remove any record ordering
	Block->elements.Empty();
	
	for (uint32_t i = 0; i < NumSourceRecords; i++)
	{
		// Copy due to TArray address check
		LLVMRecord Record = Block->records[i];
		Record.abbreviation.type = LLVMRecordAbbreviationType::None;
		
		// Special records
		switch (Record.id)
		{
		default:
			break;
		case CanonicalGenericHeaderRecordId:
			Indexing::HandleRecord(Context, Record);
			continue;
		case static_cast<uint32>(LLVMTypeRecord::StructName):
			LastNameRecord = i;
			continue;
		}
		
		// Materialize all the references in-place
		EMaterializationResult Result = MaterializeTypeReferences(Context, Record, false);
		
		// Has pending name?
		if (LastNameRecord != UINT32_MAX)
		{
			LLVMRecord NameRecord = Block->records[LastNameRecord];
			NameRecord.abbreviation.type = LLVMRecordAbbreviationType::None;
			
			// Canonicalized?
			if (NameRecord.opCount == 1)
			{
				// Fill name record
				LLVMCanonicalSymbol& Symbol = Context.Table->CanonicalSymbols.Records[NameRecord.ops[0]];
				NameRecord.opCount = Symbol.Name.Len();
				NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(NameRecord.opCount);
				AnsiToRecord(NameRecord, 0, Symbol.Name);
			}
			else
			{
				// Remove terminator
				NameRecord.opCount--;
			}

			Context.TypeTable.EmitterBlock->AddRecord(NameRecord);
			LastNameRecord = UINT32_MAX;
		}
		
		// Allocate canonical value
		uint32 Id = Context.TypeTable.ValueHeads.LinearCanonicalAllocator++;
		Record.result = Id;
		Record.userRecord = true;
		
		// Allocate LLVM value
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value))
		{
			Context.TypeTable.InlineToLocalIds.Add(Id);
			Record.sourceAnchor = Context.TypeTable.ValueHeads.DematerializedValueAllocator++;
		}
	
		Context.TypeTable.EmitterBlock->AddRecord(Record);
	}
	
	// Set limit
	Context.TypeTable.ValueHeads.MaxDematerializedValueAllocator = Context.TypeTable.ValueHeads.DematerializedValueAllocator;
}

void FShaderRuntimeMaterializerDXIL::MaterializeConstantTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block)
{
	// Number of inlined records
	uint32 NumSourceRecords = Block->records.Num();
	
	// Last type record waiting to be assigned
	uint32 LastTypeRecord = UINT32_MAX;
	
	// Remove any record ordering
	Block->elements.Empty();
	
	for (uint32_t i = 0; i < NumSourceRecords; i++)
	{
		// Copy due to TArray address check
		LLVMRecord Record = Block->records[i];
		Record.abbreviation.type = LLVMRecordAbbreviationType::None;
		
		// Special records
		switch (Record.id)
		{
		default:
			break;
		case CanonicalGenericHeaderRecordId:
			Indexing::HandleRecord(Context, Record);
			continue;
		case static_cast<uint32>(LLVMConstantRecord::SetType):
			LastTypeRecord = i;
			continue;
		}
		
		// Materialize all the references in-place
		EMaterializationResult Result = MaterializeConstantReferences(Context, Record, false);
		
		// Has pending type?
		if (LastTypeRecord != UINT32_MAX)
		{
			LLVMRecord TypeRecord = Block->records[LastTypeRecord];
			TypeRecord.abbreviation.type = LLVMRecordAbbreviationType::None;
			
			// TODO: This is a mess!
			Context.ValueTable.LastCanonicalType = UINT32_MAX;
			
			// Materialize the type
			uint32 RecordOffset = 0;
			Materialize::TypeHandler(
				Context, TypeRecord, RecordOffset,
				[&](uint32 CanonicalIndex)
				{
					return MaterializeType(Context, CanonicalIndex);
				}
			);
			
			Context.ValueTable.EmitterBlock->AddRecord(TypeRecord);
			LastTypeRecord = UINT32_MAX;
		}
		
		// Allocate canonical value
		uint32 Id = Context.ValueTable.ValueHeads.LinearCanonicalAllocator++;
		Record.result = Id;
		Record.userRecord = true;
		
		// Allocate LLVM value
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value))
		{
			Record.sourceAnchor = Context.ValueTable.ValueHeads.DematerializedValueAllocator++;
		}
	
		Context.ValueTable.EmitterBlock->AddRecord(Record);
	}
	
	// Set limit
	Context.ValueTable.ValueHeads.MaxDematerializedValueAllocator = Context.ValueTable.ValueHeads.DematerializedValueAllocator;
}

void FShaderRuntimeMaterializerDXIL::MaterializeMetadataTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block)
{
	// Special block, kinds are handled separately
	if (!Block->records.IsEmpty() && Block->records[0].id == CanonicalKindHeaderRecordId)
	{
		MaterializeMetaKindTableReferences(Context, RootBlock, Block);
		return;
	}
	
	// Number of inlined records
	uint32 NumSourceRecords = Block->records.Num();
	
	// Last name record waiting to be assigned
	uint32 LastNameRecord = UINT32_MAX;
	
	// Remove any record ordering
	Block->elements.Empty();
	
	for (uint32_t i = 0; i < NumSourceRecords; i++)
	{
		// Copy due to TArray address check
		LLVMRecord Record = Block->records[i];
		Record.abbreviation.type = LLVMRecordAbbreviationType::None;
		
		// Special records
		switch (Record.id)
		{
		default:
			break;
		case CanonicalGenericHeaderRecordId:
			Indexing::HandleRecord(Context, Record);
			continue;
		case static_cast<uint32>(LLVMMetadataRecord::Name):
			LastNameRecord = i;
			continue;
		}
		
		// Materialize all the references in-place
		EMaterializationResult Result = MaterializeMetadataReferences(Context, Record, false);
		
		// Has pending name?
		if (LastNameRecord != UINT32_MAX)
		{
			LLVMRecord NameRecord = Block->records[LastNameRecord];
			NameRecord.abbreviation.type = LLVMRecordAbbreviationType::None;
			
			// Canonicalized?
			if (NameRecord.opCount == 1)
			{
				// Fill name record
				LLVMCanonicalSymbol& Symbol = Context.Table->CanonicalSymbols.Records[NameRecord.ops[0]];
				NameRecord.opCount = Symbol.Name.Len();
				NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(NameRecord.opCount);
				AnsiToRecord(NameRecord, 0, Symbol.Name);
			}
			else
			{
				// Remove terminator
				NameRecord.opCount--;
			}

			Context.MetaTable.EmitterBlock->AddRecord(NameRecord);
			LastNameRecord = UINT32_MAX;
		}
		
		// Allocate canonical value
		uint32 Id = Context.MetaTable.ValueHeads.LinearCanonicalAllocator++;
		Record.result = Id;
		Record.userRecord = true;
		
		// Allocate LLVM value
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value))
		{
			Record.sourceAnchor = Context.MetaTable.ValueHeads.DematerializedValueAllocator++;
		}
	
		Context.MetaTable.EmitterBlock->AddRecord(Record);
	}
	
	// Set limit
	Context.MetaTable.ValueHeads.MaxDematerializedValueAllocator = Context.MetaTable.ValueHeads.DematerializedValueAllocator;
}

void FShaderRuntimeMaterializerDXIL::MaterializeMetaKindTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block)
{
	// Number of inlined records
	uint32 NumSourceRecords = Block->records.Num();
	
	// Remove any record ordering
	Block->elements.Empty();
	
	for (uint32_t i = 0; i < NumSourceRecords; i++)
	{
		// Copy due to TArray address check
		LLVMRecord Record = Block->records[i];
		Record.abbreviation.type = LLVMRecordAbbreviationType::None;
		
		// Special records
		switch (Record.id)
		{
		default:
			break;
		case CanonicalKindHeaderRecordId:
			Context.KindTable.ValueHeads.CanonicalBias = Record.ops[0];
			continue;
		case CanonicalKindListRecordId:
			{
				if (Record.opCount == 1)
				{
					const LLVMDecodedCanonicalSymbolRecord& ListSymbol = Context.Table->DecodedSymbols.Records[Record.ops[0]];
					MaterializeKindList(Context, Context.Table->DecodedSymbols.Names.GetData() + ListSymbol.NameOffset, ListSymbol.NameLength);
				}
				else
				{
					const FAnsiString InlineList = RecordToAnsi(Record, 0);
					MaterializeKindList(Context, *InlineList, InlineList.Len());
				}
				continue;
			}
		}
		
		// Allocate canonical value
		uint32 Id = Context.KindTable.ValueHeads.LinearCanonicalAllocator++;
		Record.result = Id;
		Record.userRecord = true;
		
		// Allocate LLVM value
		Record.sourceAnchor = Context.KindTable.ValueHeads.DematerializedValueAllocator++;
	
		Context.KindTable.EmitterBlock->AddRecord(Record);
	}
	
	// Set limit
	Context.KindTable.ValueHeads.MaxDematerializedValueAllocator = Context.KindTable.ValueHeads.DematerializedValueAllocator;
}

void FShaderRuntimeMaterializerDXIL::DematerializeAttachmentTableReferences(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	// Nothing implicitly references these attachment references, so we have to keep them in
	for (LLVMRecord& Record : Block->records)
	{
		uint32_t Offset = 0;
		
		// Function differentiator
		if (Record.opCount % 2 != 0)
		{
			Offset = 1;
		} 
		
		for (uint32_t i = Offset; i < Record.opCount; i += 2)
		{
			// Canonical kind
			Record.ops[i + 0] = Indexing::EncodeValue(Context.KindTable, Record.ops[i + 0]);
	
			// Canonical node
			Record.ops[i + 1] = Indexing::EncodeValue(Context.MetaTable, Record.ops[i + 1]);
		}
	}
}

void FShaderRuntimeMaterializerDXIL::MaterializeAttachmentTableReferences(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	for (LLVMRecord& Record : Block->records)
	{
		uint32_t Offset = 0;
		
		// Function differentiator
		if (Record.opCount % 2 != 0)
		{
			Offset = 1;
		} 
		
		for (uint32_t i = Offset; i < Record.opCount; i += 2)
		{
			// Kind
			if (Indexing::IsCanonical(Context.KindTable, Record.ops[i + 0]))
			{
				uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Context.KindTable, Record.ops[i + 0]);
				uint32 KindIndex = MaterializeKind(Context, CanonicalIndex);
				
				// Canonical kind
				Record.ops[i + 0] = KindIndex;
			}
			else
			{
				// Stitching handles this
				Record.ops[i + 0] |= ValueRecordNonCanonicalBit;
			}
			
			// Node
			if (Indexing::IsCanonical(Context.MetaTable, Record.ops[i + 1]))
			{
				uint32 CanonicalIndex = Indexing::GetCanonicalIndex(Context.MetaTable, Record.ops[i + 1]);
				uint32 NodeIndex = MaterializeMetadata(Context, CanonicalIndex);

				// Canonical node
				Record.ops[i + 1] = NodeIndex;
			}
			else
			{
				// Stitching handles this
				Record.ops[i + 1] |= ValueRecordNonCanonicalBit;
			}
		}
	}
}

void FShaderRuntimeMaterializerDXIL::DematerializeMetaKindTypeTable(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	const bool bKindList = IsShaderRuntimeBitExactEnabled();
	
	TArray<uint32, TArenaAllocator<>> InlineIndices;
	TArray<FAnsiString, TInlineAllocator<32>> KindNames;
	
	for (int32 i = 0; i < Block->records.Num(); i++)
	{
		const LLVMRecord& Record = Block->records[i];
		if (bKindList)
		{
			if (static_cast<int32>(Record.Op32(0)) >= KindNames.Num())
			{
				KindNames.SetNum(Record.Op32(0) + 1);
			}

			KindNames[Record.Op32(0)] = RecordToAnsi(Record, 1);
		}
		
		// Grow on demand
		if (static_cast<int32>(Record.Op32(0)) >= Context.KindTable.Values.Num())
		{
			Context.KindTable.Values.SetNum(Record.Op32(0) + 1);
		}
		
		// Try to canonicalize
		if (uint32 CanonicalIndex = CanonicalizeSymbol(Context, RecordToAnsi(Record, 1)); CanonicalIndex != UINT32_MAX)
		{
			Context.KindTable.Values[Record.Op32(0)] = FMaterializationValue {
				EMaterializationValueType::Canonical,
				CanonicalIndex
			};
		}
		else
		{			
			InlineIndices.Add(i);
		}
	}
	
	// We encode canonical indices after inline records
	Context.KindTable.ValueHeads.CanonicalBias = InlineIndices.Num();
	
	// All implicitly referenced
	Block->elements.Empty();
	
	if (InlineIndices.IsEmpty() && !bKindList)
	{
		return;
	}
	
	// Add header record
	LLVMRecord HeaderRecord;
	HeaderRecord.id = CanonicalKindHeaderRecordId;
	HeaderRecord.opCount = 1;
	HeaderRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(HeaderRecord.opCount);
	HeaderRecord.ops[0] = Context.KindTable.ValueHeads.CanonicalBias;
	Block->AddRecord(HeaderRecord);
	
	// Add back inline records
	for (uint32 InlineIndex : InlineIndices)
	{
		// Copy due to TArray address check
		LLVMRecord Record = Block->records[InlineIndex];
		Record.abbreviation.type = LLVMRecordAbbreviationType::None;
		
		// Linearize runtime index
		uint32 Id = Context.KindTable.ValueHeads.LinearDematerializedValueAllocator++;
		
		Context.KindTable.Values[Record.Op32(0)] = FMaterializationValue {
			EMaterializationValueType::Runtime,
			Id
		};
	
		// Linearize runtime index
		Record.ops[0] = Id;
		
		// Add to remote block
		Block->AddRecord(Record);
	}

	// Combine as one symbol
	if (bKindList)
	{
		FAnsiString KindList;
		for (int32 i = 0; i < KindNames.Num(); i++)
		{
			if (i > 0)
			{
				KindList.AppendChar(KindListSeparator);
			}

			KindList += KindNames[i];
		}

		// One canonical index when the table has the list, the characters inline when pruning dropped it
		LLVMRecord ListRecord;
		ListRecord.id = CanonicalKindListRecordId;
		const int32 ListIndex = CanonicalizeSymbol(Context, KindList);
		if (ListIndex != INDEX_NONE)
		{
			ListRecord.opCount = 1;
			ListRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(1);
			ListRecord.ops[0] = ListIndex;
		}
		else
		{
			ListRecord.opCount = KindList.Len();
			ListRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(FMath::Max(1, KindList.Len()));
			AnsiToRecord(ListRecord, 0, KindList);
		}

		Block->AddRecord(ListRecord);
	}
}

int32 FShaderRuntimeMaterializerDXIL::CanonicalizeSymbol(FModuleDematerializationContext& Context, const FAnsiString& Symbol)
{
	LLVMCanonicalSymbol Canonical{};
	Canonical.Name = Symbol;
		
	// Get identity hash
	FStructuralIdentityHash Hash = GetSymbolIdentityHash(Context.Table, Canonical);
		
	// New canonical?
	if (!Context.Table->CanonicalSymbols.Ids.Contains(Hash))
	{
		// If already committed, symbol isn't part of the table
		if (Context.Table->bCommitted)
		{
			return INDEX_NONE;
		}
		
		// Add it
		uint32 CanonicalIndex = Context.Table->CanonicalSymbols.Records.Num();
		Context.Table->CanonicalSymbols.Records.Add(Canonical);
		Context.Table->CanonicalSymbols.Ids.Add(Hash, CanonicalIndex);
	}
	
	int32 CanonicalIndex = Context.Table->CanonicalSymbols.Ids.FindChecked(Hash);
	if (!Context.Table->bCommitted)
	{
		Context.Table->CanonicalSymbols.Records[CanonicalIndex].HitCount++;
	}
	
	return CanonicalIndex;
}

FAnsiString FShaderRuntimeMaterializerDXIL::RecordToAnsi(const LLVMRecord& Record, uint32 OpOffset)
{
	FAnsiString Name{};
		
	for (uint32 opIndex = OpOffset; opIndex < Record.opCount; opIndex++)
	{
		Name.AppendChar(Record.ops[opIndex]);
	}
	
	return Name;
}

void FShaderRuntimeMaterializerDXIL::AnsiToRecord(LLVMRecord& Record, uint32 OpOffset, const FAnsiString& Ansi)
{
	for (int32_t i = 0; i < Ansi.Len(); i++)
	{
		Record.ops[i + OpOffset] = Ansi[i];
	}
}

void FShaderRuntimeMaterializerDXIL::DematerializeSymbolTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	for (LLVMRecord& Record : Block->records)
	{
		switch (static_cast<LLVMSymTabRecord>(Record.id))
		{
			default:
			{
				break;
			}
			case LLVMSymTabRecord::Entry:
			{
				// TODO: Patch value indices (0)!
					
				// Try to canonicalize
				if (int32 CanonicalIndex = CanonicalizeSymbol(Context, RecordToAnsi(Record, 1)); CanonicalIndex != INDEX_NONE)
				{
					// Nothing implicitly references symbols, so we instead just keep the index around
					Record.abbreviation.type = LLVMRecordAbbreviationType::None;
					Record.opCount = 2;
					Record.ops[1] = CanonicalIndex;
				}
				else
				{
					// Write terminator to differentiate
					TerminateInlineSymbol(Context, Record);
				}
			}
		}
	}
}

void FShaderRuntimeMaterializerDXIL::MaterializeSymbolTableBlock(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block)
{
	for (LLVMRecord& Record : Block->records)
	{
		switch (static_cast<LLVMSymTabRecord>(Record.id))
		{
			default:
			{
				break;
			}
			case LLVMSymTabRecord::Entry:
			{
				// Canonicalized?
				if (Record.opCount == 2)
				{
					// TODO: Patch value indices!
					uint32 ValueIndex = Record.ops[0];

					// Fill symtab record
					LLVMCanonicalSymbol& Symbol = Context.Table->CanonicalSymbols.Records[Record.ops[1]];
					Record.opCount = 1 + Symbol.Name.Len();
					Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(Record.opCount);
					Record.ops[0] = ValueIndex;
					AnsiToRecord(Record, 1, Symbol.Name);
				}
				else
				{
					// Remove terminator
					Record.opCount--;
				}
				break;
			}
		}
	}
}

template<typename T>
void FShaderRuntimeMaterializerDXIL::CreateCanonicalizedNameRecord(FModuleDematerializationContext& Context, LLVMBlock* Block, T id, const FAnsiString& Name)
{
	if (int32 CanonicalNameIndex = CanonicalizeSymbol(Context, Name); CanonicalNameIndex != INDEX_NONE)
	{
		LLVMRecord NameRecord{};
		NameRecord.id = static_cast<uint32>(id);
		NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(1);
		NameRecord.opCount = 1;
		NameRecord.ops[0] = CanonicalNameIndex;
		Block->AddRecord(NameRecord);
	}
	else
	{
		LLVMRecord NameRecord{};
		NameRecord.id = static_cast<uint32>(id);
		NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(Name.Len() + 1);
		NameRecord.opCount = Name.Len() + 1;
		NameRecord.ops[0] = CanonicalNameIndex;
		
		// Copy over inline
		for (int32 i = 0; i < Name.Len(); i++)
		{
			NameRecord.ops[i] = Name[i];
		}
		
		// Write terminator to differentiate
		NameRecord.ops[Name.Len()] = SymbolInlineTerminator;
		
		Block->AddRecord(NameRecord);
	}
}

void FShaderRuntimeMaterializerDXIL::TerminateInlineSymbol(FModuleDematerializationContext& Context, LLVMRecord& Record)
{
	// Copy over old operands
	uint64_t* ops = Context.RecordAllocator.AllocateArray<uint64_t>(Record.opCount + 1 );
	FMemory::Memcpy(ops, Record.ops, sizeof(uint64_t) * Record.opCount);
	
	// Write terminator
	ops[Record.opCount++] = SymbolInlineTerminator;
	Record.ops = ops;
}

void FShaderRuntimeMaterializerDXIL::DematerializeTypeTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	DematerializeCanonicalTableBlock(
		Context,
		Context.TypeTable,
		Context.Table->CanonicalType,
		Block, 
		[&](
			LLVMIntermediateRecord& Canonical, 
			const LLVMRecord& Record)
		{
			// Handle naming and special records
			switch (static_cast<LLVMTypeRecord>(Canonical.Id))
			{
				default:
				{
					break;
				}
				case LLVMTypeRecord::StructNamed:
				{
					Canonical.Name = Context.TypeTable.PendingName;
					Context.TypeTable.PendingName.Empty();
					break;
				}
				case LLVMTypeRecord::StructName:
				{
					Context.TypeTable.PendingName.Empty();
			
					for (uint32 opIndex = 0; opIndex < Record.opCount; opIndex++)
					{
						Context.TypeTable.PendingName.AppendChar(static_cast<ANSICHAR>(Record.Op32(opIndex)));
					}
					break;
				}
				case LLVMTypeRecord::NumEntry:
				{
					return EMaterializationResult::Skip;
				}
			}
					
			// Is this type inlined?
			bool bAnyOperandInline = false;
					
			// Handle value carry
			switch (static_cast<LLVMTypeRecord>(Record.id))
			{
				default:
					Context.TypeTable.TypeValueCarryMask.Add(true);
					break;
				case LLVMTypeRecord::NumEntry:
				case LLVMTypeRecord::StructName:
					break;
				case LLVMTypeRecord::Void:
					Context.TypeTable.TypeValueCarryMask.Add(false);
					break;
				case LLVMTypeRecord::Function:
					bool bHasCarry = Context.TypeTable.TypeValueCarryMask[Record.Op32(1)];
					Context.TypeTable.TypeValueCarryMask.Add(bHasCarry);
					break;
			}

			// Function types list the vararg flag and return type before the parameters
			if (Context.TypeTable.TypeParameterCounts.Num() < Context.TypeTable.TypeValueCarryMask.Num())
			{
				Context.TypeTable.TypeParameterCounts.Add(Record.Is(LLVMTypeRecord::Function) ? Record.opCount - 2 : 0);
			}
				
			// Actual handler
			EMaterializationResult Result = Table::TypeRecord(
				static_cast<LLVMTypeRecord>(Canonical.Id),
				Canonical.Operands.Num(),
				[&](uint32 OpIndex)
				{
					FMaterializationValue& Value = Context.TypeTable.Values[Record.Op32(OpIndex)];
						
					// If the referenced type is runtime, so is this
					if (Value.Type == EMaterializationValueType::Runtime)
					{
						bAnyOperandInline = true;
					}
						
					Canonical.Operands[OpIndex] = Value.ValueIndex;
				},
				Table::NoHandler
			);
					
			// If any operand was inlined, ignore this entire record
			if (bAnyOperandInline)
			{
				EnumAddFlags(Result, EMaterializationResult::Inline);
			}
			else
			{
				// TODO: Hack!
				if (!Canonical.Name.IsEmpty())
				{
					(void)CanonicalizeSymbol(Context, Canonical.Name);
				}
			}

			return Result;
		},
		[&](LLVMIntermediateRecord& Canonical, LLVMRecord& Record)
		{
			// Record was inlined, add name if needed
			if (!Canonical.Name.IsEmpty())
			{
				CreateCanonicalizedNameRecord(Context, Context.TypeTable.Block, LLVMTypeRecord::StructName, Canonical.Name);
			}
				
			// Patch the type references of the inlined record
			Table::TypeRecord(
				static_cast<LLVMTypeRecord>(Record.id),
				Record.opCount,
				[&](uint32 OpIndex)
				{
					FMaterializationValue& Value = Context.TypeTable.Values[Record.Op32(OpIndex)];
					Record.ops[OpIndex] = Indexing::EncodeValue(Context.TypeTable, Value);
				},
				Table::NoHandler
			);
		},
		[&](LLVMCanonicalizedTypeRecord&, uint32 CanonicalIndex, bool bHasValue, bool bInline)
		{
			if (bHasValue)
			{
				// Value allocation
				if (bInline)
				{
					Context.TypeTable.Values.Add(FMaterializationValue {
						EMaterializationValueType::Runtime,
						Context.TypeTable.ValueHeads.LinearDematerializedValueAllocator++
					});
				}
				else
				{
					Context.TypeTable.Values.Add(FMaterializationValue {
						EMaterializationValueType::Canonical,
						CanonicalIndex
					});
				}
			}
		}
	);
}

void FShaderRuntimeMaterializerDXIL::DematerializeConstantTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	// The current type
	FMaterializationValue SetTypeValue;
	
	DematerializeCanonicalTableBlock(
		Context,
		Context.ValueTable,
		Context.Table->CanonicalConstant,
		Block,
		[&](
		LLVMIntermediateRecord& Canonical,
		const LLVMRecord& Record)
	{
		// Special case
		if (Record.Is(LLVMConstantRecord::SetType))
		{
			SetTypeValue = Context.TypeTable.Values[Record.Op32(0)];
			return EMaterializationResult::Skip;
		}
				
		// If the type is inline, so is this
		bool bAnyOperandInline = SetTypeValue.Type == EMaterializationValueType::Runtime;

		EMaterializationResult Result = Table::ConstantRecord(
			static_cast<LLVMConstantRecord>(Canonical.Id),
			Record.opCount,
			[&](uint32 OpIndex)
			{
				FMaterializationValue& Value = Context.ValueTable.Values[Record.Op32(OpIndex)];
					
				// If the referenced constant is inline, so is this
				if (Value.Type == EMaterializationValueType::Runtime)
				{
					bAnyOperandInline = true;
				}
					
				Canonical.Operands[OpIndex] = Value.ValueIndex;
			},
			[&](uint32 OpIndex)
			{
				FMaterializationValue& Value = Context.TypeTable.Values[Record.Op32(OpIndex)];
					
				// If the referenced type is inline, so is this
				if (Value.Type == EMaterializationValueType::Runtime)
				{
					bAnyOperandInline = true;
				}
				
				Canonical.Operands[OpIndex] = Value.ValueIndex;
			},
			Table::NoHandler
		);
				
		// Keep space intact
		Canonical.CanonicalType = Indexing::EncodeValue(Context.TypeTable, SetTypeValue);
		
		// If any operand is inlined, then skip the entire record
		if (bAnyOperandInline)
		{
			EnumAddFlags(Result, EMaterializationResult::Inline);
		}
		
		return Result;
	},
	[&](LLVMIntermediateRecord& Canonical, LLVMRecord& Record)
	{
		checkSlow(Canonical.CanonicalType != UINT32_MAX);
			
		// TODO: This is a ginormous waste of space, check the last set type
		LLVMRecord NameRecord{};
		NameRecord.id = static_cast<uint32>(LLVMConstantRecord::SetType);
		NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(1);
		NameRecord.opCount = 1;
		NameRecord.ops[0] = Canonical.CanonicalType;
		Context.ValueTable.Block->AddRecord(NameRecord);
			
		// The constant was inlined, patch the references
		Table::ConstantRecord(
			static_cast<LLVMConstantRecord>(Canonical.Id),
			Record.opCount,
			[&](uint32 OpIndex)
			{
				FMaterializationValue& Value = Context.ValueTable.Values[Record.Op32(OpIndex)];
				Record.ops[OpIndex] = Indexing::EncodeValue(Context.ValueTable, Value);
			},
			[&](uint32 OpIndex)
			{
				FMaterializationValue& Value = Context.TypeTable.Values[Record.Op32(OpIndex)];
				Record.ops[OpIndex] = Indexing::EncodeValue(Context.TypeTable, Value);
			},
			Table::NoHandler
		);
	},
	[&](LLVMCanonicalizedConstantRecord&, uint32 CanonicalIndex, bool bHasValue, bool bInline)
	{
		if (bHasValue)
		{
			// Allocate value
			if (bInline)
			{
				Context.ValueTable.Values.Add(FMaterializationValue {
					EMaterializationValueType::Runtime,
					Context.ValueTable.ValueHeads.LinearDematerializedValueAllocator++
				});
			}
			else
			{
				Context.ValueTable.Values.Add(FMaterializationValue {
					EMaterializationValueType::Canonical,
					CanonicalIndex
				});
			}
		}
	});
}

void FShaderRuntimeMaterializerDXIL::DematerializeMetaTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block)
{
	// Special block, kinds are handled separately
	if (Block->records[0].id == static_cast<uint32_t>(LLVMMetadataRecord::Kind))
	{
		DematerializeMetaKindTypeTable(Context, Block);
		return;
	}
	
	DematerializeCanonicalTableBlock(
		Context,
		Context.MetaTable,
		Context.Table->CanonicalMetadata,	
		Block,
		[&](
		LLVMIntermediateRecord& Canonical, 
		const LLVMRecord& Record)
	{
		// Special records
		switch (static_cast<LLVMMetadataRecord>(Canonical.Id))
		{
			default:
			{
				break;
			}
			case LLVMMetadataRecord::Name:
			{
				Context.MetaTable.PendingName.Empty();
		
				for (uint32 opIndex = 0; opIndex < Record.opCount; opIndex++)
				{
					Context.MetaTable.PendingName.AppendChar(static_cast<ANSICHAR>(Record.Op32(opIndex)));
				}
					
				return EMaterializationResult::Skip;
			}
		}
				
		// Is this metadata inlined?
		bool bAnyOperandInline = false;
				
		// TODO: While we reconstruct distinct nodes structure, we currently don't reconstruct identities correctly.
		// Distinct nodes may appear multiple times to represent identity, to represent this we need to encode
		// keep a represent ordinality. That's all fine, except that distinct nodes may also be cyclical beyond
		// the self reference. So... for the time being, just skip them.
		if (Record.Is(LLVMMetadataRecord::DistinctNode))
		{
			bAnyOperandInline = true;
		}

		// Named?
		if (!Context.MetaTable.PendingName.IsEmpty())
		{
			// Metadata, along with constants and types, rely on implicit referencing to pull in dependencies
			// Named records are an exception, they have no references, and typically act as "root" nodes that pull
			// in most of the metadata tree, so always inline them.
			bAnyOperandInline = true;
			
			Canonical.Name = Context.MetaTable.PendingName;
			Context.MetaTable.PendingName.Empty();
		}
	
		EMaterializationResult Result = Table::MetadataRecord(
			static_cast<LLVMMetadataRecord>(Canonical.Id),
			Record.opCount,
			[&](uint32 opIndex, bool bNullable = true)
			{
				// Nullables are just +1
				if (bNullable)
				{
					if (Record.Op32(opIndex))
					{
						uint32 Index = Record.Op32(opIndex) - 1;
						
						// Special case, do not encode canonical nor relative self references
						if (Index == Context.MetaTable.Values.Num())
						{
							Canonical.Operands[opIndex] = MetadataRecordSelfReference;
							return;
						}
						
						const FMaterializationValue& Value = Context.MetaTable.Values[Index];
						
						// If the node is inlined, so is this
						if (Value.Type == EMaterializationValueType::Runtime)
						{
							bAnyOperandInline = true;
						}
						
						Canonical.Operands[opIndex] = Value.ValueIndex + 1;
					}
				}
				else
				{
					const FMaterializationValue& Value = Context.MetaTable.Values[Record.Op32(opIndex)];
					
					// If the node is inlined, so is this
					if (Value.Type == EMaterializationValueType::Runtime)
					{
						bAnyOperandInline = true;
					}
					
					Canonical.Operands[opIndex] = Value.ValueIndex;
				}
			},
			[&](uint32 OpIndex)
			{
				const FMaterializationValue& Value = Context.TypeTable.Values[Record.Op32(OpIndex)];
					
				// If the type is inlined, so is this
				if (Value.Type == EMaterializationValueType::Runtime)
				{
					bAnyOperandInline = true;
				}
				
				Canonical.Operands[OpIndex] = Value.ValueIndex;
			},
			[&](uint32 OpIndex)
			{
				const FMaterializationValue& Value = Context.ValueTable.Values[Record.Op32(OpIndex)];
					
				// If the type is inlined, so is this
				if (Value.Type == EMaterializationValueType::Runtime)
				{
					bAnyOperandInline = true;
				}
					
				Canonical.Operands[OpIndex] = Value.ValueIndex;
			},
			Table::NoHandler
		);
				
		// If any operand is inlined, the entire record is
		if (bAnyOperandInline)
		{
			EnumAddFlags(Result, EMaterializationResult::Inline);
		}
				
		return Result;
	},
	[&](LLVMIntermediateRecord& Canonical, LLVMRecord& Record)
	{
		// Keep the name records alive
		if (!Canonical.Name.IsEmpty())
		{
			CreateCanonicalizedNameRecord(Context, Context.MetaTable.Block, LLVMMetadataRecord::Name, Canonical.Name);
		}
			
		// The metadata was inlined, patch the references
		Table::MetadataRecord(
			static_cast<LLVMMetadataRecord>(Canonical.Id),
			Record.opCount,
			[&](uint32 opIndex, bool bNullable = true)
			{
				// Nullables are just +1
				if (bNullable)
				{
					if (Record.Op32(opIndex))
					{
						// Special case, keep self references as is
						if (Canonical.Operands[opIndex] == MetadataRecordSelfReference)
						{
							Record.ops[opIndex] = MetadataRecordSelfReference;
							return;
						}
						
						uint32 Index = Record.Op32(opIndex) - 1;
						const FMaterializationValue& Value = Context.MetaTable.Values[Index];
						Record.ops[opIndex] = Indexing::EncodeValue(Context.MetaTable, Value) + 1;
					}
				}
				else
				{
					const FMaterializationValue& Value = Context.MetaTable.Values[Record.Op32(opIndex)];
					Record.ops[opIndex] = Indexing::EncodeValue(Context.MetaTable, Value);
				}
			},
			[&](uint32 OpIndex)
            {
            	FMaterializationValue& Value = Context.TypeTable.Values[Record.Op32(OpIndex)];
				Record.ops[OpIndex] = Indexing::EncodeValue(Context.TypeTable, Value);
            },
			[&](uint32 OpIndex)
            {
            	FMaterializationValue& Value = Context.ValueTable.Values[Record.Op32(OpIndex)];
				Record.ops[OpIndex] = Indexing::EncodeValue(Context.ValueTable, Value);
            },
			Table::NoHandler
		);
	},
	[&](LLVMCanonicalizedMetadataRecord&, uint32 CanonicalIndex, bool bHasValue, bool bInline)
	{
		if (bHasValue)
		{
			// Value allocation
			if (bInline)
			{
				Context.MetaTable.Values.Add(FMaterializationValue {
					EMaterializationValueType::Runtime,
					Context.MetaTable.ValueHeads.LinearDematerializedValueAllocator++
				});
			}
			else
			{
				Context.MetaTable.Values.Add(FMaterializationValue {
					EMaterializationValueType::Canonical,
					CanonicalIndex
				});
			}
		}
	});
}

void FShaderRuntimeMaterializerDXIL::StitchFunctionTable(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	// Function locals restart at the module value count
	const uint32 AnchorBase = Context.ValueTable.ValueHeads.LinearValueAllocator;

	// The exact layout gets the operand classification as it is stitched
	FPermuteSidecar* Sidecar = Context.Sidecar;
	if (Sidecar)
	{
		if (Sidecar->BodyStart.Num() == 0)
		{
			Sidecar->ConstantEnd = AnchorBase;
		}

		Sidecar->BodyStart.Add(Sidecar->InstructionCount);
	}

	// Parameters take the first values of the body
	const int32 BodyIndex = Context.StitchedFunctionBodies++;
	for (uint32 i = 0; i < Context.FunctionBodyParameterCounts[BodyIndex]; i++)
	{
		Context.ValueTable.ValueRemap[Context.FunctionBodyParameterBases[BodyIndex] + i] = Context.ValueTable.ValueHeads.LinearValueAllocator++;
	}

	// Parameters sit below the instruction base, the permutation renumbers them like every other value ahead of the body
	Context.SidecarInstructionBase = Context.ValueTable.ValueHeads.LinearValueAllocator;

	// Stitch nested blocks
	for (LLVMBlock* ChildBlock : Block->blocks)
	{
		switch (static_cast<LLVMReservedBlock>(ChildBlock->id))
		{
			default:
			{
				break;
			}
			case LLVMReservedBlock::MetadataAttachment:
			{
				StitchAttachmentTable(Context, ChildBlock);
				break;
			}
		}
	}
	
	for (int32 RecordIndex = 0; RecordIndex < Block->records.Num(); RecordIndex++)
	{
		LLVMRecord& Record = Block->records[RecordIndex];
		Context.SidecarInstruction = INDEX_NONE;
		Context.SidecarCurrent = nullptr;
		if (Sidecar && !Record.Is(LLVMFunctionRecord::DeclareBlocks))
		{
			Context.SidecarInstruction = Sidecar->InstructionCount++;
			FPermuteInstruction Instruction;
			Instruction.OperandOffset = Sidecar->OperandCount;
			Instruction.OperandCount = Record.opCount;
			Instruction.Id = Record.id;
			Instruction.bWideOps = Record.opCount > static_cast<uint32>(GPermuteMaskOps);
			Sidecar->Instructions[Context.SidecarInstruction] = Instruction;
			Sidecar->OperandCount += Record.opCount;
			Context.SidecarCurrent = &Sidecar->Instructions[Context.SidecarInstruction];
		}

		EMaterializationResult Result = Table::FunctionRecord(
			static_cast<LLVMFunctionRecord>(Record.id),
			Record,
			[&](uint32& RecordOffset)
			{
				Stitch::TypeHandler(Context, Record, RecordOffset);
			},
			[&](uint32& RecordOffset, bool bWithValueSemantics)
			{
				// Different records have slightly different sign handling
				switch (static_cast<LLVMFunctionRecord>(Record.id))
				{
					case LLVMFunctionRecord::InstPhi:
					{
						Stitch::SignedValueHandler(
							Context, Record, RecordOffset, 
							Context.ValueTable.ValueHeads.LinearValueAllocator, 
							Record.sourceAnchor
						);
						break;
					}
					default:
					{
						Stitch::RelativeValueHandler(
							Context, Record, RecordOffset, 
							Context.ValueTable.ValueHeads.LinearValueAllocator, 
							Record.sourceAnchor,
							bWithValueSemantics
						);
						break;
					}
				}
			},
			[&](uint32& RecordOffset)
			{
				Stitch::AbsoluteValueHandler(
					Context, Record, RecordOffset, 
					Context.ValueTable.ValueHeads.LinearValueAllocator, 
					Record.sourceAnchor
				);
			}
		);
		
		// Allocate value
		const bool bValue = EnumHasAnyFlags(Result, EMaterializationResult::Value) || Record.hasValue;
		if (Context.SidecarInstruction != INDEX_NONE)
		{
			Sidecar->Instructions[Context.SidecarInstruction].bHasValue = bValue;
		}

		if (bValue)
		{
			Context.ValueTable.ValueRemap[Record.sourceAnchor] = Context.ValueTable.ValueHeads.LinearValueAllocator++;
		}
	}

	Context.SidecarInstruction = INDEX_NONE;
	Context.SidecarCurrent = nullptr;
	
	// Resolve pending relative operands
	for (FMaterializationUnresolvedOperand& UnresolvedOperand : Context.ValueTable.UnresolvedOperands)
	{
		if (UnresolvedOperand.bIsSigned)
		{
			Stitch::Resolve::SignedValueHandler(Context, UnresolvedOperand);
		}
		else
		{
			Stitch::Resolve::RelativeValueHandler(Context, UnresolvedOperand);
		}
	}
	
	// Resolve pending absolute operands
	for (FMaterializationUnresolvedOperand& UnresolvedOperand : Context.ValueTable.UnresolvedAbsoluteOperands)
	{
		Stitch::Resolve::AbsoluteValueHandler(Context, UnresolvedOperand);
	}
	
	// Local symbols name values of this body
	for (LLVMBlock* ChildBlock : Block->blocks)
	{
		if (ChildBlock->id != static_cast<uint32>(LLVMReservedBlock::ValueSymTab))
		{
			continue;
		}

		for (LLVMRecord& Record : ChildBlock->records)
		{
			if (Record.Is(LLVMSymTabRecord::Entry))
			{
				Record.ops[0] = Context.ValueTable.ValueRemap[Record.Op32(0)];
			}
		}

		if (!IsShaderRuntimeBitExactEnabled())
		{
			InflateAbbreviations(ChildBlock);
		}
	}

	// Cleanup
	Context.ValueTable.UnresolvedOperands.Reset();
	Context.ValueTable.UnresolvedAbsoluteOperands.Reset();
	Context.ValueTable.ValueHeads.LinearValueAllocator = AnchorBase;
	
	// Make sure that existing literal and fixed abbreviation operands can accomodate
	if (!IsShaderRuntimeBitExactEnabled())
	{
		InflateAbbreviations(Block);
	}
}

void FShaderRuntimeMaterializerDXIL::StitchAttachmentTable(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	for (LLVMRecord& Record : Block->records)
	{
		uint32_t Offset = 0;
		
		// Function differentiator
		if (Record.opCount % 2 != 0)
		{
			Offset = 1;
		} 
		
		for (uint32_t i = Offset; i < Record.opCount; i += 2)
		{
			// Kinds do not follow value indexing, they instead hardcode indices within the record
			
			uint32 KindOffset = i + 0;
			Stitch::KindHandler(Context, Record, KindOffset);
			
			uint32 RecordOffset = i + 1;
			Stitch::MetadataHandler(Context, Record, RecordOffset);
		}
	}
}

void FShaderRuntimeMaterializerDXIL::StitchTypeTable(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	for (const LLVMBlockElement& Element : Block->elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}
		
		LLVMRecord& Record = Block->records[Element.id];
		
		// Stitch references
		EMaterializationResult Result = Table::TypeRecord(
			static_cast<LLVMTypeRecord>(Record.id),
			Record.opCount,
			[&](uint32 RecordOffset)
			{
				Stitch::TypeHandler(Context, Record, RecordOffset);
			},
			Table::NoHandler
		);
		
		// Value allocation
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value))
		{
			// While we share the final value head, the remapped bucket is different
			if (Record.userRecord)
			{
				Context.TypeTable.ValueRemap[Record.sourceAnchor] = Context.TypeTable.ValueHeads.LinearValueAllocator++;
			}
			else
			{
				Context.TypeTable.CanonicalRemap[Record.result] = Context.TypeTable.ValueHeads.LinearValueAllocator++;
			}
		}
	}
}

void FShaderRuntimeMaterializerDXIL::StitchConstantTable(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	for (const LLVMBlockElement& Element : Block->elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}
		
		LLVMRecord& Record = Block->records[Element.id];
		
		// Stitch references
		EMaterializationResult Result = Table::ConstantRecord(
			static_cast<LLVMConstantRecord>(Record.id),
			Record.opCount,
			[&](uint32 RecordOffset)
			{
				if (Record.ops[RecordOffset] & ValueRecordNonCanonicalBit)
				{
					uint32 ValueIndex = Context.ValueTable.ValueRemap[Record.ops[RecordOffset] & ~ValueRecordNonCanonicalBit];
					Record.ops[RecordOffset] = ValueIndex;
				}
				else
				{
					Stitch::Resolve::CanonicalAbsoluteValueHandler(Context, Record, RecordOffset);
				}
			},
			[&](uint32 RecordOffset)
			{
				Stitch::TypeHandler(Context, Record, RecordOffset);
			},
			Table::NoHandler
		);
		
		// Value allocation
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value))
		{
			// While we share the final value head, the remapped bucket is different
			if (Record.userRecord)
			{
				Context.ValueTable.ValueRemap[Record.sourceAnchor] = Context.ValueTable.ValueHeads.LinearValueAllocator++;
			}
			else
			{
				Context.ValueTable.CanonicalRemap[Record.result] = Context.ValueTable.ValueHeads.LinearValueAllocator++;
			}
		}
	}
}

void FShaderRuntimeMaterializerDXIL::StitchMetadataTable(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	// Special block, kinds are handled separately
	StitchMetaKindTable(Context, Block);
	
	for (const LLVMBlockElement& Element : Block->elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}
		
		LLVMRecord& Record = Block->records[Element.id];
		
		// Nothing to stitch
		if (Record.Is(LLVMMetadataRecord::Kind))
		{
			continue;
		}
		
		// Stitch references
		EMaterializationResult Result = Table::MetadataRecord(
			static_cast<LLVMMetadataRecord>(Record.id),
			Record.opCount,
			[&](uint32 OpIndex, bool bNullable = true)
			{
				// Nullable is just +1
				if (bNullable)
				{
					if (Record.Op32(OpIndex))
					{
						uint32 Value = Record.Op32(OpIndex) - 1;
						
						// If a self reference, write the current value allocator (+1 due to nullability)
						if (Value == MetadataRecordSelfReference - 1)
						{
							Record.ops[OpIndex] = Context.MetaTable.ValueHeads.LinearValueAllocator + 1;
							return;
						}
						
						// Otherwise, remap
						if (Value & ValueRecordNonCanonicalBit)
						{
							Record.ops[OpIndex] = Context.MetaTable.ValueRemap[Value & ~ValueRecordNonCanonicalBit] + 1;
						}
						else
						{
							Record.ops[OpIndex] = Context.MetaTable.CanonicalRemap[Value] + 1;
						}
					}
				}
				else
				{
					uint32 Value = Record.Op32(OpIndex);
						
					if (Value & ValueRecordNonCanonicalBit)
					{
						Record.ops[OpIndex] = Context.MetaTable.ValueRemap[Value & ~ValueRecordNonCanonicalBit];
					}
					else
					{
						Record.ops[OpIndex] = Context.MetaTable.CanonicalRemap[Value];
					}
				}
			},
			[&](uint32 OpIndex)
			{
				uint32 Value = Record.Op32(OpIndex);
					
				if (Value & ValueRecordNonCanonicalBit)
				{
					Record.ops[OpIndex] = Context.TypeTable.ValueRemap[Value & ~ValueRecordNonCanonicalBit];
				}
				else
				{
					Record.ops[OpIndex] = Context.TypeTable.CanonicalRemap[Value];
				}
			},
			[&](uint32 OpIndex)
			{
				uint32 Value = Record.Op32(OpIndex);
					
				if (Value & ValueRecordNonCanonicalBit)
				{
					Record.ops[OpIndex] = Context.ValueTable.ValueRemap[Value & ~ValueRecordNonCanonicalBit];
				}
				else
				{
					Record.ops[OpIndex] = Context.ValueTable.CanonicalRemap[Value];
				}
			},
				Table::NoHandler
		);
		
		// Value allocation
		if (EnumHasAnyFlags(Result, EMaterializationResult::Value))
		{
			// While we share the final value head, the remapped bucket is different
			if (Record.userRecord)
			{
				Context.MetaTable.ValueRemap[Record.sourceAnchor] = Context.MetaTable.ValueHeads.LinearValueAllocator++;
			}
			else
			{
				Context.MetaTable.CanonicalRemap[Record.result] = Context.MetaTable.ValueHeads.LinearValueAllocator++;
			}
		}
	}
}

void FShaderRuntimeMaterializerDXIL::StitchMetaKindTable(FModuleMaterializationContext& Context, LLVMBlock* Block)
{
	for (const LLVMBlockElement& Element : Block->elements)
	{
		if (!Element.Is(LLVMBlockElementType::Record))
		{
			continue;
		}
		
		LLVMRecord& Record = Block->records[Element.id];
		
		if (!Record.Is(LLVMMetadataRecord::Kind))
		{
			continue;
		}
		
		// Replace index
		Record.ops[0] = Context.KindTable.ValueHeads.LinearValueAllocator;
		
		// While we share the final value head, the remapped bucket is different
		if (Record.userRecord)
		{
			Context.KindTable.ValueRemap[Record.sourceAnchor] = Context.KindTable.ValueHeads.LinearValueAllocator++;
		}
		else
		{
			Context.KindTable.CanonicalRemap[Record.result] = Context.KindTable.ValueHeads.LinearValueAllocator++;
		}
	}
}

template<typename T>
bool FShaderRuntimeMaterializerDXIL::ShouldCanonicalize(FModuleDematerializationContext& Context, LLVMCanonicalizedBucket<T>& Bucket, const FStructuralIdentityHash& Hash)
{
	// If this table isn't committed yet, we canonicalize everything to figure out what matters
	if (!Context.Table->bCommitted)
	{
		return true;
	}
	
	// Otherwise, the bucket is effectively immutable, accept what's already in there
	bool bShould = Bucket.Ids.Contains(Hash);
	return bShould;
}

template <typename T>
void FShaderRuntimeMaterializerDXIL::ToIdentity(FModuleDematerializationContext& Context, T& Canonical)
{
	// Nothing to do
}

template <>
void FShaderRuntimeMaterializerDXIL::ToIdentity<FShaderRuntimeMaterializerDXIL::LLVMCanonicalizedConstantRecord>(FModuleDematerializationContext& Context, LLVMCanonicalizedConstantRecord& Canonical)
{
	// Bring the type to its identity
	if (Canonical.CanonicalType != UINT32_MAX)
	{
		Canonical.CanonicalType = Indexing::GetCanonicalIndex(Context.TypeTable, Canonical.CanonicalType);
	}
}

void FShaderRuntimeMaterializerDXIL::GetIdentityHash(FCanonicalTable* Table, LLVMReservedBlock Block, const LLVMCanonicalizedRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex)
{
	// Derive from block
	switch (Block)
	{
		default:
			checkNoEntry();
			break;
		case LLVMReservedBlock::Type:
			GetTypeIdentityHash(Table, static_cast<const LLVMCanonicalizedTypeRecord&>(Record), StructuralHash, MemoizationCanonicalIndex);
			break;
		case LLVMReservedBlock::Constants:
			GetConstantIdentityHash(Table, static_cast<const LLVMCanonicalizedConstantRecord&>(Record), StructuralHash, MemoizationCanonicalIndex);
			break;
		case LLVMReservedBlock::Metadata:
			GetMetadataIdentityHash(Table, static_cast<const LLVMCanonicalizedMetadataRecord&>(Record), StructuralHash, MemoizationCanonicalIndex);
			break;
	}
}

void FShaderRuntimeMaterializerDXIL::GetTypeIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedTypeRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex)
{
	int32 HashOffset = StructuralHash.Offset();
	
	// Try to memoize the hashes
	if (!Table->bCommitted && MemoizationCanonicalIndex != UINT32_MAX)
	{
		if (FStructuralIdentityHash* HashIt = Table->CanonicalType.MemoizedHashes.Find(MemoizationCanonicalIndex))
		{
			StructuralHash.Append(*HashIt);
			return;
		}
	}
	
	// Append id, always first
	StructuralHash.Value(Record.Id);
	
	// Add name hash
	if (!Record.OptionalName.IsEmpty())
	{
		StructuralHash.Blob(*Record.OptionalName, Record.OptionalName.Len());
	}
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(Record.BitRange, Operands);
	
	// This is an identity hash, so propagate down
	Table::TypeRecord(
		static_cast<LLVMTypeRecord>(Record.Id),
		Operands.Num(),
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedTypeRecord& NestedType = Table->CanonicalType.Records[Operands[OpIndex]];
			GetTypeIdentityHash(Table, NestedType, StructuralHash, Operands[OpIndex]);
		},
		[&](uint32 OpIndex)
		{
			StructuralHash.Value(Operands[OpIndex]);
		}
	);
	
	// Memoize
	if (!Table->bCommitted && MemoizationCanonicalIndex != UINT32_MAX)
	{
		Table->CanonicalType.MemoizedHashes.Add(MemoizationCanonicalIndex, StructuralHash.FinalizeSubRange(HashOffset, StructuralHash.Offset()));
	}
}

void FShaderRuntimeMaterializerDXIL::GetConstantIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedConstantRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex)
{
	int32 HashOffset = StructuralHash.Offset();
	
	// Try to memoize the hashes
	if (!Table->bCommitted && MemoizationCanonicalIndex != UINT32_MAX)
	{
		if (FStructuralIdentityHash* HashIt = Table->CanonicalConstant.MemoizedHashes.Find(MemoizationCanonicalIndex))
		{
			StructuralHash.Append(*HashIt);
			return;
		}
	}
	
	// Append id, always first
	StructuralHash.Value(Record.Id);
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(Record.BitRange, Operands);
	
	// Add type hash
	if (Record.CanonicalType != UINT32_MAX)
	{
		const LLVMCanonicalizedTypeRecord& NestedType = Table->CanonicalType.Records[Record.CanonicalType];
		GetTypeIdentityHash(Table, NestedType, StructuralHash, Record.CanonicalType);
	}
	
	// This is an identity hash, so propagate down
	Table::ConstantRecord(
		static_cast<LLVMConstantRecord>(Record.Id),
		Operands.Num(),
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedConstantRecord& NestedType = Table->CanonicalConstant.Records[Operands[OpIndex]];
			GetConstantIdentityHash(Table, NestedType, StructuralHash, Operands[OpIndex]);
		},
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedTypeRecord& NestedType = Table->CanonicalType.Records[Operands[OpIndex]];
			GetTypeIdentityHash(Table, NestedType, StructuralHash, Operands[OpIndex]);
		},
		[&](uint32 OpIndex)
		{
			StructuralHash.Value(Operands[OpIndex]);
		}
	);
	
	// Memoize
	if (!Table->bCommitted && MemoizationCanonicalIndex != UINT32_MAX)
	{
		Table->CanonicalConstant.MemoizedHashes.Add(MemoizationCanonicalIndex, StructuralHash.FinalizeSubRange(HashOffset, StructuralHash.Offset()));
	}
}

void FShaderRuntimeMaterializerDXIL::GetMetadataIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedMetadataRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex)
{
	int32 HashOffset = StructuralHash.Offset();
	
	// Try to memoize the hashes
	if (!Table->bCommitted && MemoizationCanonicalIndex != UINT32_MAX)
	{
		if (FStructuralIdentityHash* HashIt = Table->CanonicalMetadata.MemoizedHashes.Find(MemoizationCanonicalIndex))
		{
			StructuralHash.Append(*HashIt);
			return;
		}
	}
	
	// Append id, always first
	StructuralHash.Value(Record.Id);
	
	// Add name hash
	if (!Record.OptionalName.IsEmpty())
	{
		StructuralHash.Blob(*Record.OptionalName, Record.OptionalName.Len());
	}
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(Record.BitRange, Operands);
	
	// This is an identity hash, so propagate down
	Table::MetadataRecord(
		static_cast<LLVMMetadataRecord>(Record.Id),
		Operands.Num(),
		[&](uint32 OpIndex, bool bNullable = true)
		{
			uint32 Idx = Operands[OpIndex];
			if (bNullable)
			{
				if (!Idx)
				{
					return;
				}
				
				Idx--;
			}
				
			if (Idx == MetadataRecordSelfReference - 1)
			{
				return;
			}
				
			const LLVMCanonicalizedMetadataRecord& NestedType = Table->CanonicalMetadata.Records[Idx];
			GetMetadataIdentityHash(Table, NestedType, StructuralHash, Idx);
		},
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedTypeRecord& NestedType = Table->CanonicalType.Records[Operands[OpIndex]];
			GetTypeIdentityHash(Table, NestedType, StructuralHash, Operands[OpIndex]);
		},
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedConstantRecord& NestedType = Table->CanonicalConstant.Records[Operands[OpIndex]];
			GetConstantIdentityHash(Table, NestedType, StructuralHash, Operands[OpIndex]);
		},
		[&](uint32 OpIndex)
		{
			StructuralHash.Value(Operands[OpIndex]);
		}
	);
	
	// Memoize
	if (!Table->bCommitted && MemoizationCanonicalIndex != UINT32_MAX)
	{
		Table->CanonicalMetadata.MemoizedHashes.Add(MemoizationCanonicalIndex, StructuralHash.FinalizeSubRange(HashOffset, StructuralHash.Offset()));
	}
}

void FShaderRuntimeMaterializerDXIL::GetSymbolIdentityHash(FCanonicalTable* Table, const LLVMCanonicalSymbol& Record, FStructuralIdentityHash& StructuralHash)
{
	StructuralHash.Blob(*Record.Name, Record.Name.Len());
}

void FShaderRuntimeMaterializerDXIL::GetFunctionIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedRecord& Record, FStructuralIdentityHash& StructuralHash)
{
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(Record.BitRange, Operands);
	
	// Add the type hash
	const LLVMCanonicalizedTypeRecord& NestedType = Table->CanonicalType.Records[Operands[0]];
	GetTypeIdentityHash(Table, NestedType, StructuralHash, Operands[0]);
	
	// The rest are literals
	StructuralHash.Blob(Operands.GetData() + 1, (Operands.Num() - 1) * Operands.GetTypeSize());
}

void FShaderRuntimeMaterializerDXIL::Merge(FCanonicalTable* Dest, FCanonicalTable* Source)
{
	/**
	 * Merge all discovered identities to a destination table
	 */
	
	double Last = FPlatformTime::Seconds();
	
	auto Logger = [&Last](const TCHAR* Label, int32 i, int32 Total)
	{
		if (double Now = FPlatformTime::Seconds(); Now - Last >= 1.0)
		{
			UE_LOGF(LogShaderRuntime, Display, "\tMerge %ls: %d/%d", Label, i, Total);
			Last = Now;
		}
	};

	for (int32 i = 0; i < Source->CanonicalType.Records.Num(); i++)
	{
		Logger(TEXT("Types"), i, Source->CanonicalType.Records.Num());
		MergeTypeIdentity(Dest, Source, Source->CanonicalType.Records[i], i, true);
	}

	for (int32 i = 0; i < Source->CanonicalConstant.Records.Num(); i++)
	{
		Logger(TEXT("Constants"), i, Source->CanonicalConstant.Records.Num());
		MergeConstantIdentity(Dest, Source, Source->CanonicalConstant.Records[i], i, true);
	}

	for (int32 i = 0; i < Source->CanonicalMetadata.Records.Num(); i++)
	{
		Logger(TEXT("Metadata"), i, Source->CanonicalMetadata.Records.Num());
		MergeMetadataIdentity(Dest, Source, Source->CanonicalMetadata.Records[i], i, true);
	}

	for (int32 i = 0; i < Source->CanonicalModuleFunctions.Records.Num(); i++)
	{
		Logger(TEXT("ModFunctions"), i, Source->CanonicalModuleFunctions.Records.Num());
		MergeModuleFunctionIdentity(Dest, Source, Source->CanonicalModuleFunctions.Records[i], true);
	}

	for (int32 i = 0; i < Source->CanonicalSymbols.Records.Num(); i++)
	{
		Logger(TEXT("Symbols"), i, Source->CanonicalSymbols.Records.Num());
		MergeSymbolIdentity(Dest, Source, Source->CanonicalSymbols.Records[i], true);
	}

#if WITH_EDITORONLY_DATA
	// Shape census state merges by plain summation
	if (Source->Cluster->Census)
	{
		if (!Dest->Cluster->Census)
		{
			Dest->Cluster->Census = MakeUnique<FLLVMClusterCensus>();
		}

		FShaderRuntimeShapeCensusDXIL::Merge(*Dest->Cluster->Census, *Source->Cluster->Census);
	}
#endif
}

uint32 FShaderRuntimeMaterializerDXIL::MergeTypeIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedTypeRecord& SourceRecord, uint32 MemoizationCanonicalIndex, bool bRegisterHits)
{
	FStructuralIdentityHash Hash = GetTypeIdentityHash(Source, SourceRecord, MemoizationCanonicalIndex);

	// If already there, just inherit the hit count
	if (uint32_t* ExistingCanonicalIndex = Dest->CanonicalType.Ids.Find(Hash))
	{
		LLVMCanonicalizedTypeRecord& Record = Dest->CanonicalType.Records[*ExistingCanonicalIndex];
		
		if (bRegisterHits)
		{
			Record.HitCount += SourceRecord.HitCount;
		}
		
		checkf(
			Hash == GetTypeIdentityHash(Dest, Record, *ExistingCanonicalIndex),
			TEXT("Canonical hash collision")
		);
		
		return *ExistingCanonicalIndex;
	}
	
	// Create canonical form
	LLVMCanonicalizedTypeRecord Record;
	Record.Id = SourceRecord.Id;
	Record.HitCount = SourceRecord.HitCount;
	Record.OptionalName = SourceRecord.OptionalName;
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(SourceRecord.BitRange, Operands);
	
	// Patch and merge nested identities
	Table::TypeRecord(
		static_cast<LLVMTypeRecord>(Record.Id),
		Operands.Num(),
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedTypeRecord& NestedSourceType = Source->CanonicalType.Records[Operands[OpIndex]];
			Operands[OpIndex] = MergeTypeIdentity(Dest, Source, NestedSourceType, Operands[OpIndex], false);
		},
		Table::NoHandler
	);
	
	PackOperandRange(Operands, Record.BitRange);
	
	// Add it
	uint32 CanonicalIndex = Dest->CanonicalType.Records.Add(Record);
	Dest->CanonicalType.Ids.Add(Hash, CanonicalIndex);
	return CanonicalIndex;
}

uint32 FShaderRuntimeMaterializerDXIL::MergeConstantIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedConstantRecord& SourceRecord, uint32 MemoizationCanonicalIndex, bool bRegisterHits)
{
	FStructuralIdentityHash Hash = GetConstantIdentityHash(Source, SourceRecord, MemoizationCanonicalIndex);

	// If already there, just inherit the hit count
	if (uint32_t* ExistingCanonicalIndex = Dest->CanonicalConstant.Ids.Find(Hash))
	{
		LLVMCanonicalizedConstantRecord& Record = Dest->CanonicalConstant.Records[*ExistingCanonicalIndex];
		
		if (bRegisterHits)
		{
			Record.HitCount += SourceRecord.HitCount;
		}
		
		checkf(
			Hash == GetConstantIdentityHash(Dest, Record, *ExistingCanonicalIndex),
			TEXT("Canonical hash collision")
		);
		
		return *ExistingCanonicalIndex;
	}
	
	// Create canonical form
	LLVMCanonicalizedConstantRecord Record;
	Record.Id = SourceRecord.Id;
	Record.HitCount = SourceRecord.HitCount;
	
	// Patch and merge type identity
	LLVMCanonicalizedTypeRecord& TypeRecord = Source->CanonicalType.Records[SourceRecord.CanonicalType];
	Record.CanonicalType = MergeTypeIdentity(Dest, Source, TypeRecord, SourceRecord.CanonicalType, true);
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(SourceRecord.BitRange, Operands);
	
	// Patch and merge nested identities
	Table::ConstantRecord(
		static_cast<LLVMConstantRecord>(Record.Id),
		Operands.Num(),
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedConstantRecord& NestedSourceType = Source->CanonicalConstant.Records[Operands[OpIndex]];
			Operands[OpIndex] = MergeConstantIdentity(Dest, Source, NestedSourceType, Operands[OpIndex], false);
		},
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedTypeRecord& NestedSourceType = Source->CanonicalType.Records[Operands[OpIndex]];
			Operands[OpIndex] = MergeTypeIdentity(Dest, Source, NestedSourceType, Operands[OpIndex], false);
		},
		Table::NoHandler
	);
	
	PackOperandRange(Operands, Record.BitRange);
	
	// Add it
	uint32 CanonicalIndex = Dest->CanonicalConstant.Records.Add(Record);
	Dest->CanonicalConstant.Ids.Add(Hash, CanonicalIndex);
	return CanonicalIndex;
}

uint32 FShaderRuntimeMaterializerDXIL::MergeMetadataIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedMetadataRecord& SourceRecord, uint32 MemoizationCanonicalIndex, bool bRegisterHits)
{
	FStructuralIdentityHash Hash = GetMetadataIdentityHash(Source, SourceRecord, MemoizationCanonicalIndex);

	// If already there, just inherit the hit count
	if (uint32_t* ExistingCanonicalIndex = Dest->CanonicalMetadata.Ids.Find(Hash))
	{
		LLVMCanonicalizedMetadataRecord& Record = Dest->CanonicalMetadata.Records[*ExistingCanonicalIndex];
		
		if (bRegisterHits)
		{
			Record.HitCount += SourceRecord.HitCount;
		}
		
		checkf(
			Hash == GetMetadataIdentityHash(Dest, Record, *ExistingCanonicalIndex),
			TEXT("Canonical hash collision")
		);
		
		return *ExistingCanonicalIndex;
	}
	
	// Create canonical form
	LLVMCanonicalizedMetadataRecord Record;
	Record.Id = SourceRecord.Id;
	Record.HitCount = SourceRecord.HitCount;
	Record.OptionalName = SourceRecord.OptionalName;
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(SourceRecord.BitRange, Operands);
	
	// Patch and merge nested identities
	Table::MetadataRecord(
		static_cast<LLVMMetadataRecord>(Record.Id),
		Operands.Num(),
		[&](uint32 OpIndex, bool bNullable = true)
		{
			uint32 Idx = Operands[OpIndex];
			if (bNullable)
			{
				if (!Idx)
				{
					return;
				}
				
				Idx--;
			}
				
			// Ignore self references
			if (Idx == MetadataRecordSelfReference - 1)
			{
				return;
			}
				
			const LLVMCanonicalizedMetadataRecord& NestedType = Source->CanonicalMetadata.Records[Idx];
			uint32 CanonicalIndex = MergeMetadataIdentity(Dest, Source, NestedType, Idx, false);
				
			if (bNullable)
			{
				Operands[OpIndex] = CanonicalIndex + 1;
			}
			else
			{
				Operands[OpIndex] = CanonicalIndex;
			}
		},
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedTypeRecord& NestedSourceType = Source->CanonicalType.Records[Operands[OpIndex]];
			Operands[OpIndex] = MergeTypeIdentity(Dest, Source, NestedSourceType, Operands[OpIndex], false);
		},
		[&](uint32 OpIndex)
		{
			const LLVMCanonicalizedConstantRecord& NestedSourceType = Source->CanonicalConstant.Records[Operands[OpIndex]];
			Operands[OpIndex] = MergeConstantIdentity(Dest, Source, NestedSourceType, Operands[OpIndex], false);
		},
		Table::NoHandler
	);
	
	PackOperandRange(Operands, Record.BitRange);
	
	// Add it
	uint32 CanonicalIndex = Dest->CanonicalMetadata.Records.Add(Record);
	Dest->CanonicalMetadata.Ids.Add(Hash, CanonicalIndex);
	return CanonicalIndex;
}

uint32 FShaderRuntimeMaterializerDXIL::MergeModuleFunctionIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedRecord& SourceRecord, bool bRegisterHits)
{
	FStructuralIdentityHash Hash = GetFunctionIdentityHash(Source, SourceRecord);

	// If already there, just inherit the hit count
	if (uint32_t* ExistingCanonicalIndex = Dest->CanonicalModuleFunctions.Ids.Find(Hash))
	{
		LLVMCanonicalizedRecord& Record = Dest->CanonicalModuleFunctions.Records[*ExistingCanonicalIndex];
		
		if (bRegisterHits)
		{
			Record.HitCount += SourceRecord.HitCount;
		}
		
		checkf(
			Hash == GetFunctionIdentityHash(Dest, Record),
			TEXT("Canonical hash collision")
		);
		
		return *ExistingCanonicalIndex;
	}
	
	// Create canonical form
	LLVMCanonicalizedRecord Record;
	Record.Id = SourceRecord.Id;
	Record.HitCount = SourceRecord.HitCount;
	
	TArray<uint64_t, TInlineAllocator<64>> Operands;
	UnpackOperandRange(SourceRecord.BitRange, Operands);
	
	// Patch and merge type identity
	const LLVMCanonicalizedTypeRecord& NestedSourceType = Source->CanonicalType.Records[Operands[0]];
	Operands[0] = MergeTypeIdentity(Dest, Source, NestedSourceType, Operands[0], false);
	
	PackOperandRange(Operands, Record.BitRange);
	
	// Add it
	uint32 CanonicalIndex = Dest->CanonicalModuleFunctions.Records.Add(Record);
	Dest->CanonicalModuleFunctions.Ids.Add(Hash, CanonicalIndex);
	return CanonicalIndex;
}

uint32 FShaderRuntimeMaterializerDXIL::MergeSymbolIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalSymbol& SourceRecord, bool bRegisterHits)
{
	FStructuralIdentityHash Hash = GetSymbolIdentityHash(Source, SourceRecord);

	// If already there, just inherit the hit count
	if (uint32_t* ExistingCanonicalIndex = Dest->CanonicalSymbols.Ids.Find(Hash))
	{
		LLVMCanonicalSymbol& Record = Dest->CanonicalSymbols.Records[*ExistingCanonicalIndex];	
		
		if (bRegisterHits)
		{
			Record.HitCount += SourceRecord.HitCount;
		}
		
		checkf(
			Hash == GetSymbolIdentityHash(Dest, Record),
			TEXT("Canonical hash collision")
		);
		
		return *ExistingCanonicalIndex;
	}
	
	// Create canonical form
	LLVMCanonicalSymbol Record;
	Record.Name = SourceRecord.Name;
	
	// Add it
	uint32 CanonicalIndex = Dest->CanonicalSymbols.Records.Add(Record);
	Dest->CanonicalSymbols.Ids.Add(Hash, CanonicalIndex);
	return CanonicalIndex;
}

EMaterializationResult FShaderRuntimeMaterializerDXIL::MaterializeTypeReferences(FModuleMaterializationContext& Context, LLVMRecord& Record, bool bInCanonicalSpace)
{
	EMaterializationResult Result = Table::TypeRecord(
		static_cast<LLVMTypeRecord>(Record.id),
		Record.opCount,
		[&](uint32 OpIndex)
		{
			uint32 Ref = Record.Op32(OpIndex);
				
			// If canonical, pull it in
			if (bInCanonicalSpace || Indexing::IsCanonical(Context.TypeTable, Ref))
			{
				uint32 CanonicalIndex = bInCanonicalSpace ? Ref : Indexing::GetCanonicalIndex(Context.TypeTable, Ref);
				uint32 Absolute = MaterializeType(Context, CanonicalIndex);
				Record.ops[OpIndex] = Absolute;
			}
			else
			{
				// Reference is in demat space, stitching handles this
				Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
			}
		},
		Table::NoHandler
	);
	
	// Handle value carry
	switch (static_cast<LLVMTypeRecord>(Record.id))
	{
		default:
			Context.TypeTable.TypeValueCarryMask.Add(true);
			break;
		case LLVMTypeRecord::NumEntry:
		case LLVMTypeRecord::StructName:
			break;
		case LLVMTypeRecord::Void:
			Context.TypeTable.TypeValueCarryMask.Add(false);
			break;
		case LLVMTypeRecord::Function:
		{
			uint32 Index = Record.Op32(1);
				
			// Handle runtime indexing
			if (Index & ValueRecordNonCanonicalBit)
			{
				Index = Context.TypeTable.InlineToLocalIds[Index & ~ValueRecordNonCanonicalBit];
			}
			
			bool bHasCarry = Context.TypeTable.TypeValueCarryMask[Index];
			Context.TypeTable.TypeValueCarryMask.Add(bHasCarry);
			break;
		}
	}

	// Function types list the vararg flag and return type before the parameters
	if (Context.TypeTable.TypeParameterCounts.Num() < Context.TypeTable.TypeValueCarryMask.Num())
	{
		Context.TypeTable.TypeParameterCounts.Add(Record.Is(LLVMTypeRecord::Function) ? Record.opCount - 2 : 0);
	}
	
	return Result;
}

EMaterializationResult FShaderRuntimeMaterializerDXIL::MaterializeConstantReferences(FModuleMaterializationContext& Context, LLVMRecord& Record, bool bInCanonicalSpace)
{
	EMaterializationResult Result = Table::ConstantRecord(
		static_cast<LLVMConstantRecord>(Record.id),
		Record.opCount,
		[&](uint32 OpIndex)
		{
			uint32 Ref = Record.Op32(OpIndex);
				
			// If canonical, pull it in
			if (bInCanonicalSpace || Indexing::IsCanonical(Context.ValueTable, Ref))
			{
				uint32 CanonicalIndex = bInCanonicalSpace ? Ref : Indexing::GetCanonicalIndex(Context.ValueTable, Ref);
				uint32 Absolute = MaterializeConstant(Context, CanonicalIndex);
				Record.ops[OpIndex] = Absolute;
			}
			else
			{
				// Reference is in demat space, stitching handles this
				Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
			}
		},
		[&](uint32 OpIndex)
		{
			uint32 Ref = Record.Op32(OpIndex);
				
			// If canonical, pull it in
			if (bInCanonicalSpace || Indexing::IsCanonical(Context.TypeTable, Ref))
			{
				uint32 CanonicalIndex = bInCanonicalSpace ? Ref : Indexing::GetCanonicalIndex(Context.TypeTable, Ref);
				uint32 Absolute = MaterializeType(Context, CanonicalIndex);
				Record.ops[OpIndex] = Absolute;
			}
			else
			{
				// Reference is in demat space, stitching handles this
				Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
			}
		},
		Table::NoHandler
	);
	
	return Result;
}

EMaterializationResult FShaderRuntimeMaterializerDXIL::MaterializeMetadataReferences(FModuleMaterializationContext& Context, LLVMRecord& Record, bool bInCanonicalSpace)
{
	EMaterializationResult Result = Table::MetadataRecord(
		static_cast<LLVMMetadataRecord>(Record.id),
		Record.opCount,
		[&](uint32 OpIndex, bool bNullable = true)
		{
			if (bNullable)
			{
				if (Record.Op32(OpIndex))
				{
					uint32 Value = Record.Op32(OpIndex) - 1;
					
					// Ignore self references
					if (Value == MetadataRecordSelfReference - 1)
					{
						return;
					}
					
					// If canonical, pull it in
					if (bInCanonicalSpace || Indexing::IsCanonical(Context.MetaTable, Value))
					{
						uint32 CanonicalIndex = bInCanonicalSpace ? Value : Indexing::GetCanonicalIndex(Context.MetaTable, Value);
						uint32 Absolute = MaterializeMetadata(Context, CanonicalIndex);
						Record.ops[OpIndex] = Absolute + 1;
					}
					else
					{
						// Reference is in demat space, stitching handles this
						Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
					}
				}
			}
			else
			{
				uint32 Value = Record.Op32(OpIndex);
				
				// If canonical, pull it in
				if (bInCanonicalSpace || Indexing::IsCanonical(Context.MetaTable, Value))
				{
					uint32 CanonicalIndex = bInCanonicalSpace ? Value : Indexing::GetCanonicalIndex(Context.MetaTable, Value);
					uint32 Absolute = MaterializeMetadata(Context, CanonicalIndex);
					Record.ops[OpIndex] = Absolute;
				}
				else
				{
					// Reference is in demat space, stitching handles this
					Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
				}
			}
		},
		[&](uint32 OpIndex)
		{
			uint32 Ref = Record.Op32(OpIndex);
							
			// If canonical, pull it in
			if (bInCanonicalSpace || Indexing::IsCanonical(Context.TypeTable, Ref))
			{
				uint32 CanonicalIndex = bInCanonicalSpace ? Ref : Indexing::GetCanonicalIndex(Context.TypeTable, Ref);
				uint32 Absolute = MaterializeType(Context, CanonicalIndex);
				Record.ops[OpIndex] = Absolute;
			}
			else
			{
				// Reference is in demat space, stitching handles this
				Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
			}
		},
		[&](uint32 OpIndex)
		{
			uint32 Ref = Record.Op32(OpIndex);
			
			// If canonical, pull it in
			if (bInCanonicalSpace || Indexing::IsCanonical(Context.ValueTable, Ref))
			{
				uint32 CanonicalIndex = bInCanonicalSpace ? Ref : Indexing::GetCanonicalIndex(Context.ValueTable, Ref);
				uint32 Absolute = MaterializeConstant(Context, CanonicalIndex);
				Record.ops[OpIndex] = Absolute;
			}
			else
			{
				// Reference is in demat space, stitching handles this
				Record.ops[OpIndex] |= ValueRecordNonCanonicalBit;
			}
		},
		Table::NoHandler
	);
	
	return Result;
}

void ResizeCanonicalTable(FMaterializationTableContext& Table, uint32 CanonicalIndex)
{
	if (static_cast<int32>(CanonicalIndex) >= Table.CanonicalToLocalIds.Num())
	{
		ResizeDefaultPOD(Table.CanonicalToLocalIds, CanonicalIndex + 1, ~0u);
	}
}

uint32_t FShaderRuntimeMaterializerDXIL::MaterializeType(FModuleMaterializationContext& Context, uint32 CanonicalIndex)
{
	// Grow on demand
	ResizeCanonicalTable(Context.TypeTable, CanonicalIndex + 1);
	
	// Already materialized?
	if (uint32 Absolute = Context.TypeTable.CanonicalToLocalIds[CanonicalIndex]; Absolute != UINT32_MAX)
	{
		return Absolute;
	}
	
	const LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalNamedRecord>& DecodedBucket = Context.Table->DecodedType;
	check(DecodedBucket.Records.Num() == Context.Table->CanonicalType.Records.Num());

	const LLVMDecodedCanonicalNamedRecord& CanonicalRecord = DecodedBucket.Records[CanonicalIndex];
	const uint64_t* CanonicalOperands = DecodedBucket.Operands.GetData() + CanonicalRecord.OperandOffset;
	
	// Create record
	LLVMRecord Record;
	Record.id = CanonicalRecord.Id;
	Record.opCount = CanonicalRecord.OperandCount;
	Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(CanonicalRecord.OperandCount);
	FMemory::Memcpy(Record.ops, CanonicalOperands, CanonicalRecord.OperandCount * sizeof(uint64_t));

	// Pull in implicit dependencies
	MaterializeTypeReferences(Context, Record, true);
	
	// If named, add it
	if (CanonicalRecord.NameLength > 0)
	{
		LLVMRecord NameRecord{};
		NameRecord.id = static_cast<uint32>(LLVMTypeRecord::StructName);
		NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(CanonicalRecord.NameLength);
		NameRecord.opCount = CanonicalRecord.NameLength;
		WidenCanonicalName(DecodedBucket.Names.GetData() + CanonicalRecord.NameOffset, CanonicalRecord.NameLength, NameRecord.ops);
				
		Context.TypeTable.EmitterBlock->AddRecord(NameRecord);
	}
	
	// Allocate canonical index
	uint32 Id = Context.TypeTable.ValueHeads.LinearCanonicalAllocator++;
	Record.result = Id;

	// Add it
	Context.TypeTable.EmitterBlock->AddRecord(Record);
	Context.TypeTable.CanonicalToLocalIds[CanonicalIndex] = Id;
	return Id;
}

uint32_t FShaderRuntimeMaterializerDXIL::MaterializeConstant(FModuleMaterializationContext& Context, uint32 CanonicalIndex)
{
	// Grow on demand
	ResizeCanonicalTable(Context.ValueTable, CanonicalIndex + 1);
	
	// Already materialized?
	if (uint32 Absolute = Context.ValueTable.CanonicalToLocalIds[CanonicalIndex]; Absolute != UINT32_MAX)
	{
		return Absolute;
	}

	const LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalConstantRecord>& DecodedBucket = Context.Table->DecodedConstant;
	check(DecodedBucket.Records.Num() == Context.Table->CanonicalConstant.Records.Num());

	const LLVMDecodedCanonicalConstantRecord& CanonicalRecord = DecodedBucket.Records[CanonicalIndex];
	const uint64_t* CanonicalOperands = DecodedBucket.Operands.GetData() + CanonicalRecord.OperandOffset;
	
	// Pull in type dependency
	uint32 AbsoluteTypeIndex = MaterializeType(Context, CanonicalRecord.CanonicalType);
	
	// Create record
	LLVMRecord Record;
	Record.id = CanonicalRecord.Id;
	Record.opCount = CanonicalRecord.OperandCount;
	Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(CanonicalRecord.OperandCount);
	FMemory::Memcpy(Record.ops, CanonicalOperands, CanonicalRecord.OperandCount * sizeof(uint64_t));
	
	// Pull in implicit dependencies
	MaterializeConstantReferences(Context, Record, true);
	
	// Lazy typing
	if (Context.ValueTable.LastCanonicalType != CanonicalRecord.CanonicalType)
	{
		LLVMRecord TypeRecord{};
		TypeRecord.id = static_cast<uint32>(LLVMConstantRecord::SetType);
		TypeRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(1);
		TypeRecord.opCount = 1;
		TypeRecord.ops[0] = AbsoluteTypeIndex;
		Context.ValueTable.EmitterBlock->AddRecord(TypeRecord);
		Context.ValueTable.LastCanonicalType = CanonicalRecord.CanonicalType;
	}
	
	// Allocate canonical index
	uint32 Id = Context.ValueTable.ValueHeads.LinearCanonicalAllocator++;
	Record.result = Id;

	// Add it
	Context.ValueTable.EmitterBlock->AddRecord(Record);
	Context.ValueTable.CanonicalToLocalIds[CanonicalIndex] = Id;
	return Id;
}

uint32_t FShaderRuntimeMaterializerDXIL::MaterializeMetadata(FModuleMaterializationContext& Context, uint32 CanonicalIndex)
{
	// Grow on demand
	ResizeCanonicalTable(Context.MetaTable, CanonicalIndex + 1);
	
	// Already materialized?
	if (uint32 KindIndex = Context.MetaTable.CanonicalToLocalIds[CanonicalIndex]; KindIndex != UINT32_MAX)
	{
		return KindIndex;
	}
	
	const LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalNamedRecord>& DecodedBucket = Context.Table->DecodedMetadata;
	check(DecodedBucket.Records.Num() == Context.Table->CanonicalMetadata.Records.Num());

	const LLVMDecodedCanonicalNamedRecord& CanonicalRecord = DecodedBucket.Records[CanonicalIndex];
	const uint64_t* CanonicalOperands = DecodedBucket.Operands.GetData() + CanonicalRecord.OperandOffset;
	
	// Create record
	LLVMRecord Record;
	Record.id = CanonicalRecord.Id;
	Record.opCount = CanonicalRecord.OperandCount;
	Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(CanonicalRecord.OperandCount);
	FMemory::Memcpy(Record.ops, CanonicalOperands, CanonicalRecord.OperandCount * sizeof(uint64_t));
	
	// Pull in implicit dependencies
	MaterializeMetadataReferences(Context, Record, true);
	
	// If named, add it
	if (CanonicalRecord.NameLength > 0)
	{
		LLVMRecord NameRecord{};
		NameRecord.id = static_cast<uint32>(LLVMMetadataRecord::Name);
		NameRecord.ops = Context.RecordAllocator.AllocateArray<uint64_t>(CanonicalRecord.NameLength);
		NameRecord.opCount = CanonicalRecord.NameLength;
		WidenCanonicalName(DecodedBucket.Names.GetData() + CanonicalRecord.NameOffset, CanonicalRecord.NameLength, NameRecord.ops);
				
		Context.MetaTable.EmitterBlock->AddRecord(NameRecord);
	}
	
	// Allocate canonical index
	uint32 Id = Context.MetaTable.ValueHeads.LinearCanonicalAllocator++;
	Record.result = Id;
	
	// Add it
	Context.MetaTable.EmitterBlock->AddRecord(Record);
	Context.MetaTable.CanonicalToLocalIds[CanonicalIndex] = Id;
	return Id;
}

void FShaderRuntimeMaterializerDXIL::MaterializeKindList(FModuleMaterializationContext& Context, const ANSICHAR* ListName, uint32 ListLength)
{
	uint32 Start = 0;
	for (uint32 i = 0; i <= ListLength; i++)
	{
		if (i < ListLength && ListName[i] != KindListSeparator)
		{
			continue;
		}

		LLVMCanonicalSymbol Kind{};
		Kind.Name.AppendChars(ListName + Start, i - Start);
		
		if (const uint32* KindIndex = Context.Table->CanonicalSymbols.Ids.Find(GetSymbolIdentityHash(Context.Table, Kind)))
		{
			MaterializeKind(Context, *KindIndex);
		}

		Start = i + 1;
	}
}

uint32_t FShaderRuntimeMaterializerDXIL::MaterializeKind(FModuleMaterializationContext& Context, uint32 CanonicalIndex)
{
	// Grow on demand
	ResizeCanonicalTable(Context.KindTable, CanonicalIndex + 1);
	
	// Already materialized?
	if (uint32 KindIndex = Context.KindTable.CanonicalToLocalIds[CanonicalIndex]; KindIndex != UINT32_MAX)
	{
		return KindIndex;
	}

	const LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalSymbolRecord>& DecodedBucket = Context.Table->DecodedSymbols;
	check(DecodedBucket.Records.Num() == Context.Table->CanonicalSymbols.Records.Num());

	const LLVMDecodedCanonicalSymbolRecord& CanonicalRecord = DecodedBucket.Records[CanonicalIndex];
	const ANSICHAR* CanonicalName = DecodedBucket.Names.GetData() + CanonicalRecord.NameOffset;
	
	// Create record
	LLVMRecord Record;
	Record.id = static_cast<uint32_t>(LLVMMetadataRecord::Kind);
	Record.opCount = CanonicalRecord.NameLength + 1;
	Record.ops = Context.RecordAllocator.AllocateArray<uint64_t>(Record.opCount);
	
	// Allocate canonical index
	uint32 Id = Context.KindTable.ValueHeads.LinearCanonicalAllocator++;
	Record.result = Id;
	Record.ops[0] = Id;
	WidenCanonicalName(CanonicalName, CanonicalRecord.NameLength, Record.ops + 1);
	
	// Add it
	Context.KindTable.EmitterBlock->AddRecord(Record);
	Context.KindTable.CanonicalToLocalIds[CanonicalIndex] = Id;
	return Id;
}

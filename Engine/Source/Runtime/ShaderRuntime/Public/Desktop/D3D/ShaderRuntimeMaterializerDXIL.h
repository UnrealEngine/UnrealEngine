// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IShaderRuntimeMaterializer.h"
#include "Containers/AnsiString.h"
#include "GPUReshape/LLVM/LLVMHeader.h"
#include "GPUReshape/LLVM/LLVMRecord.h"
#include "GPUReshape/LLVM/LLVMRecordAbbreviation.h"
#include "Hash/xxhash.h"

struct LLVMBlock;
struct DXBCPhysicalBlockScan;
struct DXILPhysicalBlockScan;
struct DXStream;
struct FMaterializationTableContext;
struct FDematerializationTableContext;
struct FModuleMaterializationContext;
struct FModuleDematerializationContext;
struct FLLVMClusterTable;
enum class EMaterializationResult : uint8;

class FShaderRuntimeMaterializerDXIL final : public IShaderRuntimeMaterializer
{
public:
	FShaderRuntimeMaterializerDXIL();
	virtual ~FShaderRuntimeMaterializerDXIL() override;

	/** IShaderRuntimeMaterializer */
	virtual FShaderRuntimeCanonicalTable* CreateCanonicalTable() override;
	virtual void Merge(FShaderRuntimeCanonicalTable* Dest, TConstArrayView<FShaderRuntimeCanonicalTable*> Tables) override;
	virtual void Discard(FShaderRuntimeCanonicalTable* Table) override;
	virtual bool Dematerialize(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) override;
	virtual bool Materialize(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) override;
	virtual bool LayoutColumnShader(const FShaderRuntimeGroupShader& Shader, const FShaderRuntimeMaterializationInfo& Info, FShaderColumnWriter& Writer) override;
	virtual bool SkipColumnShader(FShaderColumnCursors& Cursors, FShaderColumnGroupState& State) override;
	virtual bool BuildColumnShader(FShaderColumnCursors& Cursors, FShaderColumnGroupState& State, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) override;
	virtual bool PrecomputeContainerHash(TArrayView<uint8> ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info) override;
	virtual bool SurveyShapes(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* CommittedTable, FShaderRuntimeCanonicalTable* WorkerTable, const FShaderRuntimeMaterializationInfo& Info) override;
	virtual bool HasShapeTable(FShaderRuntimeCanonicalTable* Table) override;
	virtual bool Cluster(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) override;
	virtual void Serialize(FShaderRuntimeCanonicalTable* Table, FArchive& Ar) override;
	virtual void BuildDematerializationTree(FShaderRuntimeCanonicalTable* Table) override;
	virtual void Dump(FShaderRuntimeCanonicalTable* Table, bool bVerbose) override;
	virtual void Dump(bool bVerbose) override;
	virtual void Clear() override;
	virtual void Prune(FShaderRuntimeCanonicalTable* Dest, FShaderRuntimeCanonicalTable* Source) override;
	virtual void Commit(FShaderRuntimeCanonicalTable* Table) override;
	
public:
	struct FStructuralIdentityHash
	{
		bool operator==(const FStructuralIdentityHash& Other) const
		{
			return Tree == Other.Tree;
		}
		
		friend uint32 GetTypeHash(const FStructuralIdentityHash& Key)
		{
			return Key.Hash;
		}
		
		FStructuralIdentityHash FinalizeSubRange(int32 From, int32 To)
		{
			FStructuralIdentityHash SubRange;
			SubRange.Tree.Append(Tree.GetData() + From, To - From);
			SubRange.Hash = FXxHash64::HashBuffer(SubRange.Tree.GetData(), SubRange.Tree.Num()).Hash;
			return SubRange;
		}
		
		FStructuralIdentityHash& Finalize()
		{
			Hash = FXxHash64::HashBuffer(Tree.GetData(), Tree.Num()).Hash;
			return *this;
		}
		
		int32 Offset()
		{
			return Tree.Num();
		}
		
		template<typename T>
		void Value(const T& Value)
		{
			Tree.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
		}
		
		void Blob(const void* Data, uint32 ByteSize)
		{
			Tree.Append(static_cast<const uint8*>(Data), ByteSize);
		}
		
		void Append(const FStructuralIdentityHash& Other)
		{
			Tree.Append(Other.Tree);
		}
		
		/** Actual hash assigned */
		uint32 Hash = 0;
		
		/** Structural tree for key comparisons */
		TArray<uint8> Tree;
	};
	
	struct LLVMIntermediateRecord
	{
		/** Identifier of this record */
		uint32 Id = 0;
		
		/** Optional, assigned canonical type */
		uint32 CanonicalType = UINT32_MAX;
		
		/** Optional, name of this record */
		FAnsiString Name;
		
		/** All unpacked operands */
		TArray<uint64_t> Operands;
	};
	
	struct LLVMCanonicalizedHitRecord
	{
		bool operator==(const LLVMCanonicalizedHitRecord& Other) const = default;
		
		uint32 HitCount = 0;
	};
	
	struct LLVMCanonicalizedRecord : LLVMCanonicalizedHitRecord
	{
		LLVMCanonicalizedRecord() = default;
		
		LLVMCanonicalizedRecord(LLVMIntermediateRecord& Int)
		{
			Id = Int.Id;
		}
		
		bool operator==(const LLVMCanonicalizedRecord& Other) const = default;
		
		friend void operator<<(FArchive& Ar, LLVMCanonicalizedRecord& Entry)
		{
			Ar << Entry.Id;
			Ar << Entry.BitRange;
		}
		
		uint32 Id = 0;
		TArray<uint8> BitRange;
	};
	
	struct LLVMCanonicalizedTypeRecord : LLVMCanonicalizedRecord
	{
		LLVMCanonicalizedTypeRecord() = default;
		
		LLVMCanonicalizedTypeRecord(LLVMIntermediateRecord& Int) : LLVMCanonicalizedRecord((Int))
		{
			OptionalName = Int.Name;
		}
		
		bool operator==(const LLVMCanonicalizedTypeRecord& Other) const = default;
		
		friend void operator<<(FArchive& Ar, LLVMCanonicalizedTypeRecord& Entry)
		{
			Ar << static_cast<LLVMCanonicalizedRecord&>(Entry);
			Ar << Entry.OptionalName;
		}
		
		FAnsiString OptionalName;
	};
	
	struct LLVMCanonicalizedConstantRecord : LLVMCanonicalizedRecord
	{
		LLVMCanonicalizedConstantRecord() = default;
		
		LLVMCanonicalizedConstantRecord(LLVMIntermediateRecord& Int) : LLVMCanonicalizedRecord((Int))
		{
			CanonicalType = Int.CanonicalType;
		}
		
		bool operator==(const LLVMCanonicalizedConstantRecord& Other) const = default;
		
		friend void operator<<(FArchive& Ar, LLVMCanonicalizedConstantRecord& Entry)
		{
			Ar << static_cast<LLVMCanonicalizedRecord&>(Entry);
			Ar << Entry.CanonicalType;
		}
		
		uint32 CanonicalType = UINT32_MAX;
	};
	
	struct LLVMCanonicalizedMetadataRecord : LLVMCanonicalizedRecord
	{
		LLVMCanonicalizedMetadataRecord() = default;
		
		LLVMCanonicalizedMetadataRecord(LLVMIntermediateRecord& Int) : LLVMCanonicalizedRecord((Int))
		{
			OptionalName = Int.Name;
		}
		
		bool operator==(const LLVMCanonicalizedMetadataRecord& Other) const = default;
		
		friend void operator<<(FArchive& Ar, LLVMCanonicalizedMetadataRecord& Entry)
		{
			Ar << static_cast<LLVMCanonicalizedRecord&>(Entry);
			Ar << Entry.OptionalName;
		}
		
		FAnsiString OptionalName;
	};
	
	struct LLVMCanonicalSymbol : LLVMCanonicalizedHitRecord
	{
		bool operator==(const LLVMCanonicalSymbol& Other) const = default;
		
		friend void operator<<(FArchive& Ar, LLVMCanonicalSymbol& Entry)
		{
			Ar << Entry.Name;
		}
		
		FAnsiString Name;
	};
	
	template<typename T>
	struct LLVMCanonicalizedBucket
	{
		friend void operator<<(FArchive& Ar, LLVMCanonicalizedBucket& Entry)
		{
			Ar << Entry.Records;
		}
		
		/** All canonical records, what's actually serialized */
		TArray<T> Records;
		
		/** Dematerialization time, hash pair to canonical indices */
		TMap<FStructuralIdentityHash, uint32> Ids;
		
		/** Dematerialization time, Canonical index to hash memoization */
		TMap<uint32, FStructuralIdentityHash> MemoizedHashes;
	};
	
	struct LLVMDecodedCanonicalFunctionRecord
	{
		/** Offset of the first operand in the bucket operands */
		uint32 OperandOffset = 0;

		/** Number of operands */
		uint32 OperandCount = 0;
	};

	struct LLVMDecodedCanonicalConstantRecord
	{
		/** Offset of the first operand in the bucket operands */
		uint32 OperandOffset = 0;

		/** Number of operands */
		uint32 OperandCount = 0;

		/** Canonical type of this record */
		uint32 CanonicalType = UINT32_MAX;

		/** Identifier of this record */
		uint16 Id = 0;
	};

	struct LLVMDecodedCanonicalNamedRecord
	{
		/** Offset of the first operand in the bucket operands */
		uint32 OperandOffset = 0;

		/** Number of operands */
		uint32 OperandCount = 0;

		/** Offset of the first character in the bucket names */
		uint32 NameOffset = 0;

		/** Number of name characters */
		uint16 NameLength = 0;

		/** Identifier of this record */
		uint16 Id = 0;
	};

	struct LLVMDecodedCanonicalSymbolRecord
	{
		/** Offset of the first character in the bucket names */
		uint32 NameOffset = 0;

		/** Number of name characters */
		uint16 NameLength = 0;
	};

	template<typename TRecord>
	struct LLVMDecodedCanonicalBucket
	{
		void Reset()
		{
			Records.Reset();
			Operands.Reset();
			Names.Reset();
		}

		/** Canonical index -> decoded record */
		TArray<TRecord> Records;

		/** Operands of all records */
		TArray<uint64_t> Operands;

		/** Name characters of all records */
		TArray<ANSICHAR> Names;
	};

	struct FCanonicalTable : FShaderRuntimeCanonicalTable
	{
		FCanonicalTable();

		friend void operator<<(FArchive& Ar, FCanonicalTable& Table)
		{
			Table.Serialize(Ar);
		}
		
		void Serialize(FArchive& Ar);

		void BuildClusterLookups();

		void Clear();
		
		bool bCommitted = false;
		
		LLVMCanonicalizedBucket<LLVMCanonicalizedTypeRecord>     CanonicalType;
		LLVMCanonicalizedBucket<LLVMCanonicalizedConstantRecord> CanonicalConstant;
		LLVMCanonicalizedBucket<LLVMCanonicalizedMetadataRecord> CanonicalMetadata;
		LLVMCanonicalizedBucket<LLVMCanonicalizedRecord>         CanonicalModuleFunctions;
		LLVMCanonicalizedBucket<LLVMCanonicalSymbol>             CanonicalSymbols;

		LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalNamedRecord> DecodedType;
		LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalConstantRecord> DecodedConstant;
		LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalNamedRecord> DecodedMetadata;
		LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalFunctionRecord> DecodedModuleFunctions;
		LLVMDecodedCanonicalBucket<LLVMDecodedCanonicalSymbolRecord> DecodedSymbols;

		/** Instruction clustering shapes and deduplicated container parts */
		TUniquePtr<FLLVMClusterTable> Cluster;
	};
	
private:
	/** Table dumping */
	void DumpTypeTable(FCanonicalTable* Table, FStringBuilderBase& Builder);
	void DumpConstantTable(FCanonicalTable* Table, FStringBuilderBase& Builder);
	void DumpMetaTable(FCanonicalTable* Table, FStringBuilderBase& Builder);
	void DumpSymbolTable(FCanonicalTable* Table, FStringBuilderBase& Builder);

private:
	/** Standardized canonical de-materialization */
	template<typename T>
	void DematerializeCanonicalTableBlock(
		FModuleDematerializationContext& Context,
		FDematerializationTableContext& TableContext,
		LLVMCanonicalizedBucket<T>& Bucket, 
		LLVMBlock* Block,
		auto&& CanonicalizeFunctor,
		auto&& InlineStitchFunctor,
		auto&& Allocate
	);

	/** Shared body of dematerialization and shape surveying */
	bool DematerializeModule(const TConstArrayView<uint8>& ShaderCode, FCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out, FCanonicalTable* SurveyTable);

	/** Function record */
	void DematerializeModuleFunctionRecord( FModuleDematerializationContext& Context, LLVMRecord& Record);
	void MaterializeModuleFunctionRecord(FModuleMaterializationContext& Context, LLVMRecord& Record);
	
	/** Materialization */
	void MaterializeFunctionTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block);
	void MaterializeTypeTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block);
	void MaterializeConstantTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block);
	void MaterializeMetadataTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block);
	void MaterializeMetaKindTableReferences(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block);
	void MaterializeAttachmentTableReferences(FModuleMaterializationContext& Context, LLVMBlock* Block);
	void MaterializeSymbolTableBlock(FModuleMaterializationContext& Context, LLVMBlock* RootBlock, LLVMBlock* Block);

	/** Dematerialization */
	void DematerializeFunctionTableReferences(FModuleDematerializationContext& Context, LLVMBlock* Block);
	void DematerializeFunctionConstants(FModuleDematerializationContext& Context, LLVMBlock& Root);
	void DematerializeAttachmentTableReferences(FModuleDematerializationContext& Context, LLVMBlock* Block);
	void DematerializeMetaKindTypeTable(FModuleDematerializationContext& Context, LLVMBlock* Block);
	void DematerializeSymbolTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block);
	void DematerializeTypeTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block);
	void DematerializeConstantTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block);
	void DematerializeMetaTableBlock(FModuleDematerializationContext& Context, LLVMBlock* Block);
	
	/** Stitching */
	void StitchFunctionTable(FModuleMaterializationContext& Context, LLVMBlock* Block);
	void StitchAttachmentTable(FModuleMaterializationContext& Context, LLVMBlock* Block);
	void StitchTypeTable(FModuleMaterializationContext& Context, LLVMBlock* Block);
	void StitchConstantTable(FModuleMaterializationContext& Context, LLVMBlock* Block);
	void StitchMetadataTable(FModuleMaterializationContext& Context, LLVMBlock* Block);
	void StitchMetaKindTable(FModuleMaterializationContext& Context, LLVMBlock* Block);
	
	/** Check if a hash should be canonicalized or not */
	template<typename T>
	bool ShouldCanonicalize(FModuleDematerializationContext& Context, LLVMCanonicalizedBucket<T>& Bucket, const FStructuralIdentityHash& Hash);
	
private:
	/** Canonicalize a symbol */
	int32 CanonicalizeSymbol(FModuleDematerializationContext& Context, const FAnsiString& Symbol);
	
	/** Get the ansi string from a record  */
	FAnsiString RecordToAnsi(const LLVMRecord& Record, uint32 OpOffset);
	
	/** Fill a record with an ansi string */
	void AnsiToRecord(LLVMRecord& Record, uint32 OpOffset, const FAnsiString& Ansi);
	
	/** Create a name record, attempt canonicalization */
	template<typename T>
	void CreateCanonicalizedNameRecord(FModuleDematerializationContext& Context, LLVMBlock* Block, T id, const FAnsiString& Name);
	
	/** Terminate a symbolic record */
	void TerminateInlineSymbol(FModuleDematerializationContext& Context, LLVMRecord& Record);
	
private:
	/** Get an opaque identity hash */
	void GetIdentityHash(FCanonicalTable* Table, LLVMReservedBlock Block, const LLVMCanonicalizedRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex);
	
	/** Typed (hierarchical) identity hashing */
	void GetTypeIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedTypeRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex);
	void GetConstantIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedConstantRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex);
	void GetMetadataIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedMetadataRecord& Record, FStructuralIdentityHash& StructuralHash, uint32 MemoizationCanonicalIndex);
	void GetSymbolIdentityHash(FCanonicalTable* Table, const LLVMCanonicalSymbol& Record, FStructuralIdentityHash& StructuralHash);
	void GetFunctionIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedRecord& Record, FStructuralIdentityHash& StructuralHash);
	
	template<typename T>
	void ToIdentity(FModuleDematerializationContext& Context, T& Canonical);
	
private: /** Helpers */
	
	FStructuralIdentityHash GetIdentityHash(FCanonicalTable* Table, LLVMReservedBlock Block, const LLVMCanonicalizedRecord& Record, uint32 MemoizationCanonicalIndex)
	{
		FStructuralIdentityHash Hash;
		GetIdentityHash(Table, Block, Record, Hash, MemoizationCanonicalIndex);
		return Hash.Finalize();
	}
	
	FStructuralIdentityHash GetTypeIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedTypeRecord& Record, uint32 MemoizationCanonicalIndex)
	{
		FStructuralIdentityHash Hash;
		GetTypeIdentityHash(Table, Record, Hash, MemoizationCanonicalIndex);
		return Hash.Finalize();
	}
	
	FStructuralIdentityHash GetConstantIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedConstantRecord& Record, uint32 MemoizationCanonicalIndex) 
	{
		FStructuralIdentityHash Hash;
		GetConstantIdentityHash(Table, Record, Hash, MemoizationCanonicalIndex);
		return Hash.Finalize();
	}
	
	FStructuralIdentityHash GetMetadataIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedMetadataRecord& Record, uint32 MemoizationCanonicalIndex) {
		FStructuralIdentityHash Hash;
		GetMetadataIdentityHash(Table, Record, Hash, MemoizationCanonicalIndex);
		return Hash.Finalize();
	}
	
	FStructuralIdentityHash GetSymbolIdentityHash(FCanonicalTable* Table, const LLVMCanonicalSymbol& Record) {
		FStructuralIdentityHash Hash;
		GetSymbolIdentityHash(Table, Record, Hash);
		return Hash.Finalize();
	}
	
	FStructuralIdentityHash GetFunctionIdentityHash(FCanonicalTable* Table, const LLVMCanonicalizedRecord& Record) {
		FStructuralIdentityHash Hash;
		GetFunctionIdentityHash(Table, Record, Hash);
		return Hash.Finalize();
	}
	
private:
	/** Merge a canonical table */
	void Merge(FCanonicalTable* Dest, FCanonicalTable* Source);
	
	/** Canonical identity merging */
	uint32 MergeTypeIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedTypeRecord& SourceRecord, uint32 MemoizationCanonicalIndex, bool bRegisterHits);
	uint32 MergeConstantIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedConstantRecord& SourceRecord, uint32 MemoizationCanonicalIndex, bool bRegisterHits);
	uint32 MergeMetadataIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedMetadataRecord& SourceRecord, uint32 MemoizationCanonicalIndex, bool bRegisterHits);
	uint32 MergeModuleFunctionIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalizedRecord& SourceRecord, bool bRegisterHits);
	uint32 MergeSymbolIdentity(FCanonicalTable* Dest, FCanonicalTable* Source, const LLVMCanonicalSymbol& SourceRecord, bool bRegisterHits);

private:
	bool MaterializeScanned(FModuleMaterializationContext& Context, DXBCPhysicalBlockScan& DXBCScan, DXILPhysicalBlockScan& Scan, const FShaderRuntimeMaterializationInfo& Info, int32 StreamReserveBytes, DXStream& Stream);

private:
	/** Record reference materialization */
	EMaterializationResult MaterializeTypeReferences(FModuleMaterializationContext& Context, LLVMRecord& Record, bool bInCanonicalSpace);
	EMaterializationResult MaterializeConstantReferences(FModuleMaterializationContext& Context, LLVMRecord& Record, bool bInCanonicalSpace);
	EMaterializationResult MaterializeMetadataReferences(FModuleMaterializationContext& Context, LLVMRecord& Record, bool bInCanonicalSpace);
	
	/** Canonical materialization */
	uint32_t MaterializeType(FModuleMaterializationContext& Context, uint32 CanonicalIndex);
	uint32_t MaterializeConstant(FModuleMaterializationContext& Context, uint32 CanonicalIndex);
	uint32_t MaterializeMetadata(FModuleMaterializationContext& Context, uint32 CanonicalIndex);
	uint32_t MaterializeKind(FModuleMaterializationContext& Context, uint32 CanonicalIndex);
	
	/** Exception, kind lists */
	void MaterializeKindList(FModuleMaterializationContext& Context, const ANSICHAR* ListName, uint32 ListLength);

	/** Symbol identity lookup, the kind lists materialize through it */
	void BuildSymbolIdentities(FCanonicalTable* Table);
	
private:
	struct FStats
	{
		std::atomic<uint64> ShaderByteCount{0};
		std::atomic<uint64> DematerializedShaderByteCount{0};

		std::atomic<uint64> MaterializationCycleCount{0};
		std::atomic<uint64> MaterializationCount{0};
	} Stats;
	
	/** All allocated tables */
	TArray<FCanonicalTable*> LiveTables;
};

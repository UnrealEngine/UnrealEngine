// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMProcedure.h"

#include "HAL/PlatformAtomics.h"
#include "Misc/VersePath.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMBytecode.h"
#include "VerseVM/VVMBytecodeDispatcher.h"
#include "VerseVM/VVMBytecodeOps.h"
#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMDebugger.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VProcedure);
TGlobalTrivialEmergentTypePtr<&VProcedure::StaticCppClassInfo> VProcedure::GlobalTrivialEmergentType;

template <typename TVisitor>
void VProcedure::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(FilePath, TEXT("FilePath"));
	Visitor.Visit(Name, TEXT("Name"));
	VersePathData.VisitReferences(Visitor);
	Visitor.Visit(GetNamedParamsBegin(), GetNamedParamsEnd(), TEXT("NamedParams"));
	Visitor.Visit(GetConstantsBegin(), GetConstantsEnd(), TEXT("Constants"));
	ForEachOpCode([&Visitor](auto& Op) {
		Op.ForEachOperand([&Visitor](EOperandRole Role, auto& Operand, const TCHAR* Name) {
			Visitor.Visit(Operand, Name);
		});
	});
	Visitor.Visit(GetRegisterNamesBegin(), GetRegisterNamesEnd(), TEXT("RegisterNames"));
}

void VProcedure::ConductCensusImpl()
{
	// Census runs concurrently with the mutators and takes no lock. A fill's pointer and opcode stores are not ordered against
	// census's loads and stores, so either can be seen without the other:
	//  - Check the base forms too. A pointer can end up under the base opcode, and it must be cleared before its type's address is reused.
	//  - A cached form with a null pointer: LoadField and LoadFieldForCall only fill from the base opcode, so reset the opcode,
	//    and only the opcode, because storing null again could erase a concurrent fill. NewObject and CreateField refill from
	//    their IC handlers.
	// Hit paths treat a null pointer as a miss.
	ForEachOpCode([](auto& Op) {
		using OpType = std::decay_t<decltype(Op)>;
		if constexpr (IsLoadFieldOp<OpType>() || IsLoadFieldForCallOp<OpType>())
		{
			const VLoadFieldCacheEntry* Entry = Op.Cache;
			TSAN_AFTER(&Op.Cache);
			if (Entry && !FHeap::IsMarked(FHeap::EmergentTypeOffsetToPtr(Entry->EmergentTypeOffset)))
			{
				// If we find ourselves here, the mutator cannot possibly get an IC hit. The only thing that's important is the
				// below pointer store happens before we reuse the emergent type with a new allocation. Given that we handshake
				// after we run census and before we run destructors, this is guaranteed. A racing fill can only publish a live
				// entry; if this store erases it, the instruction only misses.
				Op.Cache = nullptr;
				Op.Opcode = UncachedOpcodeOf<OpType>().GetValue();
			}
			else if (!Entry && IsInlineCacheOp<OpType>())
			{
				Op.Opcode = UncachedOpcodeOf<OpType>().GetValue();
			}
		}
		else if constexpr (IsNewObjectOp<OpType>())
		{
			VEmergentType* CachedEmergentType = Op.CachedEmergentType;
			TSAN_AFTER(&Op.CachedEmergentType);
			// If the emergent type is not alive, the IC can never be hit.
			// We need to clear it before some other emergent type happens to be allocated with the same pointer.
			if (CachedEmergentType && !FHeap::IsMarked(CachedEmergentType))
			{
				Op.CachedEmergentType = nullptr;
				Op.Opcode = EOpcode::NewObject;
			}
		}
		else if constexpr (IsCreateFieldOp<OpType>())
		{
			const VCreateFieldCacheEntry* Entry = Op.Cache;
			TSAN_AFTER(&Op.Cache);
			// If any one of the emergent types is dead, there's no way to do this field transition,
			// so we need to clear the IC before another emergent type is allocated with the same pointer.
			if (Entry
				&& !(FHeap::IsMarked(FHeap::EmergentTypeOffsetToPtr(Entry->SourceEmergentTypeOffset))
					&& FHeap::IsMarked(FHeap::EmergentTypeOffsetToPtr(Entry->Case.NextEmergentTypeOffset))))
			{
				Op.Cache = nullptr;
				Op.Opcode = EOpcode::CreateField;
			}
		}
	});
}

namespace Private
{
// Helper type to detect if we need to serialize the given value
template <typename T>
struct OperandNeedsSerialization
{
};

template <>
struct OperandNeedsSerialization<FRegisterIndex> : public std::false_type
{
};

template <>
struct OperandNeedsSerialization<FValueOperand> : public std::false_type
{
};

template <typename T>
struct OperandNeedsSerialization<TOperandRange<T>> : public std::false_type
{
};

template <typename CellType>
struct OperandNeedsSerialization<TWriteBarrier<CellType>> : public std::true_type
{
};

// Disable VPackage serialization (in the NewClass opcode) for now.
template <>
struct OperandNeedsSerialization<TWriteBarrier<VPackage>> : public std::false_type
{
};
} // namespace Private

void VProcedure::SerializeLayout(FAllocationContext Context, VProcedure*& This, FStructuredArchiveVisitor& Visitor)
{
	uint32 NumNamedParameters = 0;
	uint32 NumConstants = 0;
	uint32 NumOpBytes = 0;
	uint32 NumOperands = 0;
	uint32 NumLabels = 0;
	uint32 NumUnwindEdges = 0;
	uint32 NumOpLocations = 0;
	uint32 NumRegisterNames = 0;
	if (!Visitor.IsLoading())
	{
		NumNamedParameters = This->NumNamedParameters;
		NumConstants = This->NumConstants;
		NumOpBytes = This->NumOpBytes;
		NumOperands = This->NumOperands;
		NumLabels = This->NumLabels;
		NumUnwindEdges = This->NumUnwindEdges;
		NumOpLocations = This->NumOpLocations;
		NumRegisterNames = This->NumRegisterNames;
	}

	Visitor.Visit(NumNamedParameters, TEXT("NumNamedParameters"));
	Visitor.Visit(NumConstants, TEXT("NumConstants"));
	Visitor.Visit(NumOpBytes, TEXT("NumOpBytes"));
	Visitor.Visit(NumOperands, TEXT("NumOperands"));
	Visitor.Visit(NumLabels, TEXT("NumLabels"));
	Visitor.Visit(NumUnwindEdges, TEXT("NumUnwindEdges"));
	Visitor.Visit(NumOpLocations, TEXT("NumOpLocations"));
	Visitor.Visit(NumRegisterNames, TEXT("NumRegisterNames"));
	if (Visitor.IsLoading())
	{
		This = &VProcedure::NewUninitialized(
			Context,
			NumNamedParameters,
			NumConstants,
			NumOpBytes,
			NumOperands,
			NumLabels,
			NumUnwindEdges,
			NumOpLocations,
			NumRegisterNames);
	}

	void* OpBytes = nullptr;
	TArray<uint8> SanitizedOpCodes;
	if (Visitor.IsLoading())
	{
		OpBytes = This->GetOpsBegin();
	}
	else
	{
		SanitizedOpCodes = This->SanitizeOpCodes();
		OpBytes = SanitizedOpCodes.GetData();
	}
	Visitor.VisitBulkData(OpBytes, NumOpBytes, TEXT("OpBytes"));
}

void VProcedure::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	Visitor.Visit(FilePath, TEXT("FilePath"));
	Visitor.Visit(Name, TEXT("Name"));
	VersePathData.Serialize(Visitor);
	Visitor.Visit(NumRegisters, TEXT("NumRegisters"));
	Visitor.Visit(NumPositionalParameters, TEXT("NumPositionalParameters"));
	Visitor.Visit(bCanAccessEpicInternal, TEXT("bCanAccessEpicInternal"));
	FReportedFunctions::Serialize(Visitor, ReportedFunction);
	Visitor.Visit(bNeedsHeapFrame, TEXT("bNeedsHeapFrame"));
	Visitor.Visit(bIsCompilerGenerated, TEXT("bIsCompilerGenerated"));
	Visitor.Visit(DefinitionLine, TEXT("DefinitionLine"));
	Visitor.Visit(GetNamedParamsBegin(), GetNamedParamsEnd(), TEXT("NamedParameters"));
	Visitor.Visit(GetConstantsBegin(), GetConstantsEnd(), TEXT("Constants"));

	Visitor.VisitArray(TEXT("OperandValues"), [this, &Visitor] {
		ForEachOpCode([this, &Visitor](auto& Op) {
			Op.ForEachOperand([this, &Visitor](EOperandRole, auto& Operand, const TCHAR* OperandName) {
				using DecayedType = std::decay_t<decltype(Operand)>;
				if constexpr (Private::OperandNeedsSerialization<DecayedType>::value)
				{
					Visitor.Visit(Operand, OperandName);
				}
			});
		});
	});

	Visitor.Visit(GetOperandsBegin(), GetOperandsEnd(), TEXT("Operands"));
	Visitor.Visit(GetLabelsBegin(), GetLabelsEnd(), TEXT("Labels"));
	Visitor.Visit(GetUnwindEdgesBegin(), GetUnwindEdgesEnd(), TEXT("UnwindEdges"));
	Visitor.Visit(GetOpLocationsBegin(), GetOpLocationsEnd(), TEXT("OpLocations"));
	Visitor.Visit(GetRegisterNamesBegin(), GetRegisterNamesEnd(), TEXT("RegisterNames"));

	if (Visitor.IsLoading())
	{
		Debugger::AddProcedure(*this);
	}
}

TArray<uint8> VProcedure::SanitizeOpCodes()
{
	// Concurrent cache fills can race this copy.
	// The race is benign: the copied cache fields and opcodes are reset below.
	// Copy word by word with relaxed atomic loads, because the opcode and the cache slot are the only words written concurrently.
	// Ops are 8 byte aligned and sized, so the stream is a whole number of words.
	check(NumOpBytes % sizeof(int64) == 0);
	TArray<uint8> SanitizedOpCodes;
	SanitizedOpCodes.SetNumUninitialized(NumOpBytes);
	{
		const int64* Source = BitCast<const int64*>(GetOpsBegin());
		for (uint32 WordIndex = 0; WordIndex < NumOpBytes / sizeof(int64); ++WordIndex)
		{
			const int64 Word = FPlatformAtomics::AtomicRead_Relaxed(Source + WordIndex);
			FMemory::Memcpy(&SanitizedOpCodes[WordIndex * sizeof(int64)], &Word, sizeof(Word));
		}
	}

	// Scan the opcodes looking for any operands that will need to be written out separately.
	// Blank them out in the sanitized op codes to make the output more deterministic.
	int32 NumValues = 0;
	ForEachOpCode([this, &SanitizedOpCodes, &NumValues](auto& Op) {
		Op.ForEachOperand([this, &SanitizedOpCodes, &NumValues](EOperandRole, auto& Operand, const TCHAR*) {
			using DecayedType = std::decay_t<decltype(Operand)>;
			if constexpr (Private::OperandNeedsSerialization<DecayedType>::value)
			{
				NumValues++;
				uint32 ByteOffset = BytecodeOffset(&Operand);
				check(ByteOffset >= 0 && ByteOffset + sizeof(Operand) <= NumOpBytes);
				FMemory::Memset(&SanitizedOpCodes[ByteOffset], 0, sizeof(Operand));
			}
		});

		// Write base opcodes and null caches.
		using OpType = std::decay_t<decltype(Op)>;
		if constexpr (constexpr TOptional<EOpcode> UncachedOpcode = UncachedOpcodeOf<OpType>(); UncachedOpcode.IsSet())
		{
			OpType* SavedOp = BitCast<OpType*>(&SanitizedOpCodes[BytecodeOffset(&Op)]);
			SavedOp->Opcode = UncachedOpcode.GetValue();
			if constexpr (IsNewObjectOp<OpType>())
			{
				SavedOp->CachedEmergentType = nullptr;
			}
			else
			{
				SavedOp->Cache = nullptr;
			}
		}
	});

	return SanitizedOpCodes;
}

template <typename FuncType>
void VProcedure::ForEachOpCode(FuncType&& Func)
{
	DispatchOps(*this, Forward<FuncType>(Func));
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)

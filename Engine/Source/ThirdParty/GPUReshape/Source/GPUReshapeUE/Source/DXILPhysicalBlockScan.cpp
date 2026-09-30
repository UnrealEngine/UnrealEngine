// 
// The MIT License (MIT)
// 
// Copyright (c) 2024 Advanced Micro Devices, Inc.,
// Fatalist Development AB (Avalanche Studio Group),
// and Miguel Petersen.
// 
// All Rights Reserved.
// 
// Permission is hereby granted, free of charge, to any person obtaining a copy 
// of this software and associated documentation files (the "Software"), to deal 
// in the Software without restriction, including without limitation the rights 
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies 
// of the Software, and to permit persons to whom the Software is furnished to do so, 
// subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in all 
// copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, 
// INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR 
// PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE 
// FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, 
// ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
// 

#include "GPUReshape/DXILPhysicalBlockScan.h"
#include "GPUReshape/LLVM/LLVMBitStreamReader.h"
#include "GPUReshape/LLVM/LLVMBitStreamWriter.h"
#include "GPUReshape/LLVM/LLVMBlockMetadata.h"

/*
 * The LLVM bit-stream specification is easy to understand, that is once you've already implemented it.
 *
 * LLVM Specification
 *   https://llvm.org/docs/BitCodeFormat.html#module-code-version-record
 * */

// UE Change Begin
static constexpr uint8_t  GUnabbreviatedVBRWidth = 6u;
static constexpr uint32_t GReservedAbbreviationCount = 4u;
static constexpr uint32_t GScanRecordNone = ~0u;
static constexpr uint32_t GShapeKindBits = 4u;
static constexpr uint32_t GShapeKindNone = (1u << GShapeKindBits) - 1u;
static constexpr uint32_t GShapeMaxParameters = 5u;
static constexpr uint32_t GShapeLiteralLiteralArrayOperands = 2u;
static constexpr uint32_t GShapeLiteralLiteralArrayElement = 4u;
// UE Change End

// UE Change Begin
DXILPhysicalBlockScan::DXILPhysicalBlockScan(FBitcodeArena& InArena) : Arena(InArena), recordAllocator(InArena) {

}
// UE Change End

DXILPhysicalBlockScan::~DXILPhysicalBlockScan() {
    DestroyBlockContents(&root);
}

void DXILPhysicalBlockScan::SetBlockFilter(uint64_t shlBitMask) {
    shlBlockFilter = shlBitMask;
}

bool DXILPhysicalBlockScan::Scan(const void *byteCode, uint64_t byteLength) {
    auto bcHeader = static_cast<const DXILHeader *>(byteCode);

    // Keep header
    header = *bcHeader;

    // Must be DXIL
    if (header.identifier != 'LIXD') {
        return false;
    }

    // Construct bit stream
    //   ? Bit streams begin from the identifier
    LLVMBitStreamReader stream(reinterpret_cast<const uint8_t *>(&bcHeader->identifier) + header.codeOffset, header.codeSize);

    // Validate bit stream
    if (!stream.ValidateAndConsume()) {
        return false;
    }

    // Must start with a sub-block
    if (stream.FixedEnum<LLVMReservedAbbreviation>(2) != LLVMReservedAbbreviation::EnterSubBlock) {
        return false;
    }

    // Parse block hierarchy
    if (ScanEnterSubBlock(stream, &root) != ScanResult::OK || stream.IsError()) {
        return false;
    }

    // OK
    return true;
}

// UE Change Begin
static float GetBlockRecordPreallocationFactor(LLVMReservedBlock Block)
{
	switch (Block)
	{
	default:
		return 0.0f;
	case LLVMReservedBlock::Constants:
		return 2.0f;
	case LLVMReservedBlock::Parameter:
		return 1.4f;
	case LLVMReservedBlock::MetadataAttachment:
		return 0.8f;
	case LLVMReservedBlock::Function:
		return 0.7f;
	case LLVMReservedBlock::Metadata:
		return 0.6f;
	case LLVMReservedBlock::Type:
		return 0.4f;
	case LLVMReservedBlock::ParameterGroup:
		return 0.4f;
	case LLVMReservedBlock::ValueSymTab:
		return 0.3f;
	case LLVMReservedBlock::Module:
		return 0.2f;
	}
}
// UE Change End

// UE Change Begin
static void AppendLocalAbbreviation(FScanBlockState& State, const LLVMBlock* Block, uint32_t MetadataCount) {
	const uint32_t LocalCount = static_cast<uint32_t>(Block->abbreviations.Num());
	FScanAbbreviationEntry& Entry = State.Abbreviations.AddDefaulted_GetRef();
	Entry.Tag.type = LLVMRecordAbbreviationType::BlockLocal;
	Entry.Tag.abbreviationId = LocalCount - 1;

	// The local array may have relocated, re-point every local entry
	for (uint32_t i = 0; i < LocalCount; i++) {
		State.Abbreviations[MetadataCount + i].Abbreviation = &Block->abbreviations[i];
	}
}

template<bool bByteAlignedRecords>
DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanBlockElements(LLVMBitStreamReader& stream, LLVMBlock* block) {
	// Metadata abbreviations take the first ids, local ones follow as they are defined
	FScanBlockState State;
	const uint32_t MetadataCount = block->metadata ? static_cast<uint32_t>(block->metadata->abbreviations.Num()) : 0u;
	for (uint32_t i = 0; i < MetadataCount; i++) {
		FScanAbbreviationEntry& Entry = State.Abbreviations.AddDefaulted_GetRef();
		Entry.Abbreviation = &block->metadata->abbreviations[i];
		Entry.Tag.type = LLVMRecordAbbreviationType::BlockMetadata;
		Entry.Tag.abbreviationId = i;
	}

	const uint8_t AbbreviationSize = static_cast<uint8_t>(block->abbreviationSize);

	for (;;) {
		if constexpr (bByteAlignedRecords) {
			stream.AlignByte();
		}

		const uint32_t AbbreviationId = stream.Fixed<uint32_t>(AbbreviationSize);
		if (AbbreviationId == static_cast<uint32_t>(LLVMReservedAbbreviation::EndBlock)) {
			stream.AlignDWord();
			break;
		}

		switch (AbbreviationId) {
			default: {
				const uint32_t AbbreviationIndex = AbbreviationId - GReservedAbbreviationCount;
				checkfSlow(AbbreviationIndex < static_cast<uint32_t>(State.Abbreviations.Num()), TEXT("Abbreviation id out of range"));
				if (ScanRecord(stream, block, State.Abbreviations.GetData()[AbbreviationIndex]) != ScanResult::OK) {
					return ScanResult::Error;
				}
				break;
			}
			case static_cast<uint32_t>(LLVMReservedAbbreviation::EnterSubBlock): {
				block->elements.Add(LLVMBlockElement(LLVMBlockElementType::Block, static_cast<uint32_t>(block->blocks.Num())));
				if (ScanEnterSubBlock(stream, block->blocks.Add_GetRef(new LLVMBlock())) != ScanResult::OK) {
					return ScanResult::Error;
				}
				break;
			}
			case static_cast<uint32_t>(LLVMReservedAbbreviation::DefineAbbreviation): {
				if (ScanAbbreviation(stream, block) != ScanResult::OK) {
					return ScanResult::Error;
				}
				AppendLocalAbbreviation(State, block, MetadataCount);
				break;
			}
			case static_cast<uint32_t>(LLVMReservedAbbreviation::UnabbreviatedRecord): {
				if (ScanUnabbreviatedRecord(stream, block) != ScanResult::OK) {
					return ScanResult::Error;
				}
				break;
			}
		}
	}

	return ScanResult::OK;
}
// UE Change End

DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanEnterSubBlock(LLVMBitStreamReader &stream, LLVMBlock *block) {
    /*
     * LLVM Specification
     *   [ENTER_SUBBLOCK, blockidvbr8, newabbrevlenvbr4, <align32bits>, blocklen_32]
     * */

    // Read identifier
    block->id = stream.VBR<uint32_t>(8);

    // Set uid
    block->uid = uidCounter++;

    // Any metadata?
    // UE Change Begin
    if (auto it = metadataLookup.Find(block->id)) {
        block->metadata = *it;
    }
    // UE Change End

    // Read abbreviation size
    block->abbreviationSize = stream.VBR<uint32_t>(4);
	// UE Change
	check(block->abbreviationSize <= 5);

    // Align32
    stream.AlignDWord();

    // Read number of dwords
    // UE Change
    block->blockDWords = stream.Fixed<uint32_t>();

    // Id zero indicates BLOCKINFO
    if (block->id == 0) {
        return ScanBlockInfo(stream, block, block->abbreviationSize);
    }

    // Part of filter?
    if (shlBlockFilter != UINT64_MAX && !(shlBlockFilter & (1ull << block->id))) {
    	// UE Change Begin
    	// Guaranteed dword alignment here
    	block->blockScanData = stream.GetSafeData();

        // Just skip the contents
        stream.Skip(block->blockDWords * sizeof(uint32_t));
        stream.AlignDWord();
        return ScanResult::OK;
    	// UE Change End
    }

	// UE Change Begin
	// Preallocation
	uint32_t reservedRecords = GetBlockRecordPreallocationFactor(static_cast<LLVMReservedBlock>(block->id)) * block->blockDWords;
	block->records.Reserve(reservedRecords);
	block->elements.Reserve(reservedRecords);
	// UE Change End

	// UE Change Begin
	// The alignment flag is fixed for the whole scan, pick the loop variant once per block
	if (enableRecordByteAlignment) {
		return ScanBlockElements<true>(stream, block);
	}

	return ScanBlockElements<false>(stream, block);
}

static constexpr uint32_t ShapeKey(uint32_t First, uint32_t Second, uint32_t Third, uint32_t Fourth) {
	return First | (Second << GShapeKindBits) | (Third << (2u * GShapeKindBits)) | (Fourth << (3u * GShapeKindBits));
}

static LLVMAbbreviationShape ClassifyAbbreviationShape(const TArray<LLVMAbbreviationParameter, TArenaAllocator<>>& Parameters) {
	const uint32_t Count = static_cast<uint32_t>(Parameters.Num());
	
	// Odd shape?
	if (Count < 1 || Count > GShapeMaxParameters || Parameters[0].encoding != LLVMAbbreviationEncoding::Literal) {
		return LLVMAbbreviationShape::Generic;
	}

	// Get key
	uint32_t Key = 0;
	for (uint32_t i = 1; i < GShapeMaxParameters; i++) {
		const uint32_t Kind = i < Count ? static_cast<uint32_t>(Parameters[i].encoding) : GShapeKindNone;
		Key |= Kind << ((i - 1) * GShapeKindBits);
	}

	static constexpr uint32_t GKindLiteral = static_cast<uint32_t>(LLVMAbbreviationEncoding::Literal);
	static constexpr uint32_t GKindFixed = static_cast<uint32_t>(LLVMAbbreviationEncoding::Fixed);
	static constexpr uint32_t GKindVBR = static_cast<uint32_t>(LLVMAbbreviationEncoding::VBR);
	
	switch (Key) {
		case ShapeKey(GKindLiteral, GKindLiteral, static_cast<uint32_t>(LLVMAbbreviationEncoding::Array), GKindVBR):
			return LLVMAbbreviationShape::LiteralLiteralArrayVBR;
		case ShapeKey(GKindVBR, GKindVBR, GKindVBR, GKindLiteral):
			return LLVMAbbreviationShape::VBRVBRVBRLiteral;
		case ShapeKey(GKindVBR, GKindVBR, GKindLiteral, GShapeKindNone):
			return LLVMAbbreviationShape::VBRVBRLiteral;
		case ShapeKey(GKindVBR, GKindVBR, GKindLiteral, GKindLiteral):
			return LLVMAbbreviationShape::VBRVBRLiteralLiteral;
		case ShapeKey(GKindLiteral, GKindLiteral, GShapeKindNone, GShapeKindNone):
			return LLVMAbbreviationShape::LiteralLiteral;
		case ShapeKey(GKindVBR, GKindVBR, GKindFixed, GKindFixed):
			return LLVMAbbreviationShape::VBRVBRFixedFixed;
		case ShapeKey(GKindVBR, GKindVBR, GKindFixed, GShapeKindNone):
			return LLVMAbbreviationShape::VBRVBRFixed;
		case ShapeKey(GKindVBR, GKindLiteral, GShapeKindNone, GShapeKindNone):
			return LLVMAbbreviationShape::VBRLiteral;
		default:
			return LLVMAbbreviationShape::Generic;
	}
}
// UE Change End

DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanAbbreviation(LLVMBitStreamReader &stream, LLVMBlock *block) {
    /*
     * LLVM Specification
     *   [DEFINE_ABBREV, numabbrevopsvbr5, abbrevop0, abbrevop1, …]
     * */

    // Add element
    block->elements.Add(LLVMBlockElement(LLVMBlockElementType::Abbreviation, static_cast<uint32_t>(block->abbreviations.Num())));

    // Create new abbreviation
    LLVMAbbreviation &abbreviation = block->abbreviations.AddDefaulted_GetRef();

    // Get number of ops
    auto opCount = stream.VBR<uint32_t>(5);

    // Preallocate
    // UE Change
    abbreviation.parameters.SetNumUninitialized(opCount, EAllowShrinking::No);

    // Scan all ops
    for (uint32_t i = 0; i < opCount; i++) {
        LLVMAbbreviationParameter &parameter = abbreviation.parameters[i];

        // Literal abbr?
        auto isLiteral = stream.Fixed<uint32_t>(1);

        // Scan abbr
        if (isLiteral) {
            /*
             * LLVM Specification
             *   [11, litvaluevbr8]
             * */

            parameter.encoding = LLVMAbbreviationEncoding::Literal;
            parameter.value = stream.VBR<uint64_t>(8);
        } else {
            /*
             * LLVM Specification
             *   [01, encoding3]
             *   [01, encoding3, valuevbr5]
             * */

            // Scan encoding
            parameter.encoding = stream.FixedEnum<LLVMAbbreviationEncoding>(3);
        	// UE Change
        	parameter.value = 0;

            // Read value if present
            switch (parameter.encoding) {
                default:
                    break;
                case LLVMAbbreviationEncoding::Fixed:
                case LLVMAbbreviationEncoding::VBR:
                    parameter.value = stream.VBR<uint64_t>(5);
                    break;
            }
        }
    }

	// UE Change
	abbreviation.Shape = ClassifyAbbreviationShape(abbreviation.parameters);

    // OK
    return ScanResult::OK;
}

DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanUnabbreviatedRecord(LLVMBitStreamReader &stream, LLVMBlock *block) {
    /*
     * LLVM Specification
     *   [UNABBREV_RECORD, codevbr6, numopsvbr6, op0vbr6, op1vbr6, …]
     * */

    // Add element
    block->elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32_t>(block->records.Num())));

	// UE Change Begin
	// Every field is written here or below, skip the default construction
	const int32 RecordIndex = block->records.AddUninitialized();
	LLVMRecord& record = block->records.GetData()[RecordIndex];
	record.abbreviation = LLVMRecordAbbreviation();
	record.userRecord = 0;
	record.hasValue = 0;
	record.sourceAnchor = GScanRecordNone;
	record.result = GScanRecordNone;
	record.blobSize = 0;
	record.blob = nullptr;

	// Decode from a local cursor
	LLVMBitStreamReader Cursor = stream;
	record.id = Cursor.VBR<uint32_t>(GUnabbreviatedVBRWidth);
	const uint32_t OpCount = Cursor.VBR<uint32_t>(GUnabbreviatedVBRWidth);
	uint64_t* Ops = recordAllocator.AllocateArray<uint64_t>(OpCount);

	for (uint32_t i = 0; i < OpCount; i++) {
		Ops[i] = Cursor.VBR<uint64_t>(GUnabbreviatedVBRWidth);
	}

	record.opCount = OpCount;
	record.ops = Ops;
	stream = Cursor;

	return ScanResult::OK;
	// UE Change End
}

DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanBlockInfo(LLVMBitStreamReader &stream, LLVMBlock *block, uint32_t abbreviationSize) {
    // Current metadata
    LLVMBlockMetadata *metadata{nullptr};

    // Scan all abbreviations
	for (;;) {
        // Read id
        auto abbreviationId = stream.Fixed<uint32_t>(abbreviationSize);

        // Stop current block?
        if (abbreviationId == static_cast<uint32_t>(LLVMReservedAbbreviation::EndBlock)) {
            stream.AlignDWord();
            break;
        }

        // Handle identifier
        switch (abbreviationId) {
            default: {
                checkfSlow(false, TEXT("Unexpected abbreviation id in BLOCKINFO"));
                return ScanResult::Error;
            }

            case static_cast<uint32_t>(LLVMReservedAbbreviation::DefineAbbreviation): {
                checkfSlow(metadata, TEXT("Abbreviation in BLOCKINFO without SETBID"));

                if (ScanAbbreviation(stream, metadata) != ScanResult::OK) {
                    return ScanResult::Error;
                }
                break;
            }

            case static_cast<uint32_t>(LLVMReservedAbbreviation::UnabbreviatedRecord): {
                LLVMBlockMetadata* current = metadata;

                // May change the block
                if (ScanUnabbreviatedInfoRecord(stream, &metadata) != ScanResult::OK) {
                    return ScanResult::Error;
                }

                // Add as child if new BID
                if (current != metadata) {
                    block->blocks.Add(metadata);
                }
                break;
            }
        }
    }

    // OK
    return ScanResult::OK;
}

DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanUnabbreviatedInfoRecord(LLVMBitStreamReader &stream, LLVMBlockMetadata **metadata) {
    /*
     * LLVM Specification
     *   [UNABBREV_RECORD, codevbr6, numopsvbr6, op0vbr6, op1vbr6, …]
     * */

    // Add record
    LLVMRecord record;

    // Get id
    record.id = stream.VBR<uint32_t>(6);

    // Get number of operands
    record.opCount = stream.VBR<uint32_t>(6);

    // Allocate
    record.ops = recordAllocator.AllocateArray<uint64_t>(record.opCount);

    // Scan all ops
    for (uint32_t i = 0; i < record.opCount; i++) {
        record.ops[i] = stream.VBR<uint64_t>(6);
    }

    // Handle type
    switch (record.id) {
        default: {
            break;
        }
        case static_cast<uint32_t>(LLVMBlockInfoRecord::SetBID): {
            // Allocate meta
            // UE Change
            auto *meta = new LLVMBlockMetadata();

            // Set id
            meta->id = record.Op32(0);

            // Assign lookup
            checkfSlow(record.opCount == 1, TEXT("Unexpected record count"));
            // UE Change
            metadataLookup.Add(meta->id, meta);

            // Set new metadata
            *metadata = meta;

            // OK
            return ScanResult::OK;
        }
        case static_cast<uint32_t>(LLVMBlockInfoRecord::BlockName): {
            // TODO: Parse name
            break;
        }
        case static_cast<uint32_t>(LLVMBlockInfoRecord::SetRecordName): {
            // TODO: Parse record name
            break;
        }
    }

    // Must have metadata
    (*metadata)->records.Add(record);

    // OK
    return ScanResult::OK;
}

// UE Change Begin
static FORCEINLINE uint64_t ScanTrivialAbbreviationParameter(LLVMBitStreamReader& Stream, const LLVMAbbreviationParameter& Parameter) {
	switch (Parameter.encoding) {
		default:
			checkfSlow(false, TEXT("Unexpected encoding"));
			return 0;
		case LLVMAbbreviationEncoding::Literal:
			return Parameter.value;
		case LLVMAbbreviationEncoding::Fixed:
			return Stream.Fixed<uint64_t>(static_cast<uint8_t>(Parameter.value));
		case LLVMAbbreviationEncoding::VBR:
			return Stream.VBR<uint64_t>(static_cast<uint8_t>(Parameter.value));
		case LLVMAbbreviationEncoding::Char6:
			return Stream.Char6();
	}
}

template<LLVMAbbreviationEncoding Kind>
static FORCEINLINE uint64_t ScanKind(LLVMBitStreamReader& Cursor, const LLVMAbbreviationParameter& Parameter) {
	if constexpr (Kind == LLVMAbbreviationEncoding::Fixed) {
		return Cursor.Fixed<uint64_t>(static_cast<uint8_t>(Parameter.value));
	} else if constexpr (Kind == LLVMAbbreviationEncoding::VBR) {
		return Cursor.VBR<uint64_t>(static_cast<uint8_t>(Parameter.value));
	} else if constexpr (Kind == LLVMAbbreviationEncoding::Char6) {
		return Cursor.Char6();
	} else {
		return Parameter.value;
	}
}

template<LLVMAbbreviationEncoding... Kinds>
static FORCEINLINE void ScanShapeOperands(LLVMBitStreamReader& Cursor, const LLVMAbbreviationParameter* Parameters, uint64_t* Ops) {
	uint32_t i = 0;
	(void)((Ops[i] = ScanKind<Kinds>(Cursor, Parameters[i]), i++), ...);
}

FORCEINLINE DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanRecord(LLVMBitStreamReader &stream, LLVMBlock *block, const FScanAbbreviationEntry& Entry) {
    // Add element
    block->elements.Add(LLVMBlockElement(LLVMBlockElementType::Record, static_cast<uint32_t>(block->records.Num())));

	// Every field is written here or at the end, skip the default construction
	const int32 RecordIndex = block->records.AddUninitialized();
	LLVMRecord& record = block->records.GetData()[RecordIndex];
	record.abbreviation = Entry.Tag;
	record.userRecord = 0;
	record.hasValue = 0;
	record.sourceAnchor = GScanRecordNone;
	record.result = GScanRecordNone;
	record.blobSize = 0;
	record.blob = nullptr;
	const LLVMAbbreviation* abbreviation = Entry.Abbreviation;

	// Decode from a local cursor
	LLVMBitStreamReader Cursor = stream;
	const LLVMAbbreviationParameter* Parameters = abbreviation->parameters.GetData();
	const uint32_t ParameterCount = static_cast<uint32_t>(abbreviation->parameters.Num());

	// Every parameter after the id yields at most one operand, arrays extend in place
	uint32_t Capacity = ParameterCount - 1;
	uint64_t* Ops = recordAllocator.AllocateArray<uint64_t>(Capacity);
	uint32_t OpCount = Capacity;
	record.id = static_cast<uint32_t>(Parameters[0].value);

	// Straight-line decode per shape, the parameter walk for everything else
	switch (abbreviation->Shape) {
		case LLVMAbbreviationShape::LiteralLiteralArrayVBR: {
			ScanShapeOperands<LLVMAbbreviationEncoding::Literal, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			const uint32_t ElementCount = static_cast<uint32_t>(Cursor.VBR<uint64_t>(GUnabbreviatedVBRWidth));
			const uint8_t Width = static_cast<uint8_t>(Parameters[GShapeLiteralLiteralArrayElement].value);

			Ops = recordAllocator.ExtendArray<uint64_t>(Ops, Capacity, GShapeLiteralLiteralArrayOperands + ElementCount);
			Capacity = GShapeLiteralLiteralArrayOperands + ElementCount;
			OpCount = Capacity;
			uint64_t* Elements = Ops + GShapeLiteralLiteralArrayOperands;
			for (uint32_t j = 0; j < ElementCount; j++) {
				Elements[j] = Cursor.VBR<uint64_t>(Width);
			}
			break;
		}
		case LLVMAbbreviationShape::VBRVBRVBRLiteral: {
			ScanShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRLiteral: {
			ScanShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRLiteralLiteral: {
			ScanShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::LiteralLiteral: {
			ScanShapeOperands<LLVMAbbreviationEncoding::Literal, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRFixedFixed: {
			ScanShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Fixed, LLVMAbbreviationEncoding::Fixed>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRFixed: {
			ScanShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Fixed>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRLiteral: {
			ScanShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		default: {
			return ScanRecordGeneric(stream, record, *abbreviation, Ops, Capacity);
		}
	}

	record.opCount = OpCount;
	record.ops = Ops;
	stream = Cursor;

	return ScanResult::OK;
}

DXILPhysicalBlockScan::ScanResult DXILPhysicalBlockScan::ScanRecordGeneric(LLVMBitStreamReader& stream, LLVMRecord& record, const LLVMAbbreviation& Abbreviation, uint64_t* Ops, uint32_t Capacity) {
	// Decode from a local cursor
	LLVMBitStreamReader Cursor = stream;
	const LLVMAbbreviationParameter* Parameters = Abbreviation.parameters.GetData();
	const uint32_t ParameterCount = static_cast<uint32_t>(Abbreviation.parameters.Num());
	record.id = static_cast<uint32_t>(ScanTrivialAbbreviationParameter(Cursor, Parameters[0]));
	uint32_t OpCount = 0;

	for (uint32_t i = 1; i < ParameterCount; i++) {
		const LLVMAbbreviationParameter& parameter = Parameters[i];

		switch (parameter.encoding) {
			default: {
				checkfSlow(false, TEXT("Unknown encoding"));
				return ScanResult::Error;
			}
			case LLVMAbbreviationEncoding::Literal: {
				Ops[OpCount++] = parameter.value;
				break;
			}
			case LLVMAbbreviationEncoding::Fixed: {
				Ops[OpCount++] = Cursor.Fixed<uint64_t>(static_cast<uint8_t>(parameter.value));
				break;
			}
			case LLVMAbbreviationEncoding::VBR: {
				Ops[OpCount++] = Cursor.VBR<uint64_t>(static_cast<uint8_t>(parameter.value));
				break;
			}
			case LLVMAbbreviationEncoding::Char6: {
				Ops[OpCount++] = Cursor.Char6();
				break;
			}
			case LLVMAbbreviationEncoding::Array: {
				const LLVMAbbreviationParameter& contained = Parameters[++i];
				const uint32_t ElementCount = static_cast<uint32_t>(Cursor.VBR<uint64_t>(GUnabbreviatedVBRWidth));

				Ops = recordAllocator.ExtendArray<uint64_t>(Ops, Capacity, OpCount + ElementCount);
				Capacity = OpCount + ElementCount;
				uint64_t* Elements = Ops + OpCount;
				OpCount += ElementCount;

				switch (contained.encoding) {
					default: {
						checkfSlow(false, TEXT("Unexpected encoding"));
						for (uint32_t j = 0; j < ElementCount; j++) {
							Elements[j] = 0;
						}
						break;
					}
					case LLVMAbbreviationEncoding::Literal: {
						for (uint32_t j = 0; j < ElementCount; j++) {
							Elements[j] = contained.value;
						}
						break;
					}
					case LLVMAbbreviationEncoding::Fixed: {
						const uint8_t Width = static_cast<uint8_t>(contained.value);
						for (uint32_t j = 0; j < ElementCount; j++) {
							Elements[j] = Cursor.Fixed<uint64_t>(Width);
						}
						break;
					}
					case LLVMAbbreviationEncoding::VBR: {
						const uint8_t Width = static_cast<uint8_t>(contained.value);
						for (uint32_t j = 0; j < ElementCount; j++) {
							Elements[j] = Cursor.VBR<uint64_t>(Width);
						}
						break;
					}
					case LLVMAbbreviationEncoding::Char6: {
						for (uint32_t j = 0; j < ElementCount; j++) {
							Elements[j] = Cursor.Char6();
						}
						break;
					}
				}

				checkfSlow(i == ParameterCount - 1, TEXT("Array contained type not last abbreviation parameter"));
				break;
			}
			case LLVMAbbreviationEncoding::Blob: {
				record.blobSize = Cursor.VBR<uint64_t>(GUnabbreviatedVBRWidth);
				Cursor.AlignDWord();
				record.blob = Cursor.GetSafeData();
				Cursor.Skip(static_cast<uint32_t>(record.blobSize));
				break;
			}
		}
	}

	// Blob parameters yield no operand, return the slack
	if (OpCount != Capacity) {
		Ops = recordAllocator.ExtendArray<uint64_t>(Ops, Capacity, OpCount);
	}

	record.opCount = OpCount;
	record.ops = Ops;
	stream = Cursor;

	return ScanResult::OK;
}
// UE Change End

void DXILPhysicalBlockScan::Stitch(DXStream &out) {
    // Write back header
    uint64_t headerOffset = out.Append(header);

    // Standard writer
    LLVMBitStreamWriter stream(out);

    // Add header
    stream.AddHeaderValidation();

    // Enter block
    stream.FixedEnum<LLVMReservedAbbreviation>(LLVMReservedAbbreviation::EnterSubBlock, 2);

    // Write root block
    WriteSubBlock(stream, &root);

    // Close up any loose words
    stream.Close();

    // End offset
    uint64_t endOffset = out.GetOffset();

    // Total length
    uint64_t byteLength = endOffset - headerOffset;

    // Patch header
    auto* stitchHeader = out.GetMutableDataAt<DXILHeader>(headerOffset);
    stitchHeader->dwordCount = static_cast<uint32_t>(byteLength / sizeof(uint32_t));
    stitchHeader->codeSize = static_cast<uint32_t>(byteLength - sizeof(DXILHeader));
}

// UE Change Begin
void DXILPhysicalBlockScan::DestroyBlockContents(const LLVMBlock *block) {
    for (LLVMBlock *child : block->blocks) {
        // Destroy all child containers
        DestroyBlockContents(child);

        // Release block
    	delete child;
    }
}
// UE Change End

// UE Change Begin
struct FWriteShapeEntry {
	/** Abbreviation the encoded id refers to */
	const LLVMAbbreviation* Abbreviation{nullptr};

	/** Encode shape of the current parameters */
	LLVMAbbreviationShape Shape{LLVMAbbreviationShape::Generic};
};

static void BuildWriteShapeTable(const LLVMBlock* block, TArray<FWriteShapeEntry, TArenaAllocator<>>& Table) {
	const int32 MetadataCount = block->metadata ? block->metadata->abbreviations.Num() : 0;
	Table.Reserve(MetadataCount + block->abbreviations.Num());

	// Metadata abbreviations take the first ids, then the local ones
	for (int32 i = 0; i < MetadataCount; i++) {
		const LLVMAbbreviation& Abbreviation = block->metadata->abbreviations[i];
		Table.Add(FWriteShapeEntry{.Abbreviation = &Abbreviation, .Shape = ClassifyAbbreviationShape(Abbreviation.parameters)});
	}
	for (const LLVMAbbreviation& Abbreviation : block->abbreviations) {
		Table.Add(FWriteShapeEntry{.Abbreviation = &Abbreviation, .Shape = ClassifyAbbreviationShape(Abbreviation.parameters)});
	}
}

template<LLVMAbbreviationEncoding Kind>
static FORCEINLINE void WriteKind(LLVMBitStreamWriter::FCursor& Cursor, const LLVMAbbreviationParameter& Parameter, uint64_t Op) {
	if constexpr (Kind == LLVMAbbreviationEncoding::Fixed) {
		Cursor.Variable(Op, static_cast<uint32_t>(Parameter.value));
	} else if constexpr (Kind == LLVMAbbreviationEncoding::VBR) {
		Cursor.VBR(Op, static_cast<uint32_t>(Parameter.value));
	} else if constexpr (Kind == LLVMAbbreviationEncoding::Char6) {
		Cursor.Char6(static_cast<char>(Op));
	}
}

template<LLVMAbbreviationEncoding... Kinds>
static FORCEINLINE void WriteShapeOperands(LLVMBitStreamWriter::FCursor& Cursor, const LLVMAbbreviationParameter* Parameters, const uint64_t* Ops) {
	uint32_t i = 0;
	(void)((WriteKind<Kinds>(Cursor, Parameters[i], Ops[i]), i++), ...);
}

static void WriteRecordShaped(LLVMBitStreamWriter& stream, const FWriteShapeEntry& Entry, const LLVMRecord& record) {
	LLVMBitStreamWriter::FCursor Cursor(stream);
	const LLVMAbbreviationParameter* Parameters = Entry.Abbreviation->parameters.GetData();
	const uint64_t* Ops = record.ops;

	// Straight-line encode per shape, the id is a literal in every shape
	switch (Entry.Shape) {
		default: {
			checkfSlow(false, TEXT("Generic shape in the shaped writer"));
			break;
		}
		case LLVMAbbreviationShape::LiteralLiteralArrayVBR: {
			const uint32_t Count = record.opCount - GShapeLiteralLiteralArrayOperands;
			const uint32_t Width = static_cast<uint32_t>(Parameters[GShapeLiteralLiteralArrayElement].value);
			const uint64_t* Elements = Ops + GShapeLiteralLiteralArrayOperands;

			Cursor.VBR(Count, GUnabbreviatedVBRWidth);
			for (uint32_t i = 0; i < Count; i++) {
				Cursor.VBR(Elements[i], Width);
			}
			break;
		}
		case LLVMAbbreviationShape::VBRVBRVBRLiteral: {
			WriteShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRLiteral: {
			WriteShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRLiteralLiteral: {
			WriteShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::LiteralLiteral: {
			WriteShapeOperands<LLVMAbbreviationEncoding::Literal, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRFixedFixed: {
			WriteShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Fixed, LLVMAbbreviationEncoding::Fixed>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRVBRFixed: {
			WriteShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Fixed>(Cursor, Parameters + 1, Ops);
			break;
		}
		case LLVMAbbreviationShape::VBRLiteral: {
			WriteShapeOperands<LLVMAbbreviationEncoding::VBR, LLVMAbbreviationEncoding::Literal>(Cursor, Parameters + 1, Ops);
			break;
		}
	}

	Cursor.Commit();
}
// UE Change End

DXILPhysicalBlockScan::WriteResult DXILPhysicalBlockScan::WriteSubBlock(LLVMBitStreamWriter &stream, const LLVMBlock *block) {
    /*
     * LLVM Specification
     *   [ENTER_SUBBLOCK, blockidvbr8, newabbrevlenvbr4, <align32bits>, blocklen_32]
     * */

    // Write identifier
    stream.VBR<uint32_t>(block->id, 8);

    // Write abbreviation size
    stream.VBR<uint32_t>(block->abbreviationSize, 4);

    // Align32
    stream.AlignDWord();

    // Write number of dwords
    LLVMBitStreamWriter::Position lengthPos = stream.Fixed<uint32_t>(0);

    // Id zero indicates BLOCKINFO
    if (block->id == 0) {
        return WriteBlockInfo(stream, block, lengthPos);
    }

	// UE Change Begin
	// If scan data, this block was skipped
	// Just write it in its entirety
	if (block->blockScanData) {
		return WriteBlockScanData(stream, block, lengthPos);
	}
	// UE Change End

	// UE Change Begin
	TArray<FWriteShapeEntry, TArenaAllocator<>> ShapeTable;
	BuildWriteShapeTable(block, ShapeTable);
	// UE Change End

    // Write according to element order
	for (const LLVMBlockElement& element : block->elements) {
		// UE Change Begin
		// Aligned?
		if (enableRecordByteAlignment) {
			stream.AlignByte();
		}
		// UE Change End

        switch (static_cast<LLVMBlockElementType>(element.type)) {
            case LLVMBlockElementType::Block: {
                const LLVMBlock* child = block->blocks[element.id];

                // Header
                stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::EnterSubBlock), block->abbreviationSize);

                // Write it!
                if (WriteResult result = WriteSubBlock(stream, child); result != WriteResult::OK) {
                    return result;
                }
                break;
            }
            case LLVMBlockElementType::Abbreviation: {
                const LLVMAbbreviation& abbreviation = block->abbreviations[element.id];

                // Header
                stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::DefineAbbreviation), block->abbreviationSize);

                // Write it!
                if (WriteResult result = WriteAbbreviation(stream, abbreviation); result != WriteResult::OK) {
                    return result;
                }
                break;
            }
            case LLVMBlockElementType::Record: {
                const LLVMRecord& record = block->records[element.id];

                // Has abbreviation?
                WriteResult result;
                if (record.abbreviation.type != LLVMRecordAbbreviationType::None) {
                    /*
                     * LLVM Specification
                     *   Any abbreviations defined in a BLOCKINFO record for the particular block type receive IDs first, in order, followed by any abbreviations defined within the block itself.
                     *   Abbreviated data records reference this ID to indicate what abbreviation they are invoking.
                     * */

                    uint32_t encodedAbbreviationId = 4;

                    // Determine id from scanned type
                    switch (record.abbreviation.type) {
                        default: {
                            checkfSlow(false, TEXT("Unexpected abbreviation type"));
                            break;
                        }
                        case LLVMRecordAbbreviationType::BlockMetadata: {
                            encodedAbbreviationId += record.abbreviation.abbreviationId;
                            break;
                        }
                        case LLVMRecordAbbreviationType::BlockLocal: {
                            // Index after metadata abbreviations
                            if (block->metadata) {
                                encodedAbbreviationId += static_cast<uint32_t>(block->metadata->abbreviations.Num());
                            }

                            // Local indexc
                            encodedAbbreviationId += record.abbreviation.abbreviationId;
                            break;
                        }
                    }

                    // Write id
                    stream.Fixed<uint32_t>(encodedAbbreviationId, static_cast<uint8_t>(block->abbreviationSize));

                    // Write contents
					// UE Change Begin
					const FWriteShapeEntry& Entry = ShapeTable[static_cast<int32>(encodedAbbreviationId - GReservedAbbreviationCount)];
					if (Entry.Shape == LLVMAbbreviationShape::Generic) {
						result = WriteRecord(stream, block, record);
					} else {
						WriteRecordShaped(stream, Entry, record);
						result = WriteResult::OK;
					}
					// UE Change End
                } else {
                    // Write id
                    stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::UnabbreviatedRecord), static_cast<uint8_t>(block->abbreviationSize));

                    // Write contents
                    result = WriteUnabbreviatedRecord(stream, record);
                }

                // OK?
                if (result != WriteResult::OK) {
                    return result;
                }
                break;
            }
        }
	}

	// UE Change Begin
	// Aligned?
	if (enableRecordByteAlignment) {
		stream.AlignByte();
	}
	// UE Change End

    // End block
    stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::EndBlock), block->abbreviationSize);

    // Must be aligned
    stream.AlignDWord();

    // Patch position, -1 to exclude the length itself
    stream.FixedPatch<uint32_t>(lengthPos, static_cast<uint32_t>(LLVMBitStreamWriter::Position::DWord(lengthPos, stream.Pos()) - 1));

    // OK
    return WriteResult::OK;
}

// UE Change Begin
DXILPhysicalBlockScan::WriteResult DXILPhysicalBlockScan::WriteBlockScanData(LLVMBitStreamWriter& stream, const LLVMBlock* block, const LLVMBitStreamWriter::Position& lengthPos) {
	// Write out the original scan data
	stream.WriteDWord(static_cast<const uint8_t*>(block->blockScanData), block->blockDWords);

	// Must be aligned
	stream.AlignDWord();

	// Patch position, -1 to exclude the length itself
	uint32_t length = static_cast<uint32_t>(LLVMBitStreamWriter::Position::DWord(lengthPos, stream.Pos()) - 1);
	stream.FixedPatch<uint32_t>(lengthPos, length);

	// For scan data this must always line up
	checkfSlow(length == block->blockDWords, TEXT("Mismatched scan to written block dword length"));

	// OK
	return WriteResult::OK;
}
// UE Change End

DXILPhysicalBlockScan::WriteResult DXILPhysicalBlockScan::WriteBlockInfo(LLVMBitStreamWriter &stream, const LLVMBlock *block, const LLVMBitStreamWriter::Position &lengthPos) {
    // Each metadata segment is exposed as a block
    for (const LLVMBlock* bid : block->blocks) {
        // Emit SetBID
        stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::UnabbreviatedRecord), block->abbreviationSize);
        stream.VBR<uint32_t>(static_cast<uint32_t>(LLVMBlockInfoRecord::SetBID), 6);

        // One operand [opCount, bid]
        stream.VBR<uint32_t>(1, 6);
        stream.VBR<uint32_t>(bid->id, 6);

        // Write all abbreviations
        for (const LLVMAbbreviation &abbreviation: bid->abbreviations) {
            stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::DefineAbbreviation), block->abbreviationSize);

            // Write it!
            if (WriteResult result = WriteAbbreviation(stream, abbreviation); result != WriteResult::OK) {
                return result;
            }
        }

        // Write all records
        for (const LLVMRecord &record: bid->records) {
            stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::UnabbreviatedRecord), block->abbreviationSize);

            // Write it!
            if (WriteResult result = WriteUnabbreviatedRecord(stream, record); result != WriteResult::OK) {
                return result;
            }
        }
    }

    // End block
    stream.Fixed<uint32_t>(static_cast<uint32_t>(LLVMReservedAbbreviation::EndBlock), block->abbreviationSize);

    // Must be aligned
    stream.AlignDWord();

    // Patch position, -1 to exclude the length itself
    stream.FixedPatch<uint32_t>(lengthPos, static_cast<uint32_t>(LLVMBitStreamWriter::Position::DWord(lengthPos, stream.Pos()) - 1));

    // OK
    return WriteResult::OK;
}

DXILPhysicalBlockScan::WriteResult DXILPhysicalBlockScan::WriteAbbreviation(LLVMBitStreamWriter &stream, const LLVMAbbreviation &abbreviation) {
    /*
     * LLVM Specification
     *   [DEFINE_ABBREV, numabbrevopsvbr5, abbrevop0, abbrevop1, …]
     * */

    // Write count
    stream.VBR<uint32_t>(static_cast<uint32_t>(abbreviation.parameters.Num()), 5);

    for (const LLVMAbbreviationParameter &parameter: abbreviation.parameters) {
        const bool isLiteral = parameter.encoding == LLVMAbbreviationEncoding::Literal;

        // Write literal state
        stream.Fixed<uint32_t>(isLiteral, 1);

        if (isLiteral) {
            /*
             * LLVM Specification
             *   [11, litvaluevbr8]
             * */

            stream.VBR<uint64_t>(parameter.value, 8);
        } else {
            /*
             * LLVM Specification
             *   [01, encoding3]
             *   [01, encoding3, valuevbr5]
             * */

            // Write encoding
            stream.FixedEnum<LLVMAbbreviationEncoding>(parameter.encoding, 3);

            // Write value
            switch (parameter.encoding) {
                default:
                    break;
                case LLVMAbbreviationEncoding::Fixed:
                case LLVMAbbreviationEncoding::VBR:
                    stream.VBR<uint64_t>(parameter.value, 5);
                    break;
            }
        }
    }

    // OK
    return WriteResult::OK;
}

DXILPhysicalBlockScan::WriteResult DXILPhysicalBlockScan::WriteUnabbreviatedRecord(LLVMBitStreamWriter &stream, const LLVMRecord &record) {
    /*
    * LLVM Specification
    *   [UNABBREV_RECORD, codevbr6, numopsvbr6, op0vbr6, op1vbr6, …]
    * */

	// UE Change Begin
	LLVMBitStreamWriter::FCursor Cursor(stream);

	// Id and operand count
	Cursor.VBR(record.id, GUnabbreviatedVBRWidth);
	Cursor.VBR(record.opCount, GUnabbreviatedVBRWidth);

	// Operands
	for (uint32_t i = 0; i < record.opCount; i++) {
		Cursor.VBR(record.ops[i], GUnabbreviatedVBRWidth);
	}

	Cursor.Commit();

	return WriteResult::OK;
}

static FORCEINLINE bool WriteCursorOperand(LLVMBitStreamWriter::FCursor& Cursor, const LLVMAbbreviationParameter& Parameter, uint64_t Op) {
	switch (Parameter.encoding) {
		default: {
			checkfSlow(false, TEXT("Unexpected encoding"));
			return false;
		}
		case LLVMAbbreviationEncoding::Literal: {
			break;
		}
		case LLVMAbbreviationEncoding::Fixed: {
			Cursor.Variable(Op, static_cast<uint32_t>(Parameter.value));
			break;
		}
		case LLVMAbbreviationEncoding::VBR: {
			Cursor.VBR(Op, static_cast<uint32_t>(Parameter.value));
			break;
		}
		case LLVMAbbreviationEncoding::Char6: {
			Cursor.Char6(static_cast<char>(Op));
			break;
		}
	}

	return true;
}

static FORCEINLINE bool WriteCursorOperands(LLVMBitStreamWriter::FCursor& Cursor, const LLVMAbbreviationParameter& Parameter, const uint64_t* Ops, uint32_t Count) {
	switch (Parameter.encoding) {
		default: {
			checkfSlow(false, TEXT("Unexpected encoding"));
			return false;
		}
		case LLVMAbbreviationEncoding::Literal: {
			break;
		}
		case LLVMAbbreviationEncoding::Fixed: {
			const uint32_t Width = static_cast<uint32_t>(Parameter.value);
			for (uint32_t i = 0; i < Count; i++) {
				Cursor.Variable(Ops[i], Width);
			}
			break;
		}
		case LLVMAbbreviationEncoding::VBR: {
			const uint32_t Width = static_cast<uint32_t>(Parameter.value);
			for (uint32_t i = 0; i < Count; i++) {
				Cursor.VBR(Ops[i], Width);
			}
			break;
		}
		case LLVMAbbreviationEncoding::Char6: {
			for (uint32_t i = 0; i < Count; i++) {
				Cursor.Char6(static_cast<char>(Ops[i]));
			}
			break;
		}
	}

	return true;
}
// UE Change End

DXILPhysicalBlockScan::WriteResult DXILPhysicalBlockScan::WriteRecord(LLVMBitStreamWriter &stream, const LLVMBlock *block, const LLVMRecord &record) {
    // Get abbreviation
    const LLVMAbbreviation *abbreviation{nullptr};

    // Determine from scanned type
    switch (record.abbreviation.type) {
        case LLVMRecordAbbreviationType::None:
            break;
        case LLVMRecordAbbreviationType::BlockMetadata:
            abbreviation = &block->metadata->abbreviations[record.abbreviation.abbreviationId];
            break;
        case LLVMRecordAbbreviationType::BlockLocal:
            abbreviation = &block->abbreviations[record.abbreviation.abbreviationId];
            break;
    }

    // Validate
    checkfSlow(abbreviation, TEXT("Writing abbreviated record with no abbreviation"));

	// UE Change Begin
	uint32_t operandOffset{0};
	LLVMBitStreamWriter::FCursor Cursor(stream);

	// Id, usually a literal parameter with no writeback
	if (abbreviation->parameters[0].encoding != LLVMAbbreviationEncoding::Literal) {
		WriteCursorOperand(Cursor, abbreviation->parameters[0], record.id);
	}

	// Operands
	for (uint32_t i = 1; i < static_cast<uint32_t>(abbreviation->parameters.Num()); i++) {
		const LLVMAbbreviationParameter& parameter = abbreviation->parameters[i];

		switch (parameter.encoding) {
			default: {
				checkfSlow(false, TEXT("Unknown encoding"));
				Cursor.Commit();
				return WriteResult::Error;
			}
			case LLVMAbbreviationEncoding::Literal: {
				operandOffset++;
				break;
			}
			case LLVMAbbreviationEncoding::Fixed: {
				Cursor.Variable(record.Op(operandOffset++), static_cast<uint32_t>(parameter.value));
				break;
			}
			case LLVMAbbreviationEncoding::VBR: {
				Cursor.VBR(record.Op(operandOffset++), static_cast<uint32_t>(parameter.value));
				break;
			}
			case LLVMAbbreviationEncoding::Char6: {
				Cursor.Char6(static_cast<char>(record.Op(operandOffset++)));
				break;
			}
			case LLVMAbbreviationEncoding::Array: {
				const LLVMAbbreviationParameter& contained = abbreviation->parameters[++i];
				const uint32_t count = record.opCount - operandOffset;

				Cursor.VBR(count, GUnabbreviatedVBRWidth);
				if (!WriteCursorOperands(Cursor, contained, record.ops + operandOffset, count)) {
					Cursor.Commit();
					return WriteResult::Error;
				}

				operandOffset += count;
				break;
			}
			case LLVMAbbreviationEncoding::Blob: {
				Cursor.VBR(record.blobSize, GUnabbreviatedVBRWidth);
				Cursor.Commit();

				// Blob bytes go straight to the stream, dword aligned
				stream.AlignDWord();
				checkfSlow(record.blobSize % sizeof(uint32_t) == 0, TEXT("Blob size must dword aligned"));
				stream.WriteDWord(record.blob, static_cast<uint32_t>(record.blobSize / sizeof(uint32_t)));
				Cursor.Open();
				break;
			}
		}
	}

	Cursor.Commit();

	return WriteResult::OK;
	// UE Change End
}


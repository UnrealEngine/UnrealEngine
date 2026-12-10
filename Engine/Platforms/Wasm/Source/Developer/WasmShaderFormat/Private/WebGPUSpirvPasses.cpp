// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// SPIR-V rewrites for constructs Tint cannot read or translate, from Dev-Release-5.9 ShaderFormatWGSL.cpp @60735811.

#include "WebGPUSpirvPasses.h"
#include "Misc/ScopeExit.h"
#include <initializer_list>

namespace UE::WebGPUShaderFormat::SpirvPasses
{
	/**
	 * WGSL has no infinite or NaN constants (Tint asserts on one): 32-bit float constants that are not finite become the largest
	 * finite value of their sign (NaN becomes 0). UE writes infinity as asfloat(0x7F800000) for "no limit" sentinels, where the
	 * largest float behaves the same.
	 */
	void ClampNonFiniteConstants(TArray<uint32>& Spirv)
	{
		TSet<uint32> Float32Types;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0)
			{
				break;
			}
			if (Opcode == 22 /* OpTypeFloat */ && Count >= 3 && Spirv[Word + 2] == 32)
			{
				Float32Types.Add(Spirv[Word + 1]);
			}
			else if ((Opcode == 43 /* OpConstant */ || Opcode == 50 /* OpSpecConstant */) && Count == 4 && Float32Types.Contains(Spirv[Word + 1]))
			{
				uint32& Bits = Spirv[Word + 3];
				if ((Bits & 0x7F800000u) == 0x7F800000u)
				{
					Bits = (Bits & 0x007FFFFFu) ? 0u : ((Bits & 0x80000000u) | 0x7F7FFFFFu);
				}
			}
			Word += Count;
		}
	}

	/**
	 * DXC declares ImageGatherExtended when an image offset is not a literal at the front end (TemporalAA.usf passes a
	 * function's int2 PixelOffset to SampleLevel), and keeps the capability after inlining has made every offset a
	 * ConstOffset. Tint rejects the capability itself. An Offset operand that names a constant becomes a ConstOffset; when no
	 * Offset or ConstOffsets operand is left, the capability goes. Returns true when the module changed.
	 */
	bool DropImageGatherExtended(TArray<uint32>& Spirv)
	{
		constexpr uint32 CapabilityImageGatherExtended = 25;
		constexpr uint32 OperandConstOffset = 0x8, OperandOffset = 0x10, OperandConstOffsets = 0x20;
		// The image operands mask's word in each image instruction (OpImageSampleImplicitLod 87 .. OpImageWrite 99)
		auto MaskWord = [](uint32 Opcode) -> int32
		{
			switch (Opcode)
			{
			case 87: case 88: case 91: case 92: case 95: case 98: return 5;
			case 89: case 90: case 93: case 94: case 96: case 97: return 6;
			case 99: return 4;
			default: return 0;
			}
		};
		// The operand words that precede Offset: Bias, Lod (one each), Grad (two), ConstOffset (one)
		auto OffsetOperandWord = [](uint32 Mask) -> int32
		{
			return int32((Mask & 0x1) != 0) + int32((Mask & 0x2) != 0) + 2 * int32((Mask & 0x4) != 0) + int32((Mask & OperandConstOffset) != 0);
		};
		int32 CapabilityAt = INDEX_NONE;
		TSet<uint32> Constants;
		bool bNeeded = false, bChanged = false;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return false;
			}
			if (Opcode == 17 /* OpCapability */ && Spirv[Word + 1] == CapabilityImageGatherExtended)
			{
				CapabilityAt = Word;
			}
			else if ((Opcode == 43 /* OpConstant */ || Opcode == 44 /* OpConstantComposite */ || Opcode == 46 /* OpConstantNull */) && Count >= 3)
			{
				Constants.Add(Spirv[Word + 2]);
			}
			else if ((Opcode >= 305 && Opcode <= 316) || Opcode == 320)
			{
				// OpImageSparse*: not scanned for offsets, so the capability stays (Tint rejects sparse images anyway)
				bNeeded = true;
			}
			else if (const int32 At = MaskWord(Opcode); At && int32(Count) > At)
			{
				uint32& Mask = Spirv[Word + At];
				const int32 OffsetAt = At + 1 + OffsetOperandWord(Mask);
				if ((Mask & OperandOffset) && !(Mask & OperandConstOffset) && OffsetAt < int32(Count) && Constants.Contains(Spirv[Word + OffsetAt]))
				{
					// ConstOffset is the bit below Offset, so the operand keeps its position
					Mask = (Mask & ~OperandOffset) | OperandConstOffset;
					bChanged = true;
				}
				bNeeded |= (Mask & (OperandOffset | OperandConstOffsets)) != 0;
			}
			Word += Count;
		}
		if (CapabilityAt == INDEX_NONE || bNeeded)
		{
			return bChanged;
		}
		Spirv.RemoveAt(CapabilityAt, Spirv[CapabilityAt] >> 16);
		return true;
	}

	/**
	 * DXC leaves a storage image with no format it can infer (a RWTexture of float3, or a view the shader only writes)
	 * as Unknown and declares StorageImageWriteWithoutFormat / StorageImageReadWithoutFormat; Tint rejects both (1,298
	 * SF_WEBGPU_SM5 shaders in the sweep, Lumen's screen probes, TSR, the sky LUTs). WGSL needs a texel format, but the RHI
	 * rewrites each texture_storage_ declaration to the bound texture's format when it creates the pipeline
	 * (WebGPUBindGroups.cpp), so the module's format is a placeholder of the image's sampled type (float, int or uint).
	 * SPIR-V allows no two identical image types, so each Unknown image takes the first format of its type (r32, the only
	 * read_write format without texture-formats-tier2, then rgba32, rgba16, rg32, rgba8) that no other image type of the
	 * module has. The capabilities go once no Unknown storage image is
	 * left; an rg32 placeholder declares StorageImageExtendedFormats instead. Returns true when the module changed.
	 */
	bool GiveStorageImagesAFormat(TArray<uint32>& Spirv)
	{
		constexpr uint32 CapabilityReadWithoutFormat = 55, CapabilityWriteWithoutFormat = 56, CapabilityStorageImageExtendedFormats = 49;
		constexpr uint32 FormatUnknown = 0, FormatRg32f = 6, FormatRg32i = 25, FormatRg32ui = 35;
		// SPIR-V ImageFormat candidates by sampled type: R32f Rgba32f Rgba16f Rg32f Rgba8 Rgba8Snorm; R32i Rgba32i Rgba16i
		// Rg32i Rgba8i; R32ui Rgba32ui Rgba16ui Rg32ui Rgba8ui
		static const TArray<uint32> FloatFormats = { 3, 1, 2, 6, 4, 5 }, IntFormats = { 24, 21, 22, 25, 23 }, UintFormats = { 33, 30, 31, 35, 32 };
		TMap<uint32, const TArray<uint32>*> ScalarFormats; // OpTypeFloat / OpTypeInt result id -> its candidates
		TArray<int32> Capabilities, Images;
		bool bHasExtendedFormatsCapability = false;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return false;
			}
			if (Opcode == 17 /* OpCapability */ && (Spirv[Word + 1] == CapabilityReadWithoutFormat || Spirv[Word + 1] == CapabilityWriteWithoutFormat))
			{
				Capabilities.Add(Word);
			}
			else if (Opcode == 17 /* OpCapability */ && Spirv[Word + 1] == CapabilityStorageImageExtendedFormats)
			{
				bHasExtendedFormatsCapability = true;
			}
			else if (Opcode == 22 /* OpTypeFloat */ && Count >= 3)
			{
				ScalarFormats.Add(Spirv[Word + 1], &FloatFormats);
			}
			else if (Opcode == 21 /* OpTypeInt */ && Count >= 4)
			{
				ScalarFormats.Add(Spirv[Word + 1], Spirv[Word + 3] ? &IntFormats : &UintFormats);
			}
			else if (Opcode == 25 /* OpTypeImage */ && Count >= 9)
			{
				Images.Add(Word);
			}
			Word += Count;
		}
		// An image type's operands without its result id: two declarations with the same signature are a duplicate
		auto Signature = [&Spirv](int32 Word) { return TArray<uint32>(&Spirv[Word + 2], int32(Spirv[Word] >> 16) - 2); };
		auto IsUnknownStorage = [&Spirv](int32 Word) { return Spirv[Word + 7] == 2 /* storage */ && Spirv[Word + 8] == FormatUnknown; };
		TArray<TArray<uint32>> Used;
		for (const int32 Word : Images)
		{
			if (!IsUnknownStorage(Word))
			{
				Used.Add(Signature(Word));
			}
		}

		bool bChanged = false, bUnknownLeft = false, bHasExtendedFormat = false;
		for (const int32 Word : Images)
		{
			if (!IsUnknownStorage(Word))
			{
				continue;
			}
			const TArray<uint32>* const* Candidates = ScalarFormats.Find(Spirv[Word + 2]);
			bool bFound = false;
			for (const uint32 Format : Candidates ? **Candidates : TArray<uint32>())
			{
				Spirv[Word + 8] = Format;
				if (!Used.Contains(Signature(Word)))
				{
					Used.Add(Signature(Word));
					bFound = true;
					break;
				}
			}
			if (bFound)
			{
				bChanged = true;
				const uint32 AssignedFormat = Spirv[Word + 8];
				bHasExtendedFormat |= AssignedFormat == FormatRg32f || AssignedFormat == FormatRg32i || AssignedFormat == FormatRg32ui;
			}
			else
			{
				Spirv[Word + 8] = FormatUnknown;
				bUnknownLeft = true;
			}
		}
		if (bUnknownLeft)
		{
			return bChanged;
		}

		const bool bShouldReuseCapability = bHasExtendedFormat && !bHasExtendedFormatsCapability && !Capabilities.IsEmpty();
		const int32 NumCapabilitiesKept = bShouldReuseCapability ? 1 : 0;
		for (int32 Index = Capabilities.Num() - 1; Index >= NumCapabilitiesKept; --Index)
		{
			Spirv.RemoveAt(Capabilities[Index], Spirv[Capabilities[Index]] >> 16);
			bChanged = true;
		}

		if (bShouldReuseCapability)
		{
			Spirv[Capabilities[0] + 1] = CapabilityStorageImageExtendedFormats;
		}
		else if (bHasExtendedFormat && !bHasExtendedFormatsCapability)
		{
			Spirv.Insert({ (2u << 16) | 17u /* OpCapability */, CapabilityStorageImageExtendedFormats }, 5);
		}

		return bChanged;
	}

	/** Function-body opcodes that have no result type and id (every other function instruction has its type in word 1 and its
	 *  id in word 2): line info, stores and copies, control flow and merges, barriers, atomic store, image write, primitives,
	 *  interlocks, demote and terminate */
	bool HasNoTypedResult(uint32 Opcode)
	{
		switch (Opcode)
		{
		case 0: case 8: case 56: case 62: case 63: case 64: case 99: case 218: case 219: case 220: case 221: case 224: case 225:
		case 228: case 246: case 247: case 248: case 249: case 250: case 251: case 252: case 253: case 254: case 255: case 256:
		case 257: case 317: case 4416: case 5364: case 5365: case 5380: case 5630:
			return true;
		default:
			return false;
		}
	}

	/** The words of one instruction: its opcode and word count first */
	void AppendInstruction(TArray<uint32>& Out, uint32 Opcode, std::initializer_list<uint32> Operands)
	{
		Out.Add((uint32(Operands.size() + 1) << 16) | Opcode);
		Out.Append(Operands);
	}

	/**
	 * Tint's SPIR-V reader loses a value that a loop body defines inside a nested construct when the back edge carries it to
	 * the loop header (an OpPhi of the header whose value from the continue construct is defined elsewhere in the body): the
	 * exit_loop and the next_iteration then name the loop's own result, an internal compiler error ("exit_loop: %N is not in
	 * scope"; GPU feedback compaction's BuildFeedbackHashTableCS, whose linear-probing loop returns the bucket it stopped at).
	 * On that failure the module is compiled again with each such value carried through a function variable: stored right
	 * after its definition, loaded at the start of the back-edge block. The same values, one store and one load more. Returns
	 * the values carried.
	 */
	int32 CarryLoopValuesThroughVariables(TArray<uint32>& Spirv)
	{
		struct FDef { int32 Word; uint32 Type; uint32 Block; bool bPhi; };
		struct FBlock { int32 Label; int32 AfterPhis; int32 Function; };
		TMap<uint32, uint32> FunctionPointer; // type -> OpTypePointer Function
		TMap<uint32, FDef> Defs;              // function-body result -> its definition
		TMap<uint32, FBlock> Blocks;          // label -> its block
		TArray<int32> EntryInsert;            // per function: where its entry block's variables end
		TArray<TPair<uint32, int32>> Headers; // loop header label, word of the OpLoopMerge
		int32 FirstFunction = INDEX_NONE, Function = -1;
		uint32 Block = 0;
		bool bEntry = false;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}
			if (Opcode == 54 /* OpFunction */)
			{
				FirstFunction = FirstFunction == INDEX_NONE ? Word : FirstFunction;
				++Function;
				EntryInsert.Add(INDEX_NONE);
				bEntry = true;
				Block = 0;
			}
			else if (Function < 0)
			{
				if (Opcode == 32 /* OpTypePointer */ && Count == 4 && Spirv[Word + 2] == 7 /* Function */)
				{
					FunctionPointer.Add(Spirv[Word + 3], Spirv[Word + 1]);
				}
			}
			else if (Opcode == 248 /* OpLabel */ && Count >= 2)
			{
				if (Block != 0)
				{
					bEntry = false;
				}
				Block = Spirv[Word + 1];
				Blocks.Add(Block, { Word, Word + int32(Count), Function });
				if (bEntry)
				{
					EntryInsert[Function] = Word + int32(Count);
				}
			}
			else if (Block != 0)
			{
				FBlock& Current = Blocks[Block];
				if ((Opcode == 245 /* OpPhi */ || Opcode == 8 /* OpLine */ || Opcode == 317 /* OpNoLine */) && Current.AfterPhis == Word)
				{
					Current.AfterPhis = Word + int32(Count);
				}
				if (Opcode == 59 /* OpVariable */ && bEntry && EntryInsert[Function] == Word)
				{
					EntryInsert[Function] = Word + int32(Count);
				}
				if (Opcode == 246 /* OpLoopMerge */)
				{
					Headers.Add({ Block, Word });
				}
				if (!HasNoTypedResult(Opcode) && Count >= 3)
				{
					if (Defs.Contains(Spirv[Word + 2]))
					{
						return 0; // not a module this pass reads correctly
					}
					Defs.Add(Spirv[Word + 2], { Word, Spirv[Word + 1], Block, Opcode == 245 });
				}
			}
			Word += Count;
		}
		if (FirstFunction == INDEX_NONE || Headers.Num() == 0)
		{
			return 0;
		}

		uint32 Bound = Spirv[3];
		TArray<uint32> Globals;
		TMap<int32, TArray<uint32>> InsertBefore; // word -> instructions placed before it
		TMap<uint32, uint32> Carried;             // value -> its variable
		TMap<TPair<uint32, uint32>, uint32> Loaded; // (value, block) -> the value loaded there
		int32 Count = 0;
		for (const TPair<uint32, int32>& Header : Headers)
		{
			const FBlock& HeaderBlock = Blocks[Header.Key];
			for (int32 Word = HeaderBlock.Label + int32(Spirv[HeaderBlock.Label] >> 16); Word < HeaderBlock.AfterPhis; Word += int32(Spirv[Word] >> 16))
			{
				const int32 Words = int32(Spirv[Word] >> 16);
				for (int32 Pair = 3; Pair + 1 < Words; Pair += 2)
				{
					const uint32 Value = Spirv[Word + Pair], Pred = Spirv[Word + Pair + 1];
					const FDef* Def = Defs.Find(Value);
					const FBlock* PredBlock = Blocks.Find(Pred);
					// The back edge comes from a block laid out after the header; the value is defined in the body, neither in
					// the header nor in the back-edge block itself
					if (!Def || !PredBlock || PredBlock->Label <= HeaderBlock.Label || PredBlock->Function != HeaderBlock.Function
						|| Def->Block == Pred || Def->Block == Header.Key || Blocks[Def->Block].Label <= HeaderBlock.Label)
					{
						continue;
					}
					uint32* Variable = Carried.Find(Value);
					if (!Variable)
					{
						uint32 Pointer = 0;
						if (const uint32* Found = FunctionPointer.Find(Def->Type))
						{
							Pointer = *Found;
						}
						else
						{
							Pointer = Bound++;
							FunctionPointer.Add(Def->Type, Pointer);
							AppendInstruction(Globals, 32 /* OpTypePointer */, { Pointer, 7u, Def->Type });
						}
						const uint32 NewVariable = Bound++;
						AppendInstruction(InsertBefore.FindOrAdd(EntryInsert[HeaderBlock.Function]), 59 /* OpVariable */, { Pointer, NewVariable, 7u });
						const int32 StoreAt = Def->bPhi ? Blocks[Def->Block].AfterPhis : Def->Word + int32(Spirv[Def->Word] >> 16);
						AppendInstruction(InsertBefore.FindOrAdd(StoreAt), 62 /* OpStore */, { NewVariable, Value });
						Variable = &Carried.Add(Value, NewVariable);
					}
					uint32& Load = Loaded.FindOrAdd({ Value, Pred });
					if (Load == 0)
					{
						Load = Bound++;
						AppendInstruction(InsertBefore.FindOrAdd(PredBlock->AfterPhis), 61 /* OpLoad */, { Def->Type, Load, *Variable });
					}
					Spirv[Word + Pair] = Load;
					++Count;
				}
			}
		}
		if (Count == 0)
		{
			return 0;
		}
		TArray<uint32> Out;
		Out.Reserve(Spirv.Num() + Globals.Num() + 64 * Count);
		Out.Append(Spirv.GetData(), FirstFunction);
		Out.Append(Globals);
		for (int32 Word = FirstFunction; Word < Spirv.Num(); Word += int32(Spirv[Word] >> 16))
		{
			if (const TArray<uint32>* Before = InsertBefore.Find(Word))
			{
				Out.Append(*Before);
			}
			Out.Append(&Spirv[Word], int32(Spirv[Word] >> 16));
		}
		Spirv = MoveTemp(Out);
		Spirv[3] = Bound;
		return Count;
	}

	/** Whether operand word Operand of the function-body instruction at Word is a literal, not an id: line info, extended
	 *  instruction numbers, memory access and image operand masks, composite and shuffle indices, switch case values, merge
	 *  controls, storage classes, function controls, group operations. Operands of other opcodes count as ids, which only
	 *  makes a caller that rejects unknown uses more cautious. */
	bool IsLiteralOperand(const TArray<uint32>& Spirv, int32 Word, uint32 Operand)
	{
		const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
		switch (Opcode)
		{
		case 8: // OpLine
			return Operand >= 2;
		case 12: // OpExtInst: type, result, set, instruction
			return Operand == 4;
		case 54: // OpFunction: type, result, control, function type
			return Operand == 3;
		case 59: // OpVariable: type, result, storage class, initializer
			return Operand == 3;
		case 61: // OpLoad: type, result, pointer, memory access...
			return Operand >= 4;
		case 62: case 63: // OpStore, OpCopyMemory: pointer, object/source, memory access...
			return Operand >= 3;
		case 79: // OpVectorShuffle: type, result, vector 1, vector 2, components...
			return Operand >= 5;
		case 81: // OpCompositeExtract: type, result, composite, indexes...
			return Operand >= 4;
		case 82: // OpCompositeInsert: type, result, object, composite, indexes...
			return Operand >= 5;
		case 87: case 88: case 91: case 92: case 95: case 98: // Sample(Proj)Implicit/ExplicitLod, Fetch, Read: mask after the coordinate
			return Operand == 5;
		case 89: case 90: case 93: case 94: case 96: case 97: // the Dref samples, Gather, DrefGather: mask after the reference or component
			return Operand == 6;
		case 99: // OpImageWrite: image, coordinate, texel, mask
			return Operand == 4;
		case 246: // OpLoopMerge: merge, continue, control...
			return Operand >= 3;
		case 247: // OpSelectionMerge: merge, control
			return Operand == 2;
		case 251: // OpSwitch: selector, default, (literal, label)...
			return Operand >= 3 && (Operand - 3) % 2 == 0;
		default:
			// OpGroupNonUniform reductions and ballot bit counts: type, result, scope, operation, ...
			return ((Opcode >= 349 && Opcode <= 366) || Opcode == 342) && Operand == 4 && Count > 4;
		}
	}

	/**
	 * An atomic on one component of a structured buffer of vectors (InterlockedAdd(Buffer[0].x, ...): GPU feedback
	 * compaction's CompactFeedbackHashTableCS counts its output in the first uint2) has no WGSL form: WGSL atomics are scalar
	 * atomic<u32>/atomic<i32> types, and Tint's SPIR-V reader stops with an internal compiler error ("Switch() matched no
	 * cases", vector_element_pointer.cc). On that failure the module is compiled again with every buffer of that vector type
	 * as a buffer of its 32-bit components: Buffer[i].c becomes Buffer[i * N + c], a vector load or store becomes N scalar
	 * ones, OpArrayLength is divided by N. The bytes the shader reads and writes are the same; the WebGPU binding is the same
	 * byte range. Returns the buffers rewritten, 0 when the module has a use this pass does not handle (left unchanged).
	 */
	int32 ScalarizeAtomicVectorBuffers(TArray<uint32>& Spirv)
	{
		TSet<uint32> Int32Types;
		TMap<uint32, TPair<uint32, uint32>> Vectors;      // 32-bit integer vector -> (component type, component count)
		TMap<uint32, uint32> RuntimeArrays;               // runtime array -> its element
		TMap<uint32, int32> StrideWord;                   // runtime array -> the word of its ArrayStride literal
		TMap<uint32, uint32> StructArray;                 // single-member struct -> its runtime array member
		TSet<uint32> MemberArrays;                        // runtime arrays that end a multi-member struct
		TMap<uint32, TPair<uint32, uint32>> Pointers;     // pointer -> (storage class, pointee)
		TMap<TPair<uint32, uint32>, uint32> PointerOf;    // (storage class, pointee) -> pointer
		TMap<uint32, uint32> Variables;                   // Uniform or StorageBuffer variable -> its pointer type
		TMap<uint32, uint32> TypeOf;                      // result -> its type
		TMap<TPair<uint32, uint32>, uint32> IntConstants; // (type, value) -> constant
		TMap<uint32, int32> AccessChains;                 // access chain result -> its word
		TArray<uint32> AtomicPointers;
		int32 FirstFunction = INDEX_NONE;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}
			if (Opcode == 54 /* OpFunction */ && FirstFunction == INDEX_NONE)
			{
				FirstFunction = Word;
			}
			if (FirstFunction == INDEX_NONE)
			{
				switch (Opcode)
				{
				case 71: // OpDecorate %id ArrayStride n
					if (Count == 4 && Spirv[Word + 2] == 6)
					{
						StrideWord.Add(Spirv[Word + 1], Word + 3);
					}
					break;
				case 21: // OpTypeInt
					if (Count == 4 && Spirv[Word + 2] == 32)
					{
						Int32Types.Add(Spirv[Word + 1]);
					}
					break;
				case 23: // OpTypeVector
					if (Count == 4 && Int32Types.Contains(Spirv[Word + 2]))
					{
						Vectors.Add(Spirv[Word + 1], { Spirv[Word + 2], Spirv[Word + 3] });
					}
					break;
				case 29: // OpTypeRuntimeArray
					if (Count == 3)
					{
						RuntimeArrays.Add(Spirv[Word + 1], Spirv[Word + 2]);
					}
					break;
				case 30: // OpTypeStruct
					if (Count == 3 && RuntimeArrays.Contains(Spirv[Word + 2]))
					{
						StructArray.Add(Spirv[Word + 1], Spirv[Word + 2]);
					}
					else if (Count > 3 && RuntimeArrays.Contains(Spirv[Word + int32(Count) - 1]))
					{
						MemberArrays.Add(Spirv[Word + int32(Count) - 1]);
					}

					break;
				case 32: // OpTypePointer
					if (Count == 4)
					{
						Pointers.Add(Spirv[Word + 1], { Spirv[Word + 2], Spirv[Word + 3] });
						PointerOf.Add({ Spirv[Word + 2], Spirv[Word + 3] }, Spirv[Word + 1]);
					}
					break;
				case 43: // OpConstant
					if (Count == 4 && Int32Types.Contains(Spirv[Word + 1]))
					{
						IntConstants.Add({ Spirv[Word + 1], Spirv[Word + 3] }, Spirv[Word + 2]);
					}
					break;
				case 59: // OpVariable
					if (Count >= 4 && (Spirv[Word + 3] == 2 /* Uniform */ || Spirv[Word + 3] == 12 /* StorageBuffer */))
					{
						Variables.Add(Spirv[Word + 2], Spirv[Word + 1]);
					}
					break;
				default:
					break;
				}
			}
			else if (Opcode == 65 || Opcode == 66) // OpAccessChain, OpInBoundsAccessChain
			{
				AccessChains.Add(Spirv[Word + 2], Word);
			}
			else if (Opcode == 228 /* OpAtomicStore */ && Count >= 2)
			{
				AtomicPointers.Add(Spirv[Word + 1]);
			}
			else if (Opcode >= 227 && Opcode <= 242 && Count >= 4) // OpAtomicLoad .. OpAtomicXor: the pointer in word 3
			{
				AtomicPointers.Add(Spirv[Word + 3]);
			}
			if (FirstFunction == INDEX_NONE ? (Opcode >= 41 && Opcode <= 52) || Opcode == 59 || Opcode == 1 : !HasNoTypedResult(Opcode) && Count >= 3)
			{
				TypeOf.Add(Spirv[Word + 2], Spirv[Word + 1]);
			}
			Word += Count;
		}
		if (FirstFunction == INDEX_NONE || AtomicPointers.Num() == 0)
		{
			return 0;
		}

		// The vector element arrays of the buffers an atomic addresses one component of (a three-index access chain)
		auto ArrayOfVariable = [&](uint32 Variable) -> uint32
		{
			const uint32* Pointer = Variables.Find(Variable);
			const TPair<uint32, uint32>* Pointee = Pointer ? Pointers.Find(*Pointer) : nullptr;
			const uint32* Array = Pointee ? StructArray.Find(Pointee->Value) : nullptr;
			return Array ? *Array : 0u;
		};
		auto Scalarizable = [&](uint32 Array) -> bool
		{
			const TPair<uint32, uint32>* Vector = Vectors.Find(RuntimeArrays.FindRef(Array));
			const int32* Stride = StrideWord.Find(Array);
			return !MemberArrays.Contains(Array) && Vector && Stride && Vector->Value >= 2 && Vector->Value <= 4 && Spirv[*Stride] == 4 * Vector->Value;
		};
		TSet<uint32> Arrays;
		for (const uint32 Pointer : AtomicPointers)
		{
			const int32* Chain = AccessChains.Find(Pointer);
			if (Chain && (Spirv[*Chain] >> 16) == 7)
			{
				const uint32 Array = ArrayOfVariable(Spirv[*Chain + 3]);
				if (Array && Scalarizable(Array))
				{
					Arrays.Add(Array);
				}
			}
		}
		if (Arrays.Num() == 0)
		{
			return 0;
		}
		TMap<uint32, uint32> Affected; // variable -> its storage class
		for (const TPair<uint32, uint32>& Variable : Variables)
		{
			if (Arrays.Contains(ArrayOfVariable(Variable.Key)))
			{
				Affected.Add(Variable.Key, Pointers[Variable.Value].Key);
			}
		}

		// Every use of an affected variable must be an access chain to an element or a component, or OpArrayLength; every use
		// of an element pointer must be a whole-vector load or store
		TSet<uint32> ElementPointers;
		for (int32 Word = FirstFunction; Word < Spirv.Num(); Word += int32(Spirv[Word] >> 16))
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if ((Opcode == 65 || Opcode == 66) && Affected.Contains(Spirv[Word + 3]))
			{
				if (Count == 6)
				{
					ElementPointers.Add(Spirv[Word + 2]);
				}
				else if (Count != 7)
				{
					return 0;
				}
			}
		}
		for (int32 Word = FirstFunction; Word < Spirv.Num(); Word += int32(Spirv[Word] >> 16))
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			for (uint32 Operand = 1; Operand < Count; ++Operand)
			{
				if (IsLiteralOperand(Spirv, Word, Operand))
				{
					continue;
				}
				const uint32 Id = Spirv[Word + Operand];
				const bool bVariable = Affected.Contains(Id), bElement = ElementPointers.Contains(Id);
				if (!bVariable && !bElement)
				{
					continue;
				}
				const bool bChainBase = (Opcode == 65 || Opcode == 66) && Operand == 3;
				const bool bDefinition = (Opcode == 65 || Opcode == 66) && Operand == 2;
				const bool bAllowed = bVariable ? (bChainBase || (Opcode == 68 /* OpArrayLength */ && Operand == 3))
					: (bDefinition || (Opcode == 61 /* OpLoad */ && Operand == 3) || (Opcode == 62 /* OpStore */ && Operand == 1));
				if (!bAllowed)
				{
					return 0;
				}
			}
		}

		uint32 Bound = Spirv[3];
		TArray<uint32> Globals;
		auto Constant = [&](uint32 Type, uint32 Value) -> uint32
		{
			uint32& Id = IntConstants.FindOrAdd({ Type, Value });
			if (Id == 0)
			{
				Id = Bound++;
				AppendInstruction(Globals, 43 /* OpConstant */, { Type, Id, Value });
			}
			return Id;
		};
		auto Pointer = [&](uint32 StorageClass, uint32 Type) -> uint32
		{
			uint32& Id = PointerOf.FindOrAdd({ StorageClass, Type });
			if (Id == 0)
			{
				Id = Bound++;
				AppendInstruction(Globals, 32 /* OpTypePointer */, { Id, StorageClass, Type });
			}
			return Id;
		};
		// An integer constant's (type, value), or null for an id that is not one
		auto ConstantOf = [&](uint32 Id) -> const TPair<uint32, uint32>*
		{
			for (const TPair<TPair<uint32, uint32>, uint32>& Pair : IntConstants)
			{
				if (Pair.Value == Id)
				{
					return &Pair.Key;
				}
			}
			return nullptr;
		};
		struct FElement { uint32 Variable, First, Index, Vector; };
		TMap<uint32, FElement> Elements;
		TArray<uint32> Body;
		Body.Reserve(Spirv.Num() - FirstFunction + 256);
		// Index * N (+ Component): the element's first component, in the type of the element index
		auto ComponentIndex = [&](uint32 Index, uint32 Components, uint32 Component) -> uint32
		{
			const uint32 IndexType = TypeOf.FindRef(Index);
			const uint32 Scaled = Bound++;
			AppendInstruction(Body, 132 /* OpIMul */, { IndexType, Scaled, Index, Constant(IndexType, Components) });
			if (Component == 0)
			{
				return Scaled;
			}
			// OpIAdd takes operands of its result type: a component of another integer type is converted first (a constant is
			// made again in the index type, anything else is bitcast; both are 32-bit)
			uint32 Addend = Component;
			if (const TPair<uint32, uint32>* Known = ConstantOf(Component))
			{
				if (Known->Value == 0)
				{
					return Scaled;
				}
				const uint32 Value = Known->Value;
				Addend = Known->Key == IndexType ? Component : Constant(IndexType, Value);
			}
			else if (TypeOf.FindRef(Component) != IndexType)
			{
				Addend = Bound++;
				AppendInstruction(Body, 124 /* OpBitcast */, { IndexType, Addend, Component });
			}
			const uint32 Sum = Bound++;
			AppendInstruction(Body, 128 /* OpIAdd */, { IndexType, Sum, Scaled, Addend });
			return Sum;
		};
		for (int32 Word = FirstFunction; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			const uint32* StorageClass = (Opcode == 65 || Opcode == 66 || Opcode == 68) ? Affected.Find(Spirv[Word + 3]) : nullptr;
			if (StorageClass && Opcode != 68 && Count == 7)
			{
				// Buffer[i].c: Buffer[i * N + c]
				const uint32 Array = ArrayOfVariable(Spirv[Word + 3]);
				const uint32 N = Vectors[RuntimeArrays[Array]].Value;
				if (TypeOf.FindRef(Spirv[Word + 5]) == 0)
				{
					return 0;
				}
				const uint32 Index = ComponentIndex(Spirv[Word + 5], N, Spirv[Word + 6]);
				AppendInstruction(Body, Opcode, { Spirv[Word + 1], Spirv[Word + 2], Spirv[Word + 3], Spirv[Word + 4], Index });
			}
			else if (StorageClass && Opcode != 68)
			{
				// Buffer[i] (a whole vector): its loads and stores below
				if (TypeOf.FindRef(Spirv[Word + 5]) == 0)
				{
					return 0;
				}
				Elements.Add(Spirv[Word + 2], { Spirv[Word + 3], Spirv[Word + 4], Spirv[Word + 5], RuntimeArrays[ArrayOfVariable(Spirv[Word + 3])] });
			}
			else if (StorageClass)
			{
				// OpArrayLength counts components now
				const uint32 N = Vectors[RuntimeArrays[ArrayOfVariable(Spirv[Word + 3])]].Value;
				const uint32 Components = Bound++;
				AppendInstruction(Body, 68, { Spirv[Word + 1], Components, Spirv[Word + 3], Spirv[Word + 4] });
				AppendInstruction(Body, 134 /* OpUDiv */, { Spirv[Word + 1], Spirv[Word + 2], Components, Constant(Spirv[Word + 1], N) });
			}
			else if ((Opcode == 61 && Elements.Contains(Spirv[Word + 3])) || (Opcode == 62 && Elements.Contains(Spirv[Word + 1])))
			{
				const FElement& Element = Elements[Spirv[Word + (Opcode == 61 ? 3 : 1)]];
				const TPair<uint32, uint32> Vector = Vectors[Element.Vector];
				const uint32 ScalarPointer = Pointer(Affected[Element.Variable], Vector.Key);
				const uint32 First = ComponentIndex(Element.Index, Vector.Value, 0);
				const uint32 IndexType = TypeOf.FindRef(Element.Index);
				TArray<uint32> Components;
				for (uint32 Component = 0; Component < Vector.Value; ++Component)
				{
					uint32 At = First;
					if (Component > 0)
					{
						At = Bound++;
						AppendInstruction(Body, 128 /* OpIAdd */, { IndexType, At, First, Constant(IndexType, Component) });
					}
					const uint32 ComponentPointer = Bound++;
					AppendInstruction(Body, 65 /* OpAccessChain */, { ScalarPointer, ComponentPointer, Element.Variable, Element.First, At });
					if (Opcode == 61)
					{
						const uint32 Value = Bound++;
						AppendInstruction(Body, 61, { Vector.Key, Value, ComponentPointer });
						Components.Add(Value);
					}
					else
					{
						const uint32 Value = Bound++;
						AppendInstruction(Body, 81 /* OpCompositeExtract */, { Vector.Key, Value, Spirv[Word + 2], Component });
						AppendInstruction(Body, 62, { ComponentPointer, Value });
					}
				}
				if (Opcode == 61)
				{
					Body.Add(((3u + uint32(Components.Num())) << 16) | 80u /* OpCompositeConstruct */);
					Body.Append({ Spirv[Word + 1], Spirv[Word + 2] });
					Body.Append(Components);
				}
			}
			else
			{
				Body.Append(&Spirv[Word], Count);
			}
			Word += Count;
		}
		// The arrays: elements of the component type, four bytes apart
		for (const uint32 Array : Arrays)
		{
			for (int32 Word = 5; Word < FirstFunction; Word += int32(Spirv[Word] >> 16))
			{
				if ((Spirv[Word] & 0xFFFF) == 29 && Spirv[Word + 1] == Array)
				{
					Spirv[Word + 2] = Vectors[Spirv[Word + 2]].Key;
				}
			}
			Spirv[StrideWord[Array]] = 4;
		}
		Spirv.SetNum(FirstFunction);
		Spirv.Append(Globals);
		Spirv.Append(Body);
		Spirv[3] = Bound;
		return Arrays.Num();
	}

	/**
	 * Interpolation decorations as Tint and Vulkan's validation rules want them, in fragment shaders:
	 * - DXC keeps HLSL interpolation modifiers on system values (a noperspective SV_Position, for example) as NoPerspective,
	 *   Centroid or Sample on the built-in input. WGSL allows interpolation attributes only on inputs with a location, and Tint
	 *   stops with an internal compiler error. A built-in's value does not depend on them (the fragment position is always in
	 *   window coordinates), so they are dropped from built-ins.
	 * - An integer fragment input must be Flat (VUID-StandaloneSpirv-Flat-04744), built-ins such as SV_SampleIndex included;
	 *   Tint validates the module and rejects one without it. The missing Flat is added (integers are not interpolated).
	 * Returns the number of decorations dropped or added.
	 */
	int32 NormalizeFragmentInterpolation(TArray<uint32>& Spirv)
	{
		constexpr uint32 OpEntryPoint = 15, OpTypeInt = 21, OpTypeVector = 23, OpTypePointer = 32, OpVariable = 59, OpDecorate = 71;
		constexpr uint32 ExecutionModelFragment = 4, StorageClassInput = 1;
		constexpr uint32 DecorationBuiltIn = 11, NoPerspective = 13, Flat = 14, Centroid = 16, Sample = 17;
		TSet<uint32> FragmentInterface, BuiltIns, Flats, IntegerTypes;
		TMap<uint32, uint32> PointeeOf;
		TArray<TPair<uint32, uint32>> Inputs;   // pointer type, variable
		int32 FirstDecorate = INDEX_NONE;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}
			if (Opcode == OpEntryPoint && Count >= 4 && Spirv[Word + 1] == ExecutionModelFragment)
			{
				// The name is a nul-terminated literal string from word 3; the interface ids follow it
				int32 At = Word + 3;
				while (At < Word + int32(Count))
				{
					const uint32 Chars = Spirv[At++];
					if ((Chars & 0xFFu) == 0 || (Chars & 0xFF00u) == 0 || (Chars & 0xFF0000u) == 0 || (Chars & 0xFF000000u) == 0)
					{
						break;
					}
				}
				for (; At < Word + int32(Count); ++At)
				{
					FragmentInterface.Add(Spirv[At]);
				}
			}
			else if (Opcode == OpDecorate && Count >= 3)
			{
				FirstDecorate = FirstDecorate == INDEX_NONE ? Word : FirstDecorate;
				if (Spirv[Word + 2] == DecorationBuiltIn)
				{
					BuiltIns.Add(Spirv[Word + 1]);
				}
				else if (Spirv[Word + 2] == Flat)
				{
					Flats.Add(Spirv[Word + 1]);
				}
			}
			else if (Opcode == OpTypeInt && Count >= 2)
			{
				IntegerTypes.Add(Spirv[Word + 1]);
			}
			else if (Opcode == OpTypeVector && Count >= 3 && IntegerTypes.Contains(Spirv[Word + 2]))
			{
				IntegerTypes.Add(Spirv[Word + 1]);
			}
			else if (Opcode == OpTypePointer && Count >= 4)
			{
				PointeeOf.Add(Spirv[Word + 1], Spirv[Word + 3]);
			}
			else if (Opcode == OpVariable && Count >= 4 && Spirv[Word + 3] == StorageClassInput)
			{
				Inputs.Emplace(Spirv[Word + 1], Spirv[Word + 2]);
			}
			Word += Count;
		}
		if (FirstDecorate == INDEX_NONE || FragmentInterface.IsEmpty())
		{
			return 0;
		}
		TArray<uint32> NeedFlat;
		for (const TPair<uint32, uint32>& Input : Inputs)
		{
			const uint32* Pointee = PointeeOf.Find(Input.Key);
			if (Pointee && IntegerTypes.Contains(*Pointee) && FragmentInterface.Contains(Input.Value) && !Flats.Contains(Input.Value))
			{
				NeedFlat.Add(Input.Value);
			}
		}
		int32 Changed = 0;
		for (int32 Word = FirstDecorate; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Opcode == OpDecorate && Count == 3 && BuiltIns.Contains(Spirv[Word + 1]))
			{
				const uint32 Decoration = Spirv[Word + 2];
				if (Decoration == NoPerspective || Decoration == Centroid || Decoration == Sample)
				{
					Spirv.RemoveAt(Word, Count);
					++Changed;
					continue;
				}
			}
			Word += Count;
		}
		TArray<uint32> Added;
		for (uint32 Id : NeedFlat)
		{
			Added.Append({ (3u << 16) | OpDecorate, Id, Flat });
		}
		Spirv.Insert(Added, FirstDecorate);
		return Changed + NeedFlat.Num();
	}

	/**
	 * A store through a dynamic index into one element of a function variable's vector or small array, in a block that leaves a
	 * loop (a break to an enclosing loop's merge, or a return inside a loop), becomes a store with constant element addresses
	 * only: the whole vector (each lane selects its old value or the stored one), or every element of the array (each selects
	 * its old value or the stored one). Dawn's D3D12 backend compiles the WGSL with DXC -O3, which unrolls such a loop: each
	 * unrolled iteration's exit then carries its own element pointer to one shared store, and DXC merges the stores behind a
	 * pointer phi into the local array (%p = phi i32* [ %e0, ... ], ...; store i32 %v, i32* %p; the replace-and-break loop of
	 * AddToObjectGridCell in GlobalDistanceFieldObjectGrid.ush). AMD's DX12 driver compiler crashes on that DXIL (amdxc64.dll;
	 * the GPU process is lost seconds after load, UE-411441). The index is clamped to the last element as Tint's robustness
	 * clamps the original store (min(u32(index), N - 1)), so each lane and element ends with the value the original store gave
	 * it, in range or not. Vectors, and arrays of 2 to MaxArrayElements scalars or vectors. Returns the stores rewritten.
	 */
	int32 SelectDynamicLocalStores(TArray<uint32>& Spirv)
	{
		constexpr uint32 MaxArrayElements = 8;
		constexpr uint32 StorageFunction = 7;
		struct FComposite { uint32 Element; uint32 Count; bool bVector; };
		struct FStore { int32 Word; int32 Chain; uint32 Container; };
		TMap<uint32, uint32> IntSigned;                  // 32-bit OpTypeInt -> signedness
		TSet<uint32> Scalars;                            // OpTypeBool, OpTypeInt, OpTypeFloat
		TMap<uint32, FComposite> Composites;             // OpTypeVector, OpTypeArray of a constant length
		TMap<uint32, TArray<uint32>> Structs;            // OpTypeStruct -> member types
		TMap<uint32, TPair<uint32, uint32>> Pointers;    // OpTypePointer -> storage class, pointee
		TMap<TPair<uint32, uint32>, uint32> PointerOf;   // storage class, pointee -> OpTypePointer
		TMap<uint32, uint32> Constants;                  // 32-bit integer OpConstant -> value
		TMap<TPair<uint32, uint32>, uint32> ConstantOf;  // type, value -> OpConstant
		TMap<TPair<uint32, uint32>, uint32> VectorOf;    // component, count -> OpTypeVector
		uint32 Bool = 0, Uint = 0;
		TMap<uint32, uint32> ResultType;                 // function-body result -> its type
		TMap<uint32, int32> Chains;                      // OpAccessChain / OpInBoundsAccessChain result -> its word
		TArray<FStore> Stores;
		TArray<FStore> BlockStores;                      // the current block's candidates, kept if the block leaves a loop
		TArray<uint32> OpenLoops;                        // merge labels of the loops the current block is laid out in
		int32 FirstFunction = INDEX_NONE;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}
			if (Opcode == 54 /* OpFunction */)
			{
				FirstFunction = FirstFunction == INDEX_NONE ? Word : FirstFunction;
				OpenLoops.Reset();
			}
			else if (FirstFunction == INDEX_NONE)
			{
				switch (Opcode)
				{
				case 20: // OpTypeBool
					Bool = Spirv[Word + 1];
					Scalars.Add(Spirv[Word + 1]);
					break;
				case 21: // OpTypeInt: result, width, signedness
					Scalars.Add(Spirv[Word + 1]);
					if (Spirv[Word + 2] == 32)
					{
						IntSigned.Add(Spirv[Word + 1], Spirv[Word + 3]);
						Uint = Spirv[Word + 3] == 0 ? Spirv[Word + 1] : Uint;
					}
					break;
				case 22: // OpTypeFloat
					Scalars.Add(Spirv[Word + 1]);
					break;
				case 23: // OpTypeVector: result, component, count
					Composites.Add(Spirv[Word + 1], { Spirv[Word + 2], Spirv[Word + 3], true });
					VectorOf.Add({ Spirv[Word + 2], Spirv[Word + 3] }, Spirv[Word + 1]);
					break;
				case 28: // OpTypeArray: result, element, length
					if (const uint32* Length = Constants.Find(Spirv[Word + 3]))
					{
						Composites.Add(Spirv[Word + 1], { Spirv[Word + 2], *Length, false });
					}
					break;
				case 30: // OpTypeStruct: result, members
					Structs.Add(Spirv[Word + 1], TArray<uint32>(&Spirv[Word + 2], int32(Count) - 2));
					break;
				case 32: // OpTypePointer: result, storage class, pointee
					if (Count == 4)
					{
						Pointers.Add(Spirv[Word + 1], { Spirv[Word + 2], Spirv[Word + 3] });
						PointerOf.Add({ Spirv[Word + 2], Spirv[Word + 3] }, Spirv[Word + 1]);
					}
					break;
				case 43: // OpConstant: type, result, value
					if (Count == 4 && IntSigned.Contains(Spirv[Word + 1]))
					{
						Constants.Add(Spirv[Word + 2], Spirv[Word + 3]);
						ConstantOf.Add({ Spirv[Word + 1], Spirv[Word + 3] }, Spirv[Word + 2]);
					}
					break;
				default:
					break;
				}
			}
			else if (Opcode == 248 /* OpLabel */ && Count == 2)
			{
				// A loop's blocks are laid out after its header and before its merge block (SPIR-V's structured order)
				OpenLoops.Remove(Spirv[Word + 1]);
				BlockStores.Reset();
			}
			else if (Opcode == 249 /* OpBranch */ || Opcode == 253 /* OpReturn */ || Opcode == 254 /* OpReturnValue */)
			{
				// The block leaves a loop: a branch to an enclosing loop's merge (a break), or a return inside a loop
				if (Opcode != 249 || (Count == 2 && OpenLoops.Contains(Spirv[Word + 1])))
				{
					Stores.Append(BlockStores);
				}
				BlockStores.Reset();
			}
			else if (Opcode == 246 /* OpLoopMerge */ && Count >= 3)
			{
				OpenLoops.Add(Spirv[Word + 1]);
			}
			else if (Opcode == 62 /* OpStore */ && Count >= 3)
			{
				const int32* Chain = Chains.Find(Spirv[Word + 1]);
				if (!Chain || OpenLoops.Num() == 0)
				{
					Word += Count;
					continue;
				}
				const int32 ChainWord = *Chain;
				const uint32* BaseType = ResultType.Find(Spirv[ChainWord + 3]);
				const TPair<uint32, uint32>* Base = BaseType ? Pointers.Find(*BaseType) : nullptr;
				const int32 Indices = int32(Spirv[ChainWord] >> 16) - 4;
				if (!Base || Base->Key != StorageFunction || Indices < 1)
				{
					Word += Count;
					continue;
				}
				// The composite the last index selects in, through the chain's other indices (struct members by constant)
				uint32 Container = Base->Value;
				for (int32 Index = 0; Index + 1 < Indices && Container != 0; ++Index)
				{
					if (const FComposite* Outer = Composites.Find(Container))
					{
						Container = Outer->Element;
					}
					else if (const TArray<uint32>* Members = Structs.Find(Container))
					{
						const uint32* Member = Constants.Find(Spirv[ChainWord + 4 + Index]);
						Container = Member && *Member < uint32(Members->Num()) ? (*Members)[*Member] : 0;
					}
					else
					{
						Container = 0;
					}
				}
				const uint32 Last = Spirv[ChainWord + 4 + Indices - 1];
				const uint32* LastType = ResultType.Find(Last);
				const FComposite* Composite = Composites.Find(Container);
				const FComposite* ElementVector = Composite ? Composites.Find(Composite->Element) : nullptr;
				const bool bElement = Composite && (Composite->bVector || (Composite->Count >= 2 && Composite->Count <= MaxArrayElements
					&& (Scalars.Contains(Composite->Element) || (ElementVector && ElementVector->bVector))));
				// A dynamic 32-bit integer index (a constant one already addresses its element)
				if (bElement && LastType && IntSigned.Contains(*LastType) && !Constants.Contains(Last))
				{
					BlockStores.Add({ Word, ChainWord, Container });
				}
			}
			else if (!HasNoTypedResult(Opcode) && Count >= 3)
			{
				ResultType.Add(Spirv[Word + 2], Spirv[Word + 1]);
				if ((Opcode == 65 /* OpAccessChain */ || Opcode == 66 /* OpInBoundsAccessChain */) && Count >= 5)
				{
					Chains.Add(Spirv[Word + 2], Word);
				}
			}
			Word += Count;
		}
		if (FirstFunction == INDEX_NONE || Stores.Num() == 0)
		{
			return 0;
		}

		// Types and constants the rewrite needs, declared before the first function when the module has none
		uint32 Bound = Spirv[3];
		TArray<uint32> Globals;
		auto GetUint = [&]() -> uint32
		{
			if (Uint == 0)
			{
				Uint = Bound++;
				AppendInstruction(Globals, 21 /* OpTypeInt */, { Uint, 32u, 0u });
			}
			return Uint;
		};
		auto GetBool = [&]() -> uint32
		{
			if (Bool == 0)
			{
				Bool = Bound++;
				AppendInstruction(Globals, 20 /* OpTypeBool */, { Bool });
			}
			return Bool;
		};
		auto GetVector = [&](uint32 Component, uint32 Lanes) -> uint32
		{
			uint32& Vector = VectorOf.FindOrAdd({ Component, Lanes });
			if (Vector == 0)
			{
				Vector = Bound++;
				AppendInstruction(Globals, 23 /* OpTypeVector */, { Vector, Component, Lanes });
			}
			return Vector;
		};
		auto GetConstant = [&](uint32 Value) -> uint32
		{
			const uint32 Type = GetUint();
			uint32& Constant = ConstantOf.FindOrAdd({ Type, Value });
			if (Constant == 0)
			{
				Constant = Bound++;
				AppendInstruction(Globals, 43 /* OpConstant */, { Type, Constant, Value });
			}
			return Constant;
		};
		auto GetPointer = [&](uint32 Pointee) -> uint32
		{
			uint32& Pointer = PointerOf.FindOrAdd({ StorageFunction, Pointee });
			if (Pointer == 0)
			{
				Pointer = Bound++;
				AppendInstruction(Globals, 32 /* OpTypePointer */, { Pointer, StorageFunction, Pointee });
			}
			return Pointer;
		};
		TMap<uint32, uint32> Iotas; // lanes -> OpConstantComposite (0, 1, ...) of a uint vector

		TMap<int32, TArray<uint32>> Replace; // store word -> its replacement
		for (const FStore& Store : Stores)
		{
			const int32 ChainWord = Store.Chain;
			const int32 Indices = int32(Spirv[ChainWord] >> 16) - 4;
			const uint32 Base = Spirv[ChainWord + 3], Last = Spirv[ChainWord + 4 + Indices - 1], Value = Spirv[Store.Word + 2];
			const FComposite& Composite = Composites[Store.Container];
			TArray<uint32>& Out = Replace.Add(Store.Word);
			// The index as Tint's robustness clamps it: min(u32(index), N - 1)
			const uint32 Max = GetConstant(Composite.Count - 1);
			uint32 Index = Last;
			if (IntSigned[ResultType[Last]] != 0)
			{
				Index = Bound++;
				AppendInstruction(Out, 124 /* OpBitcast */, { GetUint(), Index, Last });
			}
			const uint32 InRange = Bound++, Clamped = Bound++;
			AppendInstruction(Out, 176 /* OpULessThan */, { GetBool(), InRange, Index, Max });
			AppendInstruction(Out, 169 /* OpSelect */, { GetUint(), Clamped, InRange, Index, Max });
			// The chain's indices before the last one, which name the vector or array
			TArray<uint32> Prefix(&Spirv[ChainWord + 4], Indices - 1);
			if (Composite.bVector)
			{
				uint32 Vector = Base;
				if (Indices > 1)
				{
					Vector = Bound++;
					Out.Add((uint32(4 + Prefix.Num()) << 16) | 65 /* OpAccessChain */);
					Out.Append({ GetPointer(Store.Container), Vector, Base });
					Out.Append(Prefix);
				}
				const uint32 Lanes = Composite.Count, UintVector = GetVector(GetUint(), Lanes), BoolVector = GetVector(GetBool(), Lanes);
				uint32& Iota = Iotas.FindOrAdd(Lanes);
				if (Iota == 0)
				{
					TArray<uint32> Lane;
					for (uint32 Element = 0; Element < Lanes; ++Element)
					{
						Lane.Add(GetConstant(Element));
					}
					Iota = Bound++;
					Globals.Add((uint32(3 + Lanes) << 16) | 44 /* OpConstantComposite */);
					Globals.Append({ UintVector, Iota });
					Globals.Append(Lane);
				}
				const uint32 Old = Bound++, Splat = Bound++, Lane = Bound++, Values = Bound++, New = Bound++;
				AppendInstruction(Out, 61 /* OpLoad */, { Store.Container, Old, Vector });
				Out.Add((uint32(3 + Lanes) << 16) | 80 /* OpCompositeConstruct */);
				Out.Append({ UintVector, Splat });
				for (uint32 Element = 0; Element < Lanes; ++Element) { Out.Add(Clamped); }
				AppendInstruction(Out, 170 /* OpIEqual */, { BoolVector, Lane, Splat, Iota });
				Out.Add((uint32(3 + Lanes) << 16) | 80 /* OpCompositeConstruct */);
				Out.Append({ Store.Container, Values });
				for (uint32 Element = 0; Element < Lanes; ++Element) { Out.Add(Value); }
				AppendInstruction(Out, 169 /* OpSelect */, { Store.Container, New, Lane, Values, Old });
				AppendInstruction(Out, 62 /* OpStore */, { Vector, New });
			}
			else
			{
				// Before SPIR-V 1.4 a vector select takes a vector condition: an element vector selects with the test splatted
				const FComposite* ElementVector = Composites.Find(Composite.Element);
				const uint32 ElementPointer = Spirv[ChainWord + 1];
				for (uint32 Element = 0; Element < Composite.Count; ++Element)
				{
					const uint32 Constant = GetConstant(Element);
					const uint32 Pointer = Bound++, Old = Bound++, Hit = Bound++, New = Bound++;
					Out.Add((uint32(5 + Prefix.Num()) << 16) | 65 /* OpAccessChain */);
					Out.Append({ ElementPointer, Pointer, Base });
					Out.Append(Prefix);
					Out.Add(Constant);
					AppendInstruction(Out, 61 /* OpLoad */, { Composite.Element, Old, Pointer });
					AppendInstruction(Out, 170 /* OpIEqual */, { GetBool(), Hit, Clamped, Constant });
					uint32 Condition = Hit;
					if (ElementVector)
					{
						Condition = Bound++;
						Out.Add((uint32(3 + ElementVector->Count) << 16) | 80 /* OpCompositeConstruct */);
						Out.Append({ GetVector(GetBool(), ElementVector->Count), Condition });
						for (uint32 Lane = 0; Lane < ElementVector->Count; ++Lane) { Out.Add(Hit); }
					}
					AppendInstruction(Out, 169 /* OpSelect */, { Composite.Element, New, Condition, Value, Old });
					AppendInstruction(Out, 62 /* OpStore */, { Pointer, New });
				}
			}
		}

		TArray<uint32> Result;
		Result.Reserve(Spirv.Num() + Globals.Num() + 64 * Stores.Num());
		Result.Append(Spirv.GetData(), FirstFunction);
		Result.Append(Globals);
		for (int32 Word = FirstFunction; Word < Spirv.Num(); Word += int32(Spirv[Word] >> 16))
		{
			if (const TArray<uint32>* Instead = Replace.Find(Word))
			{
				Result.Append(*Instead);
				continue;
			}
			Result.Append(&Spirv[Word], int32(Spirv[Word] >> 16));
		}
		Spirv = MoveTemp(Result);
		Spirv[3] = Bound;
		return Stores.Num();
	}

	/** Whether the module takes a pointer to a texel (OpTypePointer of storage class Image: an Interlocked* call on a RWTexture).
	 *  WGSL has no texture atomics, and Tint's SPIR-V reader stops at the type ("unhandled SPIR-V storage class: Image"). */
	bool UsesTextureAtomics(const TArray<uint32>& Spirv)
	{
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num() || Opcode == 54 /* OpFunction */)
			{
				return false;
			}
			if (Opcode == 32 /* OpTypePointer */ && Count == 4 && Spirv[Word + 2] == 11 /* Image */)
			{
				return true;
			}
			Word += Count;
		}
		return false;
	}

	/**
	 * DXC writes DeviceMemoryBarrierWithGroupSync and AllMemoryBarrierWithGroupSync as OpControlBarrier with a
	 * Device memory scope; Tint rejects that ("control barrier requires workgroup memory scope", Niagara's fused ribbon
	 * generation). WGSL's barriers all have workgroup scope, so the memory scope becomes the execution scope (Workgroup) and the
	 * semantics stay: Tint then emits workgroupBarrier, storageBarrier and textureBarrier per semantics bit. Cross-workgroup
	 * visibility at the barrier, which WGSL cannot express, is the difference. Returns the number of barriers narrowed.
	 */
	int32 NarrowBarrierMemoryScope(TArray<uint32>& Spirv)
	{
		constexpr uint32 ScopeDevice = 1, ScopeWorkgroup = 2;
		TMap<uint32, uint32> Constants;
		int32 NumNarrowed = 0;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return NumNarrowed;
			}
			if (Opcode == 43 /* OpConstant */ && Count == 4)
			{
				Constants.Add(Spirv[Word + 2], Spirv[Word + 3]);
			}
			else if (Opcode == 224 /* OpControlBarrier: execution, memory, semantics */ && Count == 4)
			{
				const uint32* Execution = Constants.Find(Spirv[Word + 1]);
				const uint32* Memory = Constants.Find(Spirv[Word + 2]);
				if (Execution && Memory && *Execution == ScopeWorkgroup && *Memory == ScopeDevice)
				{
					Spirv[Word + 2] = Spirv[Word + 1];
					++NumNarrowed;
				}
			}
			Word += Count;
		}
		return NumNarrowed;
	}

	/**
	 * Rewrites each OpMemoryBarrier (WGSL has no memory-only barrier) in a compute module as a Workgroup OpControlBarrier.
	 * The rewritten barriers, and only they, take their scopes from a new constant, OutPromotedScope (0 when none).
	 * Limits: one in non-uniform control flow is rejected by Tint; a Device memory scope is written at Workgroup scope.
	 * Returns the barriers rewritten; OutDeviceScope has one bit per rewritten barrier in module order, set for Device scope.
	 */
	int32 PromoteMemoryBarriers(TArray<uint32>& Spirv, TBitArray<>& OutDeviceScope, uint32& OutPromotedScope, int32* OutGroupSyncBarriers)
	{
		constexpr uint32 OpEntryPoint = 15, OpTypeInt = 21, OpConstant = 43, OpControlBarrier = 224, OpMemoryBarrier = 225;
		constexpr uint32 ScopeDevice = 1, ScopeWorkgroup = 2, ExecutionModelGLCompute = 5;
		OutDeviceScope.Reset();
		OutPromotedScope = 0;
		int32 NumGroupSync = 0;
		ON_SCOPE_EXIT
		{
			if (OutGroupSyncBarriers)
			{
				*OutGroupSyncBarriers = NumGroupSync;
			}
		};
		if (Spirv.Num() < 5)
		{
			return 0;
		}
		TMap<uint32, uint32> Constants;
		uint32 UintType = 0;
		int32 UintTypeWord = -1, NumBarriers = 0;
		bool bCompute = false;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}
			if (Opcode == OpEntryPoint && Count >= 2)
			{
				if (Spirv[Word + 1] != ExecutionModelGLCompute)
				{
					return 0;
				}
				bCompute = true;
			}
			else if (Opcode == OpTypeInt && Count == 4 && Spirv[Word + 2] == 32 && Spirv[Word + 3] == 0 && UintTypeWord < 0)
			{
				UintType = Spirv[Word + 1];
				UintTypeWord = Word;
			}
			else if (Opcode == OpConstant && Count == 4)
			{
				Constants.Add(Spirv[Word + 2], Spirv[Word + 3]);
			}
			else if (Opcode == OpMemoryBarrier && Count == 3)
			{
				++NumBarriers;
			}
			else if (Opcode == OpControlBarrier && Count == 4)
			{
				++NumGroupSync;
			}
			Word += Count;
		}
		if (NumBarriers == 0 || UintTypeWord < 0 || !bCompute)
		{
			return 0;
		}

		const uint32 PromotedScope = Spirv[3];   // the module's id bound: a new id
		TArray<uint32> Out;
		Out.Reserve(Spirv.Num() + NumBarriers + 4);
		Out.Append(Spirv.GetData(), 5);
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Opcode == OpMemoryBarrier && Count == 3)
			{
				const uint32* Memory = Constants.Find(Spirv[Word + 1]);
				OutDeviceScope.Add(Memory && *Memory == ScopeDevice);

				Out.Append({ (4u << 16) | OpControlBarrier, PromotedScope, PromotedScope, Spirv[Word + 2] });
			}
			else
			{
				Out.Append(Spirv.GetData() + Word, int32(Count));
				if (Word == UintTypeWord)
				{
					// A constant follows its type in the types and constants section
					Out.Append({ (4u << 16) | OpConstant, UintType, PromotedScope, ScopeWorkgroup });
				}
			}
			Word += Count;
		}

		Out[3] = PromotedScope + 1;
		Spirv = MoveTemp(Out);
		OutPromotedScope = PromotedScope;
		return NumBarriers;
	}

	/**
	 * Removes the OpControlBarriers whose execution scope is PromotedScope and whose index among them, in module order, is
	 * set in DroppedPromoted. Every other instruction is kept. Returns the barriers removed.
	 */
	int32 DropPromotedBarriers(TArray<uint32>& Spirv, uint32 PromotedScope, const TBitArray<>& DroppedPromoted)
	{
		constexpr uint32 OpControlBarrier = 224;
		if (Spirv.Num() < 5 || PromotedScope == 0)
		{
			return 0;
		}

		TArray<uint32> Out;
		Out.Reserve(Spirv.Num());
		Out.Append(Spirv.GetData(), 5);
		int32 PromotedIndex = 0;
		int32 NumDropped = 0;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}

			const bool bIsPromoted = Opcode == OpControlBarrier && Count == 4 && Spirv[Word + 1] == PromotedScope;
			const bool bIsDropped = bIsPromoted && DroppedPromoted.IsValidIndex(PromotedIndex) && DroppedPromoted[PromotedIndex];
			PromotedIndex += bIsPromoted ? 1 : 0;
			if (bIsDropped)
			{
				++NumDropped;
			}
			else
			{
				Out.Append(Spirv.GetData() + Word, int32(Count));
			}

			Word += Count;
		}

		Spirv = MoveTemp(Out);
		return NumDropped;
	}

	/**
	 * Tint evaluates constant expressions while it converts SPIR-V and rejects what WGSL forbids at compile time
	 * (`1.0 / 0.0` not representable, smoothstep with equal constant edges, normalize of a zero vector), where HLSL gives
	 * inf or NaN at run time: material graphs produce these (base pass, depth, velocity and Slate material shaders). On
	 * that failure the module is compiled again with every constant operand of float arithmetic and of GLSL.std.450 calls
	 * read from a private variable initialised to the constant, which Tint cannot fold. Returns the operands hidden.
	 */
	int32 HideConstantOperands(TArray<uint32>& Spirv)
	{
		if (Spirv.Num() < 5)
		{
			return 0;
		}
		// Operand words (from the opcode word) that may be constants: FNegate, FAdd, FSub, FMul, FDiv, FRem, FMod,
		// VectorTimesScalar, Dot; OpExtInst of GLSL.std.450 from word 5
		auto ArithmeticOperands = [](uint32 Opcode, uint32& OutFirst, uint32& OutLast) -> bool
		{
			switch (Opcode)
			{
			case 127: OutFirst = 3; OutLast = 3; return true;
			case 129: case 131: case 133: case 136: case 140: case 141: case 142: case 148: OutFirst = 3; OutLast = 4; return true;
			default: return false;
			}
		};
		TSet<uint32> FloatTypes;
		TMap<uint32, uint32> ConstantType; // constant id -> its float scalar or vector type
		TMap<uint32, uint32> PrivatePointer; // type -> OpTypePointer Private
		uint32 Glsl = 0;
		int32 FirstFunction = INDEX_NONE;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return 0;
			}
			if (Opcode == 11 /* OpExtInstImport */ && Count >= 3 && FCStringAnsi::Strncmp(reinterpret_cast<const ANSICHAR*>(&Spirv[Word + 2]), "GLSL.std.450", 12) == 0)
			{
				Glsl = Spirv[Word + 1];
			}
			else if (Opcode == 22 /* OpTypeFloat */)
			{
				FloatTypes.Add(Spirv[Word + 1]);
			}
			else if (Opcode == 23 /* OpTypeVector */ && Count >= 4 && FloatTypes.Contains(Spirv[Word + 2]))
			{
				FloatTypes.Add(Spirv[Word + 1]);
			}
			else if ((Opcode == 43 || Opcode == 44 || Opcode == 46) /* OpConstant, OpConstantComposite, OpConstantNull */ && Count >= 3 && FloatTypes.Contains(Spirv[Word + 1]))
			{
				ConstantType.Add(Spirv[Word + 2], Spirv[Word + 1]);
			}
			else if (Opcode == 32 /* OpTypePointer */ && Count == 4 && Spirv[Word + 2] == 6 /* Private */)
			{
				PrivatePointer.Add(Spirv[Word + 3], Spirv[Word + 1]);
			}
			else if (Opcode == 54 /* OpFunction */ && FirstFunction == INDEX_NONE)
			{
				FirstFunction = Word;
			}
			Word += Count;
		}
		if (FirstFunction == INDEX_NONE || ConstantType.Num() == 0)
		{
			return 0;
		}
		uint32 Bound = Spirv[3];
		TArray<uint32> Globals; // new pointer types and variables, placed before the first function
		TMap<uint32, uint32> Variables; // constant -> private variable
		auto VariableFor = [&](uint32 Constant) -> uint32
		{
			if (const uint32* Existing = Variables.Find(Constant))
			{
				return *Existing;
			}
			const uint32 Type = ConstantType[Constant];
			uint32 Pointer = 0;
			if (const uint32* Found = PrivatePointer.Find(Type))
			{
				Pointer = *Found;
			}
			else
			{
				Pointer = Bound++;
				PrivatePointer.Add(Type, Pointer);
				Globals.Append({ (4u << 16) | 32u, Pointer, 6u, Type });
			}
			const uint32 Variable = Bound++;
			Globals.Append({ (5u << 16) | 59u, Pointer, Variable, 6u, Constant });
			Variables.Add(Constant, Variable);
			return Variable;
		};
		TArray<uint32> Body;
		Body.Reserve(Spirv.Num() - FirstFunction + 1024);
		int32 Hidden = 0;
		for (int32 Word = FirstFunction; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			uint32 First = 0, Last = 0;
			bool bCandidate = ArithmeticOperands(Opcode, First, Last);
			if (Opcode == 12 /* OpExtInst */ && Count >= 5 && Glsl != 0 && Spirv[Word + 3] == Glsl)
			{
				First = 5;
				Last = Count - 1;
				bCandidate = true;
			}
			const int32 Start = Body.Num();
			Body.Append(&Spirv[Word], Count);
			if (bCandidate)
			{
				TArray<uint32> Loads;
				for (uint32 Operand = First; Operand <= Last && Operand < Count; ++Operand)
				{
					const uint32 Id = Body[Start + Operand];
					if (ConstantType.Contains(Id))
					{
						const uint32 Loaded = Bound++;
						Loads.Append({ (4u << 16) | 61u /* OpLoad */, ConstantType[Id], Loaded, VariableFor(Id) });
						Body[Start + Operand] = Loaded;
						++Hidden;
					}
				}
				if (Loads.Num())
				{
					Body.Insert(Loads, Start);
				}
			}
			Word += Count;
		}
		if (Hidden == 0)
		{
			return 0;
		}
		Spirv.SetNum(FirstFunction);
		Spirv.Append(Globals);
		Spirv.Append(Body);
		Spirv[3] = Bound;
		return Hidden;
	}

	/**
	 * For grouped case labels (`case 1: case 10: case 11:` in ShadingModels.ush's IntegrateBxDF) DXC sometimes gives
	 * each label its own empty block that only branches to the next label's block; Tint's SPIR-V reader rejects that as a
	 * switch fallthrough (140 mobile light-function shaders, LF_AthenaClouds among them). A case target that is just
	 * OpLabel + OpBranch to another target of the same switch is retargeted to where that chain ends; the empty blocks become
	 * unreachable, which Tint accepts. Returns true when the module changed.
	 */
	bool CollapseSwitchForwarders(TArray<uint32>& Spirv)
	{
		TMap<uint32, uint32> Forward; // label of a block that only branches -> its successor
		TSet<uint32> PhiBlocks;        // Blocks whose first instruction is an OpPhi (never a new case target)
		uint32 Current = 0;
		int32 BodyAt = INDEX_NONE;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				return false;
			}
			if (Opcode == 248 /* OpLabel */ && Count == 2)
			{
				Current = Spirv[Word + 1];
				BodyAt = Word + 2;
			}
			else if ((Opcode == 8 /* OpLine */ || Opcode == 317 /* OpNoLine */) && BodyAt == Word)
			{
				BodyAt = Word + int32(Count);
			}
			else if (Opcode == 249 /* OpBranch */ && Count == 2 && BodyAt == Word)
			{
				Forward.Add(Current, Spirv[Word + 1]);
			}
			else if (Opcode == 245 /* OpPhi */ && BodyAt == Word)
			{
				PhiBlocks.Add(Current);
			}
			Word += Count;
		}
		bool bChanged = false;
		uint32 Merge = 0;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16, Opcode = Spirv[Word] & 0xFFFF;
			if (Opcode == 247 /* OpSelectionMerge */ && Count >= 2)
			{
				Merge = Spirv[Word + 1];
			}
			else if (Opcode == 251 /* OpSwitch: selector, default, (literal, label)* */ && Count >= 3)
			{
				TSet<uint32> Targets;
				Targets.Add(Spirv[Word + 2]);
				for (uint32 Operand = 4; Operand < Count; Operand += 2)
				{
					Targets.Add(Spirv[Word + Operand]);
				}
				// A default that is the merge block is not a case body: a case retargeted to the merge crashes Tint (0xC0000005,
				// AnimSequenceTransformProvider's EvalConcatenateScatterCS)
				Targets.Remove(Merge);
				auto Retarget = [&](uint32& Label)
				{
					uint32 Target = Label;
					for (int32 Steps = 0; Steps < 64; ++Steps)
					{
						const uint32* Next = Forward.Find(Target);
						if (!Next || !Targets.Contains(*Next) || *Next == Label || PhiBlocks.Contains(*Next))   // Keep phis valid
						{
							break;
						}
						Target = *Next;
					}
					bChanged |= Target != Label;
					Label = Target;
				};
				Retarget(Spirv[Word + 2]);
				for (uint32 Operand = 4; Operand < Count; Operand += 2)
				{
					Retarget(Spirv[Word + Operand]);
				}
			}
			Word += Count;
		}
		return bChanged;
	}
}

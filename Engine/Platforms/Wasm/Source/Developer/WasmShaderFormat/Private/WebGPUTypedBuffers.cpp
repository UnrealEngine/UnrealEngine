// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebGPUTypedBuffers.h"
#include "WebGPUSpirvPasses.h"
#include "WebShaderCode.h"

namespace UE::WebGPUShaderFormat
{
	namespace Op
	{
		enum : uint32
		{
			Name = 5,
			MemberName = 6,
			Capability = 17,
			TypeVoid = 19,
			TypeInt = 21,
			TypeFloat = 22,
			TypeVector = 23,
			TypeImage = 25,
			TypeRuntimeArray = 29,
			TypeStruct = 30,
			TypePointer = 32,
			TypeFunction = 33,
			Constant = 43,
			Function = 54,
			FunctionParameter = 55,
			FunctionEnd = 56,
			FunctionCall = 57,
			Variable = 59,
			ImageTexelPointer = 60,
			Load = 61,
			Store = 62,
			AccessChain = 65,
			ArrayLength = 68,
			Decorate = 71,
			MemberDecorate = 72,
			VectorShuffle = 79,
			CompositeConstruct = 80,
			CompositeExtract = 81,
			CopyObject = 83,
			ImageFetch = 95,
			ImageRead = 98,
			ImageWrite = 99,
			ImageQuerySize = 104,
			Bitcast = 124,
			Label = 248,
			Return = 253,
			ReturnValue = 254,
		};
	}

	static constexpr uint32 StorageClassUniformConstant = 0;
	static constexpr uint32 StorageClassImage = 11;
	static constexpr uint32 StorageClassStorageBuffer = 12;
	static constexpr uint32 CapabilitySampledBuffer = 46;
	static constexpr uint32 CapabilityImageBuffer = 47;
	static constexpr uint32 DecorationBlock = 2;
	static constexpr uint32 DecorationArrayStride = 6;
	static constexpr uint32 DecorationNonWritable = 24;
	static constexpr uint32 DecorationBinding = 33;
	static constexpr uint32 DecorationDescriptorSet = 34;
	static constexpr uint32 DecorationOffset = 35;
	static constexpr uint32 DimBuffer = 5;
	static constexpr uint32 ImageSampledStorage = 2;

	static void Emit(TArray<uint32>& Out, uint32 Opcode, std::initializer_list<uint32> Operands)
	{
		Out.Add((uint32(Operands.size() + 1) << 16) | Opcode);
		Out.Append(Operands);
	}

	static void EmitWithString(TArray<uint32>& Out, uint32 Opcode, std::initializer_list<uint32> Operands, const ANSICHAR* String)
	{
		const int32 Length = FCStringAnsi::Strlen(String);
		const int32 StringWords = Length / 4 + 1;
		Out.Add((uint32(Operands.size() + 1 + StringWords) << 16) | Opcode);
		Out.Append(Operands);
		const int32 Start = Out.AddZeroed(StringWords);
		FMemory::Memcpy(&Out[Start], String, Length);
	}

	struct FScalarType
	{
		EScalarClass Class = EScalarClass::Float;
		uint32 Width = 32;
	};

	// The format code of a SPIR-V image format (the format hint), or 0 for one typed buffers do not hold
	static uint32 FormatFromHint(uint32 ImageFormat)
	{
		using ESize = EWebTypedBufferComponentSize;
		using EKind = EWebTypedBufferComponentKind;
		struct FHint { uint32 ImageFormat; uint32 NumComponents; ESize Size; EKind Kind; };
		static const FHint Hints[] =
		{
			{ 1, 4, ESize::Bits32, EKind::Float }, { 2, 4, ESize::Bits16, EKind::Float }, { 3, 1, ESize::Bits32, EKind::Float },
			{ 4, 4, ESize::Bits8, EKind::Unorm }, { 5, 4, ESize::Bits8, EKind::Snorm }, { 6, 2, ESize::Bits32, EKind::Float },
			{ 7, 2, ESize::Bits16, EKind::Float }, { 9, 1, ESize::Bits16, EKind::Float }, { 10, 4, ESize::Bits16, EKind::Unorm },
			{ 11, 4, ESize::Packed1010102, EKind::Unorm }, { 12, 2, ESize::Bits16, EKind::Unorm }, { 13, 2, ESize::Bits8, EKind::Unorm },
			{ 14, 1, ESize::Bits16, EKind::Unorm }, { 15, 1, ESize::Bits8, EKind::Unorm }, { 16, 4, ESize::Bits16, EKind::Snorm },
			{ 17, 2, ESize::Bits16, EKind::Snorm }, { 18, 2, ESize::Bits8, EKind::Snorm }, { 19, 1, ESize::Bits16, EKind::Snorm },
			{ 20, 1, ESize::Bits8, EKind::Snorm }, { 21, 4, ESize::Bits32, EKind::Sint }, { 22, 4, ESize::Bits16, EKind::Sint },
			{ 23, 4, ESize::Bits8, EKind::Sint }, { 24, 1, ESize::Bits32, EKind::Sint }, { 25, 2, ESize::Bits32, EKind::Sint },
			{ 26, 2, ESize::Bits16, EKind::Sint }, { 27, 2, ESize::Bits8, EKind::Sint }, { 28, 1, ESize::Bits16, EKind::Sint },
			{ 29, 1, ESize::Bits8, EKind::Sint }, { 30, 4, ESize::Bits32, EKind::Uint }, { 31, 4, ESize::Bits16, EKind::Uint },
			{ 32, 4, ESize::Bits8, EKind::Uint }, { 33, 1, ESize::Bits32, EKind::Uint }, { 35, 2, ESize::Bits32, EKind::Uint },
			{ 36, 2, ESize::Bits16, EKind::Uint }, { 37, 2, ESize::Bits8, EKind::Uint }, { 38, 1, ESize::Bits16, EKind::Uint },
			{ 39, 1, ESize::Bits8, EKind::Uint },
		};
		for (const FHint& Hint : Hints)
		{
			if (Hint.ImageFormat == ImageFormat)
			{
				return UE::WebShaderCode::MakeTypedBufferFormat(Hint.NumComponents, Hint.Size, Hint.Kind);
			}
		}
		return 0;
	}

	// Return type, parameter count and the first two parameter types; 0 is never a SPIR-V id
	using FFunctionTypeKey = TTuple<uint32, uint32, uint32, uint32>;

	static FFunctionTypeKey MakeFunctionTypeKey(uint32 Return, TConstArrayView<uint32> Parameters)
	{
		const uint32 FirstParameter = Parameters.Num() > 0 ? Parameters[0] : 0u;
		const uint32 SecondParameter = Parameters.Num() > 1 ? Parameters[1] : 0u;
		return FFunctionTypeKey(Return, uint32(Parameters.Num()), FirstParameter, SecondParameter);
	}

	FString GetTypedBufferFormatConstant(int32 Slot)
	{
		return FString::Printf(TEXT("const ue_tb_fmt_%d : u32 = "), Slot);
	}

	bool LowerTypedBuffers(TArray<uint32>& Spirv, TArray<FLoweredTypedBuffer>& OutBuffers, FString& OutError)
	{
		if (Spirv.Num() < 5)
		{
			return true;
		}

		TMap<uint32, FScalarType> Scalars;
		TMap<uint32, TPair<uint32, uint32>> Vectors; // id -> (component type, count)
		TMap<uint32, uint32> TexelBufferImages;      // image type id -> sampled type id
		TMap<uint32, uint32> TexelBufferFormats;     // image type id -> SPIR-V image format (the format hint)
		TSet<uint32> StorageTexelBufferImages;
		TMap<uint32, TPair<uint32, uint32>> Pointers; // id -> (storage class, pointee)
		TMap<uint32, uint32> ResultTypes;
		TMap<uint32, uint32> Sets;
		TMap<uint32, uint32> Bindings;
		uint32 VoidType = 0;
		uint32 UintType = 0;
		uint32 IntType = 0;
		uint32 UintZero = 0;
		int32 FirstDecorate = INDEX_NONE;
		TMap<uint32, int32> BufferIndexOfVariable;
		TMap<uint32, uint32> SampledTypeOfVariable;
		TMap<uint32, uint32> HintOfVariable;
		TSet<uint32> StorageTexelBufferVariables;
		TMap<FFunctionTypeKey, uint32> FunctionTypes;
		bool bInFunction = false;

		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16;
			const uint32 Opcode = Spirv[Word] & 0xFFFFu;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				OutError = TEXT("malformed SPIR-V");
				return false;
			}
			const uint32* W = &Spirv[Word];
			if (Opcode == Op::Function)
			{
				bInFunction = true;
			}
			else if (Opcode == Op::FunctionEnd)
			{
				bInFunction = false;
			}
			const bool bGlobalValue = Opcode == 1 || (Opcode >= 41 && Opcode <= 46) || (Opcode >= 48 && Opcode <= 52) || Opcode == Op::Variable;
			if (Count >= 3 && Opcode != Op::Function && ((bInFunction && !SpirvPasses::HasNoTypedResult(Opcode)) || bGlobalValue))
			{
				ResultTypes.Add(W[2], W[1]);
			}
			switch (Opcode)
			{
			case Op::TypeVoid:
				VoidType = W[1];
				break;
			case Op::TypeInt:
				Scalars.Add(W[1], FScalarType{ W[3] ? EScalarClass::Sint : EScalarClass::Uint, W[2] });
				if (W[2] == 32)
				{
					(W[3] ? IntType : UintType) = W[1];
				}
				break;
			case Op::TypeFloat:
				Scalars.Add(W[1], FScalarType{ EScalarClass::Float, W[2] });
				break;
			case Op::TypeVector:
				Vectors.Add(W[1], TPair<uint32, uint32>(W[2], W[3]));
				break;
			case Op::TypeImage:
				if (W[3] == DimBuffer)
				{
					TexelBufferImages.Add(W[1], W[2]);
					TexelBufferFormats.Add(W[1], Count > 8 ? W[8] : 0);
					if (Count > 7 && W[7] == ImageSampledStorage)
					{
						StorageTexelBufferImages.Add(W[1]);
					}
				}
				break;
			case Op::TypePointer:
				Pointers.Add(W[1], TPair<uint32, uint32>(W[2], W[3]));
				break;
			case Op::TypeFunction:
				if (Count >= 3 && Count <= 5)
				{
					FunctionTypes.Add(MakeFunctionTypeKey(W[2], MakeArrayView(W + 3, int32(Count) - 3)), W[1]);
				}

				break;
			case Op::Constant:
				if (W[1] == UintType && UintType != 0 && Count == 4 && W[3] == 0)
				{
					UintZero = W[2];
				}
				break;
			case Op::Decorate:
				if (FirstDecorate == INDEX_NONE)
				{
					FirstDecorate = Word;
				}
				if (Count >= 4 && W[2] == DecorationDescriptorSet)
				{
					Sets.Add(W[1], W[3]);
				}
				else if (Count >= 4 && W[2] == DecorationBinding)
				{
					Bindings.Add(W[1], W[3]);
				}
				break;
			case Op::Variable:
				if (W[3] == StorageClassUniformConstant)
				{
					if (const TPair<uint32, uint32>* Pointer = Pointers.Find(W[1]))
					{
						if (const uint32* Sampled = TexelBufferImages.Find(Pointer->Value))
						{
							SampledTypeOfVariable.Add(W[2], *Sampled);
							HintOfVariable.Add(W[2], TexelBufferFormats.FindRef(Pointer->Value));
							if (StorageTexelBufferImages.Contains(Pointer->Value))
							{
								StorageTexelBufferVariables.Add(W[2]);
							}
						}
					}
				}
				break;
			default:
				break;
			}
			Word += Count;
		}

		TSet<uint32> TexelBufferPointers;
		for (const TPair<uint32, TPair<uint32, uint32>>& Pointer : Pointers)
		{
			if (TexelBufferImages.Contains(Pointer.Value.Value))
			{
				TexelBufferPointers.Add(Pointer.Key);
			}
		}

		if (SampledTypeOfVariable.Num() == 0)
		{
			// No texel buffer is left (dead ones were eliminated): drop their types and capabilities
			TArray<uint32> Stripped;
			Stripped.Append(Spirv.GetData(), 5);
			for (int32 Word = 5; Word < Spirv.Num();)
			{
				const uint32 Count = Spirv[Word] >> 16;
				const uint32 Opcode = Spirv[Word] & 0xFFFFu;
				const uint32* W = &Spirv[Word];
				Word += Count;
				if ((Opcode == Op::Capability && (W[1] == CapabilitySampledBuffer || W[1] == CapabilityImageBuffer))
					|| (Opcode == Op::TypeImage && TexelBufferImages.Contains(W[1]))
					|| (Opcode == Op::TypePointer && TexelBufferImages.Contains(W[3]))
					|| (Opcode == Op::Name && (TexelBufferImages.Contains(W[1]) || TexelBufferPointers.Contains(W[1]))))
				{
					continue;
				}
				Stripped.Append(W, Count);
			}
			Spirv = MoveTemp(Stripped);
			return true;
		}
		if (FirstDecorate == INDEX_NONE || VoidType == 0)
		{
			OutError = TEXT("typed buffers in a module without the expected sections");
			return false;
		}

		uint32 Bound = Spirv[3];
		auto NewId = [&Bound]() { return Bound++; };

		TArray<uint32> NewTypes;
		TArray<uint32> NewDecorations;
		TArray<uint32> NewNames;
		TArray<uint32> NewFunctions;

		if (UintType == 0)
		{
			UintType = NewId();
			Emit(NewTypes, Op::TypeInt, { UintType, 32, 0 });
		}
		if (UintZero == 0)
		{
			UintZero = NewId();
			Emit(NewTypes, Op::Constant, { UintType, UintZero, 0 });
		}

		// One word array and block per word type and access
		struct FBlockTypes
		{
			uint32 Struct = 0;
			uint32 StructPointer = 0;
			uint32 WordPointer = 0;
		};
		TMap<uint32, uint32> RuntimeArrays;
		TMap<uint32, uint32> WordPointers;
		TMap<uint32, FBlockTypes> BlockTypes; // key: word type | (writable << 31)
		auto GetBlockTypes = [&](uint32 WordType, bool bWritable, bool bAtomic = false) -> const FBlockTypes&
		{
			const uint32 Key = WordType | (bWritable ? 0x80000000u : 0u) | (bAtomic ? 0x40000000u : 0u);
			if (const FBlockTypes* Found = BlockTypes.Find(Key))
			{
				return *Found;
			}
			uint32& Array = RuntimeArrays.FindOrAdd(WordType);
			if (Array == 0)
			{
				Array = NewId();
				Emit(NewTypes, Op::TypeRuntimeArray, { Array, WordType });
				Emit(NewDecorations, Op::Decorate, { Array, DecorationArrayStride, 4 });
			}
			FBlockTypes Types;
			Types.Struct = NewId();
			Emit(NewTypes, Op::TypeStruct, { Types.Struct, Array });
			Emit(NewDecorations, Op::Decorate, { Types.Struct, DecorationBlock });
			Emit(NewDecorations, Op::MemberDecorate, { Types.Struct, 0, DecorationOffset, 0 });
			if (!bWritable)
			{
				Emit(NewDecorations, Op::MemberDecorate, { Types.Struct, 0, DecorationNonWritable });
			}
			EmitWithString(NewNames, Op::Name, { Types.Struct }, bAtomic ? "ue_tb_words_atomic" : (bWritable ? "ue_tb_words_rw" : "ue_tb_words"));
			EmitWithString(NewNames, Op::MemberName, { Types.Struct, 0 }, "words");
			Types.StructPointer = NewId();
			Emit(NewTypes, Op::TypePointer, { Types.StructPointer, StorageClassStorageBuffer, Types.Struct });
			uint32& WordPointer = WordPointers.FindOrAdd(WordType);
			if (WordPointer == 0)
			{
				WordPointer = NewId();
				Emit(NewTypes, Op::TypePointer, { WordPointer, StorageClassStorageBuffer, WordType });
			}

			Types.WordPointer = WordPointer;
			return BlockTypes.Add(Key, Types);
		};

		struct FBufferState
		{
			uint32 SampledType = 0;
			uint32 WordType = 0;
			bool bWritable = false;
			bool bAtomic = false;
			uint32 LoadFunction = 0;
			uint32 LoadType = 0;
			// Components the reads use, and the most components a write stores
			uint32 LoadComponentMask = 0;
			uint32 StoreComponents = 0;
			TMap<uint32, uint32> StoreFunctions; // texel type -> function
			TMap<uint32, uint32> SizeFunctions;  // result type -> function
		};
		TArray<FBufferState> States;

		OutBuffers.Reset();
		{
			TArray<uint32> Variables;
			SampledTypeOfVariable.GetKeys(Variables);
			Variables.Sort();
			for (const uint32 Variable : Variables)
			{
				const uint32 SampledType = SampledTypeOfVariable[Variable];
				const FScalarType* Scalar = Scalars.Find(SampledType);
				if (!Scalar || Scalar->Width != 32)
				{
					OutError = TEXT("a typed buffer of a non-32-bit element type");
					return false;
				}
				FLoweredTypedBuffer& Buffer = OutBuffers.AddDefaulted_GetRef();
				Buffer.Variable = Variable;
				Buffer.DescriptorSet = Sets.FindRef(Variable);
				Buffer.Binding = Bindings.FindRef(Variable);
				Buffer.Slot = OutBuffers.Num() - 1;
				Buffer.bWritable = StorageTexelBufferVariables.Contains(Variable);
				FBufferState& State = States.AddDefaulted_GetRef();
				State.SampledType = SampledType;
				State.WordType = Scalar->Class == EScalarClass::Sint ? (IntType ? IntType : SampledType) : UintType;
				Buffer.bSignedWords = State.WordType != UintType;
				BufferIndexOfVariable.Add(Variable, OutBuffers.Num() - 1);
			}
		}

		TMap<uint32, int32> LoadedImages; // OpLoad result -> buffer index
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16;
			const uint32 Opcode = Spirv[Word] & 0xFFFFu;
			const uint32* W = &Spirv[Word];
			if (Opcode == Op::Load && Count >= 4)
			{
				if (const int32* Index = BufferIndexOfVariable.Find(W[3]))
				{
					LoadedImages.Add(W[2], *Index);
				}
			}
			else if (Opcode == Op::CopyObject && Count >= 4)
			{
				if (const int32* Index = LoadedImages.Find(W[3]))
				{
					const int32 BufferIndex = *Index;
					LoadedImages.Add(W[2], BufferIndex);
				}
			}
			else if (Opcode == Op::ImageTexelPointer && Count >= 6)
			{
				if (const int32* Index = BufferIndexOfVariable.Find(W[3]))
				{
					OutBuffers[*Index].bAtomic = true;
				}
			}
			Word += Count;
		}
		for (int32 Index = 0; Index < OutBuffers.Num(); ++Index)
		{
			States[Index].bWritable = OutBuffers[Index].bWritable;
			States[Index].bAtomic = OutBuffers[Index].bAtomic;
			GetBlockTypes(States[Index].WordType, States[Index].bWritable, States[Index].bAtomic);
		}

		{
			TMap<uint32, int32> Fetches; // fetch result -> buffer index
			for (int32 Word = 5; Word < Spirv.Num();)
			{
				const uint32 Count = Spirv[Word] >> 16;
				const uint32 Opcode = Spirv[Word] & 0xFFFFu;
				const uint32* W = &Spirv[Word];
				if ((Opcode == Op::ImageFetch || Opcode == Op::ImageRead) && Count >= 5)
				{
					if (const int32* Index = LoadedImages.Find(W[3]))
					{
						Fetches.Add(W[2], *Index);
					}
				}
				Word += Count;
			}
			for (int32 Word = 5; Word < Spirv.Num();)
			{
				const uint32 Count = Spirv[Word] >> 16;
				const uint32 Opcode = Spirv[Word] & 0xFFFFu;
				const uint32* W = &Spirv[Word];
				Word += Count;
				if (Opcode == Op::CompositeExtract && Count >= 5)
				{
					if (const int32* Index = Fetches.Find(W[3]))
					{
						States[*Index].LoadComponentMask |= Count == 5 && W[4] < 4 ? 1u << W[4] : 0xFu;
					}
					continue;
				}
				if (Opcode == Op::VectorShuffle && Count >= 5)
				{
					const int32* First = Fetches.Find(W[3]);
					for (uint32 At = 5; At < Count; ++At)
					{
						if (First && W[At] < 4)
						{
							States[*First].LoadComponentMask |= 1u << W[At];
						}
					}
					if (const int32* Second = Fetches.Find(W[4]))
					{
						States[*Second].LoadComponentMask |= 0xFu;
					}
					continue;
				}
				const uint32 FirstOperand = (Opcode == Op::ImageFetch || Opcode == Op::ImageRead) ? 3 : 1;
				for (uint32 At = FirstOperand; At < Count; ++At)
				{
					if (const int32* Index = Fetches.Find(W[At]))
					{
						States[*Index].LoadComponentMask |= 0xFu;
					}
				}
			}
		}

		auto GetFunctionType = [&](uint32 Return, std::initializer_list<uint32> Parameters) -> uint32
		{
			const FFunctionTypeKey Key = MakeFunctionTypeKey(Return, MakeArrayView(Parameters));
			if (const uint32* Found = FunctionTypes.Find(Key))
			{
				return *Found;
			}
			const uint32 Type = NewId();
			TArray<uint32> Operands = { Type, Return };
			Operands.Append(Parameters);
			NewTypes.Add((uint32(Operands.Num() + 1) << 16) | Op::TypeFunction);
			NewTypes.Append(Operands);
			FunctionTypes.Add(Key, Type);
			return Type;
		};

		auto ToWord = [&](TArray<uint32>& Body, uint32 Value, uint32 ValueType, uint32 WordType) -> uint32
		{
			if (ValueType == WordType)
			{
				return Value;
			}
			const uint32 Result = NewId();
			Emit(Body, Op::Bitcast, { WordType, Result, Value });
			return Result;
		};

		auto MakeLoadFunction = [&](int32 Index, uint32 ResultType) -> uint32
		{
			FBufferState& State = States[Index];
			if (State.LoadFunction)
			{
				if (State.LoadType != ResultType)
				{
					return 0;
				}
				return State.LoadFunction;
			}
			const FBlockTypes& Types = GetBlockTypes(State.WordType, State.bWritable, State.bAtomic);
			const uint32 Function = NewId();
			const uint32 Parameter = NewId();
			const uint32 Pointer = NewId();
			const uint32 Loaded = NewId();
			const uint32 Composite = NewId();
			Emit(NewFunctions, Op::Function, { ResultType, Function, 0, GetFunctionType(ResultType, { UintType }) });
			Emit(NewFunctions, Op::FunctionParameter, { UintType, Parameter });
			Emit(NewFunctions, Op::Label, { NewId() });
			Emit(NewFunctions, Op::AccessChain, { Types.WordPointer, Pointer, OutBuffers[Index].Variable, UintZero, Parameter });
			Emit(NewFunctions, Op::Load, { State.WordType, Loaded, Pointer });
			const uint32 Scalar = ToWord(NewFunctions, Loaded, State.WordType, State.SampledType);
			const TPair<uint32, uint32>* Vector = Vectors.Find(ResultType);
			if (Vector)
			{
				TArray<uint32> Operands = { ResultType, Composite };
				for (uint32 Component = 0; Component < Vector->Value; ++Component)
				{
					Operands.Add(Scalar);
				}
				NewFunctions.Add((uint32(Operands.Num() + 1) << 16) | Op::CompositeConstruct);
				NewFunctions.Append(Operands);
				Emit(NewFunctions, Op::ReturnValue, { Composite });
			}
			else
			{
				Emit(NewFunctions, Op::ReturnValue, { Scalar });
			}
			Emit(NewFunctions, Op::FunctionEnd, {});
			const FString Name = FString::Printf(TEXT("ue_tb_load_%d"), Index);
			EmitWithString(NewNames, Op::Name, { Function }, TCHAR_TO_ANSI(*Name));
			const FScalarType* ResultScalar = Scalars.Find(Vector ? Vector->Key : ResultType);
			OutBuffers[Index].Functions.Add({ FLoweredTypedBufferFunction::EKind::Load, Name, ResultScalar ? ResultScalar->Class : EScalarClass::Float, Vector ? Vector->Value : 1 });
			State.LoadFunction = Function;
			State.LoadType = ResultType;
			return Function;
		};

		auto MakeStoreFunction = [&](int32 Index, uint32 TexelType) -> uint32
		{
			FBufferState& State = States[Index];
			if (const uint32* Found = State.StoreFunctions.Find(TexelType))
			{
				return *Found;
			}
			const FBlockTypes& Types = GetBlockTypes(State.WordType, true, State.bAtomic);
			const TPair<uint32, uint32>* Vector = Vectors.Find(TexelType);
			const uint32 ScalarType = Vector ? Vector->Key : TexelType;
			const uint32 Function = NewId();
			const uint32 Coordinate = NewId();
			const uint32 Texel = NewId();
			const uint32 Pointer = NewId();
			Emit(NewFunctions, Op::Function, { VoidType, Function, 0, GetFunctionType(VoidType, { UintType, TexelType }) });
			Emit(NewFunctions, Op::FunctionParameter, { UintType, Coordinate });
			Emit(NewFunctions, Op::FunctionParameter, { TexelType, Texel });
			Emit(NewFunctions, Op::Label, { NewId() });
			uint32 First = Texel;
			if (Vector)
			{
				First = NewId();
				Emit(NewFunctions, Op::CompositeExtract, { ScalarType, First, Texel, 0 });
			}
			const uint32 Value = ToWord(NewFunctions, First, ScalarType, State.WordType);
			Emit(NewFunctions, Op::AccessChain, { Types.WordPointer, Pointer, OutBuffers[Index].Variable, UintZero, Coordinate });
			Emit(NewFunctions, Op::Store, { Pointer, Value });
			Emit(NewFunctions, Op::Return, {});
			Emit(NewFunctions, Op::FunctionEnd, {});
			const FString Name = FString::Printf(TEXT("ue_tb_store_%d_%d"), Index, State.StoreFunctions.Num());
			EmitWithString(NewNames, Op::Name, { Function }, TCHAR_TO_ANSI(*Name));
			const FScalarType* Scalar = Scalars.Find(ScalarType);
			State.StoreComponents = FMath::Max<uint32>(State.StoreComponents, Vector ? Vector->Value : 1);
			OutBuffers[Index].Functions.Add({ FLoweredTypedBufferFunction::EKind::Store, Name, Scalar ? Scalar->Class : EScalarClass::Float, Vector ? Vector->Value : 1 });
			State.StoreFunctions.Add(TexelType, Function);
			return Function;
		};

		auto MakeSizeFunction = [&](int32 Index, uint32 ResultType) -> uint32
		{
			FBufferState& State = States[Index];
			if (const uint32* Found = State.SizeFunctions.Find(ResultType))
			{
				return *Found;
			}
			const uint32 Function = NewId();
			const uint32 Length = NewId();
			Emit(NewFunctions, Op::Function, { ResultType, Function, 0, GetFunctionType(ResultType, {}) });
			Emit(NewFunctions, Op::Label, { NewId() });
			Emit(NewFunctions, Op::ArrayLength, { UintType, Length, OutBuffers[Index].Variable, 0 });
			Emit(NewFunctions, Op::ReturnValue, { ToWord(NewFunctions, Length, UintType, ResultType) });
			Emit(NewFunctions, Op::FunctionEnd, {});
			const FString Name = FString::Printf(TEXT("ue_tb_size_%d_%d"), Index, State.SizeFunctions.Num());
			EmitWithString(NewNames, Op::Name, { Function }, TCHAR_TO_ANSI(*Name));
			const FScalarType* Scalar = Scalars.Find(ResultType);
			OutBuffers[Index].Functions.Add({ FLoweredTypedBufferFunction::EKind::Size, Name, Scalar ? Scalar->Class : EScalarClass::Uint, 1 });
			State.SizeFunctions.Add(ResultType, Function);
			return Function;
		};

		auto ToUint = [&](TArray<uint32>& Body, uint32 Value) -> uint32
		{
			const uint32* Type = ResultTypes.Find(Value);
			if (!Type || *Type == UintType)
			{
				return Value;
			}
			const uint32 Result = NewId();
			Emit(Body, Op::Bitcast, { UintType, Result, Value });
			return Result;
		};

		TArray<uint32> Out;
		Out.Reserve(Spirv.Num() + 256);
		Out.Append(Spirv.GetData(), 5);
		TArray<uint32> LoweredVariables;
		for (int32 Word = 5; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16;
			const uint32 Opcode = Spirv[Word] & 0xFFFFu;
			const uint32* W = &Spirv[Word];
			const TArrayView<const uint32> Instruction(W, Count);
			Word += Count;

			if (Opcode == Op::Capability && (W[1] == CapabilitySampledBuffer || W[1] == CapabilityImageBuffer))
			{
				continue;
			}
			if ((Opcode == Op::TypeImage && TexelBufferImages.Contains(W[1]))
				|| (Opcode == Op::TypePointer && (TexelBufferImages.Contains(W[3]) || W[2] == StorageClassImage))
				|| (Opcode == Op::Name && (TexelBufferImages.Contains(W[1]) || TexelBufferPointers.Contains(W[1]))))
			{
				continue;
			}
			if (Opcode == Op::Variable)
			{
				if (const int32* Index = BufferIndexOfVariable.Find(W[2]))
				{
					const FBlockTypes& Types = GetBlockTypes(States[*Index].WordType, States[*Index].bWritable, States[*Index].bAtomic);
					Emit(LoweredVariables, Op::Variable, { Types.StructPointer, W[2], StorageClassStorageBuffer });
					continue;
				}
			}

			if ((Opcode == Op::Load || Opcode == Op::CopyObject) && Count >= 4 && LoadedImages.Contains(W[2]))
			{
				continue;
			}
			if ((Opcode == Op::ImageFetch || Opcode == Op::ImageRead) && Count >= 5)
			{
				if (const int32* Index = LoadedImages.Find(W[3]))
				{
					const uint32 Function = MakeLoadFunction(*Index, W[1]);
					if (!Function)
					{
						OutError = TEXT("a typed buffer read with two result types");
						return false;
					}
					const uint32 Coordinate = ToUint(Out, W[4]);
					Emit(Out, Op::FunctionCall, { W[1], W[2], Function, Coordinate });
					continue;
				}
			}
			if (Opcode == Op::ImageWrite && Count >= 4)
			{
				if (const int32* Index = LoadedImages.Find(W[1]))
				{
					const uint32* TexelType = ResultTypes.Find(W[3]);
					if (!TexelType)
					{
						OutError = TEXT("a typed buffer write of a value without a known type");
						return false;
					}
					const uint32 Function = MakeStoreFunction(*Index, *TexelType);
					const uint32 Coordinate = ToUint(Out, W[2]);
					Emit(Out, Op::FunctionCall, { VoidType, NewId(), Function, Coordinate, W[3] });
					continue;
				}
			}
			if (Opcode == Op::ImageQuerySize && Count >= 4)
			{
				if (const int32* Index = LoadedImages.Find(W[3]))
				{
					Emit(Out, Op::FunctionCall, { W[1], W[2], MakeSizeFunction(*Index, W[1]) });
					continue;
				}
			}
			if (Opcode == Op::ImageTexelPointer && Count >= 6)
			{
				if (const int32* Index = BufferIndexOfVariable.Find(W[3]))
				{
					const TPair<uint32, uint32>* Pointer = Pointers.Find(W[1]);
					if (!Pointer || Pointer->Value != States[*Index].WordType)
					{
						OutError = TEXT("an atomic on a typed buffer of another type than its words");
						return false;
					}
					const FBlockTypes& Types = GetBlockTypes(States[*Index].WordType, true, true);
					const uint32 Coordinate = ToUint(Out, W[4]);
					Emit(Out, Op::AccessChain, { Types.WordPointer, W[2], W[3], UintZero, Coordinate });
					continue;
				}
			}
			Out.Append(Instruction.GetData(), Instruction.Num());
		}

		// Types and the lowered variables go at the end of the global section, decorations before the first decoration and
		// names after the last name; capabilities may have been dropped, so the offsets are found again
		int32 OutGlobalsEnd = INDEX_NONE;
		int32 OutDecorationsAt = INDEX_NONE;
		int32 OutNamesAt = INDEX_NONE;
		for (int32 Word = 5; Word < Out.Num();)
		{
			const uint32 Count = Out[Word] >> 16;
			const uint32 Opcode = Out[Word] & 0xFFFFu;
			if (Opcode == Op::Name || Opcode == Op::MemberName)
			{
				OutNamesAt = Word + Count;
			}
			if (Opcode == Op::Decorate && OutDecorationsAt == INDEX_NONE)
			{
				OutDecorationsAt = Word;
			}
			if (Opcode == Op::Function)
			{
				OutGlobalsEnd = Word;
				break;
			}
			Word += Count;
		}
		if (OutNamesAt == INDEX_NONE)
		{
			OutNamesAt = OutDecorationsAt;
		}
		if (OutGlobalsEnd == INDEX_NONE || OutDecorationsAt == INDEX_NONE)
		{
			OutError = TEXT("typed buffers in a module without functions or decorations");
			return false;
		}

		Out.Append(NewFunctions);
		NewTypes.Append(LoweredVariables);
		Out.Insert(NewTypes, OutGlobalsEnd);
		Out.Insert(NewDecorations, OutDecorationsAt);
		Out.Insert(NewNames, OutNamesAt);
		Out[3] = Bound;
		Spirv = MoveTemp(Out);

		for (int32 Index = 0; Index < OutBuffers.Num(); ++Index)
		{
			FLoweredTypedBuffer& Buffer = OutBuffers[Index];
			const FBufferState& State = States[Index];
			Buffer.DefaultFormat = FormatFromHint(HintOfVariable.FindRef(Buffer.Variable));
			if (Buffer.DefaultFormat == 0)
			{
				const FScalarType* Scalar = Scalars.Find(State.SampledType);
				const EScalarClass Class = Scalar ? Scalar->Class : EScalarClass::Float;
				const uint32 Read = State.LoadComponentMask ? uint32(FMath::FloorLog2(State.LoadComponentMask)) + 1 : 0;
				const uint32 NumComponents = Buffer.bAtomic ? 1 : FMath::Clamp<uint32>(FMath::Max(Read, State.StoreComponents), 1, 4);
				const EWebTypedBufferComponentKind Kind = Class == EScalarClass::Float ? EWebTypedBufferComponentKind::Float : (Class == EScalarClass::Uint ? EWebTypedBufferComponentKind::Uint : EWebTypedBufferComponentKind::Sint);
				Buffer.DefaultFormat = UE::WebShaderCode::MakeTypedBufferFormat(NumComponents, EWebTypedBufferComponentSize::Bits32, Kind);
			}
		}
		return true;
	}

	static const TCHAR* ScalarName(EScalarClass Class)
	{
		return Class == EScalarClass::Float ? TEXT("f32") : (Class == EScalarClass::Uint ? TEXT("u32") : TEXT("i32"));
	}

	// Finds `fn Name(` and the end of its body
	static bool FindFunction(const FString& Wgsl, const FString& Name, int32& OutStart, int32& OutEnd)
	{
		OutStart = Wgsl.Find(FString::Printf(TEXT("fn %s("), *Name), ESearchCase::CaseSensitive);
		if (OutStart == INDEX_NONE)
		{
			return false;
		}
		int32 Brace = Wgsl.Find(TEXT("{"), ESearchCase::CaseSensitive, ESearchDir::FromStart, OutStart);
		if (Brace == INDEX_NONE)
		{
			return false;
		}
		int32 Depth = 0;
		for (int32 Index = Brace; Index < Wgsl.Len(); ++Index)
		{
			if (Wgsl[Index] == TEXT('{'))
			{
				++Depth;
			}
			else if (Wgsl[Index] == TEXT('}') && --Depth == 0)
			{
				OutEnd = Index + 1;
				return true;
			}
		}
		return false;
	}

	bool GenerateTypedBufferWgsl(FString& Wgsl, TConstArrayView<FLoweredTypedBuffer> Buffers, TConstArrayView<FString> VariableNames, FString& OutError)
	{
		if (Buffers.Num() == 0)
		{
			return true;
		}
		FString Helpers;

		for (int32 Index = 0; Index < Buffers.Num(); ++Index)
		{
			const FLoweredTypedBuffer& Buffer = Buffers[Index];
			const FString& Var = VariableNames[Index];
			if (Var.IsEmpty())
			{
				continue;
			}
			const FString Element = Buffer.bAtomic ? FString::Printf(TEXT("atomicLoad(&%s.words[%%s])"), *Var) : FString::Printf(TEXT("%s.words[%%s]"), *Var);
			const FString Word = Buffer.bSignedWords ? FString::Printf(TEXT("bitcast<u32>(%s)"), *Element) : Element;
			auto ReadWord = [&Word](const TCHAR* IndexExpression) { return Word.Replace(TEXT("%s"), IndexExpression); };
			const FString Format = FString::Printf(TEXT("ue_tb_fmt_%d"), Buffer.Slot);
			Helpers += GetTypedBufferFormatConstant(Buffer.Slot) + FString::Printf(TEXT("0x%08xu;\n\n"), Buffer.DefaultFormat);
			const FString StoredValue = Buffer.bSignedWords ? TEXT("bitcast<i32>(v)") : TEXT("v");
			const FString Store = Buffer.bAtomic ? FString::Printf(TEXT("atomicStore(&%s.words[w], %s);"), *Var, *StoredValue) : FString::Printf(TEXT("%s.words[w] = %s;"), *Var, *StoredValue);

			// Component C of element I: the raw bits, and the format's fields
			Helpers += FString::Printf(TEXT(
				"fn ue_tb_bits_%d(i : u32, c : u32) -> u32 {\n"
				"  let f = %s;\n"
				"  let bits = 8u << ((f >> 3u) & 3u);\n"
				"  let o = (i * (f & 7u) + c) * bits;\n"
				"  let w = %s;\n"
				"  if (bits == 32u) { return w; }\n"
				"  return (w >> (o & 31u)) & ((1u << bits) - 1u);\n"
				"}\n\n"),
				Index, *Format, *ReadWord(TEXT("o >> 5u")));

			for (const FLoweredTypedBufferFunction& Function : Buffer.Functions)
			{
				FString Body;
				const TCHAR* Scalar = ScalarName(Function.Class);
				switch (Function.Kind)
				{
				case FLoweredTypedBufferFunction::EKind::Load:
				{
					FString Convert;
					if (Function.Class == EScalarClass::Float)
					{
						Convert =
							TEXT("    var x = 0.0;\n")
							TEXT("    if (kind == 0u) { x = select(unpack2x16float(v).x, bitcast<f32>(v), bits == 32u); }\n")
							TEXT("    else if (kind == 1u) { x = f32(v) / f32((1u << bits) - 1u); }\n")
							TEXT("    else if (kind == 2u) { let s = bitcast<i32>(v << (32u - bits)) >> (32u - bits); x = max(f32(s) / f32((1u << (bits - 1u)) - 1u), -1.0); }\n")
							TEXT("    else if (kind == 3u) { x = f32(v); }\n")
							TEXT("    else { x = f32(bitcast<i32>(v << (32u - bits)) >> (32u - bits)); }\n");
					}
					else if (Function.Class == EScalarClass::Uint)
					{
						Convert = TEXT("    let x = v;\n");
					}
					else
					{
						Convert = TEXT("    let x = select(bitcast<i32>(v << (32u - bits)) >> (32u - bits), bitcast<i32>(v), bits == 32u);\n");
					}
					const FString Default = Function.Class == EScalarClass::Float ? TEXT("vec4<f32>(0.0, 0.0, 0.0, 1.0)") : FString::Printf(TEXT("vec4<%s>(0, 0, 0, 1)"), Scalar);
					const FString Swizzle = Function.NumComponents == 4 ? TEXT("r") : (Function.NumComponents == 3 ? TEXT("r.xyz") : (Function.NumComponents == 2 ? TEXT("r.xy") : TEXT("r.x")));
					const FString ResultType = Function.NumComponents == 1 ? FString(Scalar) : FString::Printf(TEXT("vec%u<%s>"), Function.NumComponents, Scalar);
					Body = FString::Printf(TEXT(
						"fn %s(i : u32) -> %s {\n"
						"  let f = %s;\n"
						"  var r = %s;\n"
						"  if (((f >> 3u) & 3u) == 3u) {\n"
						"    let w = %s;\n"
						"    r = %s;\n"
						"    return %s;\n"
						"  }\n"
						"  let bits = 8u << ((f >> 3u) & 3u);\n"
						"  let kind = (f >> 5u) & 7u;\n"
						"  for (var c = 0u; c < (f & 7u); c++) {\n"
						"    let v = ue_tb_bits_%d(i, c);\n"
						"%s"
						"    r[c] = x;\n"
						"  }\n"
						"  if ((f & 256u) != 0u) { r = r.zyxw; }\n"
						"  return %s;\n"
						"}\n"),
						*Function.Name, *ResultType, *Format, *Default, *ReadWord(TEXT("i")),
						Function.Class == EScalarClass::Float
							? TEXT("vec4<f32>(f32(w & 1023u) / 1023.0, f32((w >> 10u) & 1023u) / 1023.0, f32((w >> 20u) & 1023u) / 1023.0, f32(w >> 30u) / 3.0)")
							: *FString::Printf(TEXT("vec4<%s>(%s(w & 1023u), %s((w >> 10u) & 1023u), %s((w >> 20u) & 1023u), %s(w >> 30u))"), Scalar, Scalar, Scalar, Scalar, Scalar),
						*Swizzle, Index, *Convert, *Swizzle);
					break;
				}
				case FLoweredTypedBufferFunction::EKind::Store:
				{
					const FString TexelType = Function.NumComponents == 1 ? FString(Scalar) : FString::Printf(TEXT("vec%u<%s>"), Function.NumComponents, Scalar);
					const FString Widen = Function.NumComponents == 1 ? FString::Printf(TEXT("vec4<%s>(t, %s(0), %s(0), %s(0))"), Scalar, Scalar, Scalar, Scalar)
						: (Function.NumComponents == 2 ? FString::Printf(TEXT("vec4<%s>(t, %s(0), %s(0))"), Scalar, Scalar, Scalar)
						: (Function.NumComponents == 3 ? FString::Printf(TEXT("vec4<%s>(t, %s(0))"), Scalar, Scalar) : FString(TEXT("t"))));
					FString Encode;
					if (Function.Class == EScalarClass::Float)
					{
						Encode =
							TEXT("    var v = 0u;\n")
							TEXT("    let x = t4[c];\n")
							TEXT("    if (kind == 0u) { v = select(pack2x16float(vec2<f32>(x, 0.0)), bitcast<u32>(x), bits == 32u); }\n")
							TEXT("    else if (kind == 1u) { v = u32(round(saturate(x) * f32((1u << bits) - 1u))); }\n")
							TEXT("    else if (kind == 2u) { v = bitcast<u32>(i32(round(clamp(x, -1.0, 1.0) * f32((1u << (bits - 1u)) - 1u)))); }\n")
							TEXT("    else if (kind == 3u) { v = u32(x); }\n")
							TEXT("    else { v = bitcast<u32>(i32(x)); }\n");
					}
					else
					{
						Encode = Function.Class == EScalarClass::Uint ? TEXT("    var v = t4[c];\n") : TEXT("    var v = bitcast<u32>(t4[c]);\n");
					}

					FString Packed;
					if (Function.Class == EScalarClass::Float)
					{
						Packed = TEXT("u32(round(saturate(t4.x) * 1023.0)) | (u32(round(saturate(t4.y) * 1023.0)) << 10u) | (u32(round(saturate(t4.z) * 1023.0)) << 20u) | (u32(round(saturate(t4.w) * 3.0)) << 30u)");
					}
					else
					{
						const TCHAR* Bits = Function.Class == EScalarClass::Uint ? TEXT("t4") : TEXT("bitcast<vec4<u32>>(t4)");
						Packed = FString::Printf(TEXT("(%s.x & 1023u) | ((%s.y & 1023u) << 10u) | ((%s.z & 1023u) << 20u) | ((%s.w & 3u) << 30u)"), Bits, Bits, Bits, Bits);
					}

					Body = FString::Printf(TEXT(
						"fn %s(i : u32, t : %s) {\n"
						"  let f = %s;\n"
						"  var t4 = %s;\n"
						"  if (((f >> 3u) & 3u) == 3u) {\n"
						"    let w = i;\n"
						"    let v = %s;\n"
						"    %s\n"
						"    return;\n"
						"  }\n"
						"  if ((f & 256u) != 0u) { t4 = t4.zyxw; }\n"
						"  let bits = 8u << ((f >> 3u) & 3u);\n"
						"  let kind = (f >> 5u) & 7u;\n"
						"  for (var c = 0u; c < (f & 7u); c++) {\n"
						"%s"
						"    let o = (i * (f & 7u) + c) * bits;\n"
						"    let w = o >> 5u;\n"
						"    if (bits == 32u) {\n"
						"      %s\n"
						"    } else {\n"
						"      let m = ((1u << bits) - 1u) << (o & 31u);\n"
						"      let old = %s;\n"
						"      let n = (old & ~m) | ((v << (o & 31u)) & m);\n"
						"      { let v = n; %s }\n"
						"    }\n"
						"  }\n"
						"}\n"),
						*Function.Name, *TexelType, *Format, *Widen, *Packed, *Store, *Encode, *Store, *ReadWord(TEXT("w")), *Store);
					break;
				}
				case FLoweredTypedBufferFunction::EKind::Size:
				{
					const FString Length = FString::Printf(TEXT("arrayLength(&%s.words)"), *Var);
					Body = FString::Printf(TEXT(
						"fn %s() -> %s {\n"
						"  let f = %s;\n"
						"  let bits = select((8u << ((f >> 3u) & 3u)) * (f & 7u), 32u, ((f >> 3u) & 3u) == 3u);\n"
						"  return %s((%s * 4u) / max(bits >> 3u, 1u));\n"
						"}\n"),
						*Function.Name, Scalar, *Format, Scalar, *Length);
					break;
				}
				}

				int32 Start = 0;
				int32 End = 0;
				if (!FindFunction(Wgsl, Function.Name, Start, End))
				{
					OutError = FString::Printf(TEXT("Tint's output has no function %s"), *Function.Name);
					return false;
				}
				Wgsl = Wgsl.Left(Start) + Body + Wgsl.Mid(End);
			}
		}

		// WGSL module-scope declarations may come in any order
		Wgsl += TEXT("\n") + Helpers;
		return true;
	}
}

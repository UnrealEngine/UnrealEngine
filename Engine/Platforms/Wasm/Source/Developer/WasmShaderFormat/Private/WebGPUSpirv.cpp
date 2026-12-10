// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebGPUSpirv.h"

namespace UE::WebGPUShaderFormat
{
	namespace SpirvOp
	{
		enum : uint32
		{
			ExecutionMode = 16,
			TypeImage = 25,
			TypePointer = 32,
			Variable = 59,
			ImageTexelPointer = 60,
			Load = 61,
			AccessChain = 65,
			InBoundsAccessChain = 66,
			Decorate = 71,
			CopyObject = 83,
			SampledImage = 86,
			ImageSampleImplicitLod = 87,
			ImageSampleExplicitLod = 88,
			ImageSampleDrefImplicitLod = 89,
			ImageSampleDrefExplicitLod = 90,
			ImageSampleProjImplicitLod = 91,
			ImageSampleProjExplicitLod = 92,
			ImageSampleProjDrefImplicitLod = 93,
			ImageSampleProjDrefExplicitLod = 94,
			ImageFetch = 95,
			ImageGather = 96,
			ImageDrefGather = 97,
			ImageRead = 98,
			ImageWrite = 99,
			Image = 100,
			ImageQueryLod = 105,
		};
	}

	static constexpr uint32 SpirvHeaderWords = 5;
	static constexpr uint32 SpirvDecorationNonWritable = 24;
	static constexpr uint32 SpirvDecorationNonReadable = 25;
	static constexpr uint32 SpirvExecutionModeEarlyFragmentTests = 9;

	template <typename FunctionType>
	static void ForEachInstruction(TConstArrayView<uint32> Spirv, FunctionType&& Function)
	{
		for (int32 Word = SpirvHeaderWords; Word < Spirv.Num();)
		{
			const uint32 Count = Spirv[Word] >> 16;
			if (Count == 0 || Word + int32(Count) > Spirv.Num())
			{
				break;
			}
			Function(Spirv[Word] & 0xFFFFu, Spirv.Slice(Word, Count), Word);
			Word += Count;
		}
	}

	FSpirvModuleInfo ScanSpirv(TConstArrayView<uint32> Spirv)
	{
		FSpirvModuleInfo Info;
		TMap<uint32, FSpirvImageType> ImageTypes;
		TMap<uint32, uint32> PointerTypes;
		TMap<uint32, uint32> ValueToVariable;
		TMap<uint32, TPair<uint32, uint32>> SampledImages;

		auto VariableOf = [&ValueToVariable](uint32 Id) -> uint32
		{
			const uint32* Found = ValueToVariable.Find(Id);
			return Found ? *Found : 0;
		};

		ForEachInstruction(Spirv, [&](uint32 Opcode, TConstArrayView<uint32> Op, int32)
		{
			switch (Opcode)
			{
			case SpirvOp::Decorate:
				if (Op.Num() >= 3)
				{
					Info.Decorations.FindOrAdd(Op[1]).Add(Op[2]);
				}
				break;
			case SpirvOp::TypeImage:
				if (Op.Num() >= 9)
				{
					ImageTypes.Add(Op[1], FSpirvImageType{ Op[3], Op[7], Op[8] });
				}
				break;
			case SpirvOp::TypePointer:
				if (Op.Num() >= 4)
				{
					PointerTypes.Add(Op[1], Op[3]);
				}
				break;
			case SpirvOp::Variable:
				if (Op.Num() >= 4)
				{
					const uint32 Variable = Op[2];
					ValueToVariable.Add(Variable, Variable);
					if (const uint32* Pointee = PointerTypes.Find(Op[1]))
					{
						if (const FSpirvImageType* Image = ImageTypes.Find(*Pointee))
						{
							Info.ImageVariables.Add(Variable, *Image);
						}
					}
				}
				break;
			case SpirvOp::Load:
			case SpirvOp::AccessChain:
			case SpirvOp::InBoundsAccessChain:
				if (Op.Num() >= 4)
				{
					if (const uint32 Variable = VariableOf(Op[3]))
					{
						ValueToVariable.Add(Op[2], Variable);
					}
				}
				break;
			case SpirvOp::CopyObject:
				if (Op.Num() >= 4)
				{
					if (const uint32 Variable = VariableOf(Op[3]))
					{
						ValueToVariable.Add(Op[2], Variable);
					}
					if (const TPair<uint32, uint32>* Pair = SampledImages.Find(Op[3]))
					{
						const TPair<uint32, uint32> Copied = *Pair;
						SampledImages.Add(Op[2], Copied);
					}
				}
				break;
			case SpirvOp::SampledImage:
				if (Op.Num() >= 5)
				{
					const TPair<uint32, uint32> Pair(VariableOf(Op[3]), VariableOf(Op[4]));
					SampledImages.Add(Op[2], Pair);
					if (Pair.Key && Pair.Value)
					{
						Info.TextureSamplerPairs.Add(Pair);
					}
				}
				break;
			case SpirvOp::Image:
				if (Op.Num() >= 4)
				{
					if (const TPair<uint32, uint32>* Pair = SampledImages.Find(Op[3]))
					{
						ValueToVariable.Add(Op[2], Pair->Key);
					}
				}
				break;
			case SpirvOp::ImageSampleImplicitLod:
			case SpirvOp::ImageSampleExplicitLod:
			case SpirvOp::ImageSampleDrefImplicitLod:
			case SpirvOp::ImageSampleDrefExplicitLod:
			case SpirvOp::ImageSampleProjImplicitLod:
			case SpirvOp::ImageSampleProjExplicitLod:
			case SpirvOp::ImageSampleProjDrefImplicitLod:
			case SpirvOp::ImageSampleProjDrefExplicitLod:
			case SpirvOp::ImageGather:
			case SpirvOp::ImageDrefGather:
			case SpirvOp::ImageQueryLod:
				if (Op.Num() >= 4)
				{
					if (const TPair<uint32, uint32>* Pair = SampledImages.Find(Op[3]))
					{
						const bool bComparison = Opcode == SpirvOp::ImageSampleDrefImplicitLod || Opcode == SpirvOp::ImageSampleDrefExplicitLod
							|| Opcode == SpirvOp::ImageSampleProjDrefImplicitLod || Opcode == SpirvOp::ImageSampleProjDrefExplicitLod || Opcode == SpirvOp::ImageDrefGather;
						const bool bImplicitLod = Opcode == SpirvOp::ImageSampleImplicitLod || Opcode == SpirvOp::ImageSampleDrefImplicitLod
							|| Opcode == SpirvOp::ImageSampleProjImplicitLod || Opcode == SpirvOp::ImageSampleProjDrefImplicitLod;
						for (const uint32 Variable : { Pair->Key, Pair->Value })
						{
							if (Variable)
							{
								FSpirvResourceUse& Use = Info.Uses.FindOrAdd(Variable);
								Use.bSampled = true;
								Use.bComparison |= bComparison;
								Use.bImplicitLod |= bImplicitLod;
							}
						}
					}
				}
				break;
			case SpirvOp::ImageFetch:
				if (Op.Num() >= 4)
				{
					if (const uint32 Variable = VariableOf(Op[3]))
					{
						Info.Uses.FindOrAdd(Variable).bFetched = true;
					}
				}
				break;
			case SpirvOp::ImageRead:
				if (Op.Num() >= 4)
				{
					if (const uint32 Variable = VariableOf(Op[3]))
					{
						Info.Uses.FindOrAdd(Variable).bRead = true;
					}
				}
				break;
			case SpirvOp::ImageWrite:
				if (Op.Num() >= 2)
				{
					if (const uint32 Variable = VariableOf(Op[1]))
					{
						Info.Uses.FindOrAdd(Variable).bWritten = true;
					}
				}
				break;
			case SpirvOp::ImageTexelPointer:
				if (Op.Num() >= 4)
				{
					if (const uint32 Variable = VariableOf(Op[3]))
					{
						FSpirvResourceUse& Use = Info.Uses.FindOrAdd(Variable);
						Use.bAtomic = Use.bRead = Use.bWritten = true;
					}
				}
				break;
			default:
				break;
			}
		});
		return Info;
	}

	void DecorateStorageImageAccess(TArray<uint32>& Spirv, const FSpirvModuleInfo& Info)
	{
		int32 InsertAt = INDEX_NONE;
		ForEachInstruction(Spirv, [&InsertAt](uint32 Opcode, TConstArrayView<uint32>, int32 Word)
		{
			if (InsertAt == INDEX_NONE && Opcode == SpirvOp::Decorate)
			{
				InsertAt = Word;
			}
		});
		if (InsertAt == INDEX_NONE)
		{
			return;
		}

		TArray<uint32> Added;
		for (const TPair<uint32, FSpirvImageType>& Pair : Info.ImageVariables)
		{
			const uint32 Variable = Pair.Key;
			if (Pair.Value.Sampled != 2 || Pair.Value.Dim == 5)
			{
				continue;
			}
			const FSpirvResourceUse* Use = Info.Uses.Find(Variable);
			const bool bRead = Use && Use->bRead;
			const bool bWritten = Use && Use->bWritten;
			if (!bRead && !Info.HasDecoration(Variable, SpirvDecorationNonReadable))
			{
				Added.Append({ (3u << 16) | SpirvOp::Decorate, Variable, SpirvDecorationNonReadable });
			}
			else if (bRead && !bWritten && !Info.HasDecoration(Variable, SpirvDecorationNonWritable))
			{
				Added.Append({ (3u << 16) | SpirvOp::Decorate, Variable, SpirvDecorationNonWritable });
			}
		}
		Spirv.Insert(Added, InsertAt);
	}

	void RemoveUnsupportedExecutionModes(TArray<uint32>& Spirv)
	{
		TArray<uint32> Out;
		Out.Reserve(Spirv.Num());
		Out.Append(Spirv.GetData(), FMath::Min<int32>(Spirv.Num(), SpirvHeaderWords));
		ForEachInstruction(Spirv, [&Out](uint32 Opcode, TConstArrayView<uint32> Op, int32)
		{
			if (Opcode == SpirvOp::ExecutionMode && Op.Num() >= 3 && Op[2] == SpirvExecutionModeEarlyFragmentTests)
			{
				return;
			}
			Out.Append(Op.GetData(), Op.Num());
		});
		Spirv = MoveTemp(Out);
	}

	const ANSICHAR* GetWgslTexelFormat(uint32 SpirvImageFormat)
	{
		switch (SpirvImageFormat)
		{
		case 1: return "rgba32float";
		case 2: return "rgba16float";
		case 3: return "r32float";
		case 4: return "rgba8unorm";
		case 5: return "rgba8snorm";
		case 6: return "rg32float";
		case 7: return "rg16float";
		case 8: return "rg11b10ufloat";
		case 9: return "r16float";
		case 10: return "rgba16unorm";
		case 11: return "rgb10a2unorm";
		case 12: return "rg16unorm";
		case 13: return "rg8unorm";
		case 14: return "r16unorm";
		case 15: return "r8unorm";
		case 16: return "rgba16snorm";
		case 17: return "rg16snorm";
		case 18: return "rg8snorm";
		case 19: return "r16snorm";
		case 20: return "r8snorm";
		case 21: return "rgba32sint";
		case 22: return "rgba16sint";
		case 23: return "rgba8sint";
		case 24: return "r32sint";
		case 25: return "rg32sint";
		case 26: return "rg16sint";
		case 27: return "rg8sint";
		case 28: return "r16sint";
		case 29: return "r8sint";
		case 30: return "rgba32uint";
		case 31: return "rgba16uint";
		case 32: return "rgba8uint";
		case 33: return "r32uint";
		case 34: return "rgb10a2uint";
		case 35: return "rg32uint";
		case 36: return "rg16uint";
		case 37: return "rg8uint";
		case 38: return "r16uint";
		case 39: return "r8uint";
		default: return "";
		}
	}
}

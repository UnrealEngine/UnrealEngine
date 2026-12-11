// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "MIR/MIRExtern.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRValues.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Function.h"

// A small interpreter of the linked instruction lists of a MIR module, for tests. It follows HLSL scoping
// rules: a value can only be read after it is evaluated and while the block evaluating it is executing. That verifies
// both the semantics of the module and that the analyzer placed every instruction in a block where it can legally run.
namespace UE::MIRTests
{
	// The value of an instruction: the scalars of its leaf components, one after the other. Aggregates and tuples store
	// their components in order.
	using FComponents = TArray<double, TInlineAllocator<4>>;

	inline int32 GetNumScalars(const MIR::FType& Type)
	{
		if (Type.IsCompound())
		{
			int32 NumScalars = 0;
			for (int32 Index = 0; Index < Type.GetNumComponents(); ++Index)
			{
				NumScalars += GetNumScalars(Type.GetComponentType(Index));
			}
			return NumScalars;
		}
		return Type.IsPrimitive() ? Type.GetPrimitive().NumComponents() : 1;
	}

	// Executes the linked instruction lists of an entry point.
	class FInterpreter
	{
	public:
		FInterpreter(const MIR::FModule& InModule, int32 InEntryPointIndex)
			: Module(InModule)
			, EntryPointIndex(InEntryPointIndex)
		{
		}

		// Values given to instructions instead of executing them, e.g. the inputs of the code under test. The instructions
		// must still be evaluated where they can be read.
		TMap<const MIR::FValue*, FComponents> Overrides;

		// The default value of a primitive uniform, which the frontend that declared it knows (MIR uniforms have none).
		// A uniform without one is an error.
		TFunction<const MIR::FValue*(const MIR::FPrimitiveUniformRef*)> GetUniformDefault;

		// Whether a texture read returns a value made from its texture, mode, coordinates and mip operands instead of zero:
		// equal reads return equal values, and reads differing in any of those return different ones, so a test can tell
		// which texture a value was sampled from, where and how.
		bool bDistinguishTextureReads = false;

		// How many times each user function and extern ran in the last run, by name.
		const TMap<FString, int32>& GetNumRuns() const
		{
			return NumRuns;
		}

		// Returns the value of the only output. Returns false and sets OutError on failure.
		bool Run(TArray<double>& OutValue, FString& OutError)
		{
			TArray<TArray<double>> OutputValues;
			if (!RunOutputs(OutputValues, OutError))
			{
				return false;
			}
			OutValue = MoveTemp(OutputValues[0]);
			return true;
		}

		// Returns the output values, ordered by name. Returns false and sets OutError on failure.
		bool RunOutputs(TArray<TArray<double>>& OutValues, FString& OutError)
		{
			Values.Reset();
			LoopIterations.Reset();
			Outputs.Reset();
			NumCallsRun = 0;
			NumRuns.Reset();
			Error.Reset();

			ExecuteBlock(Module.GetEntryPoint(EntryPointIndex).RootBlock, [] {});
			if (Error.IsEmpty() && Outputs.IsEmpty())
			{
				Error = TEXT("The entry point did not set its output.");
			}
			if (!Error.IsEmpty())
			{
				OutError = Error;
				return false;
			}

			Algo::SortBy(Outputs, &TPair<FString, FComponents>::Key);
			OutValues.Reset();
			for (const TPair<FString, FComponents>& Output : Outputs)
			{
				OutValues.Emplace(Output.Value);
			}
			return true;
		}

	private:
		const MIR::FModule& Module;
		int32 EntryPointIndex;

		// Values of the instructions evaluated by the blocks currently executing.
		TMap<const MIR::FValue*, FComponents> Values;

		struct FLoopIteration
		{
			FComponents Value;
			int64 Index;
		};

		// Keyed by iteration value.
		TMap<const MIR::FValue*, FLoopIteration> LoopIterations;

		int32 NumCallsRun = 0;

		TMap<FString, int32> NumRuns;

		TArray<TPair<FString, FComponents>> Outputs;

		FString Error;

		void Fail(FString Message)
		{
			if (Error.IsEmpty())
			{
				Error = MoveTemp(Message);
			}
		}

		// Preshader values are evaluated on the CPU, they are linked but never lowered to HLSL.
		static bool IsPreshaderEvaluated(const MIR::FInstruction* Instr)
		{
			return Instr->HasFlags(MIR::EValueFlags::Preshader) && !Instr->HasFlags(MIR::EValueFlags::TrivialTailSwizzle);
		}

		static MIR::EScalarKind GetScalarKind(const MIR::FValue* Value)
		{
			return Value->Type.GetPrimitive().ScalarKind;
		}

		static double ConvertToScalarKind(double X, MIR::EScalarKind Kind)
		{
			switch (Kind)
			{
				case MIR::EScalarKind::Boolean: return X != 0.0 ? 1.0 : 0.0;
				case MIR::EScalarKind::Integer: return FMath::TruncToDouble(X);
				case MIR::EScalarKind::Float: return static_cast<double>(static_cast<float>(X));
				default: return X;
			}
		}

		// Values evaluated by Block are discarded when it ends, after BeforeScopeExit runs.
		void ExecuteBlock(const MIR::FBlock& Block, TFunctionRef<void()> BeforeScopeExit)
		{
			TArray<const MIR::FInstruction*, TInlineAllocator<16>> EvaluatedInstructions;
			for (const MIR::FInstruction* Instr = Block.Instructions; Instr && Error.IsEmpty(); Instr = Instr->GetNext(EntryPointIndex))
			{
				if (IsPreshaderEvaluated(Instr))
				{
					continue;
				}
				FComponents Value = Execute(Instr);
				Values.Add(Instr, MoveTemp(Value));
				EvaluatedInstructions.Add(Instr);
			}

			if (Error.IsEmpty())
			{
				BeforeScopeExit();
			}

			for (const MIR::FInstruction* Instr : EvaluatedInstructions)
			{
				Values.Remove(Instr);
			}
		}

		FComponents Read(const MIR::FValue* Value)
		{
			if (const FComponents* Found = Values.Find(Value))
			{
				return *Found;
			}

			if (const MIR::FConstant* Constant = Value->As<MIR::FConstant>(); Constant && Constant->Type.IsString())
			{
				Fail(TEXT("A string has no value."));
				return {};
			}
			if (const MIR::FConstant* Constant = Value->As<MIR::FConstant>())
			{
				switch (GetScalarKind(Constant))
				{
					case MIR::EScalarKind::Boolean: return { Constant->Boolean ? 1.0 : 0.0 };
					case MIR::EScalarKind::Integer: return { static_cast<double>(Constant->Integer) };
					case MIR::EScalarKind::Float: return { static_cast<double>(Constant->Float) };
					case MIR::EScalarKind::Double: return { Constant->Double };
					default: break;
				}
			}

			if (const MIR::FPrimitiveUniformRef* Uniform = Value->As<MIR::FPrimitiveUniformRef>())
			{
				const MIR::FValue* Default = GetUniformDefault ? GetUniformDefault(Uniform) : nullptr;
				if (!Default)
				{
					Fail(TEXT("A uniform has no default value."));
					return {};
				}
				return Read(Default);
			}

			// Preshader and constant instructions don't depend on anything the GPU evaluates, so evaluate them on the spot.
			const MIR::FInstruction* Instr = MIR::AsInstruction(Value);
			if (Instr && (IsPreshaderEvaluated(Instr) || Instr->IsConstant()))
			{
				return Execute(Instr);
			}

			Fail(FString::Printf(TEXT("A %s is read before it is evaluated, or outside of the block evaluating it."), MIR::LexToString(Value->Kind)));
			return { 0.0 };
		}

		// Reads the component with given index, broadcasting scalars. A value that was not evaluated, e.g. an attribute
		// that isn't live, has no components and reads zero.
		double GetComponent(const FComponents& Components, int32 Index)
		{
			if (Components.Num() <= 1)
			{
				return Components.IsEmpty() ? 0.0 : Components[0];
			}
			if (!Components.IsValidIndex(Index))
			{
				Fail(FString::Printf(TEXT("Component %d is read from a value of %d components."), Index, Components.Num()));
				return 0.0;
			}
			return Components[Index];
		}

		// A value derived from what the texture read reads.
		FComponents MakeTextureReadValue(const MIR::FTextureRead* TextureRead, TConstArrayView<FComponents> Operands)
		{
			const MIR::FTextureUniformRef* Texture = TextureRead->TextureUniform->As<MIR::FTextureUniformRef>();
			const MIR::FTextureUniformId Uniform = Texture ? Texture->Analysis_Uniform : MIR::FTextureUniformId();
			uint32 Hash = HashCombine(HashCombine(GetTypeHash(Uniform.Table.Index), GetTypeHash(Uniform.Index)), GetTypeHash(static_cast<uint32>(TextureRead->Mode)));
			for (const FComponents& Operand : Operands)
			{
				Hash = HashCombine(Hash, GetTypeHash(Operand.Num()));
				for (const double Scalar : Operand)
				{
					Hash = HashCombine(Hash, GetTypeHash(Scalar));
				}
			}

			// Each component differs, and none is zero, the value of a read that isn't distinguished.
			FComponents Result;
			for (int32 Index = 0; Index < GetNumScalars(TextureRead->Type); ++Index)
			{
				Result.Add(static_cast<double>((HashCombine(Hash, GetTypeHash(Index)) & 0xFFFF) + 1) / 65537.0);
			}
			return Result;
		}

		double Dot(const FComponents& A, const FComponents& B, int32 NumComponents)
		{
			double Sum = 0.0;
			for (int32 Index = 0; Index < NumComponents; ++Index)
			{
				Sum += GetComponent(A, Index) * GetComponent(B, Index);
			}
			return Sum;
		}

		static int64 ToInt(double X)
		{
			return static_cast<int64>(X);
		}

		FComponents ExecuteOperator(const MIR::FOperator* Operator)
		{
			const MIR::FValue* Args[] = { Operator->AArg, Operator->BArg, Operator->CArg };
			FComponents ArgValues[3];
			for (int32 ArgIndex = 0; ArgIndex < MIR::GetOperatorArity(Operator->Op); ++ArgIndex)
			{
				ArgValues[ArgIndex] = Read(Args[ArgIndex]);
			}

			const MIR::EScalarKind ResultKind = GetScalarKind(Operator);
			const int32 NumArgComponents = Operator->AArg->Type.IsPrimitive() ? Operator->AArg->Type.GetPrimitive().NumComponents() : 1;

			// Operators reducing their arguments, or mixing their components.
			switch (Operator->Op)
			{
				case MIR::UO_Length:
					return { ConvertToScalarKind(FMath::Sqrt(Dot(ArgValues[0], ArgValues[0], NumArgComponents)), ResultKind) };

				case MIR::BO_Dot:
					return { ConvertToScalarKind(Dot(ArgValues[0], ArgValues[1], NumArgComponents), ResultKind) };

				case MIR::BO_Distance:
				{
					FComponents Difference;
					for (int32 Index = 0; Index < NumArgComponents; ++Index)
					{
						Difference.Add(GetComponent(ArgValues[0], Index) - GetComponent(ArgValues[1], Index));
					}
					return { ConvertToScalarKind(FMath::Sqrt(Dot(Difference, Difference, NumArgComponents)), ResultKind) };
				}

				case MIR::UO_Normalize:
				{
					const double Length = FMath::Sqrt(Dot(ArgValues[0], ArgValues[0], NumArgComponents));
					FComponents Result;
					for (int32 Index = 0; Index < NumArgComponents; ++Index)
					{
						Result.Add(ConvertToScalarKind(GetComponent(ArgValues[0], Index) / Length, ResultKind));
					}
					return Result;
				}

				case MIR::BO_Cross:
				{
					const FComponents& A = ArgValues[0];
					const FComponents& B = ArgValues[1];
					return {
						ConvertToScalarKind(GetComponent(A, 1) * GetComponent(B, 2) - GetComponent(A, 2) * GetComponent(B, 1), ResultKind),
						ConvertToScalarKind(GetComponent(A, 2) * GetComponent(B, 0) - GetComponent(A, 0) * GetComponent(B, 2), ResultKind),
						ConvertToScalarKind(GetComponent(A, 0) * GetComponent(B, 1) - GetComponent(A, 1) * GetComponent(B, 0), ResultKind),
					};
				}

				default:
					break;
			}

			FComponents Result;
			const int32 NumComponents = Operator->Type.GetPrimitive().NumComponents();
			for (int32 Index = 0; Index < NumComponents; ++Index)
			{
				const double A = GetComponent(ArgValues[0], Index);
				const double B = GetComponent(ArgValues[1], Index);
				const double C = GetComponent(ArgValues[2], Index);
				double R = 0.0;
				switch (Operator->Op)
				{
					case MIR::UO_Negate: R = -A; break;
					case MIR::UO_Not: R = A == 0.0; break;
					case MIR::UO_BitwiseNot: R = static_cast<double>(~ToInt(A)); break;
					case MIR::UO_Abs: R = FMath::Abs(A); break;
					case MIR::UO_Ceil: R = FMath::CeilToDouble(A); break;
					case MIR::UO_Floor: R = FMath::FloorToDouble(A); break;
					case MIR::UO_Frac: R = A - FMath::FloorToDouble(A); break;
					// Halves round up, like the constant folding of the emitter.
					case MIR::UO_Round: R = FMath::FloorToDouble(A + 0.5); break;
					case MIR::UO_Truncate: R = FMath::TruncToDouble(A); break;
					case MIR::UO_Saturate: R = FMath::Clamp(A, 0.0, 1.0); break;
					case MIR::UO_Sign: R = A < 0.0 ? -1.0 : (A > 0.0 ? 1.0 : 0.0); break;
					case MIR::UO_Sqrt: R = FMath::Sqrt(A); break;
					case MIR::UO_Rsqrt: R = 1.0 / FMath::Sqrt(A); break;
					case MIR::UO_Reciprocal: R = 1.0 / A; break;
					case MIR::UO_Sin: R = FMath::Sin(A); break;
					case MIR::UO_Cos: R = FMath::Cos(A); break;
					case MIR::UO_Tan: R = FMath::Tan(A); break;
					case MIR::UO_Exponential: R = FMath::Exp(A); break;
					case MIR::UO_Exponential2: R = FMath::Pow(2.0, A); break;
					case MIR::UO_Logarithm: R = FMath::Loge(A); break;
					case MIR::UO_Logarithm2: R = FMath::Log2(A); break;
					case MIR::BO_Equals: R = A == B; break;
					case MIR::BO_NotEquals: R = A != B; break;
					case MIR::BO_GreaterThan: R = A > B; break;
					case MIR::BO_GreaterThanOrEquals: R = A >= B; break;
					case MIR::BO_LessThan: R = A < B; break;
					case MIR::BO_LessThanOrEquals: R = A <= B; break;
					case MIR::BO_And: R = A != 0.0 && B != 0.0; break;
					case MIR::BO_Or: R = A != 0.0 || B != 0.0; break;
					case MIR::BO_Add: R = A + B; break;
					case MIR::BO_Subtract: R = A - B; break;
					case MIR::BO_Multiply: R = A * B; break;
					case MIR::BO_Divide:
					case MIR::BO_DivideFast: R = A / B; break;
					case MIR::BO_Modulo:
					case MIR::BO_Fmod: R = FMath::Fmod(A, B); break;
					case MIR::BO_BitwiseAnd: R = static_cast<double>(ToInt(A) & ToInt(B)); break;
					case MIR::BO_BitwiseOr: R = static_cast<double>(ToInt(A) | ToInt(B)); break;
					case MIR::BO_BitwiseXor: R = static_cast<double>(ToInt(A) ^ ToInt(B)); break;
					// Like HLSL, shifts read the low five bits of the count.
					case MIR::BO_BitShiftLeft: R = static_cast<double>(static_cast<int32>(ToInt(A)) << (ToInt(B) & 31)); break;
					case MIR::BO_BitShiftRight: R = static_cast<double>(static_cast<int32>(ToInt(A)) >> (ToInt(B) & 31)); break;
					case MIR::BO_Max: R = FMath::Max(A, B); break;
					case MIR::BO_Min: R = FMath::Min(A, B); break;
					case MIR::BO_Pow: R = FMath::Pow(A, B); break;
					case MIR::BO_Step: R = B >= A ? 1.0 : 0.0; break;
					case MIR::BO_ATan2: R = FMath::Atan2(A, B); break;
					case MIR::TO_Clamp: R = FMath::Clamp(A, B, C); break;
					case MIR::TO_Lerp: R = A + C * (B - A); break;
					case MIR::TO_Select: R = A != 0.0 ? B : C; break;
					case MIR::TO_Smoothstep:
					{
						const double T = FMath::Clamp((C - A) / (B - A), 0.0, 1.0);
						R = T * T * (3.0 - 2.0 * T);
						break;
					}
					default:
						Fail(FString::Printf(TEXT("Operator %s is not supported by the test interpreter."), MIR::LexToString(Operator->Op)));
						break;
				}
				Result.Add(ConvertToScalarKind(R, ResultKind));
			}
			return Result;
		}

		FComponents Execute(const MIR::FInstruction* Instr)
		{
			if (const FComponents* Override = Overrides.Find(Instr))
			{
				return *Override;
			}

			switch (Instr->Kind)
			{
				case MIR::VK_Nop:
					return {};

				case MIR::VK_RootOutput:
				{
					const MIR::FRootOutput* Output = static_cast<const MIR::FRootOutput*>(Instr);
					Outputs.Emplace(Output->Name.ToString(), Read(Output->Arg));
					return {};
				}

				case MIR::VK_Composite:
				{
					const MIR::FComposite* Composite = static_cast<const MIR::FComposite*>(Instr);
					FComponents Result;

					// Components of aggregates and tuples that aren't live are left zero, as their values are never evaluated.
					if (Composite->Type.IsCompound())
					{
						TConstArrayView<MIR::FValue*> Components = Composite->GetComponents();
						for (int32 Index = 0; Index < Components.Num(); ++Index)
						{
							const FComponents Component = Components[Index] && Composite->IsComponentLive(Index, EntryPointIndex) ? Read(Components[Index]) : FComponents{};
							const int32 NumScalars = GetNumScalars(Composite->Type.GetComponentType(Index));
							for (int32 ScalarIndex = 0; ScalarIndex < NumScalars; ++ScalarIndex)
							{
								Result.Add(GetComponent(Component, ScalarIndex));
							}
						}
						return Result;
					}

					for (const MIR::FValue* Component : Composite->GetComponents())
					{
						for (double X : Read(Component))
						{
							Result.Add(ConvertToScalarKind(X, GetScalarKind(Instr)));
						}
					}
					return Result;
				}

				case MIR::VK_Operator:
					return ExecuteOperator(static_cast<const MIR::FOperator*>(Instr));

				case MIR::VK_Subscript:
				{
					const MIR::FSubscript* Subscript = static_cast<const MIR::FSubscript*>(Instr);
					const MIR::FType ArgType = Subscript->Arg->Type;
					if (ArgType.IsCompound())
					{
						int32 Offset = 0;
						for (int32 Index = 0; Index < Subscript->Index; ++Index)
						{
							Offset += GetNumScalars(ArgType.GetComponentType(Index));
						}
						const FComponents Arg = Read(Subscript->Arg);
						FComponents Result;
						for (int32 ScalarIndex = 0; ScalarIndex < GetNumScalars(Subscript->Type); ++ScalarIndex)
						{
							Result.Add(GetComponent(Arg, Offset + ScalarIndex));
						}
						return Result;
					}
					return { GetComponent(Read(Subscript->Arg), Subscript->Index) };
				}

				case MIR::VK_Scalar:
					return { ConvertToScalarKind(GetComponent(Read(static_cast<const MIR::FScalar*>(Instr)->Arg), 0), GetScalarKind(Instr)) };

				case MIR::VK_PrecisionCast:
					return Read(static_cast<const MIR::FPrecisionCast*>(Instr)->Arg);

				case MIR::VK_SideEffect:
					return Read(static_cast<const MIR::FSideEffect*>(Instr)->PassthroughValue);

				case MIR::VK_StageSwitch:
					return Read(static_cast<const MIR::FStageSwitch*>(Instr)->Args[Module.GetEntryPoint(EntryPointIndex).Stage]);

				// A single pixel has no neighbors, so every value is constant across the screen.
				case MIR::VK_PartialDerivative:
				{
					FComponents Result;
					Result.Init(0.0, Read(static_cast<const MIR::FPartialDerivative*>(Instr)->Arg).Num());
					return Result;
				}

				// User functions are opaque to the interpreter, which models them as having a side effect: a call returns the
				// number of calls run so far, so where and how many times it runs shows in the result.
				case MIR::VK_Call:
				{
					const MIR::FCall* Call = static_cast<const MIR::FCall*>(Instr);
					for (int32 ArgumentIndex = 0; ArgumentIndex < Call->NumArguments; ++ArgumentIndex)
					{
						Read(Call->Arguments[ArgumentIndex]);
					}
					++NumCallsRun;
					++NumRuns.FindOrAdd(FString(Call->Function->Name));
					FComponents Result;
					Result.Init((double)NumCallsRun, GetNumScalars(Call->Type));
					return Result;
				}

				// Externs are engine code, e.g. the texture streaming markup, which tests run none of, so they read zero.
				// Reading their primitive arguments still checks their placement, and their runs are counted.
				case MIR::VK_Extern:
				{
					const MIR::FExtern* Extern = static_cast<const MIR::FExtern*>(Instr);
					for (const MIR::FValue* Argument : Extern->GetArguments())
					{
						if (Argument && Argument->Type.IsPrimitive())
						{
							Read(Argument);
						}
					}
					++NumRuns.FindOrAdd(FString(Extern->GetInfo().Name));
					FComponents Result;
					Result.Init(0.0, Instr->Type.IsPrimitive() ? GetNumScalars(Instr->Type) : 0);
					return Result;
				}

				// Test textures are never bound, so samples read zero unless bDistinguishTextureReads. Reading the operands
				// still checks their placement.
				case MIR::VK_TextureRead:
				{
					const MIR::FTextureRead* TextureRead = static_cast<const MIR::FTextureRead*>(Instr);
					TArray<FComponents, TInlineAllocator<4>> Operands;
					for (const MIR::FValue* Operand : { TextureRead->TexCoord, TextureRead->MipValue, TextureRead->TexCoordDdx, TextureRead->TexCoordDdy })
					{
						Operands.Add(Operand ? Read(Operand) : FComponents{});
					}
					if (bDistinguishTextureReads)
					{
						return MakeTextureReadValue(TextureRead, Operands);
					}
					FComponents Result;
					Result.Init(0.0, GetNumScalars(TextureRead->Type));
					return Result;
				}

				case MIR::VK_Branch:
				{
					const MIR::FBranch* Branch = static_cast<const MIR::FBranch*>(Instr);
					const bool bCondition = GetComponent(Read(Branch->ConditionArg), 0) != 0.0;
					FComponents Result;
					ExecuteBlock(bCondition ? Branch->TrueBlock[EntryPointIndex] : Branch->FalseBlock[EntryPointIndex], [this, Branch, bCondition, &Result]
					{
						Result = Read(bCondition ? Branch->TrueArg : Branch->FalseArg);
					});
					return Result;
				}

				case MIR::VK_Switch:
				{
					MIR::FSwitch const* Switch = static_cast<MIR::FSwitch const*>(Instr);
					// Compared as read, as a double, so that a selector out of the range of int64 selects the default.
					const double Selector = GetComponent(Read(Switch->GetSelector()), 0);
					const int32 UseIndex = Selector >= 0.0 && Selector < Switch->NumCases ? Switch->GetCaseUseIndex(static_cast<int32>(Selector)) : MIR::FSwitch::DefaultUseIndex;
					FComponents Result;
					ExecuteBlock(Switch->GetArmBlock(EntryPointIndex, UseIndex), [this, Switch, UseIndex, &Result]
					{
						Result = Read(Switch->GetUses()[UseIndex]);
					});
					return Result;
				}

				case MIR::VK_LoopIterationValue:
				case MIR::VK_LoopIterationIndex:
				{
					const MIR::FValue* IterationValue = Instr->IsA(MIR::VK_LoopIterationValue) ? Instr : static_cast<const MIR::FLoopIterationIndex*>(Instr)->IterationValueArg;
					const FLoopIteration* Iteration = LoopIterations.Find(IterationValue);
					if (!Iteration)
					{
						Fail(TEXT("A loop iteration value or index is evaluated outside of its loop."));
						return { 0.0 };
					}
					return Instr->IsA(MIR::VK_LoopIterationValue) ? Iteration->Value : FComponents{ static_cast<double>(Iteration->Index) };
				}

				case MIR::VK_Loop:
				{
					const MIR::FLoop* Loop = static_cast<const MIR::FLoop*>(Instr);
					FLoopIteration Iteration{ Read(Loop->InitArg), 0 };

					// Bounded so that a broken count can't hang the test.
					const int64 Count = FMath::Min(static_cast<int64>(GetComponent(Read(Loop->CountArg), 0)), int64(1) << 16);
					for (; Iteration.Index < Count && Error.IsEmpty(); ++Iteration.Index)
					{
						LoopIterations.Add(Loop->IterationValueArg, Iteration);
						FComponents Next;
						bool bContinue = true;
						ExecuteBlock(Loop->BodyBlock[EntryPointIndex], [this, Loop, &Next, &bContinue]
						{
							Next = Read(Loop->NextArg);
							bContinue = !Loop->ConditionArg || GetComponent(Read(Loop->ConditionArg), 0) != 0.0;
						});
						Iteration.Value = MoveTemp(Next);
						if (!bContinue)
						{
							break;
						}
					}
					LoopIterations.Remove(Loop->IterationValueArg);
					return Iteration.Value;
				}

				default:
					Fail(FString::Printf(TEXT("%s is not supported by the test interpreter."), MIR::LexToString(Instr->Kind)));
					return { 0.0 };
			}
		}
	};
} // namespace UE::MIRTests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

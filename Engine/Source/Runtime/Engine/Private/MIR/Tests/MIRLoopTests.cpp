// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialParameters.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "MIR/Tests/MIRTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// These tests build loops with the core emitter, analyze them, and run the resulting linked instruction lists through a
// small interpreter that follows HLSL scoping rules: a value can only be read after it is evaluated and while the block
// evaluating it is executing. That verifies both the loop semantics and that the analyzer placed every instruction in a
// block where it can legally run. Where values are placed is also checked on the module dump.
namespace UE::MIRLoopTests
{
	using namespace UE::MIRTests;
	using FValueRef = MIR::FValueRef;
	using FBuildFunction = TFunction<FValueRef(FTestEmitter&)>;
	using FComponents = TArray<double, TInlineAllocator<4>>;

	static const TCHAR* TestOutputName = TEXT("LoopTest");

	// Executes the linked instruction lists of an entry point.
	class FInterpreter
	{
	public:
		FInterpreter(const MIR::FModule& InModule, int32 InEntryPointIndex)
			: Module(InModule)
			, EntryPointIndex(InEntryPointIndex)
		{
		}

		// Executes the entry point and returns the value of its only output. Returns false and sets OutError on failure.
		bool Run(TArray<double>& OutValue, FString& OutError)
		{
			ExecuteBlock(Module.GetEntryPoint(EntryPointIndex).RootBlock, [] {});
			if (Error.IsEmpty() && !Output.IsSet())
			{
				Error = TEXT("The entry point did not set its output.");
			}
			if (!Error.IsEmpty())
			{
				OutError = Error;
				return false;
			}
			OutValue = TArray<double>(*Output);
			return true;
		}

	private:
		const MIR::FModule& Module;
		int32 EntryPointIndex;

		// Values of the instructions evaluated by the blocks currently executing.
		TMap<const MIR::FValue*, FComponents> Values;

		// The current iteration of a running loop.
		struct FLoopIteration
		{
			FComponents Value;
			int64 Index;
		};

		// Current iteration of each loop currently running, by iteration value.
		TMap<const MIR::FValue*, FLoopIteration> LoopIterations;

		// The number of user function calls run so far (see VK_Call).
		int32 NumCallsRun = 0;

		TOptional<FComponents> Output;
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

		// Executes the instructions in Block. Values evaluated by it are discarded when the block ends, after BeforeScopeExit runs.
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

			if (const MIR::FPrimitiveUniform* Uniform = Value->As<MIR::FPrimitiveUniform>())
			{
				return Read(Uniform->DefaultConstant);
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

		// Reads the component with given index, broadcasting scalars.
		static double GetComponent(const FComponents& Components, int32 Index)
		{
			return Components.IsEmpty() ? 0.0 : Components[FMath::Min(Index, Components.Num() - 1)];
		}

		// Returns the number of components of a value of given type. Aggregates store their attributes one after the other.
		static int32 GetNumComponents(const MIR::FType& Type)
		{
			if (const MIR::FAggregate* Aggregate = Type.AsAggregate())
			{
				int32 NumComponents = 0;
				for (const MIR::FAggregateAttribute& Attribute : Aggregate->Attributes)
				{
					NumComponents += GetNumComponents(Attribute.Type);
				}
				return NumComponents;
			}
			return Type.IsPrimitive() ? Type.GetPrimitive().NumComponents() : 1;
		}

		FComponents ExecuteOperator(const MIR::FOperator* Operator)
		{
			const MIR::FValue* Args[] = { Operator->AArg, Operator->BArg, Operator->CArg };
			FComponents ArgValues[3];
			for (int32 ArgIndex = 0; ArgIndex < MIR::GetOperatorArity(Operator->Op); ++ArgIndex)
			{
				ArgValues[ArgIndex] = Read(Args[ArgIndex]);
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
					case MIR::UO_Abs: R = FMath::Abs(A); break;
					case MIR::UO_Floor: R = FMath::FloorToDouble(A); break;
					case MIR::UO_Frac: R = A - FMath::FloorToDouble(A); break;
					case MIR::UO_Saturate: R = FMath::Clamp(A, 0.0, 1.0); break;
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
					case MIR::BO_Max: R = FMath::Max(A, B); break;
					case MIR::BO_Min: R = FMath::Min(A, B); break;
					case MIR::TO_Clamp: R = FMath::Clamp(A, B, C); break;
					case MIR::TO_Lerp: R = A + C * (B - A); break;
					case MIR::TO_Select: R = A != 0.0 ? B : C; break;
					default:
						Fail(FString::Printf(TEXT("Operator %s is not supported by the test interpreter."), MIR::LexToString(Operator->Op)));
						break;
				}
				Result.Add(ConvertToScalarKind(R, GetScalarKind(Operator)));
			}
			return Result;
		}

		FComponents Execute(const MIR::FInstruction* Instr)
		{
			switch (Instr->Kind)
			{
				case MIR::VK_Nop:
					return {};

				case MIR::VK_RootOutput:
					Output = Read(static_cast<const MIR::FRootOutput*>(Instr)->Arg);
					return {};

				case MIR::VK_Composite:
				{
					const MIR::FComposite* Composite = static_cast<const MIR::FComposite*>(Instr);
					FComponents Result;

					// Attributes that aren't live are left zero, as their values are never evaluated.
					if (const MIR::FAggregate* Aggregate = Composite->Type.AsAggregate())
					{
						TConstArrayView<MIR::FValue*> Attributes = Composite->GetComponents();
						for (int32 Index = 0; Index < Attributes.Num(); ++Index)
						{
							const FComponents Attribute = Attributes[Index] && Composite->IsComponentLive(Index, EntryPointIndex) ? Read(Attributes[Index]) : FComponents{};
							for (int32 ComponentIndex = 0; ComponentIndex < GetNumComponents(Aggregate->Attributes[Index].Type); ++ComponentIndex)
							{
								Result.Add(GetComponent(Attribute, ComponentIndex));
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
					if (const MIR::FAggregate* Aggregate = Subscript->Arg->Type.AsAggregate())
					{
						int32 Offset = 0;
						for (int32 Index = 0; Index < Subscript->Index; ++Index)
						{
							Offset += GetNumComponents(Aggregate->Attributes[Index].Type);
						}
						const FComponents Arg = Read(Subscript->Arg);
						FComponents Result;
						for (int32 ComponentIndex = 0; ComponentIndex < GetNumComponents(Subscript->Type); ++ComponentIndex)
						{
							Result.Add(GetComponent(Arg, Offset + ComponentIndex));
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
					FComponents Result;
					Result.Init((double)NumCallsRun, GetNumComponents(Call->Type));
					return Result;
				}

				// The test texture is never bound, so samples read zero. Reading the arguments still checks their placement.
				case MIR::VK_TextureRead:
				{
					const MIR::FTextureRead* TextureRead = static_cast<const MIR::FTextureRead*>(Instr);
					Read(TextureRead->TexCoord);
					if (TextureRead->MipValue)
					{
						Read(TextureRead->MipValue);
					}
					FComponents Result;
					Result.Init(0.0, GetNumComponents(TextureRead->Type));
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

	struct FResult
	{
		// Errors reported by the module, if it failed.
		TArray<FString> Errors;

		// The value the interpreter computed for the test output, if the module succeeded.
		TArray<double> Value;

		// Set when the interpreter could not run the module.
		FString InterpreterError;

		// The dump of the module, if it succeeded.
		FString Dump;

		bool Succeeded() const { return Errors.IsEmpty(); }
	};

	// Builds a module whose pixel entry point only outputs the value Build returns, analyzes it, and runs the entry point.
	// TextureMaterial references the texture the texture cases sample.
	static FResult Run(UMaterialInterface& TextureMaterial, bool bCompatibilityMode, const FBuildFunction& Build)
	{
		FResult Result;

		FTestModule Test;
		Test.MaterialInterface = &TextureMaterial;
		int32 EntryPointIndex = INDEX_NONE;
		const bool bSucceeded = Test.Build(bCompatibilityMode, [&Build, &EntryPointIndex](FTestEmitter& Em)
		{
			const FValueRef Value = Build(Em);
			EntryPointIndex = Em.GetStageEntryPoint(MIR::Stage_Pixel);
			if (Value && !Value.IsInvalid())
			{
				Em.RootOutput(EntryPointIndex, TestOutputName, Value);
			}
		});
		if (!bSucceeded)
		{
			Result.Errors = MoveTemp(Test.Errors);
			return Result;
		}

		FInterpreter Interpreter{ Test.Module, EntryPointIndex };
		Interpreter.Run(Result.Value, Result.InterpreterError);
		Result.Dump = Test.Dump();
		return Result;
	}

	struct FTestCase
	{
		const TCHAR* Name;
		FBuildFunction Build;

		// The expected output value, one entry per component. Empty when the module is expected to fail.
		TArray<double> Expected;

		// A substring of the error the module is expected to fail with.
		const TCHAR* ExpectedError = nullptr;

		// The minimum number of loops expected in the dump.
		int32 MinNumLoops = 0;

		// A substring expected in the dump.
		const TCHAR* ExpectedDump = nullptr;

		// Substrings expected to appear in this order in the dump.
		TArray<const TCHAR*> ExpectedDumpOrder;

		// A substring that must not appear in the dump, e.g. a constant only used by attributes that aren't live.
		const TCHAR* UnexpectedDump = nullptr;

		// A substring no error of a failing module may contain, e.g. an error caused by another one.
		const TCHAR* UnexpectedError = nullptr;
	};

	// Shorthands keeping the test graphs readable.
	static FValueRef Float(FTestEmitter& Em, float X) { return Em.ConstantFloat(X); }
	static FValueRef Int(FTestEmitter& Em, int32 X) { return Em.ConstantInt(X); }
	static FValueRef ToFloat(FTestEmitter& Em, FValueRef Value) { return Em.CastToFloat(Value, 1); }
	static FValueRef Sub(FTestEmitter& Em, FValueRef A, FValueRef B) { return Em.Operator(MIR::BO_Subtract, A, B); }
	static FValueRef IsEven(FTestEmitter& Em, FValueRef IntValue) { return Em.Operator(MIR::BO_Equals, Em.Operator(MIR::BO_Modulo, IntValue, Int(Em, 2)), Int(Em, 0)); }
	static FValueRef Uniform(FTestEmitter& Em, const TCHAR* Name, float Default) { return Em.NamedPrimitiveUniform(FName(Name), Float(Em, Default)); }

	// A small aggregate for the tests, with a float A, a float3 B and a float C.
	static const MIR::FAggregate* GetTestAggregate()
	{
		static MIR::FAggregateAttribute Attributes[] = {
			{ .Name = TEXT("A"), .Type = MIR::FType::MakeFloatScalar() },
			{ .Name = TEXT("B"), .Type = MIR::FType::MakeFloatVector(3) },
			{ .Name = TEXT("C"), .Type = MIR::FType::MakeFloatScalar() },
		};
		static const MIR::FAggregate Aggregate = MIR::FAggregate::Declare(TEXT("LoopTestAggregate"), Attributes);
		return &Aggregate;
	}

	static FValueRef MakeTestAggregate(FTestEmitter& Em, FValueRef A, FValueRef B, FValueRef C)
	{
		const FValueRef Attributes[] = { A, B, C };
		return Em.Aggregate(GetTestAggregate(), {}, Attributes);
	}

	static FValueRef Float3(FTestEmitter& Em, float X, float Y, float Z) { return Em.ConstantFloat3({ X, Y, Z }); }
	static FValueRef AttrA(FTestEmitter& Em, FValueRef Value) { return Em.Subscript(Value, 0); }
	static FValueRef AttrB(FTestEmitter& Em, FValueRef Value) { return Em.Subscript(Value, 1); }
	static FValueRef AttrC(FTestEmitter& Em, FValueRef Value) { return Em.Subscript(Value, 2); }

	// Returns the iteration value of a loop of the type of Init, which its Loop() is then given.
	static FValueRef MakeIterationValue(FTestEmitter& Em, FValueRef Init) { return Em.LoopIterationValue(Init->Type); }

	// Sum of Index over Count iterations.
	static FValueRef SumOfIndices(FTestEmitter& Em, FValueRef Count)
	{
		const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
		return Em.Loop(Loop, Float(Em, 0.0f), Count, Em.Add(Loop, ToFloat(Em, Em.LoopIterationIndex(Loop))));
	}

	// An outer loop adding up the results of an inner loop counting from the outer index, or from zero if it doesn't depend
	// on the outer loop, which then runs before it.
	static FValueRef NestedLoops(FTestEmitter& Em, int32 OuterCount, int32 InnerCount, bool bInnerDependsOnOuter)
	{
		const FValueRef Outer = MakeIterationValue(Em, Float(Em, 0.0f));
		const FValueRef InnerInit = bInnerDependsOnOuter ? ToFloat(Em, Em.LoopIterationIndex(Outer)) : Float(Em, 0.0f);
		const FValueRef Inner = MakeIterationValue(Em, InnerInit);
		const FValueRef InnerResult = Em.Loop(Inner, InnerInit, Int(Em, InnerCount), Em.Add(Inner, Float(Em, 1.0f)));
		return Em.Loop(Outer, Float(Em, 0.0f), Int(Em, OuterCount), Em.Add(Outer, InnerResult));
	}

	// Calls a user HLSL function taking no argument and returning a float, which the interpreter models as having a side effect.
	static FValueRef CallTestFunction(FTestEmitter& Em)
	{
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = TEXTVIEW("LoopTestFunction");
		Desc.ReturnType = MIR::FType::MakeFloatScalar();
		Desc.Code = TEXTVIEW("return 1.0f;");
		return Em.Call(Em.FunctionHLSL(Desc), {});
	}

	// The red channel of the test texture, referenced by the test material, sampled with an automatic or the given mip level.
	static FValueRef SampleTestTexture(FTestEmitter& Em, FValueRef TexCoord, FValueRef MipLevel = {})
	{
		const FValueRef Texture = Em.TextureUniform(TEXT("LoopTestTexture"), GEngine->DefaultTexture, MIR::FType::MakeTexture2D(), SAMPLERTYPE_Color);
		const FValueRef Sample = MipLevel.IsValid()
			? Em.TextureSampleLevel(Texture, TexCoord, MipLevel, false, {})
			: Em.TextureSample(Texture, TexCoord, false, {});
		return Em.Subscript(Sample, 0);
	}

	static TArray<FTestCase> MakeTestCases()
	{
		TArray<FTestCase> Cases;

		Cases.Add({ TEXT("Sum"), [](FTestEmitter& Em)
		{
			return SumOfIndices(Em, Int(Em, 10));
		}, { 45.0 }, nullptr, 1 });

		Cases.Add({ TEXT("ZeroIterations"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 7.0f));
			return Em.Loop(Loop, Float(Em, 7.0f), Int(Em, 0), Em.Add(Loop, Float(Em, 1.0f)));
		}, { 7.0 } });

		// The initial value and the next value are cast to the type of the loop.
		Cases.Add({ TEXT("ExplicitType"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = Em.LoopIterationValue(MIR::FType::MakeFloatVector(3));
			return Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 2), Em.Add(Loop, Em.ConstantFloat3({ 1.0f, 2.0f, 3.0f })));
		}, { 3.0, 5.0, 7.0 }, nullptr, 1 });

		Cases.Add({ TEXT("Identity"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 5.0f));
			return Em.Loop(Loop, Float(Em, 5.0f), Int(Em, 3), Loop);
		}, { 5.0 }, nullptr, 1 });

		// A float constant count is cast to an integer.
		Cases.Add({ TEXT("FloatCount"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			return Em.Loop(Loop, Float(Em, 1.0f), Float(Em, 6.0f), Em.Multiply(Loop, Float(Em, 2.0f)));
		}, { 64.0 }, nullptr, 1 });

		// The exit condition stops the loop at the end of the iteration it is false in.
		Cases.Add({ TEXT("ExitCondition"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			const FValueRef Next = Em.Multiply(Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 100), Next, Em.Operator(MIR::BO_LessThan, Next, Float(Em, 1000.0f)));
		}, { 1024.0 }, nullptr, 1 });

		// The exit condition reads the iteration value before it is replaced by the next one.
		Cases.Add({ TEXT("ExitConditionOnIterationValue"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 3.0f));
			return Em.Loop(Loop, Float(Em, 3.0f), Int(Em, 10), Sub(Em, Loop, Float(Em, 1.0f)), Loop);
		}, { -1.0 }, nullptr, 1 });

		Cases.Add({ TEXT("ConstantTrueExitCondition"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Em.ConstantBool(true));
		}, { 4.0 }, nullptr, 1 });

		Cases.Add({ TEXT("MaxCount"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 256), Em.Add(Loop, Float(Em, 1.0f)));
		}, { 256.0 }, nullptr, 1 });

		// The next iteration value reads every component of the current one.
		{
			float ExpectedX = 0.0f;
			float ExpectedY = 1.0f;
			for (int32 i = 0; i < 5; ++i)
			{
				const float ExpectedNextX = ExpectedX + ExpectedY;
				ExpectedY = ExpectedY * 0.5f + float(i);
				ExpectedX = ExpectedNextX;
			}
			Cases.Add({ TEXT("VectorIterationValue"), [](FTestEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Em.ConstantFloat2({ 0.0f, 1.0f }));
				const FValueRef LoopX = Em.Subscript(Loop, 0);
				const FValueRef LoopY = Em.Subscript(Loop, 1);
				const FValueRef Next = Em.Vector2(Em.Add(LoopX, LoopY), Em.Add(Em.Multiply(LoopY, Float(Em, 0.5f)), ToFloat(Em, Em.LoopIterationIndex(Loop))));
				return Em.Loop(Loop, Em.ConstantFloat2({ 0.0f, 1.0f }), Int(Em, 5), Next);
			}, { ExpectedX, ExpectedY } });
		}

		// The inner loop's initial value and body read the outer loop's index.
		{
			float ExpectedOuter = 0.0f;
			for (int32 i = 0; i < 3; ++i)
			{
				float ExpectedInner = float(i);
				for (int32 j = 0; j < 4; ++j)
				{
					ExpectedInner += float(j) * float(i + 1);
				}
				ExpectedOuter += ExpectedInner;
			}
			Cases.Add({ TEXT("Nested"), [](FTestEmitter& Em)
			{
				const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
				const FValueRef OuterIndex = ToFloat(Em, Em.LoopIterationIndex(OuterLoop));
				const FValueRef InnerLoop = MakeIterationValue(Em, OuterIndex);
				const FValueRef InnerNext = Em.Add(InnerLoop, Em.Multiply(ToFloat(Em, Em.LoopIterationIndex(InnerLoop)), Em.Add(OuterIndex, Float(Em, 1.0f))));
				const FValueRef Inner = Em.Loop(InnerLoop, OuterIndex, Int(Em, 4), InnerNext);
				return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(OuterLoop, Inner));
			}, { ExpectedOuter }, nullptr, 2 });
		}

		// The inner loop runs Index + 1 iterations of the outer loop, through an exit condition on both indices.
		Cases.Add({ TEXT("Triangular"), [](FTestEmitter& Em)
		{
			const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerCondition = Em.Operator(MIR::BO_LessThan, Em.LoopIterationIndex(InnerLoop), Em.LoopIterationIndex(OuterLoop));
			const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 5), Em.Add(InnerLoop, Float(Em, 1.0f)), InnerCondition);
			return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 5), Em.Add(OuterLoop, Inner));
		}, { 15.0 }, nullptr, 2 });

		// The inner loop body reads the outer loop iteration value.
		{
			float ExpectedOuter = 1.0f;
			for (int32 i = 0; i < 3; ++i)
			{
				float ExpectedInner = 0.0f;
				for (int32 j = 0; j < 2; ++j)
				{
					ExpectedInner += ExpectedOuter * 0.5f;
				}
				ExpectedOuter += ExpectedInner;
			}
			Cases.Add({ TEXT("InnerReadsOuterIterationValue"), [](FTestEmitter& Em)
			{
				const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
				const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 2), Em.Add(InnerLoop, Em.Multiply(OuterLoop, Float(Em, 0.5f))));
				return Em.Loop(OuterLoop, Float(Em, 1.0f), Int(Em, 3), Em.Add(OuterLoop, Inner));
			}, { ExpectedOuter }, nullptr, 2 });
		}

		// A dynamic branch on the loop index selects how the iteration value changes.
		{
			float ExpectedValue = 1.0f;
			for (int32 i = 0; i < 8; ++i)
			{
				ExpectedValue = (i % 2 == 0) ? ExpectedValue + float(i) : ExpectedValue * 1.5f;
			}
			Cases.Add({ TEXT("BranchInBody"), [](FTestEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef Index = Em.LoopIterationIndex(Loop);
				return Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 8), Em.Branch(IsEven(Em, Index), Em.Add(Loop, ToFloat(Em, Index)), Em.Multiply(Loop, Float(Em, 1.5f))));
			}, { ExpectedValue }, nullptr, 1 });
		}

		// A branch in the body whose arms are cheap to evaluate.
		Cases.Add({ TEXT("SelectBranchInBody"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Em.ConstantFloat2({ 1.0f, 2.0f }));
			const FValueRef LoopX = Em.Subscript(Loop, 0);
			const FValueRef LoopY = Em.Subscript(Loop, 1);
			const FValueRef Next = Em.Branch(IsEven(Em, Em.LoopIterationIndex(Loop)), Em.Vector2(LoopY, LoopX), Em.Vector2(LoopY, LoopY));
			return Em.Loop(Loop, Em.ConstantFloat2({ 1.0f, 2.0f }), Int(Em, 3), Next);
		}, { 1.0, 1.0 }, nullptr, 1 });

		// A branch on the iteration value itself stops it from changing once it saturates.
		Cases.Add({ TEXT("BranchOnIterationValue"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Increased = Em.Add(Loop, ToFloat(Em, Em.Add(Em.LoopIterationIndex(Loop), Int(Em, 1))));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 10), Em.Branch(Em.Operator(MIR::BO_GreaterThanOrEquals, Loop, Float(Em, 10.0f)), Loop, Increased));
		}, { 10.0 }, nullptr, 1 });

		// Each arm of a dynamic branch is a loop of its own.
		for (const bool bCondition : { true, false })
		{
			Cases.Add({ bCondition ? TEXT("LoopInBranchTrue") : TEXT("LoopInBranchFalse"), [bCondition](FTestEmitter& Em)
			{
				const FValueRef Condition = Em.Operator(MIR::BO_GreaterThan, Uniform(Em, TEXT("LoopTestSwitch"), bCondition ? 1.0f : 0.0f), Float(Em, 0.5f));
				const FValueRef Sum = SumOfIndices(Em, Int(Em, 4));
				const FValueRef ProductLoop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef Product = Em.Loop(ProductLoop, Float(Em, 1.0f), Int(Em, 3), Em.Multiply(ProductLoop, Float(Em, 3.0f)));
				return Em.Branch(Condition, Sum, Product);
			}, { bCondition ? 6.0 : 27.0 }, nullptr, 2 });
		}

		// The result of a loop is the initial value of the next one.
		Cases.Add({ TEXT("SequentialLoops"), [](FTestEmitter& Em)
		{
			const FValueRef First = SumOfIndices(Em, Int(Em, 5));
			const FValueRef Loop = MakeIterationValue(Em, First);
			return Em.Loop(Loop, First, Int(Em, 10), Em.Add(Loop, Float(Em, 1.0f)));
		}, { 20.0 }, nullptr, 2 });

		// Two loops with the same count and initial value but different bodies must stay distinct.
		Cases.Add({ TEXT("SiblingLoopsAreDistinct"), [](FTestEmitter& Em)
		{
			const FValueRef LoopA = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef SumA = Em.Loop(LoopA, Float(Em, 0.0f), Int(Em, 5), Em.Add(LoopA, ToFloat(Em, Em.LoopIterationIndex(LoopA))));
			const FValueRef LoopB = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef IndexB = ToFloat(Em, Em.LoopIterationIndex(LoopB));
			const FValueRef SumB = Em.Loop(LoopB, Float(Em, 0.0f), Int(Em, 5), Em.Add(LoopB, Em.Multiply(IndexB, IndexB)));
			return Em.Add(SumA, Em.Multiply(SumB, Float(Em, 100.0f)));
		}, { 3010.0 }, nullptr, 2 });

		// A value used only in the inner loop but depending only on the outer loop is computed once per outer iteration.
		Cases.Add({ TEXT("InvariantHoistedOutOfInnerLoop"), [](FTestEmitter& Em)
		{
			const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Invariant = Em.Multiply(ToFloat(Em, Em.LoopIterationIndex(OuterLoop)), Float(Em, 1234.5f));
			const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 2), Em.Add(InnerLoop, Invariant));
			return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(OuterLoop, Inner));
		}, { 7407.0 }, nullptr, 2, nullptr, { TEXT("Loop ("), TEXT("1234.5"), TEXT("Loop (") } });

		// A value used both inside and after a loop it doesn't depend on.
		Cases.Add({ TEXT("InvariantSharedWithOutside"), [](FTestEmitter& Em)
		{
			const FValueRef Invariant = Em.Multiply(SumOfIndices(Em, Int(Em, 5)), Float(Em, 2.0f));
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Add(Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 3), Em.Add(Loop, Invariant)), Invariant);
		}, { 80.0 }, nullptr, 2 });

		// An outer loop whose body branches between two different inner loops.
		{
			float ExpectedOuter = 0.0f;
			for (int32 i = 0; i < 4; ++i)
			{
				if (i % 2 == 0)
				{
					float ExpectedCounter = 0.0f;
					for (int32 j = 0; j < i + 1; ++j)
					{
						ExpectedCounter += 1.0f;
					}
					ExpectedOuter += ExpectedCounter;
				}
				else
				{
					float ExpectedDoubled = ExpectedOuter;
					for (int32 j = 0; j < 2; ++j)
					{
						ExpectedDoubled *= 2.0f;
					}
					ExpectedOuter = ExpectedDoubled;
				}
			}
			Cases.Add({ TEXT("BranchBetweenInnerLoops"), [](FTestEmitter& Em)
			{
				const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
				const FValueRef OuterIndex = Em.LoopIterationIndex(OuterLoop);
				const FValueRef CounterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
				const FValueRef CounterCondition = Em.Operator(MIR::BO_LessThan, Em.LoopIterationIndex(CounterLoop), OuterIndex);
				const FValueRef Counter = Em.Loop(CounterLoop, Float(Em, 0.0f), Int(Em, 4), Em.Add(CounterLoop, Float(Em, 1.0f)), CounterCondition);
				const FValueRef DoubledLoop = MakeIterationValue(Em, OuterLoop);
				const FValueRef Doubled = Em.Loop(DoubledLoop, OuterLoop, Int(Em, 2), Em.Multiply(DoubledLoop, Float(Em, 2.0f)));
				return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 4), Em.Branch(IsEven(Em, OuterIndex), Em.Add(OuterLoop, Counter), Doubled));
			}, { ExpectedOuter }, nullptr, 3 });
		}

		// A uniform branch around two nested loops, the inner one branching on both loop indices.
		{
			float ExpectedOuter = 0.0f;
			for (int32 i = 0; i < 4; ++i)
			{
				float ExpectedInner = 0.0f;
				for (int32 j = 0; j < 3; ++j)
				{
					ExpectedInner = ((i + j) % 2 == 0) ? ExpectedInner + float(j) : ExpectedInner - 1.0f;
				}
				ExpectedOuter += ExpectedInner * float(i + 1);
			}
			Cases.Add({ TEXT("Complex"), [](FTestEmitter& Em)
			{
				const FValueRef Condition = Em.Operator(MIR::BO_GreaterThan, Uniform(Em, TEXT("LoopTestComplexSwitch"), 1.0f), Float(Em, 0.5f));
				const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
				const FValueRef OuterIndex = Em.LoopIterationIndex(OuterLoop);
				const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
				const FValueRef InnerIndex = Em.LoopIterationIndex(InnerLoop);
				const FValueRef InnerNext = Em.Branch(IsEven(Em, Em.Add(OuterIndex, InnerIndex)), Em.Add(InnerLoop, ToFloat(Em, InnerIndex)), Sub(Em, InnerLoop, Float(Em, 1.0f)));
				const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 3), InnerNext);
				const FValueRef Outer = Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 4), Em.Add(OuterLoop, Em.Multiply(Inner, ToFloat(Em, Em.Add(OuterIndex, Int(Em, 1))))));
				return Em.Branch(Condition, Outer, Float(Em, -1.0f));
			}, { ExpectedOuter }, nullptr, 2 });
		}

		// As many loops as bits in a scope mask, and one too many.
		for (const int32 NumLoops : { MIR::MaxNumBlockScopedValues, MIR::MaxNumBlockScopedValues + 1 })
		{
			const bool bTooMany = NumLoops > MIR::MaxNumBlockScopedValues;
			Cases.Add({ bTooMany ? TEXT("TooManyLoops") : TEXT("ManySiblingLoops"), [NumLoops](FTestEmitter& Em)
			{
				FValueRef Sum = Float(Em, 0.0f);
				for (int32 LoopIndex = 0; LoopIndex < NumLoops; ++LoopIndex)
				{
					const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
					Sum = Em.Add(Sum, Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 2), Em.Add(Loop, Float(Em, 1.0f))));
				}
				return Sum;
			}, bTooMany ? TArray<double>{} : TArray<double>{ 2.0 * NumLoops }, bTooMany ? TEXT("Too many block scopes") : nullptr });
		}

		// The total number of iterations is bounded (256 by default), an iteration of a nested loop counting once per
		// iteration of the loops around it.
		Cases.Add({ TEXT("NestedLoopsAtMaxIterations"), [](FTestEmitter& Em) { return NestedLoops(Em, 16, 15, true); }, { 120.0 + 16.0 * 15.0 }, nullptr, 2 });
		Cases.Add({ TEXT("NestedLoopsAboveMaxIterations"), [](FTestEmitter& Em) { return NestedLoops(Em, 16, 16, true); }, {}, TEXT("in total") });
		Cases.Add({ TEXT("InvariantNestedLoopIterations"), [](FTestEmitter& Em) { return NestedLoops(Em, 2, 200, false); }, { 400.0 }, nullptr, 2 });
		Cases.Add({ TEXT("SiblingLoopsAboveMaxIterations"), [](FTestEmitter& Em)
		{
			return Em.Add(SumOfIndices(Em, Int(Em, 200)), SumOfIndices(Em, Int(Em, 100)));
		}, {}, TEXT("in total") });

		// A call to a user function may have side effects, so it runs in the loop body even though it doesn't depend on the
		// iteration, as does a value depending on it. Hoisted, each would run once instead of four times.
		Cases.Add({ TEXT("ImpureCallNotHoisted"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, CallTestFunction(Em)));
		}, { 1.0 + 2.0 + 3.0 + 4.0 }, nullptr, 1 });
		Cases.Add({ TEXT("ValueDependingOnImpureCallNotHoisted"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Em.Multiply(CallTestFunction(Em), Float(Em, 2.0f))));
		}, { 2.0 * (1.0 + 2.0 + 3.0 + 4.0) }, nullptr, 1 });

		// A condition that is always false stops the loop after its first iteration.
		Cases.Add({ TEXT("ConstantFalseCondition"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Em.ConstantBool(false));
		}, { 1.0 }, nullptr, 1 });

		// An error in the initial value doesn't keep the body alive outside of the loop, which would report it as used outside.
		Cases.Add({ TEXT("InitError"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Em.Error(TEXTVIEW("LoopTestInitError")), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)));
		}, {}, TEXT("LoopTestInitError"), 0, nullptr, {}, nullptr, TEXT("outside of the block") });

		// An error in the condition doesn't keep the next value, which reads the iteration value, alive outside of the loop.
		Cases.Add({ TEXT("ConditionError"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Em.Error(TEXTVIEW("LoopTestConditionError")));
		}, {}, TEXT("LoopTestConditionError"), 0, nullptr, {}, nullptr, TEXT("outside of the block") });

		// The iteration values of distinct loops of the same type are distinct values. The select picks the inner one in its
		// first component, which componentwise folding must not mistake for the outer one.
		Cases.Add({ TEXT("DistinctIterationValues"), [](FTestEmitter& Em)
		{
			const FValueRef Outer = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Inner = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Picked = Em.Select(Em.ConstantBool2(false, true), Em.Vector2(Outer, Outer), Em.Vector2(Inner, Inner));
			const FValueRef InnerResult = Em.Loop(Inner, Float(Em, 10.0f), Int(Em, 1), Em.Add(Em.Subscript(Picked, 0), Float(Em, 1.0f)));
			return Em.Loop(Outer, Float(Em, 0.0f), Int(Em, 1), InnerResult);
		}, { 11.0 } });

		// Nine loops nested in each other, each running once with a body reading the index of every loop around it.
		Cases.Add({ TEXT("DeeplyNestedLoops"), [](FTestEmitter& Em)
		{
			TArray<FValueRef> Loops;
			for (int32 Depth = 0; Depth < 9; ++Depth)
			{
				Loops.Add(MakeIterationValue(Em, Float(Em, 1.0f)));
			}
			FValueRef Next = Float(Em, 0.0f);
			for (const FValueRef& Loop : Loops)
			{
				Next = Em.Add(Next, ToFloat(Em, Em.LoopIterationIndex(Loop)));
			}
			for (int32 Depth = Loops.Num() - 1; Depth >= 0; --Depth)
			{
				Next = Em.Loop(Loops[Depth], Float(Em, 1.0f), Int(Em, 1), Em.Add(Loops[Depth], Next));
			}
			return Next;
		}, { 9.0 }, nullptr, 9 });

		// Each loop starts from the result of the previous one.
		Cases.Add({ TEXT("ManyChainedLoops"), [](FTestEmitter& Em)
		{
			FValueRef Result = Float(Em, 0.0f);
			for (int32 LoopIndex = 0; LoopIndex < 12; ++LoopIndex)
			{
				const FValueRef Loop = MakeIterationValue(Em, Result);
				Result = Em.Loop(Loop, Result, Int(Em, 2), Em.Add(Loop, Float(Em, 1.0f)));
			}
			return Result;
		}, { 24.0 } });

		// Every pixel runs the same iterations of a loop without exit condition, so derivatives in it are well defined.
		Cases.Add({ TEXT("DerivativeInFixedLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Em.PartialDerivative(Loop, MIR::EDerivativeAxis::X)));
		}, { 4.0 } });

		// A derivative not depending on the iteration of a loop with exit condition is computed outside of it.
		Cases.Add({ TEXT("InvariantDerivativeInConditionalLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Derivative = Em.PartialDerivative(Uniform(Em, TEXT("LoopTestDerivative"), 3.0f), MIR::EDerivativeAxis::Y);
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Derivative), Condition);
		}, { 3.0 } });

		// Aggregate loops carry each attribute through the iterations.
		Cases.Add({ TEXT("AggregateLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 1.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em,
				Em.Multiply(AttrA(Em, Loop), Float(Em, 2.0f)),
				Em.Add(AttrB(Em, Loop), Float3(Em, 1.0f, 2.0f, 3.0f)),
				Em.Add(AttrC(Em, Loop), AttrA(Em, Loop)));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Next);
			return Em.Add(Em.Add(AttrA(Em, Result), Em.Subscript(AttrB(Em, Result), 1)), AttrC(Em, Result));
		}, { 21.0 }, nullptr, 1, TEXT("LoopTestAggregate") });

		// Only C is read after the loop, but C reads A and A reads B, so all three are carried.
		Cases.Add({ TEXT("AggregateLoopAttributesReadByTheBody"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 10.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em,
				Em.Subscript(AttrB(Em, Loop), 0),
				Em.Add(AttrB(Em, Loop), Float(Em, 1.0f)),
				Em.Add(AttrC(Em, Loop), AttrA(Em, Loop)));
			return AttrC(Em, Em.Loop(Loop, Init, Int(Em, 3), Next));
		}, { 11.0 } });

		// B and C are not read after the loop nor by the attributes read after it, so they aren't computed. Reading the index
		// doesn't make them live either.
		Cases.Add({ TEXT("AggregateLoopIndex"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 1.0f, 1.0f, 1.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em,
				Em.Add(AttrA(Em, Loop), ToFloat(Em, Em.LoopIterationIndex(Loop))),
				Em.Multiply(AttrB(Em, Loop), Float(Em, 123.25f)),
				Em.Multiply(AttrC(Em, Loop), Float(Em, 123.25f)));
			return AttrA(Em, Em.Loop(Loop, Init, Int(Em, 4), Next));
		}, { 6.0 }, nullptr, 1, nullptr, {}, TEXT("123.25") });

		// The next value leaves attributes B and C unchanged.
		Cases.Add({ TEXT("AggregateLoopUnchangedAttributes"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 4.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), AttrB(Em, Loop), AttrC(Em, Loop));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Next);
			return Em.Add(AttrA(Em, Result), AttrC(Em, Result));
		}, { 7.0 }, nullptr, 1 });

		// Each attribute of the next value is computed from the iteration value before any is updated.
		Cases.Add({ TEXT("AggregateLoopSwap"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 1.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 2.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, AttrC(Em, Loop), AttrB(Em, Loop), AttrA(Em, Loop));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Next);
			return Em.Add(Em.Multiply(AttrA(Em, Result), Float(Em, 10.0f)), AttrC(Em, Result));
		}, { 21.0 } });

		Cases.Add({ TEXT("AggregateLoopWithCondition"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), Em.Add(AttrB(Em, Loop), Float(Em, 1.0f)), AttrC(Em, Loop));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, AttrA(Em, Loop), Float(Em, 2.0f));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 8), Next, Condition);
			return Em.Add(AttrA(Em, Result), Em.Subscript(AttrB(Em, Result), 0));
		}, { 6.0 } });

		// A float loop reading the outer aggregate loop's iteration value.
		Cases.Add({ TEXT("FloatLoopInAggregateLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 1.0f, 2.0f, 3.0f), Float(Em, 0.0f));
			const FValueRef Outer = MakeIterationValue(Em, Init);
			const FValueRef Inner = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerResult = Em.Loop(Inner, Float(Em, 0.0f), Int(Em, 3), Em.Add(Inner, Em.Subscript(AttrB(Em, Outer), 1)));
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Outer), InnerResult), AttrB(Em, Outer), Float(Em, 0.0f));
			return AttrA(Em, Em.Loop(Outer, Init, Int(Em, 2), Next));
		}, { 12.0 }, nullptr, 2 });

		// An aggregate loop starting from the iteration value of an outer aggregate loop.
		Cases.Add({ TEXT("AggregateLoopInAggregateLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 5.0f));
			const FValueRef Outer = MakeIterationValue(Em, Init);
			const FValueRef Inner = MakeIterationValue(Em, Init);
			const FValueRef InnerNext = MakeTestAggregate(Em, Em.Add(AttrA(Em, Inner), Float(Em, 1.0f)), AttrB(Em, Inner), AttrC(Em, Inner));
			const FValueRef Result = Em.Loop(Outer, Init, Int(Em, 3), Em.Loop(Inner, Outer, Int(Em, 2), InnerNext));
			return Em.Add(AttrA(Em, Result), AttrC(Em, Result));
		}, { 11.0 }, nullptr, 2 });

		// The loop is read for A, then for B once analyzed, from inside another loop, reopening the scope of its body.
		Cases.Add({ TEXT("AggregateLoopReadAgainInsideLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 1.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), Em.Add(AttrB(Em, Loop), Float(Em, 2.0f)), AttrC(Em, Loop));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 2), Next);
			const FValueRef Other = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef OtherResult = Em.Loop(Other, Float(Em, 0.0f), Int(Em, 2), Em.Add(Other, Em.Subscript(AttrB(Em, Result), 0)));
			return Em.Add(OtherResult, AttrA(Em, Result));
		}, { 12.0 } });

		// The loop is read for A, then for B once analyzed, reopening the scope of its body. When A of the next value doesn't
		// depend on the iteration, the next value comes to depend on it as it's read again, but only has users inside the loop.
		for (const bool bInvariantA : { false, true })
		{
			Cases.Add({ bInvariantA ? TEXT("AggregateLoopInvariantAttributeReadAgain") : TEXT("AggregateLoopReadAgain"), [bInvariantA](FTestEmitter& Em)
			{
				const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 1.0f, 0.0f, 0.0f), Float(Em, 0.0f));
				const FValueRef Loop = MakeIterationValue(Em, Init);
				const FValueRef NextA = bInvariantA ? Float(Em, 1.0f) : Em.Add(AttrA(Em, Loop), Float(Em, 1.0f));
				const FValueRef Next = MakeTestAggregate(Em, NextA, Em.Add(AttrB(Em, Loop), Float(Em, 2.0f)), AttrC(Em, Loop));
				const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 2), Next);
				return Em.Add(Em.Subscript(AttrB(Em, Result), 0), AttrA(Em, Result));
			}, { bInvariantA ? 6.0 : 7.0 }, nullptr, 1 });
		}

		// The loop is read for A, then for B, where only B of the aggregate branch computing the next value reads the iteration
		// value. The branch stays in the loop body.
		Cases.Add({ TEXT("AggregateBranchReadAgainInLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Condition = Em.Operator(MIR::BO_GreaterThan, Uniform(Em, TEXT("LoopTestBranchCondition"), 1.0f), Float(Em, 0.0f));
			const FValueRef True = MakeTestAggregate(Em, Float(Em, 1.0f), Em.Add(AttrB(Em, Loop), Float(Em, 1.0f)), Float(Em, 3.0f));
			const FValueRef False = MakeTestAggregate(Em, Float(Em, 2.0f), Em.Add(AttrB(Em, Loop), Float(Em, 2.0f)), Float(Em, 4.0f));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 2), Em.Branch(Condition, True, False));
			return Em.Add(Em.Subscript(AttrB(Em, Result), 0), AttrA(Em, Result));
		}, { 3.0 }, nullptr, 1 });

		// The next value V is also read after the loop through a branch. Although the branch only reads A, which doesn't depend
		// on the iteration, V is a single value used outside of the loop. The error doesn't depend on whether the analysis visits
		// the loop or the branch first.
		for (const bool bLoopFirst : { true, false })
		{
			Cases.Add({ bLoopFirst ? TEXT("AggregateSharedWithOutsideLoopFirst") : TEXT("AggregateSharedWithOutsideBranchFirst"), [bLoopFirst](FTestEmitter& Em)
			{
				const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
				const FValueRef Loop = MakeIterationValue(Em, Init);
				const FValueRef V = MakeTestAggregate(Em, Float(Em, 1.0f), Em.Add(AttrB(Em, Loop), Float(Em, 1.0f)), Float(Em, 0.0f));
				const FValueRef W = MakeTestAggregate(Em, Float(Em, 2.0f), Float3(Em, 5.0f, 5.0f, 5.0f), Float(Em, 4.0f));
				const FValueRef Condition = Em.Operator(MIR::BO_GreaterThan, Uniform(Em, TEXT("LoopTestSharedCondition"), 1.0f), Float(Em, 0.0f));
				const FValueRef Outside = AttrA(Em, Em.Branch(Condition, V, W));
				const FValueRef Inside = Em.Subscript(AttrB(Em, Em.Loop(Loop, Init, Int(Em, 2), V)), 0);

				// The analysis visits the last operand first.
				return bLoopFirst ? Em.Add(Outside, Inside) : Em.Add(Inside, Outside);
			}, {}, TEXT("used outside of") });
		}

		// The exit condition is the only reader of C, which must still be carried through the iterations.
		Cases.Add({ TEXT("AggregateAttributeReadOnlyByCondition"), [](FTestEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), AttrB(Em, Loop), Em.Add(AttrC(Em, Loop), Float(Em, 1.0f)));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, AttrC(Em, Loop), Float(Em, 1.0f));
			return AttrA(Em, Em.Loop(Loop, Init, Int(Em, 8), Next, Condition));
		}, { 2.0 }, nullptr, 1 });

		// Breaking with a value: the next value is a branch whose true arm is the value to break with, and the exit condition
		// is its negation. The false arm is only evaluated when the loop continues.
		Cases.Add({ TEXT("Break"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef bBreak = Em.Operator(MIR::BO_GreaterThanOrEquals, Loop, Float(Em, 3.0f));
			const FValueRef Continued = Em.Add(Loop, Em.Min(Em.Add(Em.Multiply(ToFloat(Em, Em.LoopIterationIndex(Loop)), Float(Em, 777.5f)), Float(Em, 1.0f)), Float(Em, 1.0f)));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 10), Em.Branch(bBreak, Em.Multiply(Loop, Float(Em, 10.0f)), Continued), Em.Not(bBreak));
		}, { 30.0 }, nullptr, 1, nullptr, { TEXT("Loop ("), TEXT("Branch ("), TEXT("777.5") } });

		// The initial value is a uniform, and the body reads a uniform and a value computed from uniforms only.
		Cases.Add({ TEXT("UniformInputs"), [](FTestEmitter& Em)
		{
			const FValueRef Init = Uniform(Em, TEXT("LoopTestInit"), 2.0f);
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Offset = Em.Multiply(Uniform(Em, TEXT("LoopTestOffset"), 1.0f), Float(Em, 2.0f));
			return Em.Loop(Loop, Init, Int(Em, 3), Em.Add(Em.Multiply(Loop, Uniform(Em, TEXT("LoopTestScale"), 3.0f)), Offset));
		}, { 80.0 }, nullptr, 1 });

		// The loop is also evaluated per vertex, in another entry point and stage.
		Cases.Add({ TEXT("SharedWithVertexStage"), [](FTestEmitter& Em)
		{
			const FValueRef Result = SumOfIndices(Em, Int(Em, 10));
			Em.Outputs(TEXTVIEW("LoopTestVertex"), { Result }, MIR::Stage_Vertex);
			return Result;
		}, { 45.0 }, nullptr, 2 });

		// Every pixel runs the same iterations of a loop without exit condition, so a sample with automatic mip selection in
		// it is well defined.
		Cases.Add({ TEXT("TextureSampleInFixedLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Loop, Loop));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample));
		}, { 4.0 }, nullptr, 1 });

		// A sample with an explicit mip level doesn't need derivatives, so it may depend on the iteration of a loop with exit
		// condition.
		Cases.Add({ TEXT("TextureSampleLevelInConditionalLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Loop, Loop), Float(Em, 0.0f));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample), Condition);
		}, { 3.0 }, nullptr, 1 });

		Cases.Add({ TEXT("MatrixLoop"), [](FTestEmitter& Em)
		{
			const MIR::FType Float2x2 = MIR::FType::MakeFloat(2, 2);
			const FValueRef Init = Em.Cast(Float(Em, 0.0f), Float2x2);
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Em.Add(Loop, Em.Cast(Float(Em, 1.0f), Float2x2)));
			return Em.Subscript(Result, 3);
		}, { 3.0 }, nullptr, 1 });

		// Invalid uses, reported by the emitter or the analyzer.

		Cases.Add({ TEXT("AggregateIndexOfNeverClosedLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f)));
			return ToFloat(Em, Em.LoopIterationIndex(Loop));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("IterationValueInInit"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Em.Add(Loop, Float(Em, 1.0f)), Int(Em, 2), Em.Add(Loop, Float(Em, 1.0f)));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("DerivativeInConditionalLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Em.PartialDerivative(Em.Multiply(Loop, Float(Em, 2.0f)), MIR::EDerivativeAxis::X)), Condition);
		}, {}, TEXT("loop with an exit condition") });

		Cases.Add({ TEXT("TextureSampleInConditionalLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Loop, Loop));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample), Condition);
		}, {}, TEXT("loop with an exit condition") });

		// The sample doesn't depend on the iteration, but its coordinates come from an impure call, which keeps it in the loop.
		Cases.Add({ TEXT("TextureSampleOnImpureValueInConditionalLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Call = CallTestFunction(Em);
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Call, Call));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample), Condition);
		}, {}, TEXT("loop with an exit condition") });

		// The derivative only depends on the inner loop, which runs without exit condition but inside a loop with one.
		Cases.Add({ TEXT("DerivativeInFixedLoopInConditionalLoop"), [](FTestEmitter& Em)
		{
			const FValueRef Outer = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Inner = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerResult = Em.Loop(Inner, Outer, Int(Em, 2), Em.Add(Inner, Em.PartialDerivative(Inner, MIR::EDerivativeAxis::X)));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Outer, Float(Em, 2.0f));
			return Em.Loop(Outer, Float(Em, 0.0f), Int(Em, 4), Em.Add(InnerResult, Float(Em, 1.0f)), Condition);
		}, {}, TEXT("loop with an exit condition") });

		// A value depending on the iteration is read by the body and after the loop.
		struct FEscapeCase
		{
			const TCHAR* Name;
			FValueRef (*MakeEscapingValue)(FTestEmitter&, FValueRef Loop);
		};
		static const FEscapeCase EscapeCases[] = {
			{ TEXT("IndexEscapes"), [](FTestEmitter& Em, FValueRef Loop) { return ToFloat(Em, Em.LoopIterationIndex(Loop)); } },
			{ TEXT("BodyValueEscapes"), [](FTestEmitter& Em, FValueRef Loop) { return Em.Multiply(Loop, Float(Em, 2.0f)); } },
			{ TEXT("IterationValueEscapes"), [](FTestEmitter&, FValueRef Loop) { return Loop; } },
		};
		for (const FEscapeCase& EscapeCase : EscapeCases)
		{
			Cases.Add({ EscapeCase.Name, [MakeEscapingValue = EscapeCase.MakeEscapingValue](FTestEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef Escaping = MakeEscapingValue(Em, Loop);
				return Em.Add(Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 4), Em.Add(Loop, Escaping)), Escaping);
			}, {}, TEXT("used outside of the block defining it") });
		}

		Cases.Add({ TEXT("InnerIndexEscapesIntoOuterBody"), [](FTestEmitter& Em)
		{
			const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerIndex = ToFloat(Em, Em.LoopIterationIndex(InnerLoop));
			const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(InnerLoop, InnerIndex));
			return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(OuterLoop, Em.Add(Inner, InnerIndex)));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("NeverClosed"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			return Em.Add(Loop, Float(Em, 1.0f));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("ClosedTwice"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			return Em.Add(Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f))), Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 2.0f))));
		}, {}, TEXT("closed more than once") });

		Cases.Add({ TEXT("EndOfNonLoop"), [](FTestEmitter& Em)
		{
			return Em.Loop(Float(Em, 1.0f), Float(Em, 0.0f), Int(Em, 1), Float(Em, 2.0f));
		}, {}, TEXT("Expected a loop iteration value") });

		// Invalid counts.
		struct FCountCase
		{
			const TCHAR* Name;
			FValueRef (*MakeCount)(FTestEmitter&);
			const TCHAR* ExpectedError;
		};
		static const FCountCase CountCases[] = {
			{ TEXT("NonConstantCount"), [](FTestEmitter& Em) { return Uniform(Em, TEXT("LoopTestCount"), 6.0f); }, TEXT("must be a constant") },
			{ TEXT("CountFromLoop"), [](FTestEmitter& Em) { return SumOfIndices(Em, Int(Em, 5)); }, TEXT("must be a constant") },
			{ TEXT("CountAboveMax"), [](FTestEmitter& Em) { return Int(Em, 257); }, TEXT("in total") },
			{ TEXT("HugeFloatCount"), [](FTestEmitter& Em) { return Float(Em, 1e20f); }, TEXT("out of range") },
			{ TEXT("NegativeCount"), [](FTestEmitter& Em) { return Int(Em, -1); }, TEXT("out of range") },
			{ TEXT("VectorCount"), [](FTestEmitter& Em) { return Em.ConstantFloat2({ 1.0f, 2.0f }); }, TEXT("Expected a scalar") },
		};
		for (const FCountCase& CountCase : CountCases)
		{
			Cases.Add({ CountCase.Name, [MakeCount = CountCase.MakeCount](FTestEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
				return Em.Loop(Loop, Float(Em, 0.0f), MakeCount(Em), Em.Add(Loop, Float(Em, 1.0f)));
			}, {}, CountCase.ExpectedError });
		}

		Cases.Add({ TEXT("ConditionEscapes"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			const FValueRef Result = Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Condition);
			return Em.Select(Condition, Result, Float(Em, 0.0f));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("SubstrateIterationValue"), [](FTestEmitter& Em)
		{
			const FValueRef Loop = Em.LoopIterationValue(MIR::FType::MakeSubstrateData());
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 2), Loop);
		}, {}, TEXT("Expected a primitive, an aggregate or a tuple") });

		return Cases;
	}

	static void RunTestCase(FAutomationTestBase& Test, UMaterialInterface& TextureMaterial, bool bCompatibilityMode, const FTestCase& Case)
	{
		const FString Context = FString::Printf(TEXT("[%s, %s]"), Case.Name, bCompatibilityMode ? TEXT("Compatibility") : TEXT("Strict"));
		const FResult Result = Run(TextureMaterial, bCompatibilityMode, Case.Build);

		if (Case.ExpectedError)
		{
			const bool bFoundError = Result.Errors.ContainsByPredicate([&Case](const FString& Error)
			{
				return Error.Contains(Case.ExpectedError);
			});
			if (!bFoundError)
			{
				Test.AddError(FString::Printf(TEXT("%s Expected an error containing '%s', got: %s"), *Context, Case.ExpectedError,
					Result.Errors.IsEmpty() ? TEXT("no errors") : *FString::Join(Result.Errors, TEXT(" | "))));
			}
			if (Case.UnexpectedError && Result.Errors.ContainsByPredicate([&Case](const FString& Error) { return Error.Contains(Case.UnexpectedError); }))
			{
				Test.AddError(FString::Printf(TEXT("%s Unexpected error containing '%s': %s"), *Context, Case.UnexpectedError, *FString::Join(Result.Errors, TEXT(" | "))));
			}
			return;
		}

		if (!Result.Succeeded())
		{
			Test.AddError(FString::Printf(TEXT("%s The module failed: %s"), *Context, *FString::Join(Result.Errors, TEXT(" | "))));
			return;
		}

		if (!Result.InterpreterError.IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("%s %s"), *Context, *Result.InterpreterError));
			return;
		}

		bool bMatches = Result.Value.Num() == Case.Expected.Num();
		for (int32 Index = 0; bMatches && Index < Case.Expected.Num(); ++Index)
		{
			bMatches = FMath::IsNearlyEqual(Result.Value[Index], Case.Expected[Index], 1e-4 * FMath::Max(1.0, FMath::Abs(Case.Expected[Index])));
		}
		if (!bMatches)
		{
			auto ToString = [](TConstArrayView<double> Values)
			{
				return FString::JoinBy(Values, TEXT(", "), [](double Value) { return FString::SanitizeFloat(Value); });
			};
			Test.AddError(FString::Printf(TEXT("%s Expected (%s), got (%s)."), *Context, *ToString(Case.Expected), *ToString(Result.Value)));
		}

		const int32 NumLoops = CountOccurrences(Result.Dump, TEXT(" = Loop ("));
		if (NumLoops < Case.MinNumLoops)
		{
			Test.AddError(FString::Printf(TEXT("%s Expected at least %d loops in the dump, found %d:\n%s"), *Context, Case.MinNumLoops, NumLoops, *Result.Dump));
		}

		if (Case.ExpectedDump && !Result.Dump.Contains(Case.ExpectedDump, ESearchCase::CaseSensitive))
		{
			Test.AddError(FString::Printf(TEXT("%s Expected '%s' in the dump:\n%s"), *Context, Case.ExpectedDump, *Result.Dump));
		}

		if (Case.UnexpectedDump && Result.Dump.Contains(Case.UnexpectedDump, ESearchCase::CaseSensitive))
		{
			Test.AddError(FString::Printf(TEXT("%s Unexpected '%s' in the dump:\n%s"), *Context, Case.UnexpectedDump, *Result.Dump));
		}

		if (!ContainsInOrder(Result.Dump, Case.ExpectedDumpOrder))
		{
			Test.AddError(FString::Printf(TEXT("%s Expected '%s' in this order in the dump:\n%s"), *Context, *FString::Join(Case.ExpectedDumpOrder, TEXT("', '")), *Result.Dump));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRLoopTest, "System.Engine.MIR.Loops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRLoopTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRLoopTests;

	// The analysis resolves the texture the texture cases sample through a material referencing it.
	// MIR_TODO: remove once texture uniforms no longer depend on the material.
	TStrongObjectPtr<UMaterial> TextureMaterial(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionTextureObject* TextureObject = NewObject<UMaterialExpressionTextureObject>(TextureMaterial.Get());
	TextureObject->Texture = GEngine->DefaultTexture;
	TextureMaterial->GetExpressionCollection().AddExpression(TextureObject);
	TextureMaterial->UpdateCachedExpressionData();

	for (const FTestCase& Case : MakeTestCases())
	{
		for (const bool bCompatibilityMode : { true, false })
		{
			RunTestCase(*this, *TextureMaterial, bCompatibilityMode, Case);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DataDrivenShaderPlatformInfo.h"
#include "MaterialShared.h"
#include "MaterialTranslator.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionLoop.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialToMIR.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRModuleGeneration.h"
#include "Materials/MIR/MIRUserData.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "RHIShaderPlatform.h"
#include "ShaderCore.h"
#include "StaticParameterSet.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// These tests build loops directly with the MIR emitter, translate them to MIR and HLSL, and run the resulting linked
// instruction lists through a small interpreter that follows HLSL scoping rules: a value can only be read after it is
// evaluated and while the block evaluating it is executing. That verifies both the loop semantics and that the
// analyzer placed every instruction in a block where it can legally run.
namespace MaterialLoopTests
{
	using FValueRef = MIR::FValueRef;
	using FBuildFunction = TFunction<FValueRef(MIR::FEmitter&)>;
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

				case MIR::VK_SetMaterialOutput:
					Output = Read(static_cast<const MIR::FSetMaterialOutput*>(Instr)->Arg);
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

	struct FTranslationResult
	{
		// Errors reported by the translation, if it failed.
		TArray<FString> Errors;

		// The value the interpreter computed for the test output, if the translation succeeded.
		TArray<double> Value;

		// Set when the interpreter could not run the translated module.
		FString InterpreterError;

		// The generated HLSL, if the translation succeeded.
		FString HLSL;

		bool Succeeded() const { return Errors.IsEmpty(); }
	};

	static TStrongObjectPtr<UMaterial> CreateTestMaterial()
	{
		TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		Material->bEnableNewHLSLGeneratorOverridden = 1;
		Material->bEnableNewHLSLGenerator = 1;
		return Material;
	}

	// Translates a module whose only output is the value Build returns, evaluated in a dedicated pixel entry point.
	static FTranslationResult Translate(UMaterial& Material, EMaterialTranslatorProfile Profile, const FBuildFunction& Build)
	{
		FTranslationResult Result;

		FMaterialResource Resource;
		Resource.SetMaterial(&Material, nullptr, GMaxRHIShaderPlatform, EMaterialQualityLevel::High);
		FStaticParameterSet StaticParameters;
		Resource.GetStaticParameterSet(StaticParameters);

		FMemStackBase SharedAllocator;
		MIR::FUserData UserData{ SharedAllocator };
		MIR::FMetadataBuilder MetadataBuilder;
		MIR::FModule Module;
		MIR::FEmitter Emitter{ Module };
		Substrate::FSubstrateTranslatorData SubstrateTranslatorData;

		MaterialToMIR::DeclareMaterialAttributesAggregate(Emitter);

		const MIR::FMaterialSettings MaterialSettings = {
			.BlendMode = Resource.GetBlendMode(),
			.MaterialDomain = Resource.GetMaterialDomain(),
			.ShadingModels = Resource.GetShadingModels(),
			.bIsShadingModelFromMaterialExpression = Resource.IsShadingModelFromMaterialExpression(),
		};

		MIR::FBuildModuleParams BuildParams;
		BuildParams.Emitter = &Emitter;
		BuildParams.MaterialInterface = &Material;
		BuildParams.ShaderPlatform = GMaxRHIShaderPlatform;
		BuildParams.FeatureLevel = GetMaxSupportedFeatureLevel(GMaxRHIShaderPlatform);
		BuildParams.QualityLevel = EMaterialQualityLevel::High;
		BuildParams.MaterialSettings = MaterialSettings;
		BuildParams.StaticParameters = &StaticParameters;
		BuildParams.Profile = Profile;
		BuildParams.MetadataBuilder = &MetadataBuilder;
		BuildParams.SubstrateTranslatorData = &SubstrateTranslatorData;
		BuildParams.UserData = &UserData;
		BuildParams.Temporary_PostBuildCallback = [&Build](MIR::FEmitter& Em)
		{
			const FValueRef Value = Build(Em);
			Em.SetCustomOutputs(TestOutputName, { Value }, MIR::EMaterialOutputFrequency::PerPixel, MIR::ECustomOutputEvaluation::DedicatedEntryPoint);
		};

		MIR::FAnalyzeModuleParams AnalyzeParams;
		AnalyzeParams.MaterialInterface = &Material;
		AnalyzeParams.MaterialSettings = MaterialSettings;
		AnalyzeParams.MetadataBuilder = &MetadataBuilder;
		AnalyzeParams.SubstrateTranslatorData = &SubstrateTranslatorData;
		AnalyzeParams.BuildUserData = &UserData;
		AnalyzeParams.NumVertexInterpolatorSlotsPerPage = FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage;
		AnalyzeParams.MaxNumVertexInterpolatorPages = FMaterialIRToHLSLTranslation::MaxNumVertexInterpolatorPages;

		if (!MIR::BuildModuleGraph(BuildParams) || !MIR::AnalyzeModule(AnalyzeParams, Module))
		{
			for (const MIR::FModule::FError& Error : Module.GetErrors())
			{
				Result.Errors.Add(Error.Message);
			}
			if (Result.Errors.IsEmpty())
			{
				Result.Errors.Add(TEXT("The translation failed without reporting an error."));
			}
			return Result;
		}

		const MIR::FModule::FCustomOutputGroup* Group = Module.GetCustomOutputGroups().FindByPredicate([](const MIR::FModule::FCustomOutputGroup& Candidate)
		{
			return Candidate.Name == TestOutputName;
		});
		if (!Group || Group->EntryPointIndex == INDEX_NONE)
		{
			Result.InterpreterError = TEXT("The test output entry point is missing.");
			return Result;
		}

		FInterpreter Interpreter{ Module, Group->EntryPointIndex };
		Interpreter.Run(Result.Value, Result.InterpreterError);

		TMap<FString, FString> ShaderParameters;
		FShaderCompilerEnvironment Environment;
		FMaterialIRToHLSLTranslation Translation{
			.Module = &Module,
			.Material = &Resource,
			.StaticParameters = &StaticParameters,
		};
		Translation.Run(ShaderParameters, Environment);
		for (const TPair<FString, FString>& Parameter : ShaderParameters)
		{
			Result.HLSL += Parameter.Value;
		}

		return Result;
	}

	static int32 CountOccurrences(const FString& Text, const TCHAR* Pattern)
	{
		int32 Count = 0;
		for (int32 Index = Text.Find(Pattern, ESearchCase::CaseSensitive); Index != INDEX_NONE; Index = Text.Find(Pattern, ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + 1))
		{
			++Count;
		}
		return Count;
	}

	struct FTestCase
	{
		const TCHAR* Name;
		FBuildFunction Build;

		// The expected output value, one entry per component. Empty when the translation is expected to fail.
		TArray<double> Expected;

		// A substring of the error the translation is expected to fail with.
		const TCHAR* ExpectedError = nullptr;

		// The minimum number of loops expected in the generated HLSL.
		int32 MinNumLoopsInHLSL = 0;

		// A substring expected in the generated HLSL.
		const TCHAR* ExpectedHLSL = nullptr;

		// Substrings expected to appear in this order in the generated HLSL.
		TArray<const TCHAR*> ExpectedHLSLOrder;

		// A substring that must not appear in the generated HLSL, e.g. a constant only used by attributes that aren't live.
		const TCHAR* UnexpectedHLSL = nullptr;

		// A substring no error of a failing translation may contain, e.g. an error caused by another one.
		const TCHAR* UnexpectedError = nullptr;
	};

	// Shorthands keeping the test graphs readable.
	static FValueRef Float(MIR::FEmitter& Em, float X) { return Em.ConstantFloat(X); }
	static FValueRef Int(MIR::FEmitter& Em, int32 X) { return Em.ConstantInt(X); }
	static FValueRef ToFloat(MIR::FEmitter& Em, FValueRef Value) { return Em.CastToFloat(Value, 1); }
	static FValueRef Sub(MIR::FEmitter& Em, FValueRef A, FValueRef B) { return Em.Operator(MIR::BO_Subtract, A, B); }
	static FValueRef IsEven(MIR::FEmitter& Em, FValueRef IntValue) { return Em.Operator(MIR::BO_Equals, Em.Operator(MIR::BO_Modulo, IntValue, Int(Em, 2)), Int(Em, 0)); }
	static FValueRef Uniform(MIR::FEmitter& Em, const TCHAR* Name, float Default) { return Em.NamedPrimitiveUniform(FName(Name), Float(Em, Default)); }

	// A small aggregate for the tests, with a float A, a float3 B and a float C.
	static const MIR::FAggregate* GetTestAggregate()
	{
		static const MIR::FAggregateAttribute Attributes[] = {
			{ .Name = TEXT("A"), .Type = MIR::FType::MakeFloatScalar() },
			{ .Name = TEXT("B"), .Type = MIR::FType::MakeFloatVector(3) },
			{ .Name = TEXT("C"), .Type = MIR::FType::MakeFloatScalar() },
		};
		static const MIR::FAggregate Aggregate{ .Name = TEXT("LoopTestAggregate"), .Attributes = Attributes };
		return &Aggregate;
	}

	static FValueRef MakeTestAggregate(MIR::FEmitter& Em, FValueRef A, FValueRef B, FValueRef C)
	{
		const FValueRef Attributes[] = { A, B, C };
		return Em.Aggregate(GetTestAggregate(), {}, Attributes);
	}

	static FValueRef Float3(MIR::FEmitter& Em, float X, float Y, float Z) { return Em.ConstantFloat3({ X, Y, Z }); }
	static FValueRef AttrA(MIR::FEmitter& Em, FValueRef Value) { return Em.Subscript(Value, 0); }
	static FValueRef AttrB(MIR::FEmitter& Em, FValueRef Value) { return Em.Subscript(Value, 1); }
	static FValueRef AttrC(MIR::FEmitter& Em, FValueRef Value) { return Em.Subscript(Value, 2); }

	// Returns the iteration value of a loop of the type of Init, which its Loop() is then given.
	static FValueRef MakeIterationValue(MIR::FEmitter& Em, FValueRef Init) { return Em.LoopIterationValue(Init->Type); }

	// Sum of Index over Count iterations.
	static FValueRef SumOfIndices(MIR::FEmitter& Em, FValueRef Count)
	{
		const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
		return Em.Loop(Loop, Float(Em, 0.0f), Count, Em.Add(Loop, ToFloat(Em, Em.LoopIterationIndex(Loop))));
	}

	// An outer loop adding up the results of an inner loop counting from the outer index, or from zero if it doesn't depend
	// on the outer loop, which then runs before it.
	static FValueRef NestedLoops(MIR::FEmitter& Em, int32 OuterCount, int32 InnerCount, bool bInnerDependsOnOuter)
	{
		const FValueRef Outer = MakeIterationValue(Em, Float(Em, 0.0f));
		const FValueRef InnerInit = bInnerDependsOnOuter ? ToFloat(Em, Em.LoopIterationIndex(Outer)) : Float(Em, 0.0f);
		const FValueRef Inner = MakeIterationValue(Em, InnerInit);
		const FValueRef InnerResult = Em.Loop(Inner, InnerInit, Int(Em, InnerCount), Em.Add(Inner, Float(Em, 1.0f)));
		return Em.Loop(Outer, Float(Em, 0.0f), Int(Em, OuterCount), Em.Add(Outer, InnerResult));
	}

	// Calls a user HLSL function taking no argument and returning a float, which the interpreter models as having a side effect.
	static FValueRef CallTestFunction(MIR::FEmitter& Em)
	{
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = TEXTVIEW("LoopTestFunction");
		Desc.ReturnType = MIR::FType::MakeFloatScalar();
		Desc.Code = TEXTVIEW("return 1.0f;");
		return Em.Call(Em.FunctionHLSL(Desc), {});
	}

	// The red channel of the test texture, referenced by the test material, sampled with an automatic or the given mip level.
	static FValueRef SampleTestTexture(MIR::FEmitter& Em, FValueRef TexCoord, FValueRef MipLevel = {})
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

		Cases.Add({ TEXT("Sum"), [](MIR::FEmitter& Em)
		{
			return SumOfIndices(Em, Int(Em, 10));
		}, { 45.0 }, nullptr, 1 });

		Cases.Add({ TEXT("ZeroIterations"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 7.0f));
			return Em.Loop(Loop, Float(Em, 7.0f), Int(Em, 0), Em.Add(Loop, Float(Em, 1.0f)));
		}, { 7.0 } });

		// The initial value and the next value are cast to the type of the loop.
		Cases.Add({ TEXT("ExplicitType"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = Em.LoopIterationValue(MIR::FType::MakeFloatVector(3));
			return Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 2), Em.Add(Loop, Em.ConstantFloat3({ 1.0f, 2.0f, 3.0f })));
		}, { 3.0, 5.0, 7.0 }, nullptr, 1 });

		Cases.Add({ TEXT("Identity"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 5.0f));
			return Em.Loop(Loop, Float(Em, 5.0f), Int(Em, 3), Loop);
		}, { 5.0 }, nullptr, 1 });

		// A float constant count is cast to an integer.
		Cases.Add({ TEXT("FloatCount"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			return Em.Loop(Loop, Float(Em, 1.0f), Float(Em, 6.0f), Em.Multiply(Loop, Float(Em, 2.0f)));
		}, { 64.0 }, nullptr, 1 });

		// The exit condition stops the loop at the end of the iteration it is false in.
		Cases.Add({ TEXT("ExitCondition"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			const FValueRef Next = Em.Multiply(Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 100), Next, Em.Operator(MIR::BO_LessThan, Next, Float(Em, 1000.0f)));
		}, { 1024.0 }, nullptr, 1, TEXT("break;") });

		// The exit condition reads the iteration value before it is replaced by the next one.
		Cases.Add({ TEXT("ExitConditionOnIterationValue"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 3.0f));
			return Em.Loop(Loop, Float(Em, 3.0f), Int(Em, 10), Sub(Em, Loop, Float(Em, 1.0f)), Loop);
		}, { -1.0 }, nullptr, 1, nullptr, { TEXT("bool _c0 = "), TEXT("_0 = _"), TEXT("if (!_c0)") } });

		Cases.Add({ TEXT("ConstantTrueExitCondition"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Em.ConstantBool(true));
		}, { 4.0 }, nullptr, 1 });

		Cases.Add({ TEXT("MaxCount"), [](MIR::FEmitter& Em)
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
			Cases.Add({ TEXT("VectorIterationValue"), [](MIR::FEmitter& Em)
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
			Cases.Add({ TEXT("Nested"), [](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("Triangular"), [](MIR::FEmitter& Em)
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
			Cases.Add({ TEXT("InnerReadsOuterIterationValue"), [](MIR::FEmitter& Em)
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
			Cases.Add({ TEXT("BranchInBody"), [](MIR::FEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef Index = Em.LoopIterationIndex(Loop);
				return Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 8), Em.Branch(IsEven(Em, Index), Em.Add(Loop, ToFloat(Em, Index)), Em.Multiply(Loop, Float(Em, 1.5f))));
			}, { ExpectedValue }, nullptr, 1 });
		}

		// A branch lowered as a select keeps each arm in its own local.
		Cases.Add({ TEXT("SelectBranchInBody"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Em.ConstantFloat2({ 1.0f, 2.0f }));
			const FValueRef LoopX = Em.Subscript(Loop, 0);
			const FValueRef LoopY = Em.Subscript(Loop, 1);
			const FValueRef Next = Em.Branch(IsEven(Em, Em.LoopIterationIndex(Loop)), Em.Vector2(LoopY, LoopX), Em.Vector2(LoopY, LoopY));
			return Em.Loop(Loop, Em.ConstantFloat2({ 1.0f, 2.0f }), Int(Em, 3), Next);
		}, { 1.0, 1.0 }, nullptr, 1, TEXT("_3 = select(_2, _4, _5)") });

		// A branch on the iteration value itself stops it from changing once it saturates.
		Cases.Add({ TEXT("BranchOnIterationValue"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Increased = Em.Add(Loop, ToFloat(Em, Em.Add(Em.LoopIterationIndex(Loop), Int(Em, 1))));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 10), Em.Branch(Em.Operator(MIR::BO_GreaterThanOrEquals, Loop, Float(Em, 10.0f)), Loop, Increased));
		}, { 10.0 }, nullptr, 1 });

		// Each arm of a dynamic branch is a loop of its own.
		for (const bool bCondition : { true, false })
		{
			Cases.Add({ bCondition ? TEXT("LoopInBranchTrue") : TEXT("LoopInBranchFalse"), [bCondition](MIR::FEmitter& Em)
			{
				const FValueRef Condition = Em.Operator(MIR::BO_GreaterThan, Uniform(Em, TEXT("LoopTestSwitch"), bCondition ? 1.0f : 0.0f), Float(Em, 0.5f));
				const FValueRef Sum = SumOfIndices(Em, Int(Em, 4));
				const FValueRef ProductLoop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef Product = Em.Loop(ProductLoop, Float(Em, 1.0f), Int(Em, 3), Em.Multiply(ProductLoop, Float(Em, 3.0f)));
				return Em.Branch(Condition, Sum, Product);
			}, { bCondition ? 6.0 : 27.0 }, nullptr, 2 });
		}

		// The result of a loop is the initial value of the next one.
		Cases.Add({ TEXT("SequentialLoops"), [](MIR::FEmitter& Em)
		{
			const FValueRef First = SumOfIndices(Em, Int(Em, 5));
			const FValueRef Loop = MakeIterationValue(Em, First);
			return Em.Loop(Loop, First, Int(Em, 10), Em.Add(Loop, Float(Em, 1.0f)));
		}, { 20.0 }, nullptr, 2 });

		// Two loops with the same count and initial value but different bodies must stay distinct.
		Cases.Add({ TEXT("SiblingLoopsAreDistinct"), [](MIR::FEmitter& Em)
		{
			const FValueRef LoopA = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef SumA = Em.Loop(LoopA, Float(Em, 0.0f), Int(Em, 5), Em.Add(LoopA, ToFloat(Em, Em.LoopIterationIndex(LoopA))));
			const FValueRef LoopB = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef IndexB = ToFloat(Em, Em.LoopIterationIndex(LoopB));
			const FValueRef SumB = Em.Loop(LoopB, Float(Em, 0.0f), Int(Em, 5), Em.Add(LoopB, Em.Multiply(IndexB, IndexB)));
			return Em.Add(SumA, Em.Multiply(SumB, Float(Em, 100.0f)));
		}, { 3010.0 }, nullptr, 2 });

		// A value used only in the inner loop but depending only on the outer loop is computed once per outer iteration.
		Cases.Add({ TEXT("InvariantHoistedOutOfInnerLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Invariant = Em.Multiply(ToFloat(Em, Em.LoopIterationIndex(OuterLoop)), Float(Em, 1234.5f));
			const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 2), Em.Add(InnerLoop, Invariant));
			return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(OuterLoop, Inner));
		}, { 7407.0 }, nullptr, 2, nullptr, { TEXT("for (int _i"), TEXT("1234.5"), TEXT("for (int _i") } });

		// A value used both inside and after a loop it doesn't depend on.
		Cases.Add({ TEXT("InvariantSharedWithOutside"), [](MIR::FEmitter& Em)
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
			Cases.Add({ TEXT("BranchBetweenInnerLoops"), [](MIR::FEmitter& Em)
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
			Cases.Add({ TEXT("Complex"), [](MIR::FEmitter& Em)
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
			Cases.Add({ bTooMany ? TEXT("TooManyLoops") : TEXT("ManySiblingLoops"), [NumLoops](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("NestedLoopsAtMaxIterations"), [](MIR::FEmitter& Em) { return NestedLoops(Em, 16, 15, true); }, { 120.0 + 16.0 * 15.0 }, nullptr, 2 });
		Cases.Add({ TEXT("NestedLoopsAboveMaxIterations"), [](MIR::FEmitter& Em) { return NestedLoops(Em, 16, 16, true); }, {}, TEXT("in total") });
		Cases.Add({ TEXT("InvariantNestedLoopIterations"), [](MIR::FEmitter& Em) { return NestedLoops(Em, 2, 200, false); }, { 400.0 }, nullptr, 2 });
		Cases.Add({ TEXT("SiblingLoopsAboveMaxIterations"), [](MIR::FEmitter& Em)
		{
			return Em.Add(SumOfIndices(Em, Int(Em, 200)), SumOfIndices(Em, Int(Em, 100)));
		}, {}, TEXT("in total") });

		// A call to a user function may have side effects, so it runs in the loop body even though it doesn't depend on the
		// iteration, as does a value depending on it. Hoisted, each would run once instead of four times.
		Cases.Add({ TEXT("ImpureCallNotHoisted"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, CallTestFunction(Em)));
		}, { 1.0 + 2.0 + 3.0 + 4.0 }, nullptr, 1 });
		Cases.Add({ TEXT("ValueDependingOnImpureCallNotHoisted"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Em.Multiply(CallTestFunction(Em), Float(Em, 2.0f))));
		}, { 2.0 * (1.0 + 2.0 + 3.0 + 4.0) }, nullptr, 1 });

		// A condition that is always false stops the loop after its first iteration.
		Cases.Add({ TEXT("ConstantFalseCondition"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Em.ConstantBool(false));
		}, { 1.0 }, nullptr, 1, nullptr, {}, TEXT("break") });

		// An error in the initial value doesn't keep the body alive outside of the loop, which would report it as used outside.
		Cases.Add({ TEXT("InitError"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Em.Error(TEXTVIEW("LoopTestInitError")), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)));
		}, {}, TEXT("LoopTestInitError"), 0, nullptr, {}, nullptr, TEXT("outside of the block") });

		// An error in the condition doesn't keep the next value, which reads the iteration value, alive outside of the loop.
		Cases.Add({ TEXT("ConditionError"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Em.Error(TEXTVIEW("LoopTestConditionError")));
		}, {}, TEXT("LoopTestConditionError"), 0, nullptr, {}, nullptr, TEXT("outside of the block") });

		// The iteration values of distinct loops of the same type are distinct values. The select picks the inner one in its
		// first component, which componentwise folding must not mistake for the outer one.
		Cases.Add({ TEXT("DistinctIterationValues"), [](MIR::FEmitter& Em)
		{
			const FValueRef Outer = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Inner = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Picked = Em.Select(Em.ConstantBool2(false, true), Em.Vector2(Outer, Outer), Em.Vector2(Inner, Inner));
			const FValueRef InnerResult = Em.Loop(Inner, Float(Em, 10.0f), Int(Em, 1), Em.Add(Em.Subscript(Picked, 0), Float(Em, 1.0f)));
			return Em.Loop(Outer, Float(Em, 0.0f), Int(Em, 1), InnerResult);
		}, { 11.0 } });

		// Nine loops nested in each other, each running once with a body reading the index of every loop around it.
		Cases.Add({ TEXT("DeeplyNestedLoops"), [](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("ManyChainedLoops"), [](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("DerivativeInFixedLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Em.PartialDerivative(Loop, MIR::EDerivativeAxis::X)));
		}, { 4.0 } });

		// A derivative not depending on the iteration of a loop with exit condition is computed outside of it.
		Cases.Add({ TEXT("InvariantDerivativeInConditionalLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Derivative = Em.PartialDerivative(Uniform(Em, TEXT("LoopTestDerivative"), 3.0f), MIR::EDerivativeAxis::Y);
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Derivative), Condition);
		}, { 3.0 } });

		// Aggregate loops carry each attribute through the iterations.
		Cases.Add({ TEXT("AggregateLoop"), [](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("AggregateLoopAttributesReadByTheBody"), [](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("AggregateLoopIndex"), [](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("AggregateLoopUnchangedAttributes"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 4.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), AttrB(Em, Loop), AttrC(Em, Loop));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Next);
			return Em.Add(AttrA(Em, Result), AttrC(Em, Result));
		}, { 7.0 }, nullptr, 1 });

		// Each attribute of the next value is computed from the iteration value before any is updated.
		Cases.Add({ TEXT("AggregateLoopSwap"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 1.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 2.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, AttrC(Em, Loop), AttrB(Em, Loop), AttrA(Em, Loop));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Next);
			return Em.Add(Em.Multiply(AttrA(Em, Result), Float(Em, 10.0f)), AttrC(Em, Result));
		}, { 21.0 } });

		Cases.Add({ TEXT("AggregateLoopWithCondition"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), Em.Add(AttrB(Em, Loop), Float(Em, 1.0f)), AttrC(Em, Loop));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, AttrA(Em, Loop), Float(Em, 2.0f));
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 8), Next, Condition);
			return Em.Add(AttrA(Em, Result), Em.Subscript(AttrB(Em, Result), 0));
		}, { 6.0 } });

		// A float loop reading the outer aggregate loop's iteration value.
		Cases.Add({ TEXT("FloatLoopInAggregateLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 1.0f, 2.0f, 3.0f), Float(Em, 0.0f));
			const FValueRef Outer = MakeIterationValue(Em, Init);
			const FValueRef Inner = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerResult = Em.Loop(Inner, Float(Em, 0.0f), Int(Em, 3), Em.Add(Inner, Em.Subscript(AttrB(Em, Outer), 1)));
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Outer), InnerResult), AttrB(Em, Outer), Float(Em, 0.0f));
			return AttrA(Em, Em.Loop(Outer, Init, Int(Em, 2), Next));
		}, { 12.0 }, nullptr, 2 });

		// An aggregate loop starting from the iteration value of an outer aggregate loop.
		Cases.Add({ TEXT("AggregateLoopInAggregateLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 5.0f));
			const FValueRef Outer = MakeIterationValue(Em, Init);
			const FValueRef Inner = MakeIterationValue(Em, Init);
			const FValueRef InnerNext = MakeTestAggregate(Em, Em.Add(AttrA(Em, Inner), Float(Em, 1.0f)), AttrB(Em, Inner), AttrC(Em, Inner));
			const FValueRef Result = Em.Loop(Outer, Init, Int(Em, 3), Em.Loop(Inner, Outer, Int(Em, 2), InnerNext));
			return Em.Add(AttrA(Em, Result), AttrC(Em, Result));
		}, { 11.0 }, nullptr, 2 });

		// The loop is read for A, then for B once analyzed, from inside another loop, reopening the scope of its body.
		Cases.Add({ TEXT("AggregateLoopReadAgainInsideLoop"), [](MIR::FEmitter& Em)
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
			Cases.Add({ bInvariantA ? TEXT("AggregateLoopInvariantAttributeReadAgain") : TEXT("AggregateLoopReadAgain"), [bInvariantA](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("AggregateBranchReadAgainInLoop"), [](MIR::FEmitter& Em)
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
			Cases.Add({ bLoopFirst ? TEXT("AggregateSharedWithOutsideLoopFirst") : TEXT("AggregateSharedWithOutsideBranchFirst"), [bLoopFirst](MIR::FEmitter& Em)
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
		Cases.Add({ TEXT("AggregateAttributeReadOnlyByCondition"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f));
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Next = MakeTestAggregate(Em, Em.Add(AttrA(Em, Loop), Float(Em, 1.0f)), AttrB(Em, Loop), Em.Add(AttrC(Em, Loop), Float(Em, 1.0f)));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, AttrC(Em, Loop), Float(Em, 1.0f));
			return AttrA(Em, Em.Loop(Loop, Init, Int(Em, 8), Next, Condition));
		}, { 2.0 }, nullptr, 1 });

		// Breaking with a value: the next value is a branch whose true arm is the value to break with, and the exit condition
		// is its negation. The false arm is only evaluated when the loop continues.
		Cases.Add({ TEXT("Break"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef bBreak = Em.Operator(MIR::BO_GreaterThanOrEquals, Loop, Float(Em, 3.0f));
			const FValueRef Continued = Em.Add(Loop, Em.Min(Em.Add(Em.Multiply(ToFloat(Em, Em.LoopIterationIndex(Loop)), Float(Em, 777.5f)), Float(Em, 1.0f)), Float(Em, 1.0f)));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 10), Em.Branch(bBreak, Em.Multiply(Loop, Float(Em, 10.0f)), Continued), Em.Not(bBreak));
		}, { 30.0 }, nullptr, 1, nullptr, { TEXT("for (int _i"), TEXT("else"), TEXT("777.5") } });

		// The initial value is a uniform, and the body reads a uniform and a value computed from uniforms only.
		Cases.Add({ TEXT("UniformInputs"), [](MIR::FEmitter& Em)
		{
			const FValueRef Init = Uniform(Em, TEXT("LoopTestInit"), 2.0f);
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Offset = Em.Multiply(Uniform(Em, TEXT("LoopTestOffset"), 1.0f), Float(Em, 2.0f));
			return Em.Loop(Loop, Init, Int(Em, 3), Em.Add(Em.Multiply(Loop, Uniform(Em, TEXT("LoopTestScale"), 3.0f)), Offset));
		}, { 80.0 }, nullptr, 1 });

		// The loop is also evaluated per vertex, in another entry point and stage.
		Cases.Add({ TEXT("SharedWithVertexStage"), [](MIR::FEmitter& Em)
		{
			const FValueRef Result = SumOfIndices(Em, Int(Em, 10));
			Em.SetCustomOutputs(TEXT("LoopTestVertex"), { Result }, MIR::EMaterialOutputFrequency::PerVertex);
			return Result;
		}, { 45.0 }, nullptr, 2 });

		// Every pixel runs the same iterations of a loop without exit condition, so a sample with automatic mip selection in
		// it is well defined.
		Cases.Add({ TEXT("TextureSampleInFixedLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Loop, Loop));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample));
		}, { 4.0 }, nullptr, 1 });

		// A sample with an explicit mip level doesn't need derivatives, so it may depend on the iteration of a loop with exit
		// condition.
		Cases.Add({ TEXT("TextureSampleLevelInConditionalLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Loop, Loop), Float(Em, 0.0f));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample), Condition);
		}, { 3.0 }, nullptr, 1 });

		Cases.Add({ TEXT("MatrixLoop"), [](MIR::FEmitter& Em)
		{
			const MIR::FType Float2x2 = MIR::FType::MakeFloat(2, 2);
			const FValueRef Init = Em.Cast(Float(Em, 0.0f), Float2x2);
			const FValueRef Loop = MakeIterationValue(Em, Init);
			const FValueRef Result = Em.Loop(Loop, Init, Int(Em, 3), Em.Add(Loop, Em.Cast(Float(Em, 1.0f), Float2x2)));
			return Em.Subscript(Result, 3);
		}, { 3.0 }, nullptr, 1 });

		// Invalid uses, reported by the emitter or the analyzer.

		Cases.Add({ TEXT("AggregateIndexOfNeverClosedLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, MakeTestAggregate(Em, Float(Em, 0.0f), Float3(Em, 0.0f, 0.0f, 0.0f), Float(Em, 0.0f)));
			return ToFloat(Em, Em.LoopIterationIndex(Loop));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("IterationValueInInit"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			return Em.Loop(Loop, Em.Add(Loop, Float(Em, 1.0f)), Int(Em, 2), Em.Add(Loop, Float(Em, 1.0f)));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("DerivativeInConditionalLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Em.PartialDerivative(Em.Multiply(Loop, Float(Em, 2.0f)), MIR::EDerivativeAxis::X)), Condition);
		}, {}, TEXT("loop with an exit condition") });

		Cases.Add({ TEXT("TextureSampleInConditionalLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Loop, Loop));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample), Condition);
		}, {}, TEXT("loop with an exit condition") });

		// The sample doesn't depend on the iteration, but its coordinates come from an impure call, which keeps it in the loop.
		Cases.Add({ TEXT("TextureSampleOnImpureValueInConditionalLoop"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Call = CallTestFunction(Em);
			const FValueRef Sample = SampleTestTexture(Em, Em.Vector2(Call, Call));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 8), Em.Add(Em.Add(Loop, Float(Em, 1.0f)), Sample), Condition);
		}, {}, TEXT("loop with an exit condition") });

		// The derivative only depends on the inner loop, which runs without exit condition but inside a loop with one.
		Cases.Add({ TEXT("DerivativeInFixedLoopInConditionalLoop"), [](MIR::FEmitter& Em)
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
			FValueRef (*MakeEscapingValue)(MIR::FEmitter&, FValueRef Loop);
		};
		static const FEscapeCase EscapeCases[] = {
			{ TEXT("IndexEscapes"), [](MIR::FEmitter& Em, FValueRef Loop) { return ToFloat(Em, Em.LoopIterationIndex(Loop)); } },
			{ TEXT("BodyValueEscapes"), [](MIR::FEmitter& Em, FValueRef Loop) { return Em.Multiply(Loop, Float(Em, 2.0f)); } },
			{ TEXT("IterationValueEscapes"), [](MIR::FEmitter&, FValueRef Loop) { return Loop; } },
		};
		for (const FEscapeCase& EscapeCase : EscapeCases)
		{
			Cases.Add({ EscapeCase.Name, [MakeEscapingValue = EscapeCase.MakeEscapingValue](MIR::FEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
				const FValueRef Escaping = MakeEscapingValue(Em, Loop);
				return Em.Add(Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 4), Em.Add(Loop, Escaping)), Escaping);
			}, {}, TEXT("used outside of the block defining it") });
		}

		Cases.Add({ TEXT("InnerIndexEscapesIntoOuterBody"), [](MIR::FEmitter& Em)
		{
			const FValueRef OuterLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerLoop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef InnerIndex = ToFloat(Em, Em.LoopIterationIndex(InnerLoop));
			const FValueRef Inner = Em.Loop(InnerLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(InnerLoop, InnerIndex));
			return Em.Loop(OuterLoop, Float(Em, 0.0f), Int(Em, 3), Em.Add(OuterLoop, Em.Add(Inner, InnerIndex)));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("NeverClosed"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			return Em.Add(Loop, Float(Em, 1.0f));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("ClosedTwice"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 1.0f));
			return Em.Add(Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f))), Em.Loop(Loop, Float(Em, 1.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 2.0f))));
		}, {}, TEXT("closed more than once") });

		Cases.Add({ TEXT("EndOfNonLoop"), [](MIR::FEmitter& Em)
		{
			return Em.Loop(Float(Em, 1.0f), Float(Em, 0.0f), Int(Em, 1), Float(Em, 2.0f));
		}, {}, TEXT("Expected a loop iteration value") });

		// Invalid counts.
		struct FCountCase
		{
			const TCHAR* Name;
			FValueRef (*MakeCount)(MIR::FEmitter&);
			const TCHAR* ExpectedError;
		};
		static const FCountCase CountCases[] = {
			{ TEXT("NonConstantCount"), [](MIR::FEmitter& Em) { return Uniform(Em, TEXT("LoopTestCount"), 6.0f); }, TEXT("must be a constant") },
			{ TEXT("CountFromLoop"), [](MIR::FEmitter& Em) { return SumOfIndices(Em, Int(Em, 5)); }, TEXT("must be a constant") },
			{ TEXT("CountAboveMax"), [](MIR::FEmitter& Em) { return Int(Em, 257); }, TEXT("in total") },
			{ TEXT("HugeFloatCount"), [](MIR::FEmitter& Em) { return Float(Em, 1e20f); }, TEXT("out of range") },
			{ TEXT("NegativeCount"), [](MIR::FEmitter& Em) { return Int(Em, -1); }, TEXT("out of range") },
			{ TEXT("VectorCount"), [](MIR::FEmitter& Em) { return Em.ConstantFloat2({ 1.0f, 2.0f }); }, TEXT("Expected a scalar") },
		};
		for (const FCountCase& CountCase : CountCases)
		{
			Cases.Add({ CountCase.Name, [MakeCount = CountCase.MakeCount](MIR::FEmitter& Em)
			{
				const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
				return Em.Loop(Loop, Float(Em, 0.0f), MakeCount(Em), Em.Add(Loop, Float(Em, 1.0f)));
			}, {}, CountCase.ExpectedError });
		}

		Cases.Add({ TEXT("ConditionEscapes"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = MakeIterationValue(Em, Float(Em, 0.0f));
			const FValueRef Condition = Em.Operator(MIR::BO_LessThan, Loop, Float(Em, 2.0f));
			const FValueRef Result = Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 4), Em.Add(Loop, Float(Em, 1.0f)), Condition);
			return Em.Select(Condition, Result, Float(Em, 0.0f));
		}, {}, TEXT("used outside of the block defining it") });

		Cases.Add({ TEXT("SubstrateIterationValue"), [](MIR::FEmitter& Em)
		{
			const FValueRef Loop = Em.LoopIterationValue(MIR::FType::MakeSubstrateData());
			return Em.Loop(Loop, Float(Em, 0.0f), Int(Em, 2), Loop);
		}, {}, TEXT("Expected a primitive or aggregate") });

		return Cases;
	}

	static void RunTestCase(FAutomationTestBase& Test, UMaterial& Material, EMaterialTranslatorProfile Profile, const FTestCase& Case)
	{
		const FString Context = FString::Printf(TEXT("[%s, %s]"), Case.Name, Profile == EMaterialTranslatorProfile::Strict ? TEXT("Strict") : TEXT("Compatibility"));
		const FTranslationResult Result = Translate(Material, Profile, Case.Build);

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
			Test.AddError(FString::Printf(TEXT("%s Translation failed: %s"), *Context, *FString::Join(Result.Errors, TEXT(" | "))));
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

		const int32 NumLoopsInHLSL = CountOccurrences(Result.HLSL, TEXT("for (int _i"));
		if (NumLoopsInHLSL < Case.MinNumLoopsInHLSL)
		{
			Test.AddError(FString::Printf(TEXT("%s Expected at least %d loops in the generated HLSL, found %d."), *Context, Case.MinNumLoopsInHLSL, NumLoopsInHLSL));
		}

		if (Case.ExpectedHLSL && !Result.HLSL.Contains(Case.ExpectedHLSL, ESearchCase::CaseSensitive))
		{
			Test.AddError(FString::Printf(TEXT("%s Expected '%s' in the generated HLSL."), *Context, Case.ExpectedHLSL));
		}

		if (const int32 UnexpectedPosition = Case.UnexpectedHLSL ? Result.HLSL.Find(Case.UnexpectedHLSL, ESearchCase::CaseSensitive) : INDEX_NONE; UnexpectedPosition != INDEX_NONE)
		{
			Test.AddError(FString::Printf(TEXT("%s Unexpected '%s' in the generated HLSL: %s"), *Context, Case.UnexpectedHLSL, *Result.HLSL.Mid(FMath::Max(0, UnexpectedPosition - 300), 400)));
		}

		int32 SearchPosition = 0;
		for (const TCHAR* Expected : Case.ExpectedHLSLOrder)
		{
			SearchPosition = Result.HLSL.Find(Expected, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchPosition);
			if (SearchPosition == INDEX_NONE)
			{
				Test.AddError(FString::Printf(TEXT("%s Expected '%s' in the generated HLSL, after the previous expected parts."), *Context, Expected));
				break;
			}
			++SearchPosition;
		}
	}

	template<typename ExpressionType>
	static ExpressionType* AddExpression(UMaterial& Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material);
		Material.GetExpressionCollection().AddExpression(Expression);
		Expression->Material = &Material;
		return Expression;
	}

	template<typename ExpressionType>
	static ExpressionType* AddExpression(UMaterialFunction& Function)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Function);
		Function.GetExpressionCollection().AddExpression(Expression);
		Expression->Function = &Function;
		return Expression;
	}

	// Translates the material, or the preview of the given expression in it, reporting its errors, whether its module contains a
	// loop, its HLSL and optionally its insights.
	static void TranslateMaterial(UMaterial& Material, TArray<FString>& OutErrors, bool& bOutHasLoop, FString& OutHLSL, UMaterialExpression* PreviewExpression = nullptr, FMaterialInsights* Insights = nullptr);

	// Returns whether the block, or any block nested in it, contains a loop.
	static bool ContainsLoop(const MIR::FBlock& Block, int32 EntryPointIndex)
	{
		for (const MIR::FInstruction* Instr = Block.Instructions; Instr; Instr = Instr->GetNext(EntryPointIndex))
		{
			if (Instr->As<MIR::FLoop>())
			{
				return true;
			}
			if (const MIR::FBranch* Branch = Instr->As<MIR::FBranch>())
			{
				if (ContainsLoop(Branch->TrueBlock[EntryPointIndex], EntryPointIndex) || ContainsLoop(Branch->FalseBlock[EntryPointIndex], EntryPointIndex))
				{
					return true;
				}
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLoopEmitterTest,
	"System.Engine.Materials.Loops.Emitter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialLoopEmitterTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLoopTests;

	TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

	// The texture the texture cases sample must be referenced by the material.
	UMaterialExpressionTextureObject* TextureObject = AddExpression<UMaterialExpressionTextureObject>(*Material);
	TextureObject->Texture = GEngine->DefaultTexture;
	Material->UpdateCachedExpressionData();

	for (const FTestCase& Case : MakeTestCases())
	{
		for (const EMaterialTranslatorProfile Profile : { EMaterialTranslatorProfile::Compatibility, EMaterialTranslatorProfile::Strict })
		{
			RunTestCase(*this, *Material, Profile, Case);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialLoopExpressionTest,
	"System.Engine.Materials.Loops.Expressions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialLoopExpressionTest::RunTest(const FString& Parameters)
{
	using namespace MaterialLoopTests;

	// Emissive = sum over four iterations of (Value + Index), starting at 0.5. Count and Init come either from constant
	// nodes, making it a float loop, or from the ConstCount and ConstInit properties, making it a float4 loop.
	// Optionally Index is also read outside of the loop, which is an error.
	auto TranslateLoopMaterial = [](bool bCountFromNode, bool bLeakIndex, TArray<FString>& OutErrors, bool& bOutHasLoop, FString& OutHLSL)
	{
		TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

		UMaterialExpressionLoop* Loop = AddExpression<UMaterialExpressionLoop>(*Material);
		if (bCountFromNode)
		{
			UMaterialExpressionConstant* Count = AddExpression<UMaterialExpressionConstant>(*Material);
			Count->R = 4.0f;
			Loop->Count.Connect(0, Count);

			UMaterialExpressionConstant* Init = AddExpression<UMaterialExpressionConstant>(*Material);
			Init->R = 0.5f;
			Loop->Init.Connect(0, Init);
		}
		else
		{
			Loop->ConstCount = 4;
			Loop->ConstInit = 0.5f;
		}

		UMaterialExpressionLoopIteration* Iteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
		Iteration->SetLoop(Loop);

		UMaterialExpressionAdd* Next = AddExpression<UMaterialExpressionAdd>(*Material);
		Next->A.Connect(1, Iteration);
		Next->B.Connect(0, Iteration);
		Loop->Next.Connect(0, Next);

		if (bLeakIndex)
		{
			UMaterialExpressionAdd* Leak = AddExpression<UMaterialExpressionAdd>(*Material);
			Leak->A.Connect(0, Loop);
			Leak->B.Connect(0, Iteration);
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Leak);
		}
		else
		{
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Loop);
		}
		TranslateMaterial(*Material, OutErrors, bOutHasLoop, OutHLSL);
	};

	for (const bool bCountFromNode : { true, false })
	{
		const TCHAR* Variant = bCountFromNode ? TEXT("count and init from nodes") : TEXT("count and init from properties");

		TArray<FString> Errors;
		bool bHasLoop = false;
		FString HLSL;
		TranslateLoopMaterial(bCountFromNode, false, Errors, bHasLoop, HLSL);
		UTEST_TRUE(*FString::Printf(TEXT("A loop material translates, %s (%s)"), Variant, *FString::Join(Errors, TEXT(" | "))), Errors.IsEmpty());
		UTEST_TRUE(*FString::Printf(TEXT("The translated module contains the loop, %s"), Variant), bHasLoop);

		const int32 LoopPosition = HLSL.Find(TEXT("for (int _i"), ESearchCase::CaseSensitive);
		UTEST_TRUE(*FString::Printf(TEXT("The generated HLSL contains the loop, %s"), Variant), LoopPosition != INDEX_NONE);
		UTEST_TRUE(*FString::Printf(TEXT("The loop count is inlined, %s"), Variant), HLSL.Contains(TEXT(" < 4; ++_i"), ESearchCase::CaseSensitive));
		UTEST_TRUE(*FString::Printf(TEXT("The loop has the type of Init, %s"), Variant), HLSL.Contains(bCountFromNode ? TEXT("float _0 = ") : TEXT("float4 _0 = "), ESearchCase::CaseSensitive));
		AddInfo(FString::Printf(TEXT("Generated loop, %s: %s"), Variant, *HLSL.Mid(FMath::Max(0, LoopPosition - 200), 500)));

		TranslateLoopMaterial(bCountFromNode, true, Errors, bHasLoop, HLSL);
		UTEST_TRUE(*FString::Printf(TEXT("Reading a loop iteration index outside of its loop is an error, %s"), Variant), Errors.ContainsByPredicate([](const FString& Error)
		{
			return Error.Contains(TEXT("used outside of"));
		}));
	}

	// MaterialAttributes = a loop over material attributes adding 0.25 to the base color at each of three iterations.
	{
		TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();
		Material->bUseMaterialAttributes = true;

		UMaterialExpressionConstant* InitColor = AddExpression<UMaterialExpressionConstant>(*Material);
		InitColor->R = 0.5f;
		UMaterialExpressionMakeMaterialAttributes* Init = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Material);
		Init->BaseColor.Connect(0, InitColor);

		UMaterialExpressionLoop* Loop = AddExpression<UMaterialExpressionLoop>(*Material);
		Loop->ConstCount = 3;
		Loop->Init.Connect(0, Init);

		UMaterialExpressionLoopIteration* Iteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
		Iteration->SetLoop(Loop);
		UMaterialExpressionBreakMaterialAttributes* Break = AddExpression<UMaterialExpressionBreakMaterialAttributes>(*Material);
		Break->MaterialAttributes.Connect(1, Iteration);

		UMaterialExpressionConstant* Step = AddExpression<UMaterialExpressionConstant>(*Material);
		Step->R = 0.25f;
		UMaterialExpressionAdd* NextColor = AddExpression<UMaterialExpressionAdd>(*Material);
		NextColor->A.Connect(0, Break);
		NextColor->B.Connect(0, Step);
		UMaterialExpressionMakeMaterialAttributes* Next = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Material);
		Next->BaseColor.Connect(0, NextColor);
		Loop->Next.Connect(0, Next);

		Material->GetEditorOnlyData()->MaterialAttributes.Connect(0, Loop);
		Material->UpdateCachedExpressionData();

		UTEST_TRUE(TEXT("A loop over material attributes results in material attributes"), Loop->IsResultMaterialAttributes(0, {}));
		UTEST_TRUE(TEXT("The iteration value of a loop over material attributes is material attributes"), Iteration->IsResultMaterialAttributes(1, {}));
		UTEST_FALSE(TEXT("The iteration index of a loop over material attributes is not material attributes"), Iteration->IsResultMaterialAttributes(0, {}));

		TArray<FString> Errors;
		bool bHasLoop = false;
		FString HLSL;
		TranslateMaterial(*Material, Errors, bHasLoop, HLSL);
		UTEST_TRUE(*FString::Printf(TEXT("A material attributes loop translates (%s)"), *FString::Join(Errors, TEXT(" | "))), Errors.IsEmpty());
		UTEST_TRUE(TEXT("The translated module contains the material attributes loop"), bHasLoop);

		const int32 LoopPosition = HLSL.Find(TEXT("for (int _i"), ESearchCase::CaseSensitive);
		UTEST_TRUE(TEXT("The generated HLSL contains the material attributes loop"), LoopPosition != INDEX_NONE);
		UTEST_TRUE(TEXT("The material attributes loop count is inlined"), HLSL.Contains(TEXT(" < 3; ++_i"), ESearchCase::CaseSensitive));
		const int32 LastLoopPosition = HLSL.Find(TEXT("for (int _i"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		AddInfo(FString::Printf(TEXT("Generated material attributes loop: %s"), *HLSL.Mid(FMath::Max(0, LastLoopPosition - 2500), 3500)));
	}

	// Emissive = an outer loop over three iterations adding the result of an inner loop, which adds the outer index twice.
	{
		TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

		UMaterialExpressionConstant* Zero = AddExpression<UMaterialExpressionConstant>(*Material);

		UMaterialExpressionLoop* Outer = AddExpression<UMaterialExpressionLoop>(*Material);
		Outer->ConstCount = 3;
		Outer->Init.Connect(0, Zero);
		UMaterialExpressionLoopIteration* OuterIteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
		OuterIteration->SetLoop(Outer);

		UMaterialExpressionLoop* Inner = AddExpression<UMaterialExpressionLoop>(*Material);
		Inner->ConstCount = 2;
		Inner->Init.Connect(0, Zero);
		UMaterialExpressionLoopIteration* InnerIteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
		InnerIteration->SetLoop(Inner);

		UMaterialExpressionAdd* InnerNext = AddExpression<UMaterialExpressionAdd>(*Material);
		InnerNext->A.Connect(1, InnerIteration);
		InnerNext->B.Connect(0, OuterIteration);
		Inner->Next.Connect(0, InnerNext);

		UMaterialExpressionAdd* OuterNext = AddExpression<UMaterialExpressionAdd>(*Material);
		OuterNext->A.Connect(1, OuterIteration);
		OuterNext->B.Connect(0, Inner);
		Outer->Next.Connect(0, OuterNext);

		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Outer);

		TArray<FString> Errors;
		bool bHasLoop = false;
		FString HLSL;
		TranslateMaterial(*Material, Errors, bHasLoop, HLSL);
		UTEST_TRUE(*FString::Printf(TEXT("Nested loop expressions translate (%s)"), *FString::Join(Errors, TEXT(" | "))), Errors.IsEmpty());
		UTEST_TRUE(TEXT("The translated module contains the nested loops"), bHasLoop);
		UTEST_TRUE(TEXT("The generated HLSL contains both nested loops"), CountOccurrences(HLSL, TEXT("for (int _i")) >= 2);
	}

	// Emissive = a material function call returning the sum over four iterations of (Value + Scale), Scale being a function
	// input read by the loop body.
	{
		TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));

		UMaterialExpressionFunctionInput* Scale = AddExpression<UMaterialExpressionFunctionInput>(*Function);
		Scale->InputName = TEXT("Scale");
		Scale->InputType = FunctionInput_Scalar;
		Scale->ConditionallyGenerateId(true);

		UMaterialExpressionConstant* Init = AddExpression<UMaterialExpressionConstant>(*Function);
		Init->R = 0.5f;
		UMaterialExpressionLoop* Loop = AddExpression<UMaterialExpressionLoop>(*Function);
		Loop->ConstCount = 4;
		Loop->Init.Connect(0, Init);
		UMaterialExpressionLoopIteration* Iteration = AddExpression<UMaterialExpressionLoopIteration>(*Function);
		Iteration->SetLoop(Loop);

		UMaterialExpressionAdd* Next = AddExpression<UMaterialExpressionAdd>(*Function);
		Next->A.Connect(1, Iteration);
		Next->B.Connect(0, Scale);
		Loop->Next.Connect(0, Next);

		UMaterialExpressionFunctionOutput* Output = AddExpression<UMaterialExpressionFunctionOutput>(*Function);
		Output->OutputName = TEXT("Result");
		Output->ConditionallyGenerateId(true);
		Output->A.Connect(0, Loop);

		TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();
		UMaterialExpressionMaterialFunctionCall* Call = AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material);
		Call->SetMaterialFunction(Function.Get());
		UTEST_EQUAL(TEXT("The loop function has one input"), Call->FunctionInputs.Num(), 1);
		UTEST_EQUAL(TEXT("The loop function has one output"), Call->FunctionOutputs.Num(), 1);

		UMaterialExpressionConstant* ScaleValue = AddExpression<UMaterialExpressionConstant>(*Material);
		ScaleValue->R = 0.25f;
		Call->FunctionInputs[0].Input.Connect(0, ScaleValue);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Call);

		TArray<FString> Errors;
		bool bHasLoop = false;
		FString HLSL;
		TranslateMaterial(*Material, Errors, bHasLoop, HLSL);
		UTEST_TRUE(*FString::Printf(TEXT("A loop in a material function translates (%s)"), *FString::Join(Errors, TEXT(" | "))), Errors.IsEmpty());
		UTEST_TRUE(TEXT("The translated module contains the loop of the material function"), bHasLoop);
		UTEST_TRUE(TEXT("The generated HLSL contains the loop of the material function"), HLSL.Contains(TEXT(" < 4; ++_i"), ESearchCase::CaseSensitive));
	}

	// A loop can be previewed, but not yet the nodes inside it, which the insights of the material tell apart for the editor.
	{
		TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

		UMaterialExpressionLoop* Loop = AddExpression<UMaterialExpressionLoop>(*Material);
		Loop->ConstCount = 4;
		UMaterialExpressionLoopIteration* Iteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
		Iteration->SetLoop(Loop);

		UMaterialExpressionAdd* Next = AddExpression<UMaterialExpressionAdd>(*Material);
		Next->A.Connect(1, Iteration);
		Next->B.Connect(0, Iteration);
		Loop->Next.Connect(0, Next);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Loop);

		{
			FMaterialInsights Insights;
			TArray<FString> Errors;
			bool bHasLoop = false;
			FString HLSL;
			TranslateMaterial(*Material, Errors, bHasLoop, HLSL, nullptr, &Insights);
			UTEST_TRUE(*FString::Printf(TEXT("The loop material translates with insights (%s)"), *FString::Join(Errors, TEXT(" | "))), Errors.IsEmpty());
			for (const UMaterialExpression* Expression : TArray<const UMaterialExpression*>{ Loop, Next, Iteration })
			{
				const FMaterialInsights::FConnectionInsight* Insight = Insights.ConnectionInsights.FindByPredicate([Expression](const FMaterialInsights::FConnectionInsight& Candidate) { return Candidate.OutputExpression == Expression; });
				UTEST_NOT_NULL(*FString::Printf(TEXT("The insights record a connection from %s"), *Expression->GetName()), Insight);
				UTEST_EQUAL(*FString::Printf(TEXT("The connection from %s is in a loop only if it is in the loop body"), *Expression->GetName()), Insight->bInLoop, Expression != Loop);
			}
		}

		for (UMaterialExpression* PreviewExpression : TArray<UMaterialExpression*>{ Loop, Next, Iteration })
		{
			TArray<FString> Errors;
			bool bHasLoop = false;
			FString HLSL;
			TranslateMaterial(*Material, Errors, bHasLoop, HLSL, PreviewExpression);
			const FString Joined = FString::Join(Errors, TEXT(" | "));
			if (PreviewExpression == Loop)
			{
				UTEST_TRUE(*FString::Printf(TEXT("The preview of a loop translates (%s)"), *Joined), Errors.IsEmpty());
				UTEST_TRUE(TEXT("The preview of a loop contains it"), bHasLoop);
			}
			else
			{
				UTEST_TRUE(*FString::Printf(TEXT("The preview of %s inside a loop fails (%s)"), *PreviewExpression->GetName(), *Joined), Joined.Contains(TEXT("never closed")));
				UTEST_TRUE(TEXT("The preview error is shown on a node"), Next->LastErrorText.Contains(TEXT("never closed")) || Iteration->LastErrorText.Contains(TEXT("never closed")));
			}
		}
	}


	// Two Loop Iteration nodes of the same loop: the index of one and the value of the other, which feeds the coordinates of a
	// texture sample, are both read by the next value.
	for (const bool bInitFromNode : { false, true })
	{
		for (const bool bLoopToOutput : { true, false })
		{
			TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

			UMaterialExpressionLoop* Loop = AddExpression<UMaterialExpressionLoop>(*Material);
			Loop->ConstCount = 4;
			if (bInitFromNode)
			{
				UMaterialExpressionConstant* Init = AddExpression<UMaterialExpressionConstant>(*Material);
				Init->R = 0.5f;
				Loop->Init.Connect(0, Init);
			}
			UMaterialExpressionLoopIteration* IndexIteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
			IndexIteration->SetLoop(Loop);
			UMaterialExpressionLoopIteration* ValueIteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
			ValueIteration->SetLoop(Loop);

			UMaterialExpressionTextureSample* Sample = AddExpression<UMaterialExpressionTextureSample>(*Material);
			Sample->Texture = GEngine->DefaultTexture;
			Sample->MipValueMode = TMVM_MipLevel;
			Sample->Coordinates.Connect(1, ValueIteration);

			UMaterialExpressionAdd* Next = AddExpression<UMaterialExpressionAdd>(*Material);
			Next->A.Connect(1, Sample);
			Next->B.Connect(0, IndexIteration);
			Loop->Next.Connect(0, Next);
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, bLoopToOutput ? static_cast<UMaterialExpression*>(Loop) : Sample);
			Material->UpdateCachedExpressionData();

			TArray<FString> Errors;
			bool bHasLoop = false;
			FString HLSL;
			TranslateMaterial(*Material, Errors, bHasLoop, HLSL);
			const FString Variant = FString::Printf(TEXT("init %s, %s"), bInitFromNode ? TEXT("from a node") : TEXT("from the property"), bLoopToOutput ? TEXT("loop to output") : TEXT("sample to output"));
			const FString Joined = FString::Join(Errors, TEXT(" | "));
			if (bLoopToOutput)
			{
				UTEST_TRUE(*FString::Printf(TEXT("Two iteration nodes of a loop translate, %s (%s)"), *Variant, *Joined), Errors.IsEmpty());
				UTEST_TRUE(*FString::Printf(TEXT("The translated module contains the loop of two iteration nodes, %s"), *Variant), bHasLoop);
			}
			else
			{
				UTEST_TRUE(*FString::Printf(TEXT("A sample in a loop never closed is an error, %s (%s)"), *Variant, *Joined), Joined.Contains(TEXT("never closed")));
			}
		}
	}

	// A loop over material attributes whose iteration value feeds the coordinates of a texture sample reports an error.
	{
		TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

		UMaterialExpressionMakeMaterialAttributes* Init = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Material);
		UMaterialExpressionLoop* Loop = AddExpression<UMaterialExpressionLoop>(*Material);
		Loop->ConstCount = 4;
		Loop->Init.Connect(0, Init);
		UMaterialExpressionLoopIteration* Iteration = AddExpression<UMaterialExpressionLoopIteration>(*Material);
		Iteration->SetLoop(Loop);

		UMaterialExpressionTextureSample* Sample = AddExpression<UMaterialExpressionTextureSample>(*Material);
		Sample->Texture = GEngine->DefaultTexture;
		Sample->MipValueMode = TMVM_MipLevel;
		Sample->Coordinates.Connect(1, Iteration);
		UMaterialExpressionMakeMaterialAttributes* Next = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Material);
		Next->BaseColor.Connect(0, Sample);
		Loop->Next.Connect(0, Next);

		UMaterialExpressionBreakMaterialAttributes* Break = AddExpression<UMaterialExpressionBreakMaterialAttributes>(*Material);
		Break->MaterialAttributes.Connect(0, Loop);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Break);
		Material->UpdateCachedExpressionData();

		TArray<FString> Errors;
		bool bHasLoop = false;
		FString HLSL;
		TranslateMaterial(*Material, Errors, bHasLoop, HLSL);
		const FString Joined = FString::Join(Errors, TEXT(" | "));
		UTEST_TRUE(*FString::Printf(TEXT("Sampling a texture at material attributes is an error (%s)"), *Joined), Joined.Contains(TEXT("Cannot construct")));
	}

	return true;
}

void MaterialLoopTests::TranslateMaterial(UMaterial& Material, TArray<FString>& OutErrors, bool& bOutHasLoop, FString& OutHLSL, UMaterialExpression* PreviewExpression, FMaterialInsights* Insights)
{
	FMaterialResource Resource;
	Resource.SetMaterial(&Material, nullptr, GMaxRHIShaderPlatform, EMaterialQualityLevel::High);
	FStaticParameterSet StaticParameters;
	Resource.GetStaticParameterSet(StaticParameters);

	FTranslateMaterialParams Params;
	Params.Material = &Resource;
	Params.FeatureLevel = GetMaxSupportedFeatureLevel(GMaxRHIShaderPlatform);
	Params.QualityLevel = EMaterialQualityLevel::High;
	Params.StaticParameters = &StaticParameters;
	Params.OutCompileErrors = &OutErrors;
	Params.bForceDisableTranslationDDC = true;
	Params.PreviewExpression = PreviewExpression;
	Params.TargetInsights = Insights;

	MIR::FModule Module;
	FMaterialCompilationOutput CompilationOutput;
	bOutHasLoop = false;
	OutHLSL.Reset();
	if (!TranslateMaterialToMIR(Params, Module, CompilationOutput))
	{
		return;
	}

	for (int32 EntryPointIndex = 0; EntryPointIndex < Module.GetNumEntryPoints(); ++EntryPointIndex)
	{
		bOutHasLoop |= ContainsLoop(Module.GetEntryPoint(EntryPointIndex).RootBlock, EntryPointIndex);
	}

	TMap<FString, FString> ShaderParameters;
	FShaderCompilerEnvironment Environment;
	FMaterialIRToHLSLTranslation Translation{
		.Module = &Module,
		.Material = &Resource,
		.StaticParameters = &StaticParameters,
	};
	Translation.Run(ShaderParameters, Environment);
	for (const TPair<FString, FString>& Parameter : ShaderParameters)
	{
		OutHLSL += Parameter.Value;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

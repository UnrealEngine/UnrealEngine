// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Shader/Preshader2.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreshader2UnitTest, "System.Engine.Materials.Preshader2.UnitTest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPreshader2UnitTest::RunTest(const FString& Parameters)
{
	// Failures assert inside the unit test, naming the opcode and case.
	UE::Preshader2::UnitTest();
	return true;
}

#if WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "MaterialShared.h"
#include "MaterialTranslator.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionArctangent2.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionDoubleVectorParameter.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionIfThenElse.h"
#include "Materials/MaterialExpressionMin.h"
#include "Materials/MaterialExpressionOperator.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionStaticSwitch.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "Math/RandomStream.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Shader/PreshaderEvaluate.h"
#include "UObject/Package.h"

namespace UE::MIRPreshaderTests
{

static constexpr EShaderPlatform TestShaderPlatform = SP_PCD3D_SM6;

template<typename T>
static T* AddExpression(UMaterial* Material)
{
	T* Expression = NewObject<T>(Material);
	Expression->Material = Material;
	Material->GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

// Inputs with a null expression use the matching constant instead.
static UMaterialExpressionOperator* AddOperator(UMaterial* Material, EMaterialExpressionOperatorKind Kind, TConstArrayView<UMaterialExpression*> Inputs, TConstArrayView<float> Constants)
{
	UMaterialExpressionOperator* Operator = AddExpression<UMaterialExpressionOperator>(Material);
	Operator->Operator = Kind;
	Operator->bAllowAddPin = false;
	Operator->Arity = Inputs.Num();
	Operator->DynamicInputs.SetNum(Inputs.Num());
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); InputIndex++)
	{
		if (Inputs[InputIndex])
		{
			Operator->DynamicInputs[InputIndex].ExpressionInput.Connect(0, Inputs[InputIndex]);
		}
		else
		{
			Operator->DynamicInputs[InputIndex].ConstValue = Constants[InputIndex];
		}
	}
	return Operator;
}

static UMaterialExpressionComponentMask* AddMask(UMaterial* Material, UMaterialExpression* Input, bool bR, bool bG)
{
	UMaterialExpressionComponentMask* Mask = AddExpression<UMaterialExpressionComponentMask>(Material);
	Mask->Input.Connect(0, Input);
	Mask->R = bR;
	Mask->G = bG;
	Mask->B = false;
	Mask->A = false;
	return Mask;
}

static UMaterialExpressionConstant* AddConstant(UMaterial* Material, float Value)
{
	UMaterialExpressionConstant* Constant = AddExpression<UMaterialExpressionConstant>(Material);
	Constant->R = Value;
	return Constant;
}

static UMaterialExpressionConstant3Vector* AddConstant3(UMaterial* Material, const FLinearColor& Value)
{
	UMaterialExpressionConstant3Vector* Constant = AddExpression<UMaterialExpressionConstant3Vector>(Material);
	Constant->Constant = Value;
	return Constant;
}

static UMaterial* NewTestMaterial()
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->bMaterialTranslatorProfileOverridden = true;
	Material->MaterialTranslatorProfile = EMaterialTranslatorProfile::Compatibility;
	return Material;
}

// Collects every value reachable from the module's entry points.
static void GatherValues(const MIR::FModule& Module, TArray<const MIR::FValue*>& OutValues)
{
	TSet<const MIR::FValue*> Visited;
	TArray<const MIR::FValue*> Stack;
	for (int32 EntryPointIndex = 0; EntryPointIndex < Module.GetNumEntryPoints(); EntryPointIndex++)
	{
		for (MIR::FInstruction* Instr = Module.GetEntryPoint(EntryPointIndex).RootBlock.Instructions; Instr; Instr = Instr->GetNext(EntryPointIndex))
		{
			Stack.Push(Instr);
		}
	}

	while (!Stack.IsEmpty())
	{
		const MIR::FValue* Value = Stack.Pop();
		bool bAlreadyVisited = false;
		Visited.Add(Value, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			continue;
		}

		OutValues.Add(Value);
		for (const MIR::FValue* Use : Value->GetUses())
		{
			if (Use)
			{
				Stack.Push(Use);
			}
		}
	}
}

// MIR translation of a material, plus HLSL lowering on request.
struct FTranslation
{
	FMaterialResource Resource;
	FStaticParameterSet StaticParameters;
	MIR::FModule Module;
	FMaterialCompilationOutput CompilationOutput;
	TArray<FString> Errors;

	bool Translate(UMaterialInterface* MaterialInterface)
	{
		Resource.SetMaterial(MaterialInterface->GetMaterial(), Cast<UMaterialInstance>(MaterialInterface), TestShaderPlatform, EMaterialQualityLevel::High);
		MaterialInterface->GetStaticParameterValues(StaticParameters);

		FTranslateMaterialParams TranslateParams;
		TranslateParams.Material = &Resource;
		TranslateParams.FeatureLevel = Resource.GetFeatureLevel();
		TranslateParams.QualityLevel = EMaterialQualityLevel::High;
		TranslateParams.StaticParameters = &StaticParameters;
		TranslateParams.OutCompileErrors = &Errors;
		TranslateParams.bForceDisableTranslationDDC = true;
		return TranslateMaterialToMIR(TranslateParams, Module, CompilationOutput);
	}

	// Translates, reporting failure as a test error.
	bool TranslateOrError(FAutomationTestBase& Test, UMaterialInterface* MaterialInterface)
	{
		if (Translate(MaterialInterface))
		{
			return true;
		}
		Test.AddError(FString::Printf(TEXT("MIR translation failed: %s"), *FString::Join(Errors, TEXT("; "))));
		return false;
	}

	// Lowers the module to HLSL, returning all generated material template snippets concatenated.
	FString TranslateToHLSL()
	{
		FMaterialIRToHLSLTranslation HLSLTranslation{
			.Module = &Module,
			.Material = &Resource,
			.StaticParameters = &StaticParameters,
		};

		TMap<FString, FString> ShaderParameters;
		FShaderCompilerEnvironment Environment;
		HLSLTranslation.Run(ShaderParameters, Environment);

		FString Code;
		for (const TPair<FString, FString>& Parameter : ShaderParameters)
		{
			Code += Parameter.Value;
			Code += TEXT("\n");
		}
		return Code;
	}
};

// Whether HLSL reads an N component bool from the given packed bit offset of the preshader buffer.
static bool HasPackedBoolRead(const FString& Code, const FUniformExpressionSet& UniformExpressionSet, int32 PackedBitOffset, int32 NumComponents)
{
	const int32 WordOffset = PackedBitOffset / 32;
	const FString Prefix = NumComponents > 1 ? FString::Printf(TEXT("UnpackUniform_bool%d(asuint("), NumComponents) : FString(TEXT("UnpackUniform_bool(asuint("));
	const FString Suffix = FString::Printf(TEXT(".PreshaderBuffer[%d][%d]), %d)"), WordOffset / 4 - (int32)UniformExpressionSet.GetUniformBufferHalfHead(), WordOffset % 4, PackedBitOffset % 32);

	for (int32 Start = Code.Find(Prefix, ESearchCase::CaseSensitive); Start != INDEX_NONE; Start = Code.Find(Prefix, ESearchCase::CaseSensitive, ESearchDir::FromStart, Start + 1))
	{
		const int32 SuffixStart = Code.Find(Suffix, ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
		if (SuffixStart != INDEX_NONE && SuffixStart - Start < 96)
		{
			return true;
		}
	}
	return false;
}

// Full shader compile of a material with MIR, including DXC.  Needs a real RHI, so returns false (and compiles nothing) under -nullrhi.
// OutNumShaders is zero when compiling produced no shader map.
static bool CompileShaders(UMaterial* Material, TArray<FString>& OutErrors, int32& OutNumShaders)
{
	OutNumShaders = 0;

	if (!FApp::CanEverRender())
	{
		return false;
	}

	if (!Material->IsUsingNewHLSLGenerator())
	{
		Material->bMaterialTranslatorProfileOverridden = true;
		Material->MaterialTranslatorProfile = EMaterialTranslatorProfile::Compatibility;
	}
	Material->PreEditChange(nullptr);
	Material->PostEditChange();

	FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	if (!Resource)
	{
		OutErrors.Add(TEXT("No material resource for the current shader platform."));
		return true;
	}
	if (!Resource->IsGameThreadShaderMapComplete())
	{
		Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
	}
	Resource->FinishCompilation();
	OutErrors = Resource->GetCompileErrors();

	const FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
	if (!ShaderMap)
	{
		OutErrors.Add(TEXT("No shader map after compiling."));
	}
	else if (!ShaderMap->GetShaderMapId().bUsingNewHLSLGenerator)
	{
		OutErrors.Add(TEXT("Shader map wasn't translated with MIR."));
	}
	else
	{
		OutNumShaders = ShaderMap->GetShaderNum();
	}
	return true;
}

static void TestShadersCompile(FAutomationTestBase& Test, UMaterial* Material)
{
	TArray<FString> ShaderErrors;
	int32 NumShaders = 0;
	if (!CompileShaders(Material, ShaderErrors, NumShaders))
	{
		Test.AddInfo(TEXT("Shader compile skipped, as rendering is disabled."));
		return;
	}
	Test.TestTrue(FString::Printf(TEXT("Shaders compile: %s"), *FString::Join(ShaderErrors, TEXT("; "))), ShaderErrors.IsEmpty());
	Test.AddInfo(FString::Printf(TEXT("Compiled %d shaders with MIR."), NumShaders));
}

// Instructions print as "<result> = <Opcode>(...)", with variants suffixed as "<Opcode>_<Variant>(".  Matches whole opcode names.
static bool IsOpcode(const FString& Instruction, const TCHAR* Opcode)
{
	return Instruction.Contains(FString::Printf(TEXT(" = %s("), Opcode), ESearchCase::CaseSensitive)
		|| Instruction.Contains(FString::Printf(TEXT(" = %s_"), Opcode), ESearchCase::CaseSensitive);
}

// Prints the material's Preshader2 bytecode to the test log, and returns it one instruction per entry.
static TArray<FString> LogBytecode(FAutomationTestBase& Test, const UE::Shader::FPreshaderData& PreshaderData)
{
	TArray<FString> Instructions;
	UE::Preshader2::Print(PreshaderData, {}, Instructions);
	Test.AddInfo(FString::Printf(TEXT("Preshader2 bytecode:\n%s"), *FString::Join(Instructions, TEXT("\n"))));
	return Instructions;
}

// Value of a MIR uniform expression computed directly from the graph.  Floats are rounded to float after every op, matching the
// preshader's single precision evaluation.  Ints and bools are stored as integral values, with bools as 0 or 1.
struct FOracleValue
{
	MIR::EScalarKind Kind = MIR::EScalarKind::Float;
	int32 NumComponents = 0;
	double Components[4] = {};

	double Get(int32 Index) const
	{
		return Components[NumComponents == 1 ? 0 : Index];
	}
};

static bool IsCheckablePrimitive(const MIR::FType& Type)
{
	TOptional<MIR::FPrimitive> Primitive = Type.AsPrimitive();
	return Primitive.IsSet() && !Primitive->IsMatrix() && Primitive->ScalarKind != MIR::EScalarKind::Double && Primitive->NumComponents() <= 4;
}

// Matches the preshader's clamping of near zero divisors.
static float SafeDivisor(float Number)
{
	if (FMath::Abs(Number) < UE_DELTA)
	{
		return Number < 0.0f ? -UE_DELTA : UE_DELTA;
	}
	return Number;
}

static TOptional<float> EvaluateUnaryFloat(MIR::EOperator Op, float A)
{
	static const float LogToLog10 = 1.0f / FMath::Loge(10.0f);
	switch (Op)
	{
		case MIR::UO_Abs:			return FMath::Abs(A);
		case MIR::UO_ACos:
		case MIR::UO_ACosFast:		return FMath::Acos(A);
		case MIR::UO_ASin:
		case MIR::UO_ASinFast:		return FMath::Asin(A);
		case MIR::UO_ATan:
		case MIR::UO_ATanFast:		return FMath::Atan(A);
		case MIR::UO_Ceil:			return FMath::CeilToFloat(A);
		case MIR::UO_Cos:			return FMath::Cos(A);
		case MIR::UO_Exponential:	return FMath::Exp(A);
		case MIR::UO_Exponential2:	return FMath::Exp2(A);
		case MIR::UO_Floor:			return FMath::FloorToFloat(A);
		case MIR::UO_Frac:			return FMath::Frac(A);
		case MIR::UO_Logarithm:		return FMath::Loge(A);
		case MIR::UO_Logarithm2:	return FMath::Log2(A);
		case MIR::UO_Logarithm10:	return FMath::Loge(A) * LogToLog10;
		case MIR::UO_Negate:		return -A;
		case MIR::UO_Reciprocal:	return 1.0f / SafeDivisor(A);
		case MIR::UO_Round:			return FMath::RoundToFloat(A);
		case MIR::UO_Saturate:		return FMath::Clamp(A, 0.0f, 1.0f);
		case MIR::UO_Sign:			return FMath::Sign(A);
		case MIR::UO_Sin:			return FMath::Sin(A);
		case MIR::UO_Sqrt:			return FMath::Sqrt(A);
		case MIR::UO_Tan:			return FMath::Tan(A);
		case MIR::UO_Truncate:		return FMath::TruncToFloat(A);
		default:					return {};
	}
}

static TOptional<float> EvaluateBinaryFloat(MIR::EOperator Op, float A, float B)
{
	switch (Op)
	{
		case MIR::BO_Add:			return A + B;
		case MIR::BO_Subtract:		return A - B;
		case MIR::BO_Multiply:		return A * B;
		case MIR::BO_Divide:		return A / SafeDivisor(B);
		case MIR::BO_Min:			return FMath::Min(A, B);
		case MIR::BO_Max:			return FMath::Max(A, B);
		case MIR::BO_Fmod:
		case MIR::BO_Modulo:		return FMath::Fmod(A, SafeDivisor(B));
		case MIR::BO_ATan2:
		case MIR::BO_ATan2Fast:		return FMath::Atan2(A, B);
		default:					return {};
	}
}

// IEEE comparison semantics:  anything involving NaN is false, except not-equals.
static bool EvaluateComparison(MIR::EOperator Op, double A, double B)
{
	if (FMath::IsNaN(A) || FMath::IsNaN(B))
	{
		return Op == MIR::BO_NotEquals;
	}
	switch (Op)
	{
		case MIR::BO_LessThan:				return A < B;
		case MIR::BO_LessThanOrEquals:		return A <= B;
		case MIR::BO_GreaterThan:			return A > B;
		case MIR::BO_GreaterThanOrEquals:	return A >= B;
		case MIR::BO_Equals:				return A == B;
		default:							return A != B;
	}
}

// Evaluates MIR uniform values without going through the preshader emitter, register allocation, fixup, or bytecode, so it can check
// all of those.  Values depending on anything it doesn't model (textures, doubles, unsupported ops) evaluate to unset.
class FPreshaderOracle
{
public:
	TMap<const MIR::FValue*, FOracleValue> ParameterValues;

	TOptional<FOracleValue> Evaluate(const MIR::FValue* Value)
	{
		if (const TOptional<FOracleValue>* Cached = Cache.Find(Value))
		{
			return *Cached;
		}
		TOptional<FOracleValue> Result = EvaluateUncached(Value);
		Cache.Add(Value, Result);
		return Result;
	}

private:
	TMap<const MIR::FValue*, TOptional<FOracleValue>> Cache;

	TOptional<FOracleValue> EvaluateUncached(const MIR::FValue* Value)
	{
		if (!Value || !IsCheckablePrimitive(Value->Type))
		{
			return {};
		}

		const MIR::FPrimitive Primitive = Value->Type.GetPrimitive();
		FOracleValue Result;
		Result.Kind = Primitive.ScalarKind;
		Result.NumComponents = Primitive.NumComponents();

		if (const FOracleValue* Parameter = ParameterValues.Find(Value))
		{
			return *Parameter;
		}
		else if (const MIR::FConstant* Constant = MIR::As<MIR::FConstant>(Value))
		{
			switch (Result.Kind)
			{
				case MIR::EScalarKind::Boolean:	Result.Components[0] = Constant->Boolean ? 1.0 : 0.0; break;
				case MIR::EScalarKind::Integer:	Result.Components[0] = (double)Constant->Integer; break;
				default:						Result.Components[0] = Constant->Float; break;
			}
			return Result;
		}
		else if (const MIR::FComposite* Composite = MIR::As<MIR::FComposite>(Value))
		{
			TConstArrayView<MIR::FValue*> Components = Composite->GetComponents();
			if (Components.Num() != Result.NumComponents)
			{
				return {};
			}
			for (int32 Index = 0; Index < Components.Num(); Index++)
			{
				TOptional<FOracleValue> Component = Evaluate(Components[Index]);
				if (!Component || Component->NumComponents != 1)
				{
					return {};
				}
				Result.Components[Index] = Component->Components[0];
			}
			return Result;
		}
		else if (const MIR::FSubscript* Subscript = MIR::As<MIR::FSubscript>(Value))
		{
			TOptional<FOracleValue> Arg = Evaluate(Subscript->Arg);
			if (!Arg || Subscript->Index >= Arg->NumComponents)
			{
				return {};
			}
			Result.Components[0] = Arg->Components[Subscript->Index];
			return Result;
		}
		else if (const MIR::FOperator* Operator = MIR::As<MIR::FOperator>(Value))
		{
			return EvaluateOperator(Operator, Result);
		}
		return {};
	}

	TOptional<FOracleValue> EvaluateOperator(const MIR::FOperator* Operator, FOracleValue Result)
	{
		const int32 Arity = MIR::GetOperatorArity(Operator->Op);
		TOptional<FOracleValue> Args[3];
		const MIR::FValue* ArgValues[3] = { Operator->AArg, Operator->BArg, Operator->CArg };
		for (int32 ArgIndex = 0; ArgIndex < Arity; ArgIndex++)
		{
			Args[ArgIndex] = Evaluate(ArgValues[ArgIndex]);
			if (!Args[ArgIndex])
			{
				return {};
			}
		}
		const FOracleValue& A = *Args[0];

		switch (Operator->Op)
		{
			case MIR::UO_Not:
			case MIR::BO_And:
			case MIR::BO_Or:
				for (int32 Index = 0; Index < Result.NumComponents; Index++)
				{
					const bool bA = A.Get(Index) != 0.0;
					const bool bB = Arity > 1 && Args[1]->Get(Index) != 0.0;
					const bool bResult = Operator->Op == MIR::UO_Not ? !bA : (Operator->Op == MIR::BO_And ? (bA && bB) : (bA || bB));
					Result.Components[Index] = bResult ? 1.0 : 0.0;
				}
				return Result;

			case MIR::BO_LessThan:
			case MIR::BO_LessThanOrEquals:
			case MIR::BO_GreaterThan:
			case MIR::BO_GreaterThanOrEquals:
			case MIR::BO_Equals:
			case MIR::BO_NotEquals:
				for (int32 Index = 0; Index < Result.NumComponents; Index++)
				{
					Result.Components[Index] = EvaluateComparison(Operator->Op, A.Get(Index), Args[1]->Get(Index)) ? 1.0 : 0.0;
				}
				return Result;

			case MIR::TO_Select:
				for (int32 Index = 0; Index < Result.NumComponents; Index++)
				{
					Result.Components[Index] = A.Get(Index) != 0.0 ? Args[1]->Get(Index) : Args[2]->Get(Index);
				}
				return Result;

			case MIR::UO_Length:
			case MIR::UO_Normalize:
			{
				float SumOfSquares = 0.0f;
				for (int32 Index = 0; Index < A.NumComponents; Index++)
				{
					SumOfSquares += FMath::Square((float)A.Components[Index]);
				}
				if (Operator->Op == MIR::UO_Length)
				{
					Result.Components[0] = FMath::Sqrt(SumOfSquares);
				}
				else
				{
					const float Scale = FMath::InvSqrt(FMath::Max(SumOfSquares, UE_DELTA * UE_DELTA));
					for (int32 Index = 0; Index < Result.NumComponents; Index++)
					{
						Result.Components[Index] = (float)A.Get(Index) * Scale;
					}
				}
				return Result;
			}

			case MIR::BO_Dot:
			{
				float Sum = 0.0f;
				const int32 NumComponents = FMath::Max(A.NumComponents, Args[1]->NumComponents);
				for (int32 Index = 0; Index < NumComponents; Index++)
				{
					Sum += (float)A.Get(Index) * (float)Args[1]->Get(Index);
				}
				Result.Components[0] = Sum;
				return Result;
			}

			case MIR::BO_Cross:
			{
				const FOracleValue& B = *Args[1];
				Result.Components[0] = (float)A.Get(1) * (float)B.Get(2) - (float)A.Get(2) * (float)B.Get(1);
				Result.Components[1] = (float)A.Get(2) * (float)B.Get(0) - (float)A.Get(0) * (float)B.Get(2);
				Result.Components[2] = (float)A.Get(0) * (float)B.Get(1) - (float)A.Get(1) * (float)B.Get(0);
				return Result;
			}

			default:
				break;
		}

		// Remaining ops are per component float math.
		if (Result.Kind != MIR::EScalarKind::Float || A.Kind != MIR::EScalarKind::Float)
		{
			return {};
		}
		for (int32 Index = 0; Index < Result.NumComponents; Index++)
		{
			TOptional<float> Component = Arity == 1
				? EvaluateUnaryFloat(Operator->Op, (float)A.Get(Index))
				: EvaluateBinaryFloat(Operator->Op, (float)A.Get(Index), (float)Args[1]->Get(Index));
			if (!Component)
			{
				return {};
			}
			Result.Components[Index] = *Component;
		}
		return Result;
	}
};

static FString DescribeValue(const MIR::FValue* Value)
{
	if (const MIR::FPrimitiveUniform* Parameter = MIR::As<MIR::FPrimitiveUniform>(Value))
	{
		return FString::Printf(TEXT("parameter \"%s\""), *FName(Parameter->Name).ToString());
	}
	if (const MIR::FOperator* Operator = MIR::As<MIR::FOperator>(Value))
	{
		return FString::Printf(TEXT("%s %s"), MIR::LexToString(Operator->Op), *Value->Type.GetSpelling());
	}
	return FString::Printf(TEXT("value kind %d %s"), (int32)Value->Kind, *Value->Type.GetSpelling());
}

struct FPreshaderCheckStats
{
	int32 CheckedOutputs = 0;
	int32 CheckedBoolOutputs = 0;
	int32 SkippedOutputs = 0;
	int32 Mismatches = 0;
	int32 PredicateInstructions = 0;
	int32 PackBoolInstructions = 0;
	int32 UnpackBoolInstructions = 0;
	TArray<FString> CheckedDescriptions;
};

// Evaluates the material's Preshader2 bytecode with default and then randomized parameter values, and checks every GPU visible output
// the oracle can compute against the oracle's value.
static void VerifyPreshaderOutputs(FAutomationTestBase& Test, const FString& Label, const FTranslation& Translation, int32 NumTrials, FPreshaderCheckStats& OutStats)
{
	TArray<const MIR::FValue*> Values;
	GatherValues(Translation.Module, Values);

	TArray<const MIR::FPrimitiveUniform*> Parameters;
	TArray<const MIR::FValue*> Outputs;
	for (const MIR::FValue* Value : Values)
	{
		if (!Value->Analysis_PreshaderOffset)
		{
			continue;
		}
		if (const MIR::FPrimitiveUniform* Parameter = MIR::As<MIR::FPrimitiveUniform>(Value))
		{
			Parameters.Add(Parameter);
		}
		if (Value->HasFlags(MIR::EValueFlags::PreshaderOut) && IsCheckablePrimitive(Value->Type))
		{
			Outputs.Add(Value);
		}
	}

	const FUniformExpressionSet& UniformExpressionSet = Translation.CompilationOutput.UniformExpressionSet;
	const UE::Shader::FPreshaderData& PreshaderData = UniformExpressionSet.GetPreshaderData();

	TArray<FString> Instructions;
	UE::Preshader2::Print(PreshaderData, {}, Instructions);
	for (const FString& Instruction : Instructions)
	{
		OutStats.PackBoolInstructions += IsOpcode(Instruction, TEXT("PackBool")) ? 1 : 0;
		OutStats.UnpackBoolInstructions += IsOpcode(Instruction, TEXT("UnpackBool")) ? 1 : 0;
		for (const TCHAR* Predicate : { TEXT("Not"), TEXT("And"), TEXT("Or"), TEXT("LessThan"), TEXT("LessThanOrEqual"), TEXT("Equal"), TEXT("NotEqual"), TEXT("Select") })
		{
			if (IsOpcode(Instruction, Predicate))
			{
				OutStats.PredicateInstructions++;
				break;
			}
		}
	}

	TArray<float> Buffer;
	Buffer.SetNumUninitialized((UniformExpressionSet.GetUniformBufferSize() + PreshaderData.Preshader2TemporarySize) * 4);
	uint32* Words = (uint32*)Buffer.GetData();

	// Bits of the GPU visible buffer owned by packed bools.  Every other bit of a word holding packed bools must keep the background
	// pattern, so packing can't clobber its neighbors.
	const uint32 BackgroundWord = 0xa5a5a5a5u;
	const int32 UniformBufferWords = UniformExpressionSet.GetUniformBufferSize() * 4;
	TMap<int32, uint32> PackedBoolMasks;
	for (const MIR::FValue* Value : Values)
	{
		const MIR::FPrimitiveUniform* Parameter = MIR::As<MIR::FPrimitiveUniform>(Value);
		if (!Value->Analysis_PreshaderOffset || !Value->Type.IsBoolean() || (!Parameter && !Value->HasFlags(MIR::EValueFlags::PreshaderOut)))
		{
			continue;
		}
		const int32 FirstBit = Value->Analysis_PreshaderOffset - 1;
		const int32 NumBits = (Parameter && Value->Type.IsVector()) ? Parameter->Analysis_NumComponents() : Value->Type.GetPrimitive().NumComponents();
		for (int32 Bit = FirstBit; Bit < FirstBit + NumBits; Bit++)
		{
			if (Bit / 32 < UniformBufferWords)
			{
				PackedBoolMasks.FindOrAdd(Bit / 32) |= 1u << (Bit % 32);
			}
		}
	}

	const float InterestingValues[] = { -2.0f, -1.0f, -0.5f, 0.0f, 0.25f, 0.5f, 1.0f, 2.0f, 3.0f };
	FRandomStream Random(GetTypeHash(Label));
	FMaterialRenderContext RenderContext(nullptr, Translation.Resource, false);

	int32 ReportedMismatches = 0;
	auto ReportMismatch = [&](const FString& Message)
	{
		OutStats.Mismatches++;
		if (ReportedMismatches++ < 20)
		{
			Test.AddError(Message);
		}
	};

	for (int32 Trial = 0; Trial < NumTrials; Trial++)
	{
		FPreshaderOracle Oracle;
		FMemory::Memset(Buffer.GetData(), 0xa5, Buffer.Num() * sizeof(float));

		// Trial zero uses default values, the others random ones, biased towards small values that make comparisons go both ways, and
		// towards repeating an earlier value so equality comparisons are hit too.
		TArray<float, TInlineAllocator<32>> UsedFloats;
		for (const MIR::FPrimitiveUniform* Parameter : Parameters)
		{
			if (!IsCheckablePrimitive(Parameter->Type))
			{
				continue;
			}
			TOptional<FOracleValue> Value = Oracle.Evaluate(Parameter->DefaultConstant);
			if (!Value)
			{
				continue;
			}

			if (Trial > 0)
			{
				for (int32 Index = 0; Index < Value->NumComponents; Index++)
				{
					switch (Value->Kind)
					{
						case MIR::EScalarKind::Boolean:	Value->Components[Index] = Random.RandHelper(2); break;
						case MIR::EScalarKind::Integer:	Value->Components[Index] = Random.RandRange(-3, 3); break;
						default:
						{
							const float Roll = Random.FRand();
							const float Component = (Roll < 0.25f && !UsedFloats.IsEmpty()) ? UsedFloats[Random.RandHelper(UsedFloats.Num())]
								: Roll < 0.7f ? InterestingValues[Random.RandHelper(UE_ARRAY_COUNT(InterestingValues))]
								: Random.FRandRange(-4.0f, 4.0f);
							Value->Components[Index] = Component;
							UsedFloats.Add(Component);
							break;
						}
					}
				}
			}
			Oracle.ParameterValues.Add(Parameter, *Value);

			const int32 Offset = Parameter->Analysis_PreshaderOffset - 1;
			const int32 NumWritten = Parameter->Type.IsVector() ? Parameter->Analysis_NumComponents() : 1;
			for (int32 Index = 0; Index < NumWritten; Index++)
			{
				switch (Value->Kind)
				{
					case MIR::EScalarKind::Boolean:
					{
						uint32& Word = Words[(Offset + Index) / 32];
						const uint32 Bit = 1u << ((Offset + Index) % 32);
						Word = Value->Components[Index] != 0.0 ? (Word | Bit) : (Word & ~Bit);
						break;
					}
					case MIR::EScalarKind::Integer:	Words[Offset + Index] = (uint32)(int32)Value->Components[Index]; break;
					default:						Buffer[Offset + Index] = (float)Value->Components[Index]; break;
				}
			}
		}

		UE::Shader::FPreshaderDataContext DataContext(PreshaderData, Buffer);
		UE::Preshader2::Evaluate(DataContext, &RenderContext);

		for (const MIR::FValue* Output : Outputs)
		{
			TOptional<FOracleValue> Expected = Oracle.Evaluate(Output);
			if (!Expected)
			{
				OutStats.SkippedOutputs += Trial == 0 ? 1 : 0;
				continue;
			}
			if (Trial == 0)
			{
				OutStats.CheckedOutputs++;
				OutStats.CheckedBoolOutputs += Expected->Kind == MIR::EScalarKind::Boolean ? 1 : 0;
				OutStats.CheckedDescriptions.Add(DescribeValue(Output));
			}

			const MIR::FPrimitiveUniform* OutputParameter = MIR::As<MIR::FPrimitiveUniform>(Output);
			const int32 Offset = Output->Analysis_PreshaderOffset - 1;
			const int32 NumComponents = (OutputParameter && Output->Type.IsVector()) ? OutputParameter->Analysis_NumComponents() : Expected->NumComponents;
			for (int32 Index = 0; Index < NumComponents; Index++)
			{
				double Actual;
				switch (Expected->Kind)
				{
					case MIR::EScalarKind::Boolean:	Actual = (Words[(Offset + Index) / 32] >> ((Offset + Index) % 32)) & 1u; break;
					case MIR::EScalarKind::Integer:	Actual = (int32)Words[Offset + Index]; break;
					default:						Actual = Buffer[Offset + Index]; break;
				}

				const double ExpectedComponent = Expected->Components[Index];
				// Exact equality first, so matching infinities (for example Log of zero) count as a match.
				const bool bBothNaN = FMath::IsNaN(Actual) && FMath::IsNaN(ExpectedComponent);
				const bool bMatch = Actual == ExpectedComponent || bBothNaN || FMath::Abs(Actual - ExpectedComponent) <= 1.0e-5 * FMath::Max(1.0, FMath::Abs(ExpectedComponent));
				if (!bMatch)
				{
					ReportMismatch(FString::Printf(TEXT("%s, trial %d:  %s component %d is %g, expected %g"), *Label, Trial, *DescribeValue(Output), Index, Actual, ExpectedComponent));
				}
			}
		}

		for (const TPair<int32, uint32>& PackedBoolMask : PackedBoolMasks)
		{
			const uint32 Word = Words[PackedBoolMask.Key];
			if ((Word ^ BackgroundWord) & ~PackedBoolMask.Value)
			{
				ReportMismatch(FString::Printf(TEXT("%s, trial %d:  packed bool word %d is %08x, which changed bits outside its bools (%08x)"), *Label, Trial, PackedBoolMask.Key, Word, PackedBoolMask.Value));
			}
		}
	}
}

} // namespace UE::MIRPreshaderTests

// Builds a material whose uniform conditional (A > B) && Flag selects a constant and drives dynamic branches, translates it with MIR, and
// checks the Preshader2 bytecode against the oracle, including the packed bools the GPU reads, and the HLSL that reads them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRPreshaderConditionalTest, "System.Engine.Materials.MIR.PreshaderConditional", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRPreshaderConditionalTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRPreshaderTests;

	UMaterial* Material = NewTestMaterial();

	UMaterialExpressionScalarParameter* ParameterA = AddExpression<UMaterialExpressionScalarParameter>(Material);
	ParameterA->ParameterName = FName("A");
	ParameterA->DefaultValue = 2.0f;

	UMaterialExpressionScalarParameter* ParameterB = AddExpression<UMaterialExpressionScalarParameter>(Material);
	ParameterB->ParameterName = FName("B");
	ParameterB->DefaultValue = 1.0f;

	UMaterialExpressionStaticBoolParameter* ParameterFlag = AddExpression<UMaterialExpressionStaticBoolParameter>(Material);
	ParameterFlag->ParameterName = FName("Flag");
	ParameterFlag->DefaultValue = true;
	ParameterFlag->DynamicBranch = true;

	UMaterialExpressionOperator* Greater = AddOperator(Material, EMaterialExpressionOperatorKind::GreaterThan, { ParameterA, ParameterB }, { 0.0f, 0.0f });
	UMaterialExpressionOperator* Both = AddOperator(Material, EMaterialExpressionOperatorKind::And, { Greater, ParameterFlag }, { 0.0f, 0.0f });
	UMaterialExpressionOperator* Select = AddOperator(Material, EMaterialExpressionOperatorKind::Select, { Both, nullptr, nullptr }, { 0.0f, 3.0f, 5.0f });

	// Non-uniform arms keep the condition consumers on the GPU, so the computed bool and the bool parameter both become GPU visible.
	UMaterialExpressionTextureCoordinate* TexCoord = AddExpression<UMaterialExpressionTextureCoordinate>(Material);

	UMaterialExpressionIfThenElse* IfThenElse = AddExpression<UMaterialExpressionIfThenElse>(Material);
	IfThenElse->Condition.Connect(0, Both);
	IfThenElse->True.Connect(0, AddMask(Material, TexCoord, true, false));
	IfThenElse->False.Connect(0, AddConstant(Material, 0.25f));

	UMaterialExpressionStaticSwitch* Switch = AddExpression<UMaterialExpressionStaticSwitch>(Material);
	Switch->Value.Connect(0, ParameterFlag);
	Switch->A.Connect(0, AddMask(Material, TexCoord, false, true));
	Switch->B.Connect(0, AddConstant(Material, 0.75f));

	Material->GetExpressionInputForProperty(MP_BaseColor)->Connect(0, Select);
	Material->GetExpressionInputForProperty(MP_Roughness)->Connect(0, IfThenElse);
	Material->GetExpressionInputForProperty(MP_Metallic)->Connect(0, Switch);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	if (!Translation.TranslateOrError(*this, Material))
	{
		return false;
	}

	// Locate the GPU visible bools.  Offsets are stored plus one, and bools use packed bit offsets.
	TArray<const MIR::FValue*> Values;
	GatherValues(Translation.Module, Values);

	int32 FlagBit = INDEX_NONE;
	int32 BothBit = INDEX_NONE;
	for (const MIR::FValue* Value : Values)
	{
		if (!Value->Analysis_PreshaderOffset || !Value->HasFlags(MIR::EValueFlags::PreshaderOut))
		{
			continue;
		}

		const MIR::FPrimitiveUniform* Parameter = MIR::As<MIR::FPrimitiveUniform>(Value);
		const MIR::FOperator* Operator = MIR::As<MIR::FOperator>(Value);
		if (Parameter && FName(Parameter->Name) == FName("Flag"))
		{
			FlagBit = Value->Analysis_PreshaderOffset - 1;
		}
		else if (Operator && Operator->Op == MIR::BO_And)
		{
			BothBit = Value->Analysis_PreshaderOffset - 1;
		}
	}

	if (!TestTrue(TEXT("Flag is a GPU visible bool"), FlagBit != INDEX_NONE)
		|| !TestTrue(TEXT("(A > B) && Flag is a GPU visible bool"), BothBit != INDEX_NONE))
	{
		return false;
	}

	const FUniformExpressionSet& UniformExpressionSet = Translation.CompilationOutput.UniformExpressionSet;
	const TArray<FString> Instructions = LogBytecode(*this, UniformExpressionSet.GetPreshaderData());

	// A > B is emitted as B < A.
	for (const TCHAR* Expected : { TEXT("LessThan"), TEXT("UnpackBool"), TEXT("And"), TEXT("Select"), TEXT("PackBool") })
	{
		const bool bFound = Instructions.ContainsByPredicate([Expected](const FString& Instruction) { return IsOpcode(Instruction, Expected); });
		TestTrue(FString::Printf(TEXT("Bytecode contains %s"), Expected), bFound);
	}

	// Default A = 2, B = 1, Flag = true selects 3, plus randomized values.  Also checks packing leaves neighboring bits alone.
	FPreshaderCheckStats Stats;
	VerifyPreshaderOutputs(*this, TEXT("PreshaderConditional"), Translation, 64, Stats);
	AddInfo(FString::Printf(TEXT("Oracle checked:  %s"), *FString::Join(Stats.CheckedDescriptions, TEXT(", "))));
	TestTrue(TEXT("Oracle checked the select output and both packed bools"), Stats.CheckedOutputs >= 3 && Stats.CheckedBoolOutputs >= 2);

	// The GPU reads both packed bools at the bits the preshader writes.
	const FString Code = Translation.TranslateToHLSL();
	TestTrue(TEXT("HLSL reads (A > B) && Flag from its packed bit"), HasPackedBoolRead(Code, UniformExpressionSet, BothBit, 1));
	TestTrue(TEXT("HLSL reads Flag from its packed bit"), HasPackedBoolRead(Code, UniformExpressionSet, FlagBit, 1));

	TestShadersCompile(*this, Material);
	return true;
}

// Uniform comparison of a vector parameter producing a bool3, negated and consumed by a non-uniform select, plus a single component of it
// driving a dynamic branch.  Covers vector PackBool, the GPU's UnpackUniform_bool3 read, and the bit offset of an alias of a packed bool.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRPreshaderBoolVectorTest, "System.Engine.Materials.MIR.PreshaderBoolVector", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRPreshaderBoolVectorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRPreshaderTests;

	UMaterial* Material = NewTestMaterial();

	UMaterialExpressionVectorParameter* ParameterV = AddExpression<UMaterialExpressionVectorParameter>(Material);
	ParameterV->ParameterName = FName("V");
	ParameterV->DefaultValue = FLinearColor(1.0f, -1.0f, 2.0f, 0.0f);

	UMaterialExpressionOperator* Positive = AddOperator(Material, EMaterialExpressionOperatorKind::GreaterThan, { ParameterV, nullptr }, { 0.0f, 0.0f });
	UMaterialExpressionOperator* NotPositive = AddOperator(Material, EMaterialExpressionOperatorKind::Not, { Positive }, { 0.0f });

	UMaterialExpressionTextureCoordinate* TexCoord = AddExpression<UMaterialExpressionTextureCoordinate>(Material);
	UMaterialExpressionOperator* Varying = AddOperator(Material, EMaterialExpressionOperatorKind::Multiply, { AddMask(Material, TexCoord, true, false), AddConstant3(Material, FLinearColor(1.0f, 2.0f, 3.0f)) }, { 0.0f, 0.0f });
	UMaterialExpressionOperator* Select = AddOperator(Material, EMaterialExpressionOperatorKind::Select, { NotPositive, Varying, AddConstant3(Material, FLinearColor(4.0f, 5.0f, 6.0f)) }, { 0.0f, 0.0f, 0.0f });

	UMaterialExpressionIfThenElse* IfThenElse = AddExpression<UMaterialExpressionIfThenElse>(Material);
	IfThenElse->Condition.Connect(0, AddMask(Material, NotPositive, false, true));
	IfThenElse->True.Connect(0, AddMask(Material, TexCoord, true, false));
	IfThenElse->False.Connect(0, AddConstant(Material, 0.5f));

	Material->GetExpressionInputForProperty(MP_BaseColor)->Connect(0, Select);
	Material->GetExpressionInputForProperty(MP_Roughness)->Connect(0, IfThenElse);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	if (!Translation.TranslateOrError(*this, Material))
	{
		return false;
	}

	TArray<const MIR::FValue*> Values;
	GatherValues(Translation.Module, Values);

	int32 VectorBit = INDEX_NONE;
	int32 ComponentBit = INDEX_NONE;
	for (const MIR::FValue* Value : Values)
	{
		if (!Value->Analysis_PreshaderOffset || !Value->HasFlags(MIR::EValueFlags::PreshaderOut) || !Value->Type.IsBoolean())
		{
			continue;
		}
		if (Value->Type.IsVector(3))
		{
			VectorBit = Value->Analysis_PreshaderOffset - 1;
		}
		else if (Value->Type.IsScalar())
		{
			ComponentBit = Value->Analysis_PreshaderOffset - 1;
		}
	}

	const FUniformExpressionSet& UniformExpressionSet = Translation.CompilationOutput.UniformExpressionSet;
	LogBytecode(*this, UniformExpressionSet.GetPreshaderData());

	if (!TestTrue(TEXT("!(V.rgb > 0) is a GPU visible bool3"), VectorBit != INDEX_NONE)
		|| !TestTrue(TEXT("!(V.g > 0) is a GPU visible bool"), ComponentBit != INDEX_NONE))
	{
		return false;
	}
	TestEqual(TEXT("A bool3 occupies consecutive bits of one word"), VectorBit / 32, (VectorBit + 2) / 32);
	TestEqual(TEXT("The component alias reads the second bit of the packed bool3"), ComponentBit, VectorBit + 1);

	// Default V = (1, -1, 2), so !(V.rgb > 0) = (0, 1, 0), plus randomized values.
	FPreshaderCheckStats Stats;
	VerifyPreshaderOutputs(*this, TEXT("PreshaderBoolVector"), Translation, 32, Stats);
	AddInfo(FString::Printf(TEXT("Oracle checked:  %s"), *FString::Join(Stats.CheckedDescriptions, TEXT(", "))));
	TestTrue(TEXT("Oracle checked the packed bool outputs"), Stats.CheckedBoolOutputs >= 2);
	TestEqual(TEXT("Bytecode packs the bool3 once"), Stats.PackBoolInstructions, 1);

	const FString Code = Translation.TranslateToHLSL();
	TestTrue(TEXT("HLSL reads the bool3 with UnpackUniform_bool3"), HasPackedBoolRead(Code, UniformExpressionSet, VectorBit, 3));
	TestTrue(TEXT("HLSL reads the component from the bool3's second bit"), HasPackedBoolRead(Code, UniformExpressionSet, ComponentBit, 1));

	TestShadersCompile(*this, Material);
	return true;
}

// Rules that mirror legacy uniform expressions must not treat an If result as uniform, even though MIR now evaluates it in the preshader:
// legacy If always emits shader code.  In the Compatibility mode, Atan2 of uniform inputs only keeps the first component, and Min/Max
// of uniform inputs keeps A's type instead of promoting to LWC.  Divide folds a reciprocal only for a uniform divisor of a non-uniform
// dividend.  An If result as input must get the behavior legacy gives a non-uniform value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRPreshaderCompatibilityUniformTest, "System.Engine.Materials.MIR.PreshaderCompatibilityUniform", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRPreshaderCompatibilityUniformTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRPreshaderTests;

	UMaterial* Material = NewTestMaterial();
	Material->bMaterialTranslatorProfileOverridden = true;
	Material->MaterialTranslatorProfile = EMaterialTranslatorProfile::Compatibility;

	auto AddVectorParameter = [Material](const TCHAR* Name, const FLinearColor& Value)
	{
		UMaterialExpressionVectorParameter* Parameter = AddExpression<UMaterialExpressionVectorParameter>(Material);
		Parameter->ParameterName = FName(Name);
		Parameter->DefaultValue = Value;
		return Parameter;
	};

	UMaterialExpressionIf* If = AddExpression<UMaterialExpressionIf>(Material);
	If->A.Connect(0, AddVectorParameter(TEXT("IfA"), FLinearColor(1.0f, 2.0f, 3.0f)));
	If->B.Connect(0, AddVectorParameter(TEXT("IfB"), FLinearColor(0.0f, 2.5f, 0.0f)));
	If->AGreaterThanB.Connect(0, AddVectorParameter(TEXT("IfGreater"), FLinearColor(0.5f, 1.0f, 1.5f)));
	If->ALessThanB.Connect(0, AddVectorParameter(TEXT("IfLess"), FLinearColor(2.0f, 2.0f, 2.0f)));

	UMaterialExpressionVectorParameter* ParameterX = AddVectorParameter(TEXT("X"), FLinearColor(1.0f, 1.0f, 1.0f));

	UMaterialExpressionArctangent2* IfAtan2 = AddExpression<UMaterialExpressionArctangent2>(Material);
	IfAtan2->Y.Connect(0, If);
	IfAtan2->X.Connect(0, ParameterX);

	UMaterialExpressionArctangent2* ParameterAtan2 = AddExpression<UMaterialExpressionArctangent2>(Material);
	ParameterAtan2->Y.Connect(0, AddVectorParameter(TEXT("Y"), FLinearColor(0.5f, 1.0f, 2.0f)));
	ParameterAtan2->X.Connect(0, ParameterX);

	UMaterialExpressionDoubleVectorParameter* DoubleParameter = AddExpression<UMaterialExpressionDoubleVectorParameter>(Material);
	DoubleParameter->ParameterName = FName("D");
	DoubleParameter->DefaultValue = FVector4d(1.0, 1.0, 1.0, 0.0);

	UMaterialExpressionMin* Min = AddExpression<UMaterialExpressionMin>(Material);
	Min->A.Connect(0, If);
	Min->B.Connect(0, DoubleParameter);

	UMaterialExpressionScalarParameter* ParameterS = AddExpression<UMaterialExpressionScalarParameter>(Material);
	ParameterS->ParameterName = FName("S");
	ParameterS->DefaultValue = 4.0f;

	// If result divided by a parameter:  legacy treats the dividend as non-uniform, so it multiplies by the divisor's reciprocal.
	UMaterialExpressionComponentMask* IfX = AddMask(Material, If, true, false);
	UMaterialExpressionDivide* IfByParameter = AddExpression<UMaterialExpressionDivide>(Material);
	IfByParameter->A.Connect(0, IfX);
	IfByParameter->B.Connect(0, ParameterS);

	// Varying value divided by an If result:  legacy treats the divisor as non-uniform, so it divides.
	UMaterialExpressionDivide* VaryingByIf = AddExpression<UMaterialExpressionDivide>(Material);
	VaryingByIf->A.Connect(0, AddMask(Material, AddExpression<UMaterialExpressionTextureCoordinate>(Material), true, false));
	VaryingByIf->B.Connect(0, IfX);

	Material->GetExpressionInputForProperty(MP_BaseColor)->Connect(0, IfAtan2);
	Material->GetExpressionInputForProperty(MP_Roughness)->Connect(0, ParameterAtan2);
	Material->GetExpressionInputForProperty(MP_EmissiveColor)->Connect(0, Min);
	Material->GetExpressionInputForProperty(MP_Specular)->Connect(0, IfByParameter);
	Material->GetExpressionInputForProperty(MP_Metallic)->Connect(0, VaryingByIf);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	if (!Translation.TranslateOrError(*this, Material))
	{
		return false;
	}

	TArray<const MIR::FValue*> Values;
	GatherValues(Translation.Module, Values);

	bool bVectorAtan2 = false;
	bool bScalarAtan2 = false;
	bool bDoubleMin = false;
	bool bReciprocal = false;
	bool bDivide = false;
	for (const MIR::FValue* Value : Values)
	{
		const MIR::FOperator* Operator = MIR::As<MIR::FOperator>(Value);
		if (!Operator)
		{
			continue;
		}
		if (Operator->Op == MIR::BO_ATan2 || Operator->Op == MIR::BO_ATan2Fast)
		{
			bVectorAtan2 |= Value->Type.IsVector(3);
			bScalarAtan2 |= Value->Type.IsScalar();
		}
		bDoubleMin |= Operator->Op == MIR::BO_Min && Value->Type.IsDouble();
		bReciprocal |= Operator->Op == MIR::UO_Reciprocal;
		bDivide |= Operator->Op == MIR::BO_Divide;
	}

	TestTrue(TEXT("Atan2 of an If result stays per component"), bVectorAtan2);
	TestTrue(TEXT("Atan2 of parameters keeps legacy's first component behavior"), bScalarAtan2);
	TestTrue(TEXT("Min of an If result and a double parameter promotes to LWC"), bDoubleMin);
	TestTrue(TEXT("If result divided by a parameter multiplies by the reciprocal"), bReciprocal);
	TestTrue(TEXT("Varying value divided by an If result divides"), bDivide);

	// The If now runs in the preshader, so its outputs must also evaluate correctly.
	FPreshaderCheckStats Stats;
	VerifyPreshaderOutputs(*this, TEXT("PreshaderCompatibilityUniform"), Translation, 32, Stats);
	AddInfo(FString::Printf(TEXT("Oracle checked:  %s"), *FString::Join(Stats.CheckedDescriptions, TEXT(", "))));
	TestTrue(TEXT("Oracle checked the If driven outputs"), Stats.CheckedOutputs >= 1);
	return true;
}

// Checks existing materials:  translates each with MIR and HLSL, verifies every GPU visible preshader output the oracle can evaluate across
// default and randomized parameters, and optionally compiles shaders.  Materials come from a list file given with
// -MIRPreshaderOracleList=<file>, one object path per line, or a folder ending in '/' to check every material under it.  Add
// -MIRPreshaderOracleCompile to also compile shaders (needs rendering), and -MIRPreshaderOracleMax=<N> to cap the material count.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMIRPreshaderOracleTest, "System.Engine.Materials.MIR.PreshaderOracle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FMIRPreshaderOracleTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	FString ListFile;
	TArray<FString> Lines;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MIRPreshaderOracleList="), ListFile) || !FFileHelper::LoadFileToStringArray(Lines, *ListFile))
	{
		return;
	}

	int32 MaxMaterials = MAX_int32;
	FParse::Value(FCommandLine::Get(), TEXT("MIRPreshaderOracleMax="), MaxMaterials);

	TArray<FString> Paths;
	for (FString& Line : Lines)
	{
		Line.TrimStartAndEndInline();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
		{
			continue;
		}

		if (Line.EndsWith(TEXT("/")))
		{
			const FString Folder = Line.LeftChop(1);
			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
			AssetRegistry.ScanPathsSynchronous({ Folder });

			TArray<FAssetData> Assets;
			AssetRegistry.GetAssetsByPath(FName(Folder), Assets, /*bRecursive=*/ true);
			for (const FAssetData& Asset : Assets)
			{
				if (Asset.AssetClassPath == UMaterial::StaticClass()->GetClassPathName())
				{
					Paths.AddUnique(Asset.GetObjectPathString());
				}
			}
		}
		else
		{
			Paths.AddUnique(Line);
		}
	}

	for (int32 Index = 0; Index < FMath::Min(Paths.Num(), MaxMaterials); Index++)
	{
		// Full package paths, as different folders often hold materials with the same name.
		OutBeautifiedNames.Add(FPackageName::ObjectPathToPackageName(Paths[Index]).Replace(TEXT("/"), TEXT("_")).Replace(TEXT("."), TEXT("_")));
		OutTestCommands.Add(Paths[Index]);
	}
}

bool FMIRPreshaderOracleTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRPreshaderTests;

	UMaterialInterface* MaterialInterface = LoadObject<UMaterialInterface>(nullptr, *Parameters);
	if (!MaterialInterface)
	{
		AddError(FString::Printf(TEXT("Could not load %s"), *Parameters));
		return false;
	}

	FTranslation Translation;
	if (!Translation.Translate(MaterialInterface))
	{
		// A material MIR can't translate isn't a preshader problem.
		AddWarning(FString::Printf(TEXT("%s:  MIR translation failed, nothing checked: %s"), *Parameters, *FString::Join(Translation.Errors, TEXT("; "))));
		return true;
	}

	FPreshaderCheckStats Stats;
	VerifyPreshaderOutputs(*this, MaterialInterface->GetName(), Translation, 32, Stats);

	const FString Code = Translation.TranslateToHLSL();
	int32 BoolReads = 0;
	for (int32 Start = Code.Find(TEXT("UnpackUniform_bool"), ESearchCase::CaseSensitive); Start != INDEX_NONE; Start = Code.Find(TEXT("UnpackUniform_bool"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start + 1))
	{
		BoolReads++;
	}

	AddInfo(FString::Printf(TEXT("MIRPRESHADERORACLE %s | outputs checked %d (bools %d), not modeled %d, mismatches %d | predicate ops %d, UnpackBool %d, PackBool %d | HLSL bool reads %d"),
		*Parameters, Stats.CheckedOutputs, Stats.CheckedBoolOutputs, Stats.SkippedOutputs, Stats.Mismatches, Stats.PredicateInstructions, Stats.UnpackBoolInstructions, Stats.PackBoolInstructions, BoolReads));

	if (FParse::Param(FCommandLine::Get(), TEXT("MIRPreshaderOracleCompile")))
	{
		// Compiling changes the material's translator settings in memory, so only base materials are compiled.  The asset is never saved.
		TArray<FString> ShaderErrors;
		int32 NumShaders = 0;
		UMaterial* Material = Cast<UMaterial>(MaterialInterface);
		if (Material && CompileShaders(Material, ShaderErrors, NumShaders))
		{
			TestTrue(FString::Printf(TEXT("%s shaders compile: %s"), *Parameters, *FString::Join(ShaderErrors, TEXT("; "))), ShaderErrors.IsEmpty());
			AddInfo(FString::Printf(TEXT("MIRPRESHADERORACLE COMPILE %s | errors %d"), *Parameters, ShaderErrors.Num()));
		}
	}

	return true;
}

#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/IConsoleManager.h"
#include "Internationalization/Regex.h"
#include "MaterialShared.h"
#include "Misc/ScopeExit.h"
#include "Materials/Material.h"
#include "Materials/MaterialToMIR.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MIR/MIRExtern.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRModuleGeneration.h"
#include "Materials/MIR/MIRUserData.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Shader/Preshader2.h"
#include "Shader/PreshaderEvaluate.h"
#include "UObject/Package.h"

namespace UE::MIRTupleTests
{

using MIR::FEmitter;
using MIR::FType;
using MIR::FValueRef;

static constexpr EShaderPlatform TestShaderPlatform = SP_PCD3D_SM6;

static UMaterial* NewTestMaterial(EMaterialTranslatorProfile Profile)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->bEnableNewHLSLGeneratorOverridden = true;
	Material->bEnableNewHLSLGenerator = true;
	Material->bMaterialTranslatorProfileOverridden = true;
	Material->MaterialTranslatorProfile = Profile;
	Material->UpdateCachedExpressionData();
	return Material;
}

// MIR translation of a material where the test emits extra values at root scope, as no material expression emits tuples.
struct FTupleTranslation
{
	FMaterialResource Resource;
	FStaticParameterSet StaticParameters;
	MIR::FModule Module;
	TArray<FString> Errors;

	// Mirrors TranslateMaterialToMIR, calling Body at root scope before material outputs are emitted.
	bool Translate(UMaterial* Material, TFunctionRef<void(FEmitter&)> Body)
	{
		Resource.SetMaterial(Material, nullptr, TestShaderPlatform, EMaterialQualityLevel::High);
		Material->GetStaticParameterValues(StaticParameters);

		FMemStackBase SharedAllocator;
		MIR::FUserData UserData{ SharedAllocator };
		MIR::FMetadataBuilder MetadataBuilder;
		Substrate::FSubstrateTranslatorData SubstrateTranslatorData;
		Module.Empty();
		FEmitter Emitter{ Module };
		MaterialToMIR::DeclareMaterialAttributesAggregate(Emitter);

		const MIR::FMaterialSettings MaterialSettings = {
			.BlendMode = Resource.GetBlendMode(),
			.MaterialDomain = Resource.GetMaterialDomain(),
			.ShadingModels = Resource.GetShadingModels(),
			.bIsShadingModelFromMaterialExpression = Resource.IsShadingModelFromMaterialExpression(),
			.bBakeNormalsToTangentSpace = Resource.ShouldBakeNormalsToTangentSpace(),
		};

		MIR::FBuildModuleParams BuildParams = {
			.Emitter = &Emitter,
			.MaterialInterface = Material,
			.ShaderPlatform = TestShaderPlatform,
			.FeatureLevel = Resource.GetFeatureLevel(),
			.QualityLevel = EMaterialQualityLevel::High,
			.MaterialSettings = MaterialSettings,
			.StaticParameters = &StaticParameters,
			.Profile = Material->GetTranslatorProfile(),
			.bBreakLoopsPerOutput = Material->GetTranslatorProfile() == EMaterialTranslatorProfile::Compatibility,
			.Temporary_PostBuildCallback = [this, &Body](FEmitter& Em)
			{
				Body(Em);
				MaterialToMIR::VirtualTexture::PostBuild(Em, Module);
			},
			.MetadataBuilder = &MetadataBuilder,
			.SubstrateTranslatorData = &SubstrateTranslatorData,
			.UserData = &UserData,
		};

		MIR::FAnalyzeModuleParams AnalyzeParams = {
			.MaterialInterface = Material,
			.MaterialSettings = MaterialSettings,
			.MetadataBuilder = &MetadataBuilder,
			.SubstrateTranslatorData = &SubstrateTranslatorData,
			.BuildUserData = &UserData,
			.NumVertexInterpolatorSlotsPerPage = FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage,
			.MaxNumVertexInterpolatorPages = FMaterialIRToHLSLTranslation::MaxNumVertexInterpolatorPages,
		};

		const bool bSuccess = MIR::BuildModuleGraph(BuildParams) && MIR::AnalyzeModule(AnalyzeParams, Module);
		for (const MIR::FModule::FError& Error : Module.GetErrors())
		{
			Errors.Add(Error.Message);
		}
		return bSuccess;
	}

	bool TranslateOrError(FAutomationTestBase& Test, UMaterial* Material, TFunctionRef<void(FEmitter&)> Body)
	{
		if (Translate(Material, Body))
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

// Values the tests build tuples from. Derived from the texture coordinate so they are neither constant nor uniform.
struct FDynamicValues
{
	FValueRef UV;        // float2
	FValueRef Condition; // bool
	FValueRef A;         // float2
	FValueRef B;         // float3
	FValueRef C;         // float2
	FValueRef D;         // float3

	explicit FDynamicValues(FEmitter& Em)
	{
		UV = MaterialToMIR::EmitTexCoord(Em, 0);
		FValueRef U = Em.Subscript(UV, 0);
		FValueRef V = Em.Subscript(UV, 1);
		Condition = Em.LessThan(U, Em.ConstantFloat(0.5f));
		A = Em.Sin(UV);
		B = Em.Vector3(Em.Sin(U), Em.Cos(V), Em.Multiply(U, V));
		C = Em.Cos(UV);
		D = Em.Vector3(Em.Cos(U), Em.Sin(V), Em.Add(U, V));
	}
};

// A side effect emitting no code.
struct FTupleTestEffectExtern
{
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXT("TupleTestEffect"),
			.Type = FType::MakeVoid(),
			.Flags = MIR::EExternFlags::ZeroDifferentials,
		};
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
	}
};

static FType Float(int32 NumComponents)
{
	return FType::MakeFloatVector(NumComponents);
}

// Returns the local index L of the first tuple element local declared as "<Type> _L_<ElementIndex>;", or INDEX_NONE.
static int32 FindTupleElementLocal(const FString& Code, const TCHAR* Type, int32 ElementIndex)
{
	const FRegexPattern Pattern(FString::Printf(TEXT("\\b%s _(\\d+)_%d;"), Type, ElementIndex));
	FRegexMatcher Matcher(Pattern, Code);
	return Matcher.FindNext() ? FCString::Atoi(*Matcher.GetCaptureGroup(1)) : INDEX_NONE;
}

static int32 CountOccurrences(const FString& Code, const FString& Needle)
{
	int32 Count = 0;
	for (int32 Index = Code.Find(Needle, ESearchCase::CaseSensitive); Index != INDEX_NONE; Index = Code.Find(Needle, ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + Needle.Len()))
	{
		++Count;
	}
	return Count;
}

} // namespace UE::MIRTupleTests

// Tuple types and values: deduplication, subscripts, type queries, common types, casts and branch folding.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleEmitterTest, "System.Engine.Materials.MIR.Tuple.Emitter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleEmitterTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	FTupleTranslation Translation;
	Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [this](FEmitter& Em)
	{
		const FDynamicValues Values{ Em };

		// Tuple types are recorded once per element list, in order.
		const FType Float3Float2[] = { Float(3), Float(2) };
		const FType Float2Float3[] = { Float(2), Float(3) };
		const FType Float3Only[] = { Float(3) };
		const FType TupleType = Em.TupleType(Float3Float2);
		TestTrue(TEXT("Equal element lists share the tuple type"), Em.TupleType(Float3Float2) == TupleType);
		TestTrue(TEXT("Equal element lists share the tuple descriptor"), Em.TupleType(Float3Float2).AsTuple() == TupleType.AsTuple());
		TestTrue(TEXT("Element order distinguishes tuple types"), Em.TupleType(Float2Float3) != TupleType);
		TestTrue(TEXT("Arity distinguishes tuple types"), Em.TupleType(Float3Only) != TupleType);
		TestEqual(TEXT("Tuple spelling"), TupleType.GetSpelling(), FString(TEXT("tuple<float3, float2>")));

		// Type queries.
		TestTrue(TEXT("Tuple is compound"), TupleType.IsCompound());
		TestFalse(TEXT("Tuple is not primitive"), TupleType.IsPrimitive());
		TestTrue(TEXT("Tuple supports phi"), TupleType.SupportsPhi());
		TestEqual(TEXT("Tuple component count is its arity"), TupleType.GetNumComponents(), 2);
		TestTrue(TEXT("Primitive types are not compound"), !Float(3).IsCompound() && !Float(3).AsTuple());

		// Construction yields a deduplicated composite of the elements.
		const FValueRef Tuple = Em.Tuple(Values.B, Values.A);
		TestTrue(TEXT("Tuple has the tuple type of its elements"), Tuple && Tuple->Type == TupleType);
		TestTrue(TEXT("Tuple is a composite"), MIR::As<MIR::FComposite>(Tuple.Value) != nullptr);
		TestTrue(TEXT("Equal tuples deduplicate"), Em.Tuple(Values.B, Values.A) == Tuple);
		TestTrue(TEXT("Element order distinguishes tuples"), Em.Tuple(Values.A, Values.B) != Tuple);

		// Mixed scalar kinds and a single element.
		const FValueRef Mixed = Em.Tuple(Em.ConstantInt(7), Values.Condition, Values.A);
		TestTrue(TEXT("Mixed element kinds"), Mixed && Mixed->Type.GetSpelling() == TEXT("tuple<int, bool, float2>"));
		const FValueRef SingleElement[] = { Values.B };
		const FValueRef Single = Em.Tuple(SingleElement);
		TestTrue(TEXT("Single element tuple"), Single && Single->Type == Em.TupleType(Float3Only));
		TestTrue(TEXT("Single element tuple is not its element"), Single != Values.B);

		// The maximum number of elements.
		TArray<FValueRef> MaxElements;
		for (int32 Index = 0; Index < MIR::MaxComponentsPerValue; ++Index)
		{
			MaxElements.Add(Em.ConstantInt(Index));
		}
		const FValueRef MaxTuple = Em.Tuple(MaxElements);
		TestTrue(TEXT("Tuple with the maximum number of elements"), MaxTuple.IsNotPoison() && MaxTuple->Type.GetNumComponents() == MIR::MaxComponentsPerValue);
		TestTrue(TEXT("Last element of the maximum tuple"), Em.Subscript(MaxTuple, MIR::MaxComponentsPerValue - 1) == MaxElements.Last());

		// Subscripts of a tuple composite yield its elements.
		TestTrue(TEXT("Subscript 0 is the first element"), Em.Subscript(Tuple, 0) == Values.B);
		TestTrue(TEXT("Subscript 1 is the second element"), Em.Subscript(Tuple, 1) == Values.A);

		// A null element makes the tuple null.
		TestFalse(TEXT("Null element yields null"), (bool)Em.Tuple(Values.A, FValueRef{}));

		// Common types are element-wise.
		const FType IntFloat[] = { FType::MakeIntScalar(), FType::MakeFloatScalar() };
		const FType Float2Float[] = { Float(2), FType::MakeFloatScalar() };
		const FType Float2Float2[] = { Float(2), Float(2) };
		TestTrue(TEXT("Common type of equal tuples"), Em.TryGetCommonType(TupleType, TupleType) == TupleType);
		TestTrue(TEXT("Common type is element-wise"), Em.TryGetCommonType(Em.TupleType(IntFloat), Em.TupleType(Float2Float)) == Em.TupleType(Float2Float));
		TestTrue(TEXT("No common type across arities"), Em.TryGetCommonType(TupleType, Em.TupleType(Float3Only)).IsPoison());
		TestTrue(TEXT("No common type with a primitive"), Em.TryGetCommonType(TupleType, Float(3)).IsPoison());
		TestTrue(TEXT("No common type with a primitive (reversed)"), Em.TryGetCommonType(Float(3), TupleType).IsPoison());

		// Casts are element-wise.
		const FValueRef Cast = Em.Cast(Em.Tuple(Em.ConstantInt(1), Values.Condition), Em.TupleType(Float2Float2));
		TestTrue(TEXT("Cast yields the target tuple type"), Cast.IsNotPoison() && Cast->Type == Em.TupleType(Float2Float2));
		TestTrue(TEXT("Cast element 0 is float2"), Em.Subscript(Cast, 0)->Type == Float(2));
		TestTrue(TEXT("Cast element 1 is float2"), Em.Subscript(Cast, 1)->Type == Float(2));
		TestTrue(TEXT("Cast to the same type is a no-op"), Em.Cast(Tuple, TupleType) == Tuple);

		// Branches with a static condition pick an arm.
		const FValueRef Other = Em.Tuple(Values.D, Values.C);
		TestTrue(TEXT("Static true condition picks the true arm"), Em.Branch(Em.ConstantBool(true), Tuple, Other) == Tuple);
		TestTrue(TEXT("Static false condition picks the false arm"), Em.Branch(Em.ConstantBool(false), Tuple, Other) == Other);

		// Identical arms need no branch.
		TestTrue(TEXT("Identical arms collapse"), Em.Branch(Values.Condition, Tuple, Tuple) == Tuple);

		// Elements shared by both arms skip the branch.
		const FValueRef Shared = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.B, Values.C));
		TestTrue(TEXT("Shared-element branch keeps the tuple type"), Shared.IsNotPoison() && Shared->Type == TupleType);
		TestTrue(TEXT("Shared element is extracted directly"), Em.Subscript(Shared, 0) == Values.B);
		TestTrue(TEXT("Differing element is branched"), Em.Subscript(Shared, 1) != Values.A && Em.Subscript(Shared, 1) != Values.C);

		// Fully differing arms keep the tuple type.
		const FValueRef Differing = Em.Branch(Values.Condition, Tuple, Other);
		TestTrue(TEXT("Differing branch keeps the tuple type"), Differing.IsNotPoison() && Differing->Type == TupleType);

		// Branches convert arms to their common tuple type.
		const FValueRef Promoted = Em.Branch(Values.Condition, Em.Tuple(Values.Condition, Em.Subscript(Values.UV, 0)), Em.Tuple(Values.A, Em.ConstantInt(3)));
		const FType Float2FloatType = Em.TupleType(Float2Float);
		TestTrue(TEXT("Branch arms are promoted to the common tuple type"), Promoted.IsNotPoison() && Promoted->Type == Float2FloatType);

		// Tuples of constants become a tuple of per-element selects.
		// Precision markup applies to each element, leaving the marked up tuple untouched.
		const MIR::EPrecisionFlags TupleFlags = Tuple->PrecisionFlags;
		const FValueRef Marked = Em.PrecisionCast(Tuple, MIR::EPrecisionFlags::HalfRequested);
		TestTrue(TEXT("Precision cast keeps the tuple type"), Marked.IsNotPoison() && Marked->Type == TupleType);
		TestTrue(TEXT("Precision cast is a new tuple"), Marked != Tuple && MIR::As<MIR::FComposite>(Marked.Value) != nullptr);
		TestTrue(TEXT("Precision cast marks up each element"), MIR::As<MIR::FPrecisionCast>(Em.Subscript(Marked, 0).Value) && MIR::As<MIR::FPrecisionCast>(Em.Subscript(Marked, 1).Value));
		TestTrue(TEXT("Precision cast leaves the tuple flags alone"), Tuple->PrecisionFlags == TupleFlags);

		// Preshaders don't support the precision cast, so uniform and constant elements are left alone.
		const FValueRef Uniform = Em.NamedPrimitiveUniform(FName("TupleEmitterUniform"), Em.ConstantFloat(1.0f));
		const FValueRef MarkedMixed = Em.PrecisionCast(Em.Tuple(Uniform, Em.ConstantFloat(2.0f), Values.A), MIR::EPrecisionFlags::HalfRequested);
		TestTrue(TEXT("Precision cast leaves a uniform element alone"), Em.Subscript(MarkedMixed, 0) == Uniform);
		TestTrue(TEXT("Precision cast leaves a constant element alone"), Em.Subscript(MarkedMixed, 1)->IsConstant());
		TestTrue(TEXT("Precision cast marks up a dynamic element"), MIR::As<MIR::FPrecisionCast>(Em.Subscript(MarkedMixed, 2).Value) != nullptr);

		const FValueRef ConstantBranch = Em.Branch(Values.Condition, Em.Tuple(Em.ConstantFloat(1.0f), Em.ConstantInt(2)), Em.Tuple(Em.ConstantFloat(3.0f), Em.ConstantInt(4)));
		const FType FloatInt[] = { FType::MakeFloatScalar(), FType::MakeIntScalar() };
		TestTrue(TEXT("Constant tuple branch keeps the tuple type"), ConstantBranch.IsNotPoison() && ConstantBranch->Type == Em.TupleType(FloatInt));
		TestTrue(TEXT("Constant tuple branch is a tuple composite"), MIR::As<MIR::FComposite>(ConstantBranch.Value) != nullptr);
		TestTrue(TEXT("Constant tuple branch element is not a branch"), !MIR::As<MIR::FBranch>(Em.Subscript(ConstantBranch, 0).Value));

		// An element of a branched tuple is differentiable even when its siblings aren't.
		const FValueRef UniformA = Em.NamedPrimitiveUniform(FName("TupleDerivativeA"), Em.ConstantFloat(1.0f));
		const FValueRef UniformB = Em.NamedPrimitiveUniform(FName("TupleDerivativeB"), Em.ConstantFloat(2.0f));
		const FValueRef IntElement = Em.Cast(Em.Multiply(Em.Subscript(Values.UV, 0), Em.ConstantFloat(8.0f)), FType::MakeIntScalar());
		const FValueRef MixedBranch = Em.Branch(Values.Condition, Em.Tuple(UniformA, IntElement), Em.Tuple(UniformB, Em.Add(IntElement, Em.ConstantInt(1))));
		const FValueRef Derivative = Em.AnalyticalPartialDerivative(Em.Subscript(MixedBranch, 0), MIR::EDerivativeAxis::X);
		TestTrue(TEXT("Derivative of a branched tuple element"), Derivative.IsNotPoison() && Derivative->Type == FType::MakeFloatScalar());

		// A dynamic element's derivative is branched like the element.
		const FValueRef DynamicBranch = Em.Branch(Values.Condition, Em.Tuple(Values.A, IntElement), Em.Tuple(Values.C, Em.Add(IntElement, Em.ConstantInt(1))));
		const FValueRef DynamicDerivative = Em.AnalyticalPartialDerivative(Em.Subscript(DynamicBranch, 0), MIR::EDerivativeAxis::X);
		TestTrue(TEXT("Derivative of a dynamic branched tuple element"), DynamicDerivative.IsNotPoison() && DynamicDerivative->Type == Float(2) && !DynamicDerivative->IsConstant());
		const FValueRef ExpectedDerivative = Em.Branch(Values.Condition, Em.AnalyticalPartialDerivative(Values.A, MIR::EDerivativeAxis::X), Em.AnalyticalPartialDerivative(Values.C, MIR::EDerivativeAxis::X));
		TestTrue(TEXT("Derivative of a dynamic branched tuple element is the branch of the arm derivatives"), DynamicDerivative == ExpectedDerivative);

		// Through nested side effects, which are kept alive.
		const FValueRef Effect = Em.Extern<FTupleTestEffectExtern>({});
		const FValueRef WrappedTuple = Em.SideEffect(Em.Tuple(Em.SideEffect(Values.A, Effect), IntElement), Effect);
		const FValueRef WrappedDerivative = Em.AnalyticalPartialDerivative(Em.Subscript(WrappedTuple, 0), MIR::EDerivativeAxis::X);
		TestTrue(TEXT("Derivative of a tuple element through side effects"), WrappedDerivative.IsNotPoison() && MIR::As<MIR::FSideEffect>(WrappedDerivative.Value) != nullptr);

		// Select doesn't take matrices, so constant tuples with matrix elements are branched as a whole.
		const FType Float2x2 = FType::MakeFloat(2, 2);
		const FValueRef MatrixTupleBranch = Em.Branch(Values.Condition, Em.Tuple(Em.ConstantZero(Float2x2), Em.ConstantFloat(1.0f)), Em.Tuple(Em.ConstantOne(Float2x2), Em.ConstantFloat(2.0f)));
		const FType Float2x2Float[] = { Float2x2, FType::MakeFloatScalar() };
		TestTrue(TEXT("Constant tuple branch with a matrix element"), MatrixTupleBranch.IsNotPoison() && MatrixTupleBranch->Type == Em.TupleType(Float2x2Float));
	});
	return true;
}

// Invalid tuple usage reports errors rather than crashing. The compatibility profile defers errors to analysis, so dead ones never fail the translation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleErrorsTest, "System.Engine.Materials.MIR.Tuple.Errors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	FTupleTranslation Translation;
	Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Compatibility), [this](FEmitter& Em)
	{
		const FDynamicValues Values{ Em };
		const FValueRef Tuple = Em.Tuple(Values.B, Values.A);

		TestTrue(TEXT("Subscript past the last element"), Em.Subscript(Tuple, 2).IsPoison());
		TestTrue(TEXT("Subscript past the last element of a branched tuple"), Em.Subscript(Em.Branch(Values.Condition, Tuple, Em.Tuple(Values.D, Values.C)), 2).IsPoison());
		TestTrue(TEXT("Nested tuple"), Em.Tuple(Tuple, Values.A).IsPoison());
		TestTrue(TEXT("Column vector element"), Em.Tuple(Em.Transpose(Values.B), Values.A).IsPoison());

		TArray<FValueRef> TooManyElements;
		for (int32 Index = 0; Index <= MIR::MaxComponentsPerValue; ++Index)
		{
			TooManyElements.Add(Em.ConstantInt(Index));
		}
		TestTrue(TEXT("Too many elements"), Em.Tuple(TooManyElements).IsPoison());

		TestTrue(TEXT("Poison element"), Em.Tuple(Values.A, Em.Subscript(Tuple, 5)).IsPoison());

		const FType FloatOnly[] = { FType::MakeFloatScalar() };
		const FType FloatFloat[] = { FType::MakeFloatScalar(), FType::MakeFloatScalar() };
		TestTrue(TEXT("Cast to a tuple of another arity"), Em.Cast(Tuple, Em.TupleType(FloatOnly)).IsPoison());
		TestTrue(TEXT("Cast a tuple to a primitive"), Em.Cast(Tuple, FType::MakeFloatScalar()).IsPoison());
		TestTrue(TEXT("Cast a primitive to a tuple"), Em.Cast(Values.A, Em.TupleType(FloatFloat)).IsPoison());

		const FValueRef SingleElement[] = { Values.B };
		TestTrue(TEXT("Branch over tuples of different arities"), Em.Branch(Values.Condition, Tuple, Em.Tuple(SingleElement)).IsPoison());
		TestTrue(TEXT("Branch over a tuple and a primitive"), Em.Branch(Values.Condition, Tuple, Values.A).IsPoison());
		TestTrue(TEXT("Arithmetic on a tuple"), Em.Add(Tuple, Tuple).IsPoison());

		// Values that only accept specific types.
		TestTrue(TEXT("Select over tuples"), Em.Select(Values.Condition, Tuple, Tuple).IsPoison());
		TestTrue(TEXT("Tuple as a condition"), Em.Branch(Tuple, Values.A, Values.C).IsPoison());
		TestTrue(TEXT("Swizzle of a tuple"), Em.Swizzle(Tuple, MIR::FSwizzleMask::XY()).IsPoison());
		TestTrue(TEXT("Derivative of a tuple"), Em.PartialDerivative(Tuple, MIR::EDerivativeAxis::X).IsPoison());
		TestTrue(TEXT("Interpolated tuple"), Em.VertexInterpolator(Tuple).IsPoison());
		TestTrue(TEXT("Nop of a tuple"), Em.Nop(Tuple).IsPoison());
		TestTrue(TEXT("Default of a tuple type"), Em.ConstantDefault(Tuple->Type).IsPoison());
		TestTrue(TEXT("Uniform with a tuple default"), Em.NamedPrimitiveUniform(FName("TupleUniform"), Em.Tuple(Em.ConstantFloat(1.0f), Em.ConstantInt(2))).IsPoison());

		// Values whose arguments are spelled in the generated code.
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = TEXTVIEW("TupleTestFunction");
		Desc.ReturnType = FType::MakeFloatScalar();
		Desc.PushInputOnlyParameter(FName("X"), FType::MakeFloatScalar());
		Desc.Code = TEXTVIEW("return X;");
		const FValueRef CallArguments[] = { Tuple };
		TestTrue(TEXT("Call with a tuple argument"), Em.Call(Em.FunctionHLSL(Desc), CallArguments).IsPoison());
		TestTrue(TEXT("Extern with a tuple argument"), Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("$0") }, Tuple).IsPoison());
	});
	return true;
}

// Custom outputs are typed by their value, so a tuple custom output fails the translation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleCustomOutputTest, "System.Engine.Materials.MIR.Tuple.CustomOutput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleCustomOutputTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	FTupleTranslation Translation;
	const bool bTranslated = Translation.Translate(NewTestMaterial(EMaterialTranslatorProfile::Compatibility), [](FEmitter& Em)
	{
		const FDynamicValues Values{ Em };
		const FValueRef Outputs[] = { Values.A, Em.Tuple(Values.B, Values.A) };
		Em.SetCustomOutputs(TEXTVIEW("TupleOutput"), Outputs, MIR::EMaterialOutputFrequency::PerPixel);
	});

	TestFalse(TEXT("Translation fails"), bTranslated);
	const bool bReported = Translation.Errors.ContainsByPredicate([](const FString& Error)
	{
		return Error.Contains(TEXT("Custom output 'TupleOutput1' cannot be a tuple."));
	});
	TestTrue(FString::Printf(TEXT("The tuple custom output is reported: %s"), *FString::Join(Translation.Errors, TEXT("; "))), bReported);
	TestTrue(TEXT("No custom output group is declared"), Translation.Module.GetCustomOutputGroups().IsEmpty());
	return true;
}

// HLSL lowering of tuples: per element locals, phi assignment in both arms of a branch, and dead elements.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTupleHLSLTest, "System.Engine.Materials.MIR.Tuple.HLSL", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTupleHLSLTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// Both elements of a branched tuple are live.
	{
		FTupleTranslation Translation;
		const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [](FEmitter& Em)
		{
			const FDynamicValues Values{ Em };
			const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.D, Values.C));
			const FValueRef Outputs[] = { Em.Subscript(Tuple, 0), Em.Subscript(Tuple, 1) };
			Em.SetCustomOutputs(TEXTVIEW("TupleFull"), Outputs, MIR::EMaterialOutputFrequency::PerPixel);
		});

		if (bTranslated)
		{
			const FString Code = Translation.TranslateToHLSL();
			const int32 Local = FindTupleElementLocal(Code, TEXT("float3"), 0);
			AddInfo(FString::Printf(TEXT("TupleFull HLSL:\n%s"), *Code));
			TestTrue(TEXT("Element 0 is declared as a float3 local"), Local != INDEX_NONE);
			TestEqual(TEXT("Element 1 is declared as a float2 local of the same tuple"), FindTupleElementLocal(Code, TEXT("float2"), 1), Local);
			// Each entry point lowering the tuple (pixel and compute) declares it once and assigns it in both arms.
			const int32 NumDeclarations = CountOccurrences(Code, FString::Printf(TEXT("float3 _%d_0;"), Local));
			TestTrue(TEXT("Tuple is declared"), NumDeclarations > 0);
			TestEqual(TEXT("Element 0 is assigned in both arms"), CountOccurrences(Code, FString::Printf(TEXT("_%d_0 = "), Local)), 2 * NumDeclarations);
			TestEqual(TEXT("Element 1 is assigned in both arms"), CountOccurrences(Code, FString::Printf(TEXT("_%d_1 = "), Local)), 2 * NumDeclarations);
			TestTrue(TEXT("Branch is lowered as an if"), Code.Contains(TEXT("if ("), ESearchCase::CaseSensitive));
			TestFalse(TEXT("No tuple type is spelled"), Code.Contains(TEXT("tuple<"), ESearchCase::CaseSensitive));

			// The true arm computes B (with a multiply) and A, the false arm D (with an add) and C.
			const int32 IfStart = Code.Find(TEXT("if ("), ESearchCase::CaseSensitive, ESearchDir::FromStart, Code.Find(FString::Printf(TEXT("float3 _%d_0;"), Local)));
			const int32 ElseStart = Code.Find(TEXT("else"), ESearchCase::CaseSensitive, ESearchDir::FromStart, IfStart);
			const int32 ElseEnd = Code.Find(TEXT("TupleFull0 = "), ESearchCase::CaseSensitive, ESearchDir::FromStart, ElseStart);
			if (TestTrue(TEXT("Branch arms are found"), IfStart != INDEX_NONE && ElseStart != INDEX_NONE && ElseEnd != INDEX_NONE))
			{
				const FString TrueArm = Code.Mid(IfStart, ElseStart - IfStart);
				const FString FalseArm = Code.Mid(ElseStart, ElseEnd - ElseStart);
				TestTrue(TEXT("The true arm assigns the true elements"), TrueArm.Contains(TEXT(" * ")) && !TrueArm.Contains(TEXT(" + ")));
				TestTrue(TEXT("The false arm assigns the false elements"), FalseArm.Contains(TEXT(" + ")) && !FalseArm.Contains(TEXT(" * ")));
			}
		}
	}

	// Only the second element is live: the first gets neither a local nor assignments.
	{
		FTupleTranslation Translation;
		const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [](FEmitter& Em)
		{
			const FDynamicValues Values{ Em };
			const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.D, Values.C));
			const FValueRef Outputs[] = { Em.Subscript(Tuple, 1) };
			Em.SetCustomOutputs(TEXTVIEW("TuplePartial"), Outputs, MIR::EMaterialOutputFrequency::PerPixel);
		});

		if (bTranslated)
		{
			const FString Code = Translation.TranslateToHLSL();
			const int32 Local = FindTupleElementLocal(Code, TEXT("float2"), 1);
			AddInfo(FString::Printf(TEXT("TuplePartial HLSL:\n%s"), *Code));
			TestTrue(TEXT("Live element is declared"), Local != INDEX_NONE);
			TestFalse(TEXT("Dead element is not declared or assigned"), Local != INDEX_NONE && Code.Contains(FString::Printf(TEXT("_%d_0"), Local), ESearchCase::CaseSensitive));
			const int32 NumDeclarations = CountOccurrences(Code, FString::Printf(TEXT("float2 _%d_1;"), Local));
			TestEqual(TEXT("Live element is assigned in both arms"), CountOccurrences(Code, FString::Printf(TEXT("_%d_1 = "), Local)), 2 * NumDeclarations);
		}
	}

	// A side effect passes only the read elements of a tuple through: the others get no local.
	{
		FTupleTranslation Translation;
		const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [](FEmitter& Em)
		{
			const FDynamicValues Values{ Em };
			const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Values.B, Values.A), Em.Tuple(Values.D, Values.C));
			const FValueRef Wrapped = Em.SideEffect(Tuple, Em.Extern<FTupleTestEffectExtern>({}));
			const FValueRef Outputs[] = { Em.Subscript(Wrapped, 1) };
			Em.SetCustomOutputs(TEXTVIEW("TupleSideEffect"), Outputs, MIR::EMaterialOutputFrequency::PerPixel);
		});

		if (bTranslated)
		{
			const FString Code = Translation.TranslateToHLSL();
			const int32 Local = FindTupleElementLocal(Code, TEXT("float2"), 1);
			AddInfo(FString::Printf(TEXT("TupleSideEffect HLSL:\n%s"), *Code));
			TestTrue(TEXT("Read element through a side effect is declared"), Local != INDEX_NONE);
			TestFalse(TEXT("Unread element through a side effect is not declared"), Local != INDEX_NONE && Code.Contains(FString::Printf(TEXT("_%d_0"), Local), ESearchCase::CaseSensitive));
		}
	}

	// A side effect around a tuple stage switch passes only the read elements through.
	{
		FTupleTranslation Translation;
		const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [](FEmitter& Em)
		{
			const FDynamicValues Values{ Em };
			const FValueRef VertexTuple = Em.Tuple(Values.B, Values.A);
			const FValueRef PixelTuple = Em.Tuple(Values.D, Values.C);
			const FValueRef PerStage = Em.StageSwitch(VertexTuple->Type, VertexTuple, PixelTuple, PixelTuple);
			const FValueRef Wrapped = Em.SideEffect(PerStage, Em.Extern<FTupleTestEffectExtern>({}));
			const FValueRef Outputs[] = { Em.Subscript(Wrapped, 0) };
			Em.SetCustomOutputs(TEXTVIEW("TupleStageSideEffect"), Outputs, MIR::EMaterialOutputFrequency::PerPixel);
		});

		if (bTranslated)
		{
			const FString Code = Translation.TranslateToHLSL();
			AddInfo(FString::Printf(TEXT("TupleStageSideEffect HLSL:\n%s"), *Code));
			TestTrue(TEXT("Read element through a stage switch is declared"), FindTupleElementLocal(Code, TEXT("float3"), 0) != INDEX_NONE);
			TestEqual(TEXT("Unread element through a stage switch is not declared"), FindTupleElementLocal(Code, TEXT("float2"), 1), (int32)INDEX_NONE);
		}
	}

	// Nested branches, a shared element, mixed scalar kinds, and a tuple used in the pixel and vertex stages.
	{
		FTupleTranslation Translation;
		const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [](FEmitter& Em)
		{
			const FDynamicValues Values{ Em };
			const FValueRef OuterCondition = Em.LessThan(Em.Subscript(Values.UV, 1), Em.ConstantFloat(0.25f));
			const FValueRef Index = Em.Cast(Em.Multiply(Em.Subscript(Values.UV, 0), Em.ConstantFloat(8.0f)), FType::MakeIntScalar());
			const FValueRef Inner = Em.Branch(Values.Condition, Em.Tuple(Values.B, Index, Values.A), Em.Tuple(Values.D, Em.ConstantInt(1), Values.A));
			const FValueRef Outer = Em.Branch(OuterCondition, Inner, Em.Tuple(Values.B, Em.ConstantInt(2), Values.C));
			const FValueRef PixelOutputs[] = { Em.Subscript(Outer, 0), Em.Cast(Em.Subscript(Outer, 1), FType::MakeFloatScalar()), Em.Subscript(Outer, 2) };
			Em.SetCustomOutputs(TEXTVIEW("TupleNested"), PixelOutputs, MIR::EMaterialOutputFrequency::PerPixel);
			const FValueRef VertexOutputs[] = { Em.Subscript(Outer, 2) };
			Em.SetCustomOutputs(TEXTVIEW("TupleNestedVertex"), VertexOutputs, MIR::EMaterialOutputFrequency::PerVertex);
		});

		if (bTranslated)
		{
			const FString Code = Translation.TranslateToHLSL();
			AddInfo(FString::Printf(TEXT("TupleNested HLSL:\n%s"), *Code));
			TestTrue(TEXT("Int element is declared"), FindTupleElementLocal(Code, TEXT("int"), 1) != INDEX_NONE);
			TestTrue(TEXT("Float3 element is declared"), FindTupleElementLocal(Code, TEXT("float3"), 0) != INDEX_NONE);
			TestFalse(TEXT("No tuple type is spelled"), Code.Contains(TEXT("tuple<"), ESearchCase::CaseSensitive));
		}
	}

	return true;
}

// A uniform tuple element read by a later entry point than the one first analyzing the tuple must reach the GPU with its value.
// Stages are analyzed in reverse execution order, so the element is dead in the pixel entry point, analyzed first, and live in the vertex one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTuplePreshaderTest, "System.Engine.Materials.MIR.Tuple.Preshader", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTuplePreshaderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	const float Defaults[] = { 1.0f, 2.0f, 3.0f, 5.0f, 7.0f, 11.0f };
	const MIR::FValue* UniformElement = nullptr;
	TArray<const MIR::FValue*> UniformParameters;

	FTupleTranslation Translation;
	const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [&](FEmitter& Em)
	{
		const FDynamicValues Values{ Em };
		FValueRef Scalars[6];
		for (int32 Index = 0; Index < 6; ++Index)
		{
			Scalars[Index] = Em.NamedPrimitiveUniform(FName(*FString::Printf(TEXT("TupleParameter%d"), Index)), Em.ConstantFloat(Defaults[Index]));
			UniformParameters.Add(Scalars[Index]);
		}
		const FValueRef TrueElement = Em.Vector3(Scalars[0], Scalars[1], Scalars[2]);
		const FValueRef FalseElement = Em.Vector3(Scalars[3], Scalars[4], Scalars[5]);
		UniformElement = TrueElement;

		const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(TrueElement, Values.A), Em.Tuple(FalseElement, Values.C));
		const FValueRef PixelOutputs[] = { Em.Subscript(Tuple, 1) };
		Em.SetCustomOutputs(TEXTVIEW("TuplePixel"), PixelOutputs, MIR::EMaterialOutputFrequency::PerPixel);
		const FValueRef VertexOutputs[] = { Em.Subscript(Tuple, 0) };
		Em.SetCustomOutputs(TEXTVIEW("TupleVertex"), VertexOutputs, MIR::EMaterialOutputFrequency::PerVertex);
	});

	if (!bTranslated)
	{
		return false;
	}

	if (!TestTrue(TEXT("Uniform element reaches the GPU"), UniformElement->HasFlags(MIR::EValueFlags::PreshaderOut) && UniformElement->Analysis_PreshaderOffset != 0))
	{
		return false;
	}

	// Evaluate the preshader with the parameter defaults and read back the element.
	const FUniformExpressionSet& UniformExpressionSet = Translation.Module.GetCompilationOutput().UniformExpressionSet;
	const UE::Shader::FPreshaderData& PreshaderData = UniformExpressionSet.GetPreshaderData();
	TArray<float> Buffer;
	Buffer.Init(-1.0f, (UniformExpressionSet.GetUniformBufferSize() + PreshaderData.Preshader2TemporarySize) * 4);
	for (int32 Index = 0; Index < UniformParameters.Num(); ++Index)
	{
		if (UniformParameters[Index]->Analysis_PreshaderOffset)
		{
			Buffer[UniformParameters[Index]->Analysis_PreshaderOffset - 1] = Defaults[Index];
		}
	}

	FMaterialRenderContext RenderContext(nullptr, Translation.Resource, false);
	UE::Shader::FPreshaderDataContext DataContext(PreshaderData, Buffer);
	UE::Preshader2::Evaluate(DataContext, &RenderContext);

	const int32 Offset = UniformElement->Analysis_PreshaderOffset - 1;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestEqual(FString::Printf(TEXT("Uniform element component %d"), Index), Buffer[Offset + Index], Defaults[Index]);
	}
	return true;
}

// Tuple elements are stored in full precision locals, so half demotion by their consumers must not reach reads out of them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTuplePrecisionTest, "System.Engine.Materials.MIR.Tuple.Precision", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTuplePrecisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRTupleTests;

	// Full promotion and half demotion.
	IConsoleVariable* BackwardProp = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Material.Translator.PrecisionBackwardProp"));
	if (!TestNotNull(TEXT("Backward precision propagation CVar"), BackwardProp))
	{
		return false;
	}
	// Override at console priority so a console setting doesn't win. Afterwards, restore a console setting, or drop the
	// override from the priority history otherwise.
	const int32 PreviousBackwardProp = BackwardProp->GetInt();
	const bool bWasSetByConsole = (BackwardProp->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	BackwardProp->Set(2, ECVF_SetByConsole);
	ON_SCOPE_EXIT
	{
		if (bWasSetByConsole)
		{
			BackwardProp->Set(PreviousBackwardProp, ECVF_SetByConsole);
		}
		else
		{
			BackwardProp->Unset(ECVF_SetByConsole);
		}
	};

	const MIR::FValue* ElementRead = nullptr;
	const MIR::FValue* HalfConsumer = nullptr;
	const MIR::FValue* ElementProducer = nullptr;
	const MIR::FValue* UnboundedRead = nullptr;
	const MIR::FValue* FullProducer = nullptr;
	const MIR::FValue* LaterUnboundedRead = nullptr;
	const MIR::FValue* SiblingProducer = nullptr;
	const MIR::FValue* BoundedArmProducer = nullptr;
	const MIR::FValue* MarkedRead = nullptr;
	const MIR::FValue* MarkedProducer = nullptr;
	FTupleTranslation Translation;
	const bool bTranslated = Translation.TranslateOrError(*this, NewTestMaterial(EMaterialTranslatorProfile::Strict), [&](FEmitter& Em)
	{
		const FDynamicValues Values{ Em };
		const FValueRef Producer = Em.Multiply(Values.B, Values.D);
		const FValueRef Tuple = Em.Branch(Values.Condition, Em.Tuple(Producer, Values.A), Em.Tuple(Em.Add(Values.B, Values.D), Values.C));
		const FValueRef Read = Em.Subscript(Tuple, 0);
		const FValueRef Sum = Em.Add(Read, Values.B);
		ElementRead = Read;
		HalfConsumer = Sum;
		ElementProducer = Producer;

		// An unbounded element (e.g. derived from time) stays unbounded when read out, so it is never narrowed.
		const FValueRef Unbounded = Em.Multiply(Values.C, Em.ConstantFloat(1000.0f));
		Unbounded->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef UnboundedTuple = Em.Branch(Values.Condition, Em.Tuple(Unbounded, Values.B), Em.Tuple(Values.A, Values.D));
		UnboundedRead = Em.Subscript(UnboundedTuple, 0);
		const FValueRef UnboundedOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(UnboundedTuple, 0), Values.C), MIR::EPrecisionFlags::HalfRequested) };
		Em.SetCustomOutputs(TEXTVIEW("TupleUnbounded"), UnboundedOutputs, MIR::EMaterialOutputFrequency::PerPixel);

		// A read output as is votes Full, which its tuple relays to the values the element comes from.
		const FValueRef Full = Em.Subtract(Values.B, Values.D);
		const FValueRef FullTuple = Em.Branch(Values.Condition, Em.Tuple(Full, Values.C), Em.Tuple(Em.Cos(Values.B), Values.A));
		FullProducer = Full;
		const FValueRef FullOutputs[] = { Em.Subscript(FullTuple, 0) };
		Em.SetCustomOutputs(TEXTVIEW("TupleFullOutput"), FullOutputs, MIR::EMaterialOutputFrequency::PerPixel);

		// An element becoming live after the tuple was first analyzed, whose unboundedness is only known once analyzed.
		const FValueRef UnboundedLeaf = Em.Multiply(Values.A, Em.ConstantFloat(2000.0f));
		UnboundedLeaf->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef LaterTuple = Em.Branch(Values.Condition, Em.Tuple(Values.D, Em.Multiply(UnboundedLeaf, Values.C)), Em.Tuple(Values.B, Values.A));
		LaterUnboundedRead = Em.Subscript(LaterTuple, 1);
		const FValueRef FirstOutputs[] = { Em.Subscript(LaterTuple, 0) };
		Em.SetCustomOutputs(TEXTVIEW("TupleLaterA"), FirstOutputs, MIR::EMaterialOutputFrequency::PerPixel);
		const FValueRef LaterOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(LaterTuple, 1), Values.C), MIR::EPrecisionFlags::HalfRequested) };
		Em.SetCustomOutputs(TEXTVIEW("TupleLaterB"), LaterOutputs, MIR::EMaterialOutputFrequency::PerPixel);

		// A vote only reaches the values the read element comes from, not its siblings (here read by a call, which doesn't vote).
		const FValueRef Sibling = Em.Multiply(Values.D, Values.B);
		const FValueRef SiblingTuple = Em.Branch(Values.Condition, Em.Tuple(Em.Subtract(Values.A, Values.C), Sibling), Em.Tuple(Em.Cos(Values.A), Em.Sin(Values.D)));
		SiblingProducer = Sibling;
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = TEXTVIEW("TupleSiblingFunction");
		Desc.ReturnType = Float(3);
		Desc.PushInputOnlyParameter(FName("X"), Float(3));
		Desc.Code = TEXTVIEW("return X;");
		const FValueRef CallArguments[] = { Em.Subscript(SiblingTuple, 1) };
		const FValueRef SiblingOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(SiblingTuple, 0), Values.C), MIR::EPrecisionFlags::HalfRequested), Em.Call(Em.FunctionHLSL(Desc), CallArguments) };
		Em.SetCustomOutputs(TEXTVIEW("TupleSibling"), SiblingOutputs, MIR::EMaterialOutputFrequency::PerPixel);

		// An unbounded read relays Full, also to its bounded arm.
		const FValueRef UnboundedArm = Em.Multiply(Values.C, Em.ConstantFloat(3000.0f));
		UnboundedArm->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
		const FValueRef BoundedArm = Em.Add(Values.A, Values.C);
		BoundedArmProducer = BoundedArm;
		const FValueRef MixedTuple = Em.Branch(Values.Condition, Em.Tuple(UnboundedArm, Values.B), Em.Tuple(BoundedArm, Values.D));
		const FValueRef MixedOutputs[] = { Em.PrecisionCast(Em.Add(Em.Subscript(MixedTuple, 0), Values.A), MIR::EPrecisionFlags::HalfRequested) };
		Em.SetCustomOutputs(TEXTVIEW("TupleMixedUnbounded"), MixedOutputs, MIR::EMaterialOutputFrequency::PerPixel);
		const FValueRef Outputs[] = { Em.PrecisionCast(Sum, MIR::EPrecisionFlags::HalfRequested) };
		Em.SetCustomOutputs(TEXTVIEW("TuplePrecision"), Outputs, MIR::EMaterialOutputFrequency::PerPixel);

		// A precision cast tuple with a uniform element, used in dynamic arithmetic, still translates.
		const FValueRef Uniform = Em.NamedPrimitiveUniform(FName("TuplePrecisionUniform"), Em.ConstantFloat(3.0f));
		const FValueRef Marked = Em.PrecisionCast(Em.Tuple(Uniform, Values.A), MIR::EPrecisionFlags::HalfRequested);
		const FValueRef UniformOutputs[] = { Em.Add(Em.Subscript(Marked, 0), Em.Subscript(Values.UV, 0)), Em.Subscript(Marked, 1) };
		Em.SetCustomOutputs(TEXTVIEW("TuplePrecisionUniform"), UniformOutputs, MIR::EMaterialOutputFrequency::PerPixel);

		// A read marked Half directly, as a half material output does, stays full and relays the markup instead.
		const FValueRef MarkedElement = Em.Multiply(Values.A, Values.D);
		const FValueRef MarkedTuple = Em.Branch(Values.Condition, Em.Tuple(MarkedElement, Values.B), Em.Tuple(Em.Sin(Values.C), Values.D));
		const FValueRef MarkedElementRead = Em.Subscript(MarkedTuple, 0);
		MarkedElementRead->PrecisionFlags |= MIR::EPrecisionFlags::HalfRequested;
		MarkedRead = MarkedElementRead;
		MarkedProducer = MarkedElement;
		const FValueRef MarkedOutputs[] = { MarkedElementRead };
		Em.SetCustomOutputs(TEXTVIEW("TupleMarkedRead"), MarkedOutputs, MIR::EMaterialOutputFrequency::PerPixel);
	});

	if (!bTranslated)
	{
		return false;
	}

	TestTrue(TEXT("The consumer is demoted to half"), HalfConsumer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("The tuple element read stays full"), ElementRead->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("The consumer's vote reaches the value the element comes from"), ElementProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("An unbounded element stays unbounded when read out"), EnumHasAnyFlags(UnboundedRead->PrecisionFlags, MIR::EPrecisionFlags::Unbounded));
	TestFalse(TEXT("A full read keeps the value its element comes from full"), FullProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("An element live after the tuple's first analysis stays unbounded when read out"), EnumHasAnyFlags(LaterUnboundedRead->PrecisionFlags, MIR::EPrecisionFlags::Unbounded));
	TestFalse(TEXT("A vote doesn't reach the siblings of the read element"), SiblingProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("An unbounded read keeps its bounded arm full"), BoundedArmProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestFalse(TEXT("A read marked Half stays full"), MarkedRead->HasFlags(MIR::EValueFlags::Analysis_Half));
	TestTrue(TEXT("A read marked Half relays the markup to the value its element comes from"), MarkedProducer->HasFlags(MIR::EValueFlags::Analysis_Half));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

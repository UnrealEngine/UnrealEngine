// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The checks the legacy translator makes when Substrate expressions register and look up their operators. A correct graph
// never trips most of them, so the tests call the translator data directly.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/EngineTypes.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "Materials/LegacySubstrateTranslatorData.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/SubstrateMaterialInfo.h"
#include "MaterialShared.h"
#include "StaticParameterSet.h"
#include "SubstrateDefinitions.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace LegacySubstrateOperatorRegistrationTests
{
	// The Substrate data of a legacy translation that has registered nothing yet. Errors go to the material resource.
	struct FRegistration
	{
		TStrongObjectPtr<UMaterial> Material;
		// Stands for the expression an operator or its parent comes from.
		UMaterialExpression* Expression = nullptr;
		FMaterialResource Resource;
		FStaticParameterSet StaticParameters;
		FMaterialCompilationOutput CompilationOutput;
		TUniquePtr<FHLSLMaterialTranslator> Compiler;
		Substrate::FLegacySubstrateTranslatorData Data;

		FRegistration()
			: Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient))
		{
			Expression = NewObject<UMaterialExpressionConstant>(Material.Get());
			Expression->MaterialExpressionGuid = FGuid(1, 2, 3, 4);
			Resource.SetMaterial(Material.Get(), nullptr, GMaxRHIShaderPlatform, EMaterialQualityLevel::High);
			const EShaderPlatform ShaderPlatform = Resource.GetShaderPlatform();
			Compiler = MakeUnique<FHLSLMaterialTranslator>(&Resource, CompilationOutput, StaticParameters, ShaderPlatform, Resource.GetQualityLevel(), GetMaxSupportedFeatureLevel(ShaderPlatform));
			Data.Initialize(Material.Get(), CompilationOutput, *Compiler);
		}

		FSubstrateOperator& Register(const FGuid& PathGuid, UMaterialExpression* Parent = nullptr, const FGuid& ParentPathGuid = FGuid())
		{
			return Data.SubstrateCompilationRegisterOperator(SUBSTRATE_OPERATOR_BSDF, PathGuid, FGuid(), Parent, ParentPathGuid);
		}

		int32 NumErrors() const
		{
			return Resource.GetCompileErrors().Num();
		}

		bool LastErrorContains(const TCHAR* Text) const
		{
			return NumErrors() > 0 && Resource.GetCompileErrors().Last().Contains(Text, ESearchCase::CaseSensitive);
		}
	};

	static FGuid PathGuid(uint32 Index)
	{
		return FGuid(0xABC, 0, 0, Index + 1);
	}
}

// Catches: two nodes on the same path of the graph sharing one operator, which breaks the generated Substrate tree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateDuplicateOperatorTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateOperatorDuplicatePath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateDuplicateOperatorTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	UTEST_EQUAL(TEXT("The first operator gets index 0"), Registration.Register(PathGuid(0)).Index, 0);
	UTEST_EQUAL(TEXT("Registering it reports nothing"), Registration.NumErrors(), 0);

	UTEST_EQUAL(TEXT("A second operator on the same path gets no index"), Registration.Register(PathGuid(0)).Index, int32(INDEX_NONE));
	UTEST_EQUAL(TEXT("It is one error"), Registration.NumErrors(), 1);
	UTEST_TRUE(TEXT("The error is about the repeated path"), Registration.LastErrorContains(TEXT("multiple times within a Substrate material topology with the same graph path GUID")));
	UTEST_EQUAL(TEXT("The next operator takes the next index"), Registration.Register(PathGuid(1)).Index, 1);
	return true;
}

// Catches: registering past the reserved size, which would reallocate the operators while callers hold references to them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateTooManyOperatorsTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateOperatorLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateTooManyOperatorsTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	for (int32 Index = 0; Index < SUBSTRATE_MAX_COMPILER_REGISTERED_OPERATOR_COUNT; ++Index)
	{
		UTEST_EQUAL(TEXT("An operator within the limit gets its index"), Registration.Register(PathGuid(Index)).Index, Index);
	}
	UTEST_EQUAL(TEXT("The limit itself is allowed"), Registration.NumErrors(), 0);

	UTEST_EQUAL(TEXT("One operator more gets no index"), Registration.Register(PathGuid(SUBSTRATE_MAX_COMPILER_REGISTERED_OPERATOR_COUNT)).Index, int32(INDEX_NONE));
	UTEST_EQUAL(TEXT("It is one error"), Registration.NumErrors(), 1);
	UTEST_TRUE(TEXT("The error is about the number of operators"), Registration.LastErrorContains(TEXT("have too many Substrate Operators")));
	return true;
}

// Catches: an operator added as a second root when its parent is not registered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateUnknownParentTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateOperatorUnknownParent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateUnknownParentTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	UTEST_EQUAL(TEXT("An operator with an unknown parent gets no index"), Registration.Register(PathGuid(1), Registration.Expression, PathGuid(0)).Index, int32(INDEX_NONE));
	UTEST_EQUAL(TEXT("It is one error"), Registration.NumErrors(), 1);
	UTEST_TRUE(TEXT("The error is about the parent"), Registration.LastErrorContains(TEXT("tries to register unknown operator parents")));

	// The root has no parent expression, so its unknown parent path is no error.
	UTEST_EQUAL(TEXT("The root registers"), Registration.Register(PathGuid(0)).Index, 0);
	const FSubstrateOperator& Child = Registration.Register(PathGuid(1), Registration.Expression, PathGuid(0));
	UTEST_EQUAL(TEXT("The child registers once its parent is known"), Child.Index, 1);
	UTEST_EQUAL(TEXT("The child points to its parent"), Child.ParentIndex, 0);
	UTEST_EQUAL(TEXT("Neither reports an error"), Registration.NumErrors(), 1);
	return true;
}

// Catches: a failed lookup that returns a registered operator, or an operator still holding what an earlier caller wrote to
// the one returned for errors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateOperatorLookupTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateOperatorLookup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateOperatorLookupTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	FSubstrateOperator& Registered = Registration.Register(PathGuid(0));
	UTEST_TRUE(TEXT("The registered operator is found by path"), &Registration.Data.SubstrateCompilationGetOperator(PathGuid(0)) == &Registered);
	UTEST_TRUE(TEXT("The registered operator is found by index"), Registration.Data.SubstrateCompilationGetOperatorFromIndex(0) == &Registered);

	FSubstrateOperator& Missing = Registration.Data.SubstrateCompilationGetOperator(PathGuid(1));
	UTEST_TRUE(TEXT("An unknown path gives another operator"), &Missing != &Registered);
	Missing.Index = 7;
	Missing.BSDFType = SUBSTRATE_BSDF_TYPE_HAIR;
	const FSubstrateOperator& MissingAgain = Registration.Data.SubstrateCompilationGetOperator(PathGuid(2));
	UTEST_EQUAL(TEXT("The next unknown path gives an operator without index"), MissingAgain.Index, int32(INDEX_NONE));
	UTEST_EQUAL(TEXT("The next unknown path gives an operator without BSDF type"), MissingAgain.BSDFType, 0);
	UTEST_EQUAL(TEXT("A lookup by path reports nothing"), Registration.NumErrors(), 0);

	UTEST_NULL(TEXT("The index after the last has no operator"), Registration.Data.SubstrateCompilationGetOperatorFromIndex(1));
	UTEST_EQUAL(TEXT("The index after the last is an error"), Registration.NumErrors(), 1);
	UTEST_TRUE(TEXT("The error is about the index"), Registration.LastErrorContains(TEXT("OperatorIndex out of range")));
	UTEST_NULL(TEXT("INDEX_NONE has no operator"), Registration.Data.SubstrateCompilationGetOperatorFromIndex(INDEX_NONE));
	UTEST_EQUAL(TEXT("INDEX_NONE is an error"), Registration.NumErrors(), 2);
	return true;
}

// Catches: a thickness index that was never pushed reading outside the array of thickness inputs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateThicknessLookupTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateThicknessLookup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateThicknessLookupTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	FExpressionInput Thickness;
	const int32 Index = Registration.Data.SubstrateThicknessStackPush(nullptr, &Thickness);
	const auto* Found = Registration.Data.SubstrateThicknessStackGetExpression(Index);
	UTEST_NOT_NULL(TEXT("The pushed thickness is found"), Found);
	UTEST_TRUE(TEXT("It is the pushed input"), Found->ExpressionInput == &Thickness);
	UTEST_EQUAL(TEXT("Finding it reports nothing"), Registration.NumErrors(), 0);

	UTEST_NULL(TEXT("The index after the last has no thickness"), Registration.Data.SubstrateThicknessStackGetExpression(Index + 1));
	UTEST_EQUAL(TEXT("The index after the last is an error"), Registration.NumErrors(), 1);
	UTEST_TRUE(TEXT("The error is about the thickness"), Registration.LastErrorContains(TEXT("could not be found")));
	UTEST_NULL(TEXT("INDEX_NONE has no thickness"), Registration.Data.SubstrateThicknessStackGetExpression(INDEX_NONE));
	UTEST_EQUAL(TEXT("INDEX_NONE is an error"), Registration.NumErrors(), 2);
	Registration.Data.SubstrateThicknessStackPop();
	return true;
}

// Catches: the depth limit moving, or being forgotten when the crawl leaves the deep branch. A cyclic graph is found by it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateTreeDepthTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateTreeStackDepth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateTreeDepthTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	// The stack starts with the root.
	for (int32 Depth = 1; Depth < SUBSTRATE_TREE_MAX_DEPTH; ++Depth)
	{
		Registration.Data.SubstrateTreeStackPush(Registration.Expression, 0);
	}
	UTEST_FALSE(TEXT("The deepest allowed tree is accepted"), Registration.Data.GetSubstrateTreeOutOfStackDepthOccurred());
	Registration.Data.SubstrateTreeStackPush(Registration.Expression, 0);
	UTEST_TRUE(TEXT("One level more is too deep"), Registration.Data.GetSubstrateTreeOutOfStackDepthOccurred());
	Registration.Data.SubstrateTreeStackPop();
	Registration.Data.SubstrateTreeStackPop();
	// The crawl goes on with the next branch, which is not too deep itself.
	Registration.Data.SubstrateTreeStackPush(Registration.Expression, 1);
	UTEST_TRUE(TEXT("It stays too deep in the next branch"), Registration.Data.GetSubstrateTreeOutOfStackDepthOccurred());
	return true;
}

// Catches: a path id that leaves out the input, the node or the parent. One slab wired to both inputs of an operator would then
// register twice on one path, which fails a valid material. An id that does not repeat loses the operator when the expressions are compiled.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateTreePathTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateTreePathIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateTreePathTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	Substrate::FLegacySubstrateTranslatorData& Data = Registration.Data;
	UMaterialExpression* const Node = Registration.Expression;
	UMaterialExpression* const OtherNode = NewObject<UMaterialExpressionConstant>(Registration.Material.Get());
	OtherNode->MaterialExpressionGuid = FGuid(1, 2, 3, 5);

	const FGuid Root = Data.SubstrateTreeStackGetPathUniqueId();
	UTEST_FALSE(TEXT("The root has no parent path"), Data.SubstrateTreeStackGetParentPathUniqueId().IsValid());

	const FGuid Input0 = Data.SubstrateTreeStackPush(Node, 0);
	UTEST_EQUAL(TEXT("The pushed path is the current one"), Data.SubstrateTreeStackGetPathUniqueId(), Input0);
	UTEST_EQUAL(TEXT("Its parent is the root"), Data.SubstrateTreeStackGetParentPathUniqueId(), Root);
	const FGuid Nested = Data.SubstrateTreeStackPush(Node, 0);
	UTEST_EQUAL(TEXT("The parent of a nested path is the path above it"), Data.SubstrateTreeStackGetParentPathUniqueId(), Input0);
	Data.SubstrateTreeStackPop();
	Data.SubstrateTreeStackPop();
	UTEST_EQUAL(TEXT("Leaving both levels gives the root again"), Data.SubstrateTreeStackGetPathUniqueId(), Root);

	const FGuid Input1 = Data.SubstrateTreeStackPush(Node, 1);
	Data.SubstrateTreeStackPop();
	const FGuid OtherInput0 = Data.SubstrateTreeStackPush(OtherNode, 0);
	Data.SubstrateTreeStackPop();
	const FGuid Input0Again = Data.SubstrateTreeStackPush(Node, 0);
	Data.SubstrateTreeStackPop();

	UTEST_NOT_EQUAL(TEXT("Another input is another path"), Input1, Input0);
	UTEST_NOT_EQUAL(TEXT("Another node is another path"), OtherInput0, Input0);
	UTEST_NOT_EQUAL(TEXT("The same node and input below another parent is another path"), Nested, Input0);
	UTEST_EQUAL(TEXT("The same path has the same id again"), Input0Again, Input0);
	return true;
}

// Catches: a converted legacy material not being marked as one, or its operator keeping a type that the tree processing does not know.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateConversionOperatorTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateOperatorFromLegacyConversion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateConversionOperatorTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	Registration.Register(PathGuid(0));
	UTEST_FALSE(TEXT("A Substrate BSDF is no conversion"), Registration.Data.bSubstrateUsesConversionFromLegacy);

	const FSubstrateOperator& Converted = Registration.Data.SubstrateCompilationRegisterOperator(SUBSTRATE_OPERATOR_BSDF_LEGACY, PathGuid(1), FGuid(), nullptr, FGuid());
	UTEST_TRUE(TEXT("The material is marked as converted"), Registration.Data.bSubstrateUsesConversionFromLegacy);
	UTEST_EQUAL(TEXT("The operator is a plain BSDF"), Converted.OperatorType, SUBSTRATE_OPERATOR_BSDF);
	UTEST_EQUAL(TEXT("It gets the next index"), Converted.Index, 1);
	UTEST_EQUAL(TEXT("It reports nothing"), Registration.NumErrors(), 0);
	return true;
}

// Catches: the fully simplified material being assigned outside its #if, where the code it refers to is compiled out, or never.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLegacySubstrateFullySimplifiedInputTest,
	"System.Engine.Materials.Translation.Legacy.SubstrateFullySimplifiedInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLegacySubstrateFullySimplifiedInputTest::RunTest(const FString& Parameters)
{
	using namespace LegacySubstrateOperatorRegistrationTests;

	FRegistration Registration;
	FString Code = TEXT("Before;\n");
	Registration.Data.GeneratePixelInputInitializerHLSLCode(Code);
	UTEST_EQUAL(TEXT("Without a fully simplified material nothing is added"), Code, TEXT("Before;\n"));

	Registration.Data.FullySimplifiedSubstrateFrontMaterialTranslatedCodeChunks = TEXT("Local7");
	Registration.Data.GeneratePixelInputInitializerHLSLCode(Code);
	const int32 If = Code.Find(TEXT("#if SUBSTRATE_USE_FULLYSIMPLIFIED_MATERIAL == 1"));
	const int32 Assignment = Code.Find(TEXT("PixelMaterialInputs.FullySimplifiedFrontMaterial = Local7;"));
	const int32 EndIf = Code.Find(TEXT("#endif"));
	UTEST_TRUE(TEXT("The code before it is kept"), Code.StartsWith(TEXT("Before;\n")));
	UTEST_TRUE(TEXT("It is assigned inside its #if"), If != INDEX_NONE && If < Assignment && Assignment < EndIf);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

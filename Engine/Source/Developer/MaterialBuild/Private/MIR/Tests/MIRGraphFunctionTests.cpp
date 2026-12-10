// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MIR/MIREmitter.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "MIR/Tests/MIRTestUtils.h"

// Graph functions: user functions whose body is a graph of MIR instructions in their own entry point, ending in a
// return. Emitting, calling, liveness across the call, unique ids and the errors of misuse.
namespace UE::MIRGraphFunctionTests
{
	using namespace UE::MIRTests;
	using MIR::FValueRef;

	// Declares "float3 TestTwice(float3 A) { return A * 2; }".
	static MIR::FFunctionGraph* DeclareTestTwice(FTestEmitter& InOutEm, const MIR::EStage InBodyStage = MIR::Stage_Pixel)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = TEXTVIEW("TestTwice");
		Desc.ReturnType = Float(3);
		Desc.BodyStage = InBodyStage;
		Desc.PushInputOnlyParameter(FName("A"), Float(3));

		MIR::FFunction* Function = InOutEm.BeginFunctionGraph(Desc);
		if (!Function)
		{
			return nullptr;
		}
		(void)InOutEm.EndFunctionGraph(Function, InOutEm.Multiply(InOutEm.FunctionParameter(Function, 0), InOutEm.ConstantFloat(2.0f)));
		return static_cast<MIR::FFunctionGraph*>(Function);
	}

	// Declares "float <Name>() { return <Value>; }" as a graph function.
	static MIR::FFunctionGraph* DeclareConstantFunction(FTestEmitter& InOutEm, const FStringView InName, const float InValue)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = InName;
		Desc.ReturnType = MIR::FType::MakeFloatScalar();

		MIR::FFunction* Function = InOutEm.BeginFunctionGraph(Desc);
		if (!Function)
		{
			return nullptr;
		}
		(void)InOutEm.EndFunctionGraph(Function, InOutEm.ConstantFloat(InValue));
		return static_cast<MIR::FFunctionGraph*>(Function);
	}

	// Declares "float <Name>() { return <Value>; }" as an HLSL function.
	static MIR::FFunction* DeclareConstantFunctionHLSL(FTestEmitter& InOutEm, const FStringView InName, const FStringView InCode)
	{
		MIR::FFunctionHLSLDesc Desc;
		Desc.Name = InName;
		Desc.ReturnType = MIR::FType::MakeFloatScalar();
		Desc.Code = InCode;
		return InOutEm.FunctionHLSL(Desc);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionEmitAndCallTest, "System.Engine.MIR.GraphFunctions.EmitAndCall", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionEmitAndCallTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	{
		FTestModule Test;
		MIR::FModule& Module = Test.Module;
		MIR::FFunctionGraph* F = nullptr;
		const auto Build = [&F](FTestEmitter& Em)
		{
			F = DeclareTestTwice(Em);
			const FValueRef UV = Em.TestInput();
			const FValueRef Argument = Em.Vector3(Em.Subscript(UV, 0), Em.Subscript(UV, 1), Em.Subscript(UV, 0));
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(F, { Argument }) });
		};

		UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
		UTEST_NOT_NULL("declared", F);
		const FString Dump = Test.Dump();

		UTEST_EQUAL("one graph function", Module.GetFunctionGraphs().Num(), 1);
		UTEST_EQUAL("kind", (int32)F->Kind, (int32)MIR::FFunctionKind::Graph);
		UTEST_EQUAL("body entry point stage", (int32)Module.GetEntryPoint(F->EntryPointIndex).Stage, (int32)MIR::Stage_Pixel);
		UTEST_EQUAL("single output", Module.GetEntryPoint(F->EntryPointIndex).Outputs.Num(), 1);
		UTEST_EQUAL("output is a return", (int32)Module.GetEntryPoint(F->EntryPointIndex).Outputs[0]->Kind, (int32)MIR::VK_Return);
		UTEST_TRUE("called", F->Analysis_bCalled);
		UTEST_TRUE("called from pixel", MIR::IsStageInMask(MIR::Stage_Pixel, F->Analysis_CallStageMask));
		UTEST_TRUE("dump shows the parameter and the return", Dump.Contains(TEXT("FunctionParameter")) && Dump.Contains(TEXT("Return")));
		UTEST_TRUE("dump shows the call", Dump.Contains(TEXT("FunctionGraph=\"TestTwice\"")));
	}

	// An HLSL function call takes an aggregate argument. The components already have their attribute types, so this does
	// not tell whether a cast would be applied, only that the call refers to the emitted aggregate.
	{
		FTestModule Test;
		FValueRef Arg;
		MIR::FCall const* CallInstr = nullptr;
		const auto Build = [&Arg, &CallInstr](FTestEmitter& Em)
		{
			MIR::FFunctionHLSLDesc Desc;
			Desc.Name = TEXTVIEW("FunctionHLSL");
			Desc.ReturnType = MIR::FType::MakeFloatScalar();
			Desc.Code = TEXTVIEW("return 1.0f;");
			Desc.PushInputOnlyParameter(FName("Arg"), MIR::FType::MakeAggregate(GetTestAggregate()));
			MIR::FFunction* Function = Em.FunctionHLSL(Desc);

			Arg = Em.Aggregate(GetTestAggregate(), {}, TConstArrayView<FValueRef>{ Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)), Em.ConstantFloat(4.0f) });
			const FValueRef Call = Em.Call(Function, { Arg });
			CallInstr = Call.IsNullOrPoison() ? nullptr : Call->As<MIR::FCall>();
			Em.Outputs(TEXTVIEW("Out"), { Call });
		};

		UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
		UTEST_NOT_NULL("call emitted", CallInstr);
		UTEST_TRUE("the call argument is the emitted aggregate", CallInstr->Arguments[0] == Arg.Value);
	}

	return true;
}

// A value that does not reach the return is dead, the return value keeps all its components live, and the body of a
// function nothing calls is not analyzed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionLivenessTest, "System.Engine.MIR.GraphFunctions.Liveness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionLivenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	FTestModule Test;
	MIR::FFunctionGraph* Uncalled = nullptr;
	MIR::FPrimitiveUniformRef* U = nullptr;
	MIR::FPrimitiveUniformRef* Dead = nullptr;
	MIR::FPrimitiveUniformRef* V = nullptr;
	const auto Build = [&](FTestEmitter& Em)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = TEXTVIEW("F");
		Desc.ReturnType = Float(3);
		MIR::FFunction* Called = Em.BeginFunctionGraph(Desc);
		if (!Called)
		{
			return;
		}
		const FValueRef UValue = Em.NamedPrimitiveUniform(FName("U"), Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)));
		const FValueRef DeadValue = Em.NamedPrimitiveUniform(FName("Dead"), Em.ConstantFloat3(FVector3f(4.0f, 5.0f, 6.0f)));
		U = UValue->As<MIR::FPrimitiveUniformRef>();
		Dead = DeadValue->As<MIR::FPrimitiveUniformRef>();
		(void)Em.EndFunctionGraph(Called, UValue);

		Desc.Name = TEXTVIEW("Uncalled");
		MIR::FFunction* UncalledFunction = Em.BeginFunctionGraph(Desc);
		if (!UncalledFunction)
		{
			return;
		}
		const FValueRef VValue = Em.NamedPrimitiveUniform(FName("V"), Em.ConstantFloat3(FVector3f(7.0f, 8.0f, 9.0f)));
		V = VValue->As<MIR::FPrimitiveUniformRef>();
		(void)Em.EndFunctionGraph(UncalledFunction, VValue);
		Uncalled = static_cast<MIR::FFunctionGraph*>(UncalledFunction);

		Em.Outputs(TEXTVIEW("Out"), { Em.Subscript(Em.Call(Called, {}), 0) });
	};

	UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
	UTEST_NOT_NULL("uniform U", U);
	UTEST_NOT_NULL("uniform Dead", Dead);
	UTEST_NOT_NULL("uniform V", V);
	UTEST_NOT_NULL("uncalled", Uncalled);

	UTEST_EQUAL("function outputs stay fully live", U->Analysis_NumAllocatedComponents(), 3);
	UTEST_FALSE("a value that does not reach the return is dead", Dead->IsAnalyzed(MIR::Stage_Pixel));
	UTEST_FALSE("uncalled", Uncalled->Analysis_bCalled);
	UTEST_FALSE("an uncalled body is not analyzed", V->IsAnalyzedInAnyStage());
	UTEST_FALSE("the entry point of an uncalled body is not analyzed", Test.Module.IsEntryPointAnalyzed(Uncalled->EntryPointIndex));

	const FString Dump = Test.Dump();
	UTEST_TRUE("the dump shows the called body", TestDump(*this, TEXT("F body"), Dump.Contains(TEXT("\"F\"")), Dump));
	UTEST_TRUE("the dump skips the uncalled body", TestDump(*this, TEXT("no Uncalled body"), !Dump.Contains(TEXT("\"Uncalled\"")), Dump));
	return true;
}

// Graph and HLSL functions share one numbering, graph functions take their id when declared and HLSL functions when
// first called.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionUniqueIdsTest, "System.Engine.MIR.GraphFunctions.UniqueIds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionUniqueIdsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	{
		FTestModule Test;
		MIR::FFunctionGraph* A = nullptr;
		MIR::FFunctionGraph* B = nullptr;
		MIR::FFunction* HLSL = nullptr;
		const auto Build = [&](FTestEmitter& Em)
		{
			A = DeclareConstantFunction(Em, TEXTVIEW("Same"), 1.0f);
			B = DeclareConstantFunction(Em, TEXTVIEW("Same"), 2.0f);
			HLSL = DeclareConstantFunctionHLSL(Em, TEXTVIEW("FunctionHLSL"), TEXTVIEW("return 3.0f;"));
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(A, {}), Em.Call(B, {}), Em.Call(HLSL, {}) });
		};

		UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
		UTEST_NOT_NULL("first declared", A);
		UTEST_NOT_NULL("second declared", B);
		UTEST_NOT_NULL("HLSL declared", HLSL);
		UTEST_EQUAL("first graph function id", (int32)A->UniqueId, 1);
		UTEST_EQUAL("second graph function id", (int32)B->UniqueId, 2);
		UTEST_EQUAL("HLSL function id", (int32)HLSL->UniqueId, 3);
	}

	// Without graph functions the HLSL functions keep their numbering.
	{
		FTestModule Test;
		MIR::FFunction* A = nullptr;
		MIR::FFunction* B = nullptr;
		const auto Build = [&](FTestEmitter& Em)
		{
			A = DeclareConstantFunctionHLSL(Em, TEXTVIEW("FirstHLSL"), TEXTVIEW("return 1.0f;"));
			B = DeclareConstantFunctionHLSL(Em, TEXTVIEW("SecondHLSL"), TEXTVIEW("return 2.0f;"));
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(A, {}), Em.Call(B, {}) });
		};

		UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
		// HLSL functions are numbered in the order analysis reaches their calls, which is not the order they are emitted in.
		UTEST_TRUE("the ids are 1 and 2", (A->UniqueId == 1 && B->UniqueId == 2) || (A->UniqueId == 2 && B->UniqueId == 1));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionErrorsTest, "System.Engine.MIR.GraphFunctions.Errors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	// An input-output parameter.
	{
		FTestModule Test;
		MIR::FFunction* Function = nullptr;
		bool bReturned = false;
		UTEST_FALSE("fails", Test.Build(false, [&Function, &bReturned](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("InOut");
			Desc.ReturnType = Float(3);
			Desc.PushInputOutputParameter(FName("A"), Float(3));
			Function = Em.BeginFunctionGraph(Desc);
			bReturned = true;
		}));
		UTEST_TRUE("declaration returned", bReturned);
		UTEST_NULL("not declared", Function);
		UTEST_TRUE("error", Test.HasError(TEXT("only input-only parameters are supported")));
	}

	// An output-only parameter.
	{
		FTestModule Test;
		MIR::FFunction* Function = nullptr;
		bool bReturned = false;
		UTEST_FALSE("fails", Test.Build(false, [&Function, &bReturned](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("OutOnly");
			Desc.ReturnType = Float(3);
			Desc.PushOutputOnlyParameter(FName("A"), Float(3));
			Function = Em.BeginFunctionGraph(Desc);
			bReturned = true;
		}));
		UTEST_TRUE("declaration returned", bReturned);
		UTEST_NULL("not declared", Function);
		UTEST_TRUE("error", Test.HasError(TEXT("only input-only parameters are supported")));
	}

	// A texture parameter.
	{
		FTestModule Test;
		MIR::FFunction* Function = nullptr;
		bool bReturned = false;
		UTEST_FALSE("fails", Test.Build(false, [&Function, &bReturned](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("Texture");
			Desc.ReturnType = Float(3);
			Desc.PushInputOnlyParameter(FName("T"), MIR::FType::MakeTexture2D());
			Function = Em.BeginFunctionGraph(Desc);
			bReturned = true;
		}));
		UTEST_TRUE("declaration returned", bReturned);
		UTEST_NULL("not declared", Function);
		UTEST_TRUE("error", Test.HasError(TEXT("is not supported")));
	}

	// A body for a stage that is neither pixel nor compute.
	{
		FTestModule Test;
		MIR::FFunction* Function = nullptr;
		bool bReturned = false;
		UTEST_FALSE("fails", Test.Build(false, [&Function, &bReturned](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("Vertex");
			Desc.ReturnType = Float(3);
			Desc.BodyStage = MIR::Stage_Vertex;
			Function = Em.BeginFunctionGraph(Desc);
			bReturned = true;
		}));
		UTEST_TRUE("declaration returned", bReturned);
		UTEST_NULL("not declared", Function);
		UTEST_TRUE("error", Test.HasError(TEXT("must be built for the pixel or compute stage")));
	}

	// A parameter the function does not have.
	{
		FTestModule Test;
		bool bPoison = false;
		UTEST_FALSE("fails", Test.Build(false, [&bPoison](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em);
			bPoison = Em.FunctionParameter(Function, 5).IsPoison();
		}));
		UTEST_TRUE("poison", bPoison);
		UTEST_TRUE("error", Test.HasError(TEXT("has no input parameter 5")));
	}

	// A parameter of an HLSL function.
	{
		FTestModule Test;
		bool bPoison = false;
		UTEST_FALSE("fails", Test.Build(false, [&bPoison](FTestEmitter& Em)
		{
			MIR::FFunction* Function = DeclareConstantFunctionHLSL(Em, TEXTVIEW("FunctionHLSL"), TEXTVIEW("return 1.0f;"));
			bPoison = Em.FunctionParameter(Function, 0).IsPoison();
		}));
		UTEST_TRUE("poison", bPoison);
		UTEST_TRUE("error", Test.HasError(TEXT("is not a graph function")));
	}

	// A body with no return value.
	{
		FTestModule Test;
		bool bEnded = true;
		UTEST_FALSE("fails", Test.Build(false, [&bEnded](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("NoReturn");
			Desc.ReturnType = Float(3);
			MIR::FFunction* Function = Em.BeginFunctionGraph(Desc);
			bEnded = Em.EndFunctionGraph(Function, {});
		}));
		UTEST_FALSE("not ended", bEnded);
		UTEST_TRUE("error", Test.HasError(TEXT("has no return value")));
	}

	// Two return values.
	{
		FTestModule Test;
		bool bEndedFirst = false;
		bool bEndedSecond = true;
		UTEST_FALSE("fails", Test.Build(false, [&bEndedFirst, &bEndedSecond](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("TwoReturns");
			Desc.ReturnType = Float(3);
			Desc.PushInputOnlyParameter(FName("A"), Float(3));
			MIR::FFunction* Function = Em.BeginFunctionGraph(Desc);
			bEndedFirst = Em.EndFunctionGraph(Function, Em.FunctionParameter(Function, 0));
			bEndedSecond = Em.EndFunctionGraph(Function, Em.FunctionParameter(Function, 0));
		}));
		UTEST_TRUE("the first return is accepted", bEndedFirst);
		UTEST_FALSE("the second return is rejected", bEndedSecond);
		UTEST_TRUE("error", Test.HasError(TEXT("already has a return value")));
	}

	// A call to a function whose body was never ended.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("NeverEnded");
			Desc.ReturnType = Float(3);
			MIR::FFunction* Function = Em.BeginFunctionGraph(Desc);
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, {}) });
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("body was never ended with EndFunctionGraph")));
	}

	// A pixel body called from the vertex stage.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em);
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, { Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)) }) }, MIR::Stage_Vertex);
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("is built for the Pixel stage and cannot be called from the Vertex stage")));
	}

	// A compute body called from the pixel stage.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em, MIR::Stage_Compute);
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, { Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)) }) }, MIR::Stage_Pixel);
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("is built for the Compute stage and cannot be called from the Pixel stage")));
	}

	// A pixel body called from the compute stage.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em, MIR::Stage_Pixel);
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, { Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)) }) }, MIR::Stage_Compute);
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("is built for the Pixel stage and cannot be called from the Compute stage")));
	}

	// A compute body called from the compute stage.
	{
		FTestModule Test;
		UTEST_TRUE("builds", Test.BuildOrError(*this, false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em, MIR::Stage_Compute);
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, { Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)) }) }, MIR::Stage_Compute);
		}));
	}

	return true;
}

// A compute body calls another compute body. Each body is analyzed when the first call to it is, so the body of the
// inner function is analyzed inside the analysis of the outer body, itself inside the analysis of the root.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionNestedCallTest, "System.Engine.MIR.GraphFunctions.NestedCall", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionNestedCallTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	FTestModule Test;
	MIR::FFunctionGraph* Inner = nullptr;
	MIR::FFunctionGraph* Outer = nullptr;
	MIR::FPrimitiveUniformRef* U = nullptr;
	const auto Build = [&](FTestEmitter& Em)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = TEXTVIEW("Inner");
		Desc.ReturnType = Float(3);
		Desc.BodyStage = MIR::Stage_Compute;
		MIR::FFunction* InnerFunction = Em.BeginFunctionGraph(Desc);
		if (!InnerFunction)
		{
			return;
		}
		const FValueRef UValue = Em.NamedPrimitiveUniform(FName("U"), Em.ConstantFloat3(FVector3f(1.0f, 2.0f, 3.0f)));
		U = UValue->As<MIR::FPrimitiveUniformRef>();
		(void)Em.EndFunctionGraph(InnerFunction, UValue);
		Inner = static_cast<MIR::FFunctionGraph*>(InnerFunction);

		Desc.Name = TEXTVIEW("Outer");
		MIR::FFunction* OuterFunction = Em.BeginFunctionGraph(Desc);
		if (!OuterFunction)
		{
			return;
		}
		(void)Em.EndFunctionGraph(OuterFunction, Em.Multiply(Em.Call(InnerFunction, {}), Em.ConstantFloat(2.0f)));
		Outer = static_cast<MIR::FFunctionGraph*>(OuterFunction);

		Em.Outputs(TEXTVIEW("Out"), { Em.Call(OuterFunction, {}) }, MIR::Stage_Compute);
	};

	UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
	UTEST_NOT_NULL("inner", Inner);
	UTEST_NOT_NULL("outer", Outer);
	UTEST_NOT_NULL("uniform U", U);
	UTEST_TRUE("outer is called", Outer->Analysis_bCalled);
	UTEST_TRUE("inner is called", Inner->Analysis_bCalled);
	UTEST_TRUE("inner is called from compute", MIR::IsStageInMask(MIR::Stage_Compute, Inner->Analysis_CallStageMask));
	UTEST_TRUE("the body of inner is analyzed", Test.Module.IsEntryPointAnalyzed(Inner->EntryPointIndex));
	UTEST_TRUE("the uniform of inner is analyzed", U->IsAnalyzed(MIR::Stage_Compute));
	return true;
}

// A pixel body reads a vertex interpolator. The body enables the interpolator write in the vertex stage entry point,
// which is analyzed after the pixel stage and the bodies its calls reach.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionBodyReadsInterpolatorTest, "System.Engine.MIR.GraphFunctions.BodyReadsInterpolator", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionBodyReadsInterpolatorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	FTestModule Test;
	MIR::FFunctionGraph* Body = nullptr;
	const auto Build = [&](FTestEmitter& Em)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = TEXTVIEW("ReadsInterpolator");
		Desc.ReturnType = Float(2);
		Desc.BodyStage = MIR::Stage_Pixel;
		MIR::FFunction* Function = Em.BeginFunctionGraph(Desc);
		if (!Function)
		{
			return;
		}
		(void)Em.EndFunctionGraph(Function, Em.TestVertexInterpolator(Em.TestInput()));
		Body = static_cast<MIR::FFunctionGraph*>(Function);

		Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, {}) }, MIR::Stage_Pixel);
	};

	UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
	UTEST_NOT_NULL("declared", Body);
	UTEST_TRUE("called", Body->Analysis_bCalled);
	UTEST_TRUE("the body is analyzed", Test.Module.IsEntryPointAnalyzed(Body->EntryPointIndex));
	UTEST_TRUE("the interpolator is used", Test.AnalysisResult.bUsesVertexInterpolator);
	return true;
}

// A body declared before the entry point calling it, so its entry point comes first in module order, is analyzed
// when its caller reaches the call all the same.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionLateEntryPointTest, "System.Engine.MIR.GraphFunctions.LateEntryPoint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionLateEntryPointTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	FTestModule Test;
	MIR::FFunctionGraph* F = nullptr;
	int32 PixelEntryPointIndex = INDEX_NONE;
	const auto Build = [&](FTestEmitter& Em)
	{
		F = DeclareTestTwice(Em);
		if (!F)
		{
			return;
		}
		PixelEntryPointIndex = Test.Module.AddEntryPoint(TEXTVIEW("LatePixel"), MIR::Stage_Pixel);
		const FValueRef UV = Em.TestInput();
		const FValueRef Argument = Em.Vector3(Em.Subscript(UV, 0), Em.Subscript(UV, 1), Em.Subscript(UV, 0));
		Em.RootOutput(PixelEntryPointIndex, TEXTVIEW("Out"), Em.Call(F, { Argument }));
	};

	UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
	UTEST_NOT_NULL("declared", F);
	UTEST_TRUE("the caller entry point comes after the body", PixelEntryPointIndex > F->EntryPointIndex);
	UTEST_TRUE("called", F->Analysis_bCalled);
	UTEST_TRUE("the body is analyzed", Test.Module.IsEntryPointAnalyzed(F->EntryPointIndex));
	UTEST_TRUE("the return is analyzed", Test.Module.GetEntryPoint(F->EntryPointIndex).Outputs[0]->IsAnalyzed(MIR::Stage_Pixel));
	return true;
}

// A call carries the graph properties of the body of the function it calls, analyzed before the call is. An HLSL
// function that is not pure makes its calls impure, and a body calling one makes the calls to its function impure too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionBodyPropertiesTest, "System.Engine.MIR.GraphFunctions.BodyProperties", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionBodyPropertiesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	for (const bool bPureBody : { true, false })
	{
		FTestModule Test;
		MIR::FValue* Call = nullptr;
		int32 PixelEntryPointIndex = INDEX_NONE;
		const auto Build = [&](FTestEmitter& Em)
		{
			MIR::FFunctionHLSLDesc HLSLDesc;
			HLSLDesc.Name = TEXTVIEW("Effect");
			HLSLDesc.ReturnType = MIR::FType::MakeFloatScalar();
			HLSLDesc.Code = TEXTVIEW("return 1;");
			HLSLDesc.bPure = bPureBody;
			MIR::FFunction* Effect = Em.FunctionHLSL(HLSLDesc);

			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("CallsEffect");
			Desc.ReturnType = MIR::FType::MakeFloatScalar();
			// Pure itself, so the call is impure only through its body.
			Desc.bPure = true;
			MIR::FFunction* Function = Em.BeginFunctionGraph(Desc);
			if (!Function || !Effect)
			{
				return;
			}
			(void)Em.EndFunctionGraph(Function, Em.Call(Effect, {}));

			PixelEntryPointIndex = Em.GetStageEntryPoint(MIR::Stage_Pixel);
			const FValueRef CallValue = Em.Call(Function, {});
			Call = CallValue.Value;
			Em.Outputs(TEXTVIEW("Out"), { CallValue });
		};

		UTEST_TRUE("builds and analyzes", Test.BuildOrError(*this, false, Build));
		UTEST_NOT_NULL("call", Call);
		UTEST_EQUAL(bPureBody ? TEXT("a pure body leaves the call pure") : TEXT("an impure body makes the call impure"),
			Call->HasAccumulatedGraphProperties(MIR::EGraphProperties::Impure, PixelEntryPointIndex), !bPureBody);
	}
	return true;
}

// HLSL has no recursion, so a body reaching a call to its own function is an error, directly or through another body.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionRecursionTest, "System.Engine.MIR.GraphFunctions.Recursion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionRecursionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	// The body calls its own function.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("Self");
			Desc.ReturnType = MIR::FType::MakeFloatScalar();
			MIR::FFunction* Function = Em.BeginFunctionGraph(Desc);
			if (!Function)
			{
				return;
			}
			(void)Em.EndFunctionGraph(Function, Em.Add(Em.Call(Function, {}), Em.ConstantFloat(1.0f)));
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Function, {}) });
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("Graph function 'Self' calls itself")));
	}

	// Two bodies call each other.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraphDesc Desc;
			Desc.ReturnType = MIR::FType::MakeFloatScalar();
			Desc.Name = TEXTVIEW("A");
			MIR::FFunction* A = Em.BeginFunctionGraph(Desc);
			Desc.Name = TEXTVIEW("B");
			MIR::FFunction* B = Em.BeginFunctionGraph(Desc);
			if (!A || !B)
			{
				return;
			}
			(void)Em.EndFunctionGraph(B, Em.Add(Em.Call(A, {}), Em.ConstantFloat(1.0f)));
			(void)Em.EndFunctionGraph(A, Em.Add(Em.Call(B, {}), Em.ConstantFloat(2.0f)));
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(A, {}) });
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("Graph function 'A' calls itself")));
	}

	return true;
}

// A parameter only has a value in the body of its function.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionParameterOutsideBodyTest, "System.Engine.MIR.GraphFunctions.ParameterOutsideBody", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionParameterOutsideBodyTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	// Read by a stage entry point.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em);
			if (!Function)
			{
				return;
			}
			Em.Outputs(TEXTVIEW("Out"), { Em.Add(Em.FunctionParameter(Function, 0), Em.ConstantFloat(1.0f)) });
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("Parameter 0 of graph function 'TestTwice' is read outside the body of the function.")));
	}

	// Read by the body of another function.
	{
		FTestModule Test;
		UTEST_FALSE("fails", Test.Build(false, [](FTestEmitter& Em)
		{
			MIR::FFunctionGraph* Function = DeclareTestTwice(Em);
			if (!Function)
			{
				return;
			}
			MIR::FFunctionGraphDesc Desc;
			Desc.Name = TEXTVIEW("Other");
			Desc.ReturnType = Float(3);
			MIR::FFunction* Other = Em.BeginFunctionGraph(Desc);
			if (!Other)
			{
				return;
			}
			(void)Em.EndFunctionGraph(Other, Em.FunctionParameter(Function, 0));
			Em.Outputs(TEXTVIEW("Out"), { Em.Call(Other, {}) });
		}));
		UTEST_TRUE("error", Test.HasError(TEXT("Parameter 0 of graph function 'TestTwice' is read outside the body of the function.")));
	}

	return true;
}

namespace UE::MIRGraphFunctionTests
{
	// Declares the compute graph function "float4 F(float4 P)", whose body InBody builds from the value of P. The body
	// reads the uniforms of InBodyTable.
	static MIR::FFunctionGraph* DeclareComputeF(FTestEmitter& InOutEm, MIR::FUniformTableId InBodyTable, TFunctionRef<FValueRef(FValueRef)> InBody)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = TEXTVIEW("F");
		Desc.ReturnType = Float(4);
		Desc.BodyStage = MIR::Stage_Compute;
		Desc.PushInputOnlyParameter(FName("P"), Float(4));

		MIR::FFunction* Function = InOutEm.BeginFunctionGraph(Desc);
		if (!Function)
		{
			return nullptr;
		}
		MIR::FFunctionGraph* FunctionGraph = static_cast<MIR::FFunctionGraph*>(Function);
		InOutEm.GetModule().GetEntryPoint(FunctionGraph->EntryPointIndex).UniformTable = InBodyTable;
		(void)InOutEm.EndFunctionGraph(Function, InBody(InOutEm.FunctionParameter(Function, 0)));
		return FunctionGraph;
	}

	// A float4 that is neither constant nor uniform.
	static FValueRef DynamicFloat4(FTestEmitter& InOutEm)
	{
		const FValueRef UV = InOutEm.TestInput();
		return InOutEm.Vector4(InOutEm.Subscript(UV, 0), InOutEm.Subscript(UV, 1), InOutEm.ConstantFloat(0.0f), InOutEm.ConstantFloat(1.0f));
	}

	// Returns whether the uniform table holds the uniform of the given uniform value.
	static bool TableHolds(MIR::FUniformTable const& InTable, MIR::FValue const* InRef)
	{
		return InTable.Primitives.ContainsByPredicate([InRef](MIR::FPrimitiveUniform const& Uniform) { return Uniform.Ref == InRef; })
			|| InTable.Textures.ContainsByPredicate([InRef](MIR::FTextureUniform const& Uniform) { return Uniform.Ref == InRef; });
	}
}

// A body reading the uniforms of a table of its own, the way a material layer body reads its parameter scope: each table
// packs only its uniforms from location 0, and the first use in the body orders the table of the body.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionUniformTablesTest, "System.Engine.MIR.GraphFunctions.UniformTables", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionUniformTablesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	MIR::FPrimitiveUniformRef* R0 = nullptr;
	MIR::FPrimitiveUniformRef* R1 = nullptr;
	MIR::FPrimitiveUniformRef* A0 = nullptr;
	MIR::FPrimitiveUniformRef* A1 = nullptr;
	MIR::FUniformTableId BodyTable;

	FTestModule Test;
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&](FTestEmitter& Em)
	{
		MIR::FEmitter& CoreEm = Em;
		const FValueRef R0Value = CoreEm.PrimitiveUniform(Float(4));
		const FValueRef R1Value = CoreEm.PrimitiveUniform(Float(4));

		// The body reads A0 first although A1 was emitted first. The uniforms are read by values depending on P, which
		// is not uniform, so the GPU reads both from the buffer of the body table.
		BodyTable = Test.Module.AddUniformTable({});
		MIR::FFunctionGraph* F = DeclareComputeF(Em, BodyTable, [&](FValueRef P)
		{
			const FValueRef A1Value = CoreEm.PrimitiveUniform(Float(4));
			const FValueRef A0Value = CoreEm.PrimitiveUniform(Float(4));
			A1 = A1Value->As<MIR::FPrimitiveUniformRef>();
			A0 = A0Value->As<MIR::FPrimitiveUniformRef>();
			return Em.Add(Em.Multiply(A0Value, P), A1Value);
		});

		R0 = R0Value->As<MIR::FPrimitiveUniformRef>();
		R1 = R1Value->As<MIR::FPrimitiveUniformRef>();
		Em.Outputs(TEXTVIEW("Pixel"), { R0Value, R1Value });
		if (F)
		{
			// A root uniform crosses into the body as an argument.
			Em.Outputs(TEXTVIEW("Compute"), { Em.Call(F, { DynamicFloat4(Em) }), Em.Call(F, { R0Value }) }, MIR::Stage_Compute);
		}
	});
	if (!bBuilt || !R0 || !R1 || !A0 || !A1)
	{
		return false;
	}

	MIR::FUniformTable const& Root = Test.Module.GetUniformTable(Test.UniformTable);
	MIR::FUniformTable const& Body = Test.Module.GetUniformTable(BodyTable);
	UTEST_EQUAL("one result per table", Test.AnalysisResult.UniformTables.Num(), Test.Module.GetNumUniformTables());
	UTEST_TRUE("root uniforms", TableHolds(Root, R0) && TableHolds(Root, R1) && !TableHolds(Root, A0) && !TableHolds(Root, A1));
	UTEST_TRUE("body uniforms", Body.Primitives.Num() == 2 && TableHolds(Body, A0) && TableHolds(Body, A1));
	UTEST_TRUE("the ids carry the table", A0->Analysis_Uniform.Table == BodyTable && R0->Analysis_Uniform.Table == Test.UniformTable);
	UTEST_EQUAL("the root table lists only its own", Root.Primitives.Num(), 2);
	UTEST_EQUAL("the body table packs only its own", Body.NumFloat4s, 2);
	UTEST_EQUAL("the first used body uniform takes slot 0 of the body table", Test.Module.GetUniform(A0->Analysis_Uniform).Location / 4, 0);
	UTEST_EQUAL("then the other", Test.Module.GetUniform(A1->Analysis_Uniform).Location / 4, 1);
	UTEST_TRUE("a body uniform is read by the compute stage", Test.Module.GetUniform(A0->Analysis_Uniform).Stages == MIR::EStageMask::Compute);
	return true;
}

// A body table laid out with the settings of a material layer table (full precision, no half precision regions, no
// vertex stage block) next to a root table defaulting to half precision.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionFullPrecisionTableTest, "System.Engine.MIR.GraphFunctions.FullPrecisionTable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionFullPrecisionTableTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	MIR::FPrimitiveUniformRef* A = nullptr;
	MIR::FValue* Product = nullptr;
	MIR::FUniformTableId BodyTable;

	FTestModule Test;
	Test.bDefaultUniformsHalf = true;
	const bool bBuilt = Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&](FTestEmitter& Em)
	{
		MIR::FEmitter& CoreEm = Em;
		const FValueRef RootUniform = CoreEm.PrimitiveUniform(Float(4));

		BodyTable = Test.Module.AddUniformTable({ .bDefaultUniformsHalf = false, .bVertexStageUniformsFirst = false, .bAllowHalfUniforms = false });
		MIR::FFunctionGraph* F = DeclareComputeF(Em, BodyTable, [&](FValueRef P)
		{
			// The body uniform asks for half precision explicitly, which a table without half precision regions does not honor.
			const FValueRef AValue = Em.ApplyPrecisionMarkup(CoreEm.PrimitiveUniform(Float(4)), MIR::EPrecisionFlags::HalfRequested);
			A = AValue->As<MIR::FPrimitiveUniformRef>();

			// A half operand and the uniform: the product is half only if the uniform resolved half.
			const FValueRef ProductValue = Em.Multiply(Em.ApplyPrecisionMarkup(P, MIR::EPrecisionFlags::HalfRequested), AValue);
			Product = ProductValue.Value;
			return ProductValue;
		});

		Em.Outputs(TEXTVIEW("Pixel"), { RootUniform });
		if (F)
		{
			Em.Outputs(TEXTVIEW("Compute"), { Em.Call(F, { DynamicFloat4(Em) }) }, MIR::Stage_Compute);
		}
	});
	if (!bBuilt || !A || !Product)
	{
		return false;
	}

	MIR::FUniformTable const& Root = Test.Module.GetUniformTable(Test.UniformTable);
	MIR::FUniformTable const& Body = Test.Module.GetUniformTable(BodyTable);
	UTEST_TRUE("root goes half", Root.NumHalfHeadFloat4s + Root.NumHalfTailFloat4s > 0);
	UTEST_EQUAL("the body table has no half head", Body.NumHalfHeadFloat4s, 0);
	UTEST_EQUAL("no half tail", Body.NumHalfTailFloat4s, 0);
	UTEST_EQUAL("no vertex stage block", Body.NumVertexStageFloat4s, 0);
	UTEST_FALSE("the body uniform is full precision", A->HasFlags(MIR::EValueFlags::Analysis_Half));
	UTEST_FALSE("the value reading it resolves its precision from the full precision uniform", Product->HasFlags(MIR::EValueFlags::Analysis_Half));
	return true;
}

// A uniform read by a body and by its caller of the same stage, whose entry points have different tables, whether the
// body reads it directly or through a value computed from it. A body of the caller's table reads it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRGraphFunctionUniformTableLeakTest, "System.Engine.MIR.GraphFunctions.UniformTableLeak", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRGraphFunctionUniformTableLeakTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRGraphFunctionTests;

	for (const bool bComputed : { false, true })
	{
		FTestModule Test;
		const bool bBuilt = Test.Build(/*bCompatibilityMode*/ false, [&](FTestEmitter& Em)
		{
			MIR::FEmitter& CoreEm = Em;
			FValueRef Shared = CoreEm.PrimitiveUniform(Float(4));
			if (bComputed)
			{
				Shared = Em.Multiply(Shared, Em.ConstantFloat(2.0f));
			}
			MIR::FFunctionGraph* F = DeclareComputeF(Em, Test.Module.AddUniformTable({}), [&](FValueRef P) { return Em.Multiply(P, Shared); });
			if (F)
			{
				Em.Outputs(TEXTVIEW("Compute"), { Em.Multiply(Shared, DynamicFloat4(Em)), Em.Call(F, { DynamicFloat4(Em) }) }, MIR::Stage_Compute);
			}
		});
		UTEST_FALSE(bComputed ? TEXT("computed, the analysis fails") : TEXT("direct, the analysis fails"), bBuilt);
		UTEST_TRUE(bComputed ? TEXT("computed, the uniform is reported") : TEXT("direct, the uniform is reported"), Test.HasError(TEXT("A uniform is read by the code of two uniform tables.")));
		UTEST_EQUAL(bComputed ? TEXT("computed, reported once") : TEXT("direct, reported once"), Test.Errors.Num(), 1);
	}

	{
		FTestModule Test;
		UTEST_TRUE("a body of the caller's table reads the uniform", Test.BuildOrError(*this, /*bCompatibilityMode*/ false, [&](FTestEmitter& Em)
		{
			MIR::FEmitter& CoreEm = Em;
			const FValueRef Shared = CoreEm.PrimitiveUniform(Float(4));
			MIR::FFunctionGraph* F = DeclareComputeF(Em, Test.UniformTable, [&](FValueRef P) { return Em.Multiply(P, Shared); });
			if (F)
			{
				Em.Outputs(TEXTVIEW("Compute"), { Em.Multiply(Shared, DynamicFloat4(Em)), Em.Call(F, { DynamicFloat4(Em) }) }, MIR::Stage_Compute);
			}
		}));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

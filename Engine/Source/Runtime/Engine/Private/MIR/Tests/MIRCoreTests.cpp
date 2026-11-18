// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MaterialShared.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRExtern.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "MIR/Tests/MIRTestUtils.h"
#include "MIR/MIRValues.h"
#include "Misc/MemStack.h"
#include "RHIShaderPlatform.h"

// The MIR core on its own, with no frontend bound unless a test binds one to compare: error reporting and attribution,
// and root output liveness through the module analysis.
namespace UE::MIRCoreTests
{

using namespace UE::MIRTests;
using MIR::FValueRef;

// Reports an error when analyzed.
struct FErrorTestExtern
{
	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXT("ErrorTest"),
			.Type = MIR::FType::MakeFloatScalar(),
		};
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		Context.Error(TEXT("The error test extern was analyzed."));
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << TEXT("0.0f");
	}
};

// Marks a root output of an earlier stage live when analyzed.
struct FMarkLiveTestExtern
{
	MIR::FRootOutput* Output;

	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXT("MarkLiveTest"),
			.Type = MIR::FType::MakeFloatScalar(),
		};
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		Context.MarkLive(Output);
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << TEXT("0.0f");
	}
};

// A frontend attributing every value to the same source and naming every input "TestInput".
struct FTestFrontend : MIR::IFrontend
{
	MIR::FValueSource Source;

	virtual const MIR::FValueSource* FindSource(const MIR::FValue* Value) const override
	{
		return &Source;
	}

	virtual FString GetInputName(const MIR::FValueSource* InSource, const void* Input) const override
	{
		return TEXT("TestInput");
	}
};

// Analyzes the module for the running shader platform, with no material, and the given frontend, null for none.
static bool Analyze(MIR::FModule& Module, MIR::IFrontend* Frontend)
{
	FUniformExpressionSet UniformExpressionSet;
	const MIR::FModuleAnalyzerSettings Settings{
		.UniformExpressionSet = &UniformExpressionSet,
		.ShaderPlatform = GMaxRHIShaderPlatform,
		.Frontend = Frontend,
		.NumVertexInterpolatorSlotsPerPage = 2,
		.MaxNumVertexInterpolatorPages = 16,
	};
	MIR::FModuleAnalysisResult Result;
	return MIR::AnalyzeModule(Module, Settings, Result);
}

} // namespace UE::MIRCoreTests

// MIR reports errors without a frontend bound: analysis errors are attributed to no source, and inputs are only
// mentioned by name when a frontend knows it. The same errors with a test frontend bound show what it changes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRErrorsWithoutFrontendTest, "System.Engine.MIR.Errors.WithoutFrontend", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRErrorsWithoutFrontendTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	for (const bool bBindFrontend : { false, true })
	{
		const TCHAR* Variant = bBindFrontend ? TEXT("with a frontend") : TEXT("without a frontend");
		FTestFrontend Frontend;
		MIR::IFrontend* const BoundFrontend = bBindFrontend ? &Frontend : nullptr;

		// An extern reporting an error from its analysis.
		{
			MIR::FModule Module;
			const int32 EntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
			FTestEmitter Em{ Module, /*bCompatibilityMode*/ false };
			Em.Frontend = BoundFrontend;
			Em.RootOutput(EntryPointIndex, TEXTVIEW("Output"), Em.Extern<FErrorTestExtern>({}));

			UTEST_FALSE(*FString::Printf(TEXT("The analysis fails, %s"), Variant), Analyze(Module, BoundFrontend));
			UTEST_EQUAL(*FString::Printf(TEXT("The extern error is reported once, %s"), Variant), Module.GetErrors().Num(), 1);
			const MIR::FModule::FError& Error = Module.GetErrors()[0];
			UTEST_EQUAL(*FString::Printf(TEXT("The extern error message, %s"), Variant), Error.Message, FString(TEXT("The error test extern was analyzed.")));
			const MIR::FValueSource* const ExpectedSource = bBindFrontend ? &Frontend.Source : nullptr;
			UTEST_TRUE(*FString::Printf(TEXT("The extern error is attributed to the source the frontend finds, %s"), Variant), Error.Source == ExpectedSource);
		}

		// A type check failing on a value read from an input. The emitter has a current source, so only the frontend decides
		// whether the input can be named.
		{
			MIR::FModule Module;
			FTestEmitter Em{ Module, /*bCompatibilityMode*/ false };
			Em.Frontend = BoundFrontend;
			Em.SetCurrentSource(&Frontend.Source);

			const int32 InputTag = 0;
			const FValueRef FromInput{ Em.ConstantFloat(1.0f), &InputTag };
			const FValueRef Checked = Em.CheckIsMatrix(FromInput);
			UTEST_FALSE(*FString::Printf(TEXT("The type check fails, %s"), Variant), Checked.IsValid());
			UTEST_EQUAL(*FString::Printf(TEXT("The type check error is reported once, %s"), Variant), Module.GetErrors().Num(), 1);

			const FString& Message = Module.GetErrors()[0].Message;
			AddInfo(FString::Printf(TEXT("Type check error, %s: %s"), Variant, *Message));
			UTEST_TRUE(*FString::Printf(TEXT("The type check error is reported, %s"), Variant), Message.Contains(TEXT("Expected a matrix value, got a 'float' instead."), ESearchCase::CaseSensitive));
			if (bBindFrontend)
			{
				UTEST_TRUE(TEXT("A frontend names the input"), Message.StartsWith(TEXT("From expression input 'TestInput': "), ESearchCase::CaseSensitive));
			}
			else
			{
				UTEST_FALSE(TEXT("Without a frontend the input is not mentioned"), Message.Contains(TEXT("From expression input"), ESearchCase::CaseSensitive));
			}
		}
	}

	return true;
}

// A root output starts live or dead, and an extern of a later stage can mark a dead one live during the analysis.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRRootOutputLivenessTest, "System.Engine.MIR.RootOutputLiveness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRRootOutputLivenessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	{
		MIR::FModule Module;
		const int32 EntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Test"), MIR::Stage_Pixel, 2);
		MIR::FEmitter Emitter{ Module };

		MIR::FRootOutput* LiveOutput = Emitter.RootOutput(EntryPointIndex, TEXTVIEW("Live"), Emitter.ConstantFloat(1.0f));
		MIR::FRootOutput* DeadOutput = Emitter.RootOutput(EntryPointIndex, TEXTVIEW("Dead"), Emitter.ConstantFloat(2.0f), 0, MIR::ERootOutputLiveness::StartsDead);

		const TArray<MIR::FInstruction*>& Outputs = Module.GetEntryPoint(EntryPointIndex).Outputs;
		UTEST_TRUE(TEXT("A root output starts live by default"), Outputs.Contains(LiveOutput));
		UTEST_FALSE(TEXT("A root output created dead is not an output of its entry point"), Outputs.Contains(DeadOutput));
		UTEST_EQUAL(TEXT("A root output records its entry point"), DeadOutput->EntryPointIndex, EntryPointIndex);
	}

	// The pixel entry point is analyzed before the vertex one, so its extern can mark a vertex output live in time.
	{
		MIR::FModule Module;
		const int32 VertexEntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Vertex"), MIR::Stage_Vertex, 2);
		const int32 PixelEntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
		FTestEmitter Em{ Module, /*bCompatibilityMode*/ false };

		MIR::FRootOutput* MarkedOutput = Em.RootOutput(VertexEntryPointIndex, TEXTVIEW("Marked"), Em.ConstantFloat(1.0f), 0, MIR::ERootOutputLiveness::StartsDead);
		MIR::FRootOutput* UnmarkedOutput = Em.RootOutput(VertexEntryPointIndex, TEXTVIEW("Unmarked"), Em.ConstantFloat(2.0f), 0, MIR::ERootOutputLiveness::StartsDead);
		Em.RootOutput(PixelEntryPointIndex, TEXTVIEW("Reader"), Em.Extern<FMarkLiveTestExtern>({ MarkedOutput }));

		UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, nullptr));
		const TArray<MIR::FInstruction*>& VertexOutputs = Module.GetEntryPoint(VertexEntryPointIndex).Outputs;
		UTEST_TRUE(TEXT("A dead root output marked live is an output of its entry point"), VertexOutputs.Contains(MarkedOutput));
		UTEST_TRUE(TEXT("A dead root output marked live is analyzed in its stage"), MarkedOutput->IsAnalyzed(MIR::Stage_Vertex));
		UTEST_FALSE(TEXT("A dead root output nothing marks live stays out of its entry point"), VertexOutputs.Contains(UnmarkedOutput));
		UTEST_FALSE(TEXT("A dead root output nothing marks live is not analyzed"), UnmarkedOutput->IsAnalyzedInAnyStage());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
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
static bool Analyze(MIR::FModule& Module, MIR::IFrontend* Frontend, MIR::FModuleAnalysisResult& OutResult)
{
	const MIR::FModuleAnalyzerSettings Settings{
		.ShaderPlatform = GMaxRHIShaderPlatform,
		.Frontend = Frontend,
		.NumVertexInterpolatorSlotsPerPage = 2,
		.MaxNumVertexInterpolatorPages = 16,
	};
	return MIR::AnalyzeModule(Module, Settings, OutResult);
}

static bool Analyze(MIR::FModule& Module, MIR::IFrontend* Frontend)
{
	MIR::FModuleAnalysisResult Result;
	return Analyze(Module, Frontend, Result);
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

// Every uniform declaration is a distinct uniform, and the analysis reports the live ones with their location.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRUniformsTest, "System.Engine.MIR.Uniforms", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRUniformsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	{
		MIR::FModule Module;
		MIR::FEmitter Emitter{ Module };
		UTEST_TRUE(TEXT("A matrix uniform is rejected"), Emitter.PrimitiveUniform(MIR::FType::MakePrimitive(MIR::EScalarKind::Float, 4, 4)).IsPoison());
		UTEST_TRUE(TEXT("A column vector uniform is rejected"), Emitter.PrimitiveUniform(MIR::FType::MakePrimitive(MIR::EScalarKind::Float, 3, 1)).IsPoison());
		UTEST_TRUE(TEXT("A uniform of a type that is not primitive is rejected"), Emitter.PrimitiveUniform(MIR::FType::MakeTexture2D()).IsPoison());
	}

	MIR::FModule Module;
	const int32 EntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 5);
	FTestEmitter Em{ Module, /*bCompatibilityMode*/ false };
	MIR::FEmitter& CoreEm = Em;

	const MIR::FType Float4 = MIR::FType::MakeFloatVector(4);
	const FValueRef Uniform = CoreEm.PrimitiveUniform(Float4);
	const FValueRef OtherUniform = CoreEm.PrimitiveUniform(Float4);
	UTEST_TRUE(TEXT("Every declaration is another uniform"), OtherUniform != Uniform);

	const FValueRef DeadUniform = CoreEm.PrimitiveUniform(Float4);

	const FValueRef Texture = CoreEm.TextureUniform(MIR::FType::MakeTexture2D(), GEngine->DefaultTexture);
	UTEST_TRUE(TEXT("Every declaration is another texture uniform"), CoreEm.TextureUniform(MIR::FType::MakeTexture2D(), GEngine->DefaultTexture) != Texture);

	// The uniforms are numbered in declaration order.
	UTEST_EQUAL(TEXT("The first uniform has Id 0"), Uniform->As<MIR::FPrimitiveUniform>()->Id, 0u);
	UTEST_EQUAL(TEXT("The second uniform has Id 1"), OtherUniform->As<MIR::FPrimitiveUniform>()->Id, 1u);
	UTEST_EQUAL(TEXT("Texture uniforms are numbered with the others"), Texture->As<MIR::FTextureUniform>()->Id, 3u);

	// Only the first two components of the first uniform are read.
	const FValueRef Input = Em.TestInput();
	Em.RootOutput(EntryPointIndex, TEXTVIEW("Partial"), Em.Add(Em.Swizzle(Uniform, MIR::FSwizzleMask::XY()), Input));
	Em.RootOutput(EntryPointIndex, TEXTVIEW("Whole"), Em.Multiply(OtherUniform, Em.Subscript(Input, 0)));
	Em.RootOutput(EntryPointIndex, TEXTVIEW("Sample"), Em.TextureSample(Texture, Input, false, {}));

	// A uniform can be of any scalar kind.
	const FValueRef IntUniform = CoreEm.PrimitiveUniform(MIR::FType::MakeIntScalar());
	const FValueRef BoolVectorUniform = CoreEm.PrimitiveUniform(MIR::FType::MakePrimitive(MIR::EScalarKind::Boolean, 1, 3));
	const FDynamicValues Values(Em, Input);
	Em.RootOutput(EntryPointIndex, TEXTVIEW("Int"), Em.Add(IntUniform, Em.CastToInt(Em.Subscript(Input, 0), 1)));
	Em.RootOutput(EntryPointIndex, TEXTVIEW("BoolVector"), Em.Select(BoolVectorUniform, Values.B, Values.D));

	MIR::FModuleAnalysisResult Result;
	UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, nullptr, Result));

	UTEST_EQUAL(TEXT("The analysis reports the live uniforms"), Result.Uniforms.Num(), 5);
	UTEST_TRUE(TEXT("A live integer uniform is reported"), Result.Uniforms.Contains(IntUniform.Value));
	UTEST_TRUE(TEXT("A live bool vector uniform is reported"), Result.Uniforms.Contains(BoolVectorUniform.Value));
	UTEST_TRUE(TEXT("Integer and bool vector uniforms have a location"), IntUniform->Analysis_PreshaderOffset != 0 && BoolVectorUniform->Analysis_PreshaderOffset != 0);
	UTEST_TRUE(TEXT("A live primitive uniform is reported"), Result.Uniforms.Contains(Uniform.Value));
	UTEST_TRUE(TEXT("The other live primitive uniform is reported"), Result.Uniforms.Contains(OtherUniform.Value));
	UTEST_TRUE(TEXT("A live texture uniform is reported"), Result.Uniforms.Contains(Texture.Value));
	UTEST_FALSE(TEXT("A uniform nothing reads is not reported"), Result.Uniforms.Contains(DeadUniform.Value));

	// Primitive uniforms get a location in the preshader buffer, sized by the components read.
	const MIR::FPrimitiveUniform* PartialUniform = Uniform->As<MIR::FPrimitiveUniform>();
	const MIR::FPrimitiveUniform* WholeUniform = OtherUniform->As<MIR::FPrimitiveUniform>();
	UTEST_EQUAL(TEXT("A partially read uniform takes the components read"), PartialUniform->Analysis_NumAllocatedComponents(), 2);
	UTEST_EQUAL(TEXT("A wholly read uniform takes all its components"), WholeUniform->Analysis_NumAllocatedComponents(), 4);
	UTEST_TRUE(TEXT("Live primitive uniforms have a location"), PartialUniform->Analysis_PreshaderOffset != 0 && WholeUniform->Analysis_PreshaderOffset != 0);

	const int32 PartialBegin = PartialUniform->Analysis_PreshaderOffset - 1;
	const int32 WholeBegin = WholeUniform->Analysis_PreshaderOffset - 1;
	const int32 NumBufferComponents = Result.NumPreshaderFloat4s * 4;
	UTEST_TRUE(TEXT("The locations are inside the preshader buffer"), PartialBegin + 2 <= NumBufferComponents && WholeBegin + 4 <= NumBufferComponents);
	UTEST_TRUE(TEXT("The locations do not overlap"), PartialBegin + 2 <= WholeBegin || WholeBegin + 4 <= PartialBegin);

	const MIR::FTextureUniform* TextureUniform = Texture->As<MIR::FTextureUniform>();
	UTEST_TRUE(TEXT("The reads of a texture resolve its precision"), TextureUniform->Analysis_ReadPrecision != MIR::ETextureUniformPrecision::Unresolved);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

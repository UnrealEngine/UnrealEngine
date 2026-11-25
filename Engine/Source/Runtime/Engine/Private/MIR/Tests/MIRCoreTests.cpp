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

// Names every tagged value "the test input" and records errors.
struct FTestFrontend : MIR::FNullFrontend
{
	struct FError
	{
		FString Message;
		const MIR::FValue* Value;
	};

	TArray<FError> Errors;

	virtual FString FormatError(FStringView Message, TConstArrayView<const void*> Sources) override
	{
		return Sources.IsEmpty() ? FString(Message) : FString::Printf(TEXT("From the test input: %.*s"), Message.Len(), Message.GetData());
	}

	virtual void ReportError(FStringView Message, const MIR::FValue* Value, uint32 ReportIndex) override
	{
		Errors.Add({ FString(Message), Value });
	}
};

// Analyzes for the running shader platform, with no material.
static bool Analyze(MIR::FModule& Module, MIR::IFrontend& Frontend, MIR::FModuleAnalysisResult& OutResult)
{
	const MIR::FModuleAnalysisParams AnalysisParams{
		.Module = &Module,
		.Frontend = &Frontend,
		.ShaderPlatform = GMaxRHIShaderPlatform,
		.NumVertexInterpolatorSlotsPerPage = 2,
		.MaxNumVertexInterpolatorPages = 16,
	};
	return MIR::AnalyzeModule(AnalysisParams, OutResult);
}

static bool Analyze(MIR::FModule& Module, MIR::IFrontend& Frontend)
{
	MIR::FModuleAnalysisResult Result;
	return Analyze(Module, Frontend, Result);
}

} // namespace UE::MIRCoreTests

// Errors go to the frontend given to the emitter and the analysis, which formats and attributes them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRErrorsFrontendTest, "System.Engine.MIR.Errors.Frontend", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRErrorsFrontendTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	// An extern reporting an error from its analysis, about the extern itself.
	{
		FTestFrontend Frontend;
		MIR::FModule Module;
		const int32 EntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
		FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };
		const FValueRef ErrorExtern = Em.Extern<FErrorTestExtern>({});
		Em.RootOutput(EntryPointIndex, TEXTVIEW("Output"), ErrorExtern);

		UTEST_FALSE(TEXT("The analysis fails"), Analyze(Module, Frontend));
		UTEST_EQUAL(TEXT("The extern error is reported once"), Frontend.Errors.Num(), 1);
		UTEST_EQUAL(TEXT("The extern error message"), Frontend.Errors[0].Message, FString(TEXT("The error test extern was analyzed.")));
		UTEST_TRUE(TEXT("The extern error is about the extern"), Frontend.Errors[0].Value == ErrorExtern.Value);
	}

	// A type check failing on a value read from a frontend source, reported while emitting.
	{
		FTestFrontend Frontend;
		MIR::FModule Module;
		FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };

		const int32 SourceTag = 0;
		const FValueRef FromSource{ Em.ConstantFloat(1.0f), &SourceTag };
		const FValueRef Checked = Em.CheckIsMatrix(FromSource);
		UTEST_FALSE(TEXT("The type check fails"), Checked.IsValid());
		UTEST_TRUE(TEXT("The emitter is in the error state"), Em.IsInvalid());
		UTEST_EQUAL(TEXT("The type check error is reported once"), Frontend.Errors.Num(), 1);
		AddInfo(FString::Printf(TEXT("Type check error: %s"), *Frontend.Errors[0].Message));
		UTEST_EQUAL(TEXT("The frontend formats the type check error"), Frontend.Errors[0].Message, FString(TEXT("From the test input: Expected a matrix value, got a 'float' instead.")));
		UTEST_TRUE(TEXT("An error reported while emitting is about no value"), Frontend.Errors[0].Value == nullptr);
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
		FTestFrontend Frontend;
		MIR::FEmitter Emitter{ { .Module = &Module, .Frontend = &Frontend } };

		MIR::FRootOutput* LiveOutput = Emitter.RootOutput(EntryPointIndex, TEXTVIEW("Live"), Emitter.ConstantFloat(1.0f));
		MIR::FRootOutput* DeadOutput = Emitter.RootOutput(EntryPointIndex, TEXTVIEW("Dead"), Emitter.ConstantFloat(2.0f), 0, MIR::ERootOutputLiveness::StartsDead);

		const TArray<MIR::FInstruction*>& Outputs = Module.GetEntryPoint(EntryPointIndex).Outputs;
		UTEST_TRUE(TEXT("A root output starts live by default"), Outputs.Contains(LiveOutput));
		UTEST_FALSE(TEXT("A root output created dead is not an output of its entry point"), Outputs.Contains(DeadOutput));
		UTEST_EQUAL(TEXT("A root output records its entry point"), DeadOutput->EntryPointIndex, EntryPointIndex);
		UTEST_TRUE(TEXT("Emitting root outputs reports no error"), Frontend.Errors.IsEmpty());
	}

	// The pixel entry point is analyzed before the vertex one, so its extern can mark a vertex output live in time.
	{
		MIR::FModule Module;
		const int32 VertexEntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Vertex"), MIR::Stage_Vertex, 2);
		const int32 PixelEntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
		FTestFrontend Frontend;
		FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };

		MIR::FRootOutput* MarkedOutput = Em.RootOutput(VertexEntryPointIndex, TEXTVIEW("Marked"), Em.ConstantFloat(1.0f), 0, MIR::ERootOutputLiveness::StartsDead);
		MIR::FRootOutput* UnmarkedOutput = Em.RootOutput(VertexEntryPointIndex, TEXTVIEW("Unmarked"), Em.ConstantFloat(2.0f), 0, MIR::ERootOutputLiveness::StartsDead);
		Em.RootOutput(PixelEntryPointIndex, TEXTVIEW("Reader"), Em.Extern<FMarkLiveTestExtern>({ MarkedOutput }));

		UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, Frontend));
		const TArray<MIR::FInstruction*>& VertexOutputs = Module.GetEntryPoint(VertexEntryPointIndex).Outputs;
		UTEST_TRUE(TEXT("A dead root output marked live is an output of its entry point"), VertexOutputs.Contains(MarkedOutput));
		UTEST_TRUE(TEXT("A dead root output marked live is analyzed in its stage"), MarkedOutput->IsAnalyzed(MIR::Stage_Vertex));
		UTEST_FALSE(TEXT("A dead root output nothing marks live stays out of its entry point"), VertexOutputs.Contains(UnmarkedOutput));
		UTEST_FALSE(TEXT("A dead root output nothing marks live is not analyzed"), UnmarkedOutput->IsAnalyzedInAnyStage());
		UTEST_TRUE(TEXT("Marking a root output live reports no error"), Frontend.Errors.IsEmpty());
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
		FTestFrontend Frontend;
		MIR::FEmitter Emitter{ { .Module = &Module, .Frontend = &Frontend } };
		UTEST_TRUE(TEXT("A matrix uniform is rejected"), Emitter.PrimitiveUniform(MIR::FType::MakePrimitive(MIR::EScalarKind::Float, 4, 4)).IsPoison());
		UTEST_TRUE(TEXT("A column vector uniform is rejected"), Emitter.PrimitiveUniform(MIR::FType::MakePrimitive(MIR::EScalarKind::Float, 3, 1)).IsPoison());
		UTEST_TRUE(TEXT("A uniform of a type that is not primitive is rejected"), Emitter.PrimitiveUniform(MIR::FType::MakeTexture2D()).IsPoison());
	}

	MIR::FModule Module;
	const int32 EntryPointIndex = Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 5);
	FTestFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };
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
	UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, Frontend, Result));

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

// Strings are constants read while building: equal ones are the same constant, and one reaching generated code is an
// analysis error.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRStringsTest, "System.Engine.MIR.Strings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRStringsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	MIR::FModule Module;
	Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
	FTestFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };

	const FValueRef Blurred = Em.ConstantString(TEXTVIEW("Blurred"));
	UTEST_TRUE(TEXT("A string constant is of the string type"), Blurred->Type.IsString() && Blurred->Type.GetSpelling() == TEXT("string"));
	UTEST_TRUE(TEXT("A string constant is a constant"), Blurred->IsConstant());
	UTEST_TRUE(TEXT("A string constant reads back its characters"), Blurred->TryGetConstantString()->Equals(TEXTVIEW("Blurred"), ESearchCase::CaseSensitive));
	UTEST_TRUE(TEXT("Equal strings are the same constant"), Em.ConstantString(FString(TEXT("Blur")) + TEXT("red")) == Blurred);
	UTEST_TRUE(TEXT("Different strings are different constants"), Em.ConstantString(TEXTVIEW("Sharp")) != Blurred);
	const FValueRef LowerCase = Em.ConstantString(TEXTVIEW("blurred"));
	UTEST_TRUE(TEXT("Strings differing by case are different constants"), LowerCase != Blurred && LowerCase->TryGetConstantString()->Equals(TEXTVIEW("blurred"), ESearchCase::CaseSensitive));
	UTEST_TRUE(TEXT("The default of a string is the empty string"), Em.ConstantDefault(MIR::FType::MakeString())->TryGetConstantString() == FStringView());
	UTEST_FALSE(TEXT("A number isn't a string"), Em.ConstantFloat(1.0f)->TryGetConstantString().IsSet());
	UTEST_TRUE(TEXT("A string isn't a number"), Em.Cast(Blurred, MIR::FType::MakeFloatScalar()).IsPoison());

	// A string a live value reads is an analysis error, reported once.
	{
		MIR::FModule OutputModule;
		const int32 EntryPointIndex = OutputModule.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
		FTestFrontend OutputFrontend;
		FTestEmitter OutputEm{ { .Module = &OutputModule, .Frontend = &OutputFrontend }, /*bCompatibilityMode*/ false };
		OutputEm.RootOutput(EntryPointIndex, TEXTVIEW("Name"), OutputEm.ConstantString(TEXTVIEW("Blurred")));
		UTEST_TRUE(TEXT("Outputting a string is not an error of the emitter"), OutputFrontend.Errors.IsEmpty());
		UTEST_FALSE(TEXT("The analysis rejects a string reaching the generated code"), Analyze(OutputModule, OutputFrontend));
		UTEST_EQUAL(TEXT("The string is reported once"), OutputFrontend.Errors.Num(), 1);
		UTEST_TRUE(TEXT("The error tells a string has no value"), OutputFrontend.Errors[0].Message.Contains(TEXT("A string has no value in generated code")));
	}

	// In compatibility mode, a string kept by a failed operation for its error is not one more error.
	{
		MIR::FModule DeferredModule;
		const int32 EntryPointIndex = DeferredModule.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
		FTestFrontend DeferredFrontend;
		FTestEmitter DeferredEm{ { .Module = &DeferredModule, .Frontend = &DeferredFrontend }, /*bCompatibilityMode*/ true };
		DeferredEm.RootOutput(EntryPointIndex, TEXTVIEW("Sum"), DeferredEm.Add(DeferredEm.ConstantString(TEXTVIEW("Blurred")), DeferredEm.TestInput()));
		UTEST_FALSE(TEXT("The analysis reports the deferred error of the operation"), Analyze(DeferredModule, DeferredFrontend));
		UTEST_EQUAL(TEXT("Only the error of the operation is reported"), DeferredFrontend.Errors.Num(), 1);
		UTEST_FALSE(TEXT("The string of the failed operation is not reported"), DeferredFrontend.Errors[0].Message.Contains(TEXT("A string has no value in generated code")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRIdempotentOperatorsTest, "System.Engine.MIR.IdempotentOperators", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRIdempotentOperatorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	MIR::FModule Module;
	Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
	FTestFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };

	// Idempotent operators fold, e.g. floor(floor(x)) is floor(x), for uniform, shader, vector and scalar operands.
	const FValueRef Operands[] = { Em.PrimitiveUniform(MIR::FType::MakeFloatVector(3)), Em.TestInput(), Em.Subscript(Em.TestInput(), 0) };
	for (const FValueRef& X : Operands)
	{
		for (const MIR::EOperator Op : { MIR::UO_Abs, MIR::UO_Ceil, MIR::UO_Floor, MIR::UO_Round, MIR::UO_Saturate, MIR::UO_Sign, MIR::UO_Truncate })
		{
			const FValueRef Once = Em.Operator(Op, X);
			UTEST_TRUE(*FString::Printf(TEXT("%s of its own result is its result"), MIR::LexToString(Op)), Em.Operator(Op, Once) == Once);
			UTEST_TRUE(*FString::Printf(TEXT("%s of its operand is not its operand"), MIR::LexToString(Op)), Once != X);
		}

		// The frac of a tiny negative number rounds to 1, whose frac is 0.
		UTEST_TRUE(TEXT("Frac of its own result is not its result"), Em.Frac(Em.Frac(X)) != Em.Frac(X));
		UTEST_TRUE(TEXT("An operator of the result of another one is not that result"), Em.Abs(Em.Sign(X)) != Em.Sign(X));
	}
	UTEST_TRUE(TEXT("Folding reports no error"), Frontend.Errors.IsEmpty());
	return true;
}

// Comparing a value with itself is a constant of the type of the comparison.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRSelfComparisonTest, "System.Engine.MIR.SelfComparison", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRSelfComparisonTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	MIR::FModule Module;
	Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
	FTestFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };

	const FValueRef Vector = Em.TestInput();
	const FValueRef Scalar = Em.Subscript(Vector, 0);
	for (const FValueRef& X : { Vector, Scalar })
	{
		const int32 NumComponents = X->Type.GetPrimitive().NumComponents();
		const MIR::FType BoolType = MIR::FType::MakePrimitive(MIR::EScalarKind::Boolean, 1, NumComponents);
		for (const MIR::EOperator Op : { MIR::BO_Equals, MIR::BO_GreaterThanOrEquals, MIR::BO_LessThanOrEquals })
		{
			UTEST_TRUE(*FString::Printf(TEXT("%s of a value and itself is true in every component"), MIR::LexToString(Op)), Em.Operator(Op, X, X) == Em.ConstantOne(BoolType));
		}
		for (const MIR::EOperator Op : { MIR::BO_NotEquals, MIR::BO_GreaterThan, MIR::BO_LessThan })
		{
			UTEST_TRUE(*FString::Printf(TEXT("%s of a value and itself is false in every component"), MIR::LexToString(Op)), Em.Operator(Op, X, X) == Em.ConstantZero(BoolType));
		}
	}
	UTEST_TRUE(TEXT("A comparison of different values is not folded"), !Em.Operator(MIR::BO_Equals, Scalar, Em.Subscript(Vector, 1))->IsConstant());
	UTEST_TRUE(TEXT("Folding reports no error"), Frontend.Errors.IsEmpty());
	return true;
}

// A type mismatch error names each value's source.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRTypeMismatchErrorTest, "System.Engine.MIR.TypeMismatchError", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRTypeMismatchErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	// Source tags are the names themselves. RunTest disables AutoRTFM for everything in its scope, and the functions this
	// overrides have it enabled, so the class enables it explicitly.
	struct AUTORTFM_ENABLE FNamingFrontend : FTestFrontend
	{
		virtual FString GetSourceName(const void* Source) const override
		{
			return FString::Printf(TEXT("input '%s'"), static_cast<const TCHAR*>(Source));
		}
	};

	MIR::FModule Module;
	Module.AddEntryPoint(TEXTVIEW("Pixel"), MIR::Stage_Pixel, 1);
	FNamingFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };

	FValueRef A = Em.TestInput();
	A.Source = TEXT("A");
	// A vector and an aggregate have no common type.
	FValueRef B = Em.Aggregate(GetTestAggregate());
	B.Source = TEXT("B");
	const FString BType = B->Type.GetSpelling();
	FValueRef Untagged = A;
	Untagged.Source = nullptr;

	const FValueRef Condition = Em.LessThan(Em.Subscript(A, 0), Em.ConstantFloat(0.5f));
	UTEST_TRUE(TEXT("A branch has no value of no common type"), Em.Branch(Condition, A, B).IsPoison());
	UTEST_EQUAL(TEXT("The mismatch is reported once"), Frontend.Errors.Num(), 1);
	UTEST_EQUAL(TEXT("Each type is followed by where its value comes from"), Frontend.Errors[0].Message, FString::Printf(TEXT("No common type between 'float2' (from input 'A') and '%s' (from input 'B')."), *BType));

	Em.ResetState();
	UTEST_TRUE(TEXT("Nor has a branch of a value read from nowhere"), Em.Branch(Condition, Untagged, B).IsPoison());
	UTEST_EQUAL(TEXT("The second mismatch is reported"), Frontend.Errors.Num(), 2);
	UTEST_EQUAL(TEXT("A value read from nowhere is only described by its type"), Frontend.Errors[1].Message, FString::Printf(TEXT("No common type between 'float2' and '%s' (from input 'B')."), *BType));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

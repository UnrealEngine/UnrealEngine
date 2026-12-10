// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "MIR/MIRDebug.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRExtern.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "MIR/Tests/MIRTestUtils.h"
#include "MIR/MIRValues.h"
#include "Misc/MemStack.h"
#include "RHIShaderPlatform.h"
#include "Shader/Preshader2.h"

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

// Declares a uniform when analyzed, in the table of the entry point analyzing it.
struct FDeclareUniformTestExtern
{
	MIR::FPrimitiveUniformId* Uniform;

	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXT("DeclareUniformTest"),
			.Type = MIR::FType::MakeFloatScalar(),
		};
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		*Uniform = Context.PrimitiveUniform(MIR::FType::MakeIntVector(4));
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
	}

	void CopyTo(FDeclareUniformTestExtern& Other) const
	{
		Other.Uniform = Uniform;
	}
};

// Reads a uniform another extern declared when analyzed.
struct FReadUniformTestExtern
{
	const MIR::FPrimitiveUniformId* Uniform;

	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXT("ReadUniformTest"),
			.Type = MIR::FType::MakeFloatScalar(),
		};
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		Context.ReadUniform(*Uniform);
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
	}

	void CopyTo(FReadUniformTestExtern& Other) const
	{
		Other.Uniform = Uniform;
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

// The uniforms a test reads from a uniform table, one in each stage.
struct FStageUniforms
{
	FValueRef Vertex;
	FValueRef Pixel;
};

// Names every tagged value "the test input" and the uniforms in UniformNames, and records errors.
struct FTestFrontend : MIR::FNullFrontend
{
	struct FError
	{
		FString Message;
		const MIR::FValue* Value;
	};

	TArray<FError> Errors;
	TMap<const MIR::FValue*, FString> UniformNames;

	virtual FString GetUniformName(const MIR::FValue* Uniform) const override
	{
		return UniformNames.FindRef(Uniform);
	}

	virtual FString FormatError(FStringView Message, TConstArrayView<const void*> Sources) override
	{
		return Sources.IsEmpty() ? FString(Message) : FString::Printf(TEXT("From the test input: %.*s"), Message.Len(), Message.GetData());
	}

	virtual void ReportError(FStringView Message, const MIR::FValue* Value, uint32 ReportIndex) override
	{
		Errors.Add({ FString(Message), Value });
	}
};

// Returns the first word a primitive uniform takes in the primitive buffer of its table. A bool is located by bit.
static int32 GetFirstWord(const MIR::FPrimitiveUniform& Uniform)
{
	return Uniform.Type.IsBoolean() ? Uniform.Location / 32 : Uniform.Location;
}

// Returns the number of words a primitive uniform takes in the primitive buffer of its table.
static int32 GetNumWords(const MIR::FPrimitiveUniform& Uniform)
{
	return Uniform.Type.IsBoolean() ? 1 : Uniform.NumComponents;
}

// Analyzes for the running shader platform, with no material.
static bool Analyze(MIR::FModule& Module, MIR::IFrontend& Frontend, MIR::FModuleAnalysisResult& OutResult)
{
	const MIR::FModuleAnalysisParams AnalysisParams{
		.Module = &Module,
		.Frontend = &Frontend,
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
	const MIR::FUniformTableId Table = Em.GetUniformTable();

	const MIR::FType Float4 = MIR::FType::MakeFloatVector(4);
	const FValueRef Uniform = CoreEm.PrimitiveUniform(Float4);
	const FValueRef OtherUniform = CoreEm.PrimitiveUniform(Float4);
	UTEST_TRUE(TEXT("Every declaration is another uniform"), OtherUniform != Uniform);

	// Two uniforms of the same type stay different values when an operation on vectors of them folds per component.
	{
		const FValueRef ScalarA = CoreEm.PrimitiveUniform(MIR::FType::MakeFloatScalar());
		const FValueRef ScalarB = CoreEm.PrimitiveUniform(MIR::FType::MakeFloatScalar());
		const FValueRef Selected = Em.Select(Em.Vector2(Em.ConstantBool(true), Em.ConstantBool(false)), Em.Vector2(ScalarA, ScalarA), Em.Vector2(ScalarB, ScalarB));
		UTEST_TRUE(TEXT("A fold per component keeps the uniform of each component"), Em.Subscript(Selected, 0) == ScalarA && Em.Subscript(Selected, 1) == ScalarB);
	}

	const FValueRef DeadUniform = CoreEm.PrimitiveUniform(Float4);

	const FValueRef Texture = CoreEm.TextureUniform(MIR::FType::MakeTexture2D(), GetMutableDefault<UTexture2D>());
	UTEST_TRUE(TEXT("Every declaration is another texture uniform"), CoreEm.TextureUniform(MIR::FType::MakeTexture2D(), GetMutableDefault<UTexture2D>()) != Texture);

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

	// An extern declares a uniform of its own when it is analyzed.
	MIR::FPrimitiveUniformId DeclaredUniform;
	Em.RootOutput(EntryPointIndex, TEXTVIEW("Declared"), Em.Extern<FDeclareUniformTestExtern>({ &DeclaredUniform }));

	MIR::FModuleAnalysisResult Result;
	UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, Frontend, Result));

	auto GetUniform = [](FValueRef Value) { return Value->As<MIR::FPrimitiveUniformRef>()->Analysis_Uniform; };

	const MIR::FUniformTable& UniformTable = Module.GetUniformTable(Table);
	UTEST_EQUAL(TEXT("The uniform table lists the live primitive uniforms"), UniformTable.Primitives.Num(), 5);
	UTEST_EQUAL(TEXT("The uniform table lists the live texture uniforms"), UniformTable.Textures.Num(), 1);
	UTEST_TRUE(TEXT("A live integer uniform is allocated"), GetUniform(IntUniform).IsValid());
	UTEST_TRUE(TEXT("A live bool vector uniform is allocated"), GetUniform(BoolVectorUniform).IsValid());
	UTEST_FALSE(TEXT("A uniform nothing reads is not allocated"), GetUniform(DeadUniform).IsValid());

	// Primitive uniforms get a location in the primitive buffer, sized by the components read.
	UTEST_TRUE(TEXT("Live primitive uniforms are allocated"), GetUniform(Uniform).IsValid() && GetUniform(OtherUniform).IsValid());
	const MIR::FPrimitiveUniform& Partial = Module.GetUniform(GetUniform(Uniform));
	const MIR::FPrimitiveUniform& Whole = Module.GetUniform(GetUniform(OtherUniform));
	UTEST_TRUE(TEXT("A uniform knows the value referring to it"), Partial.Ref == Uniform.Value);
	UTEST_TRUE(TEXT("A uniform knows the stages reading it"), Partial.Stages == MIR::EStageMask::Pixel);
	UTEST_EQUAL(TEXT("A partially read uniform takes the components read"), Partial.NumComponents, 2);
	UTEST_EQUAL(TEXT("A wholly read uniform takes all its components"), Whole.NumComponents, 4);

	UTEST_TRUE(TEXT("The uniform an extern declares is allocated"), DeclaredUniform.IsValid());
	const MIR::FPrimitiveUniform& Declared = Module.GetUniform(DeclaredUniform);
	UTEST_TRUE(TEXT("No value refers to the uniform an extern declares"), Declared.Ref == nullptr);
	UTEST_TRUE(TEXT("The stages reading it are the ones of the extern"), Declared.Stages == MIR::EStageMask::Pixel);
	UTEST_EQUAL(TEXT("It takes all its components"), Declared.NumComponents, 4);

	// Every live primitive uniform has words of its own inside the primitive buffer.
	const int32 NumBufferWords = UniformTable.NumFloat4s * 4;
	for (int32 Index = 0; Index < UniformTable.Primitives.Num(); ++Index)
	{
		const MIR::FPrimitiveUniform& Primitive = UniformTable.Primitives[Index];
		const int32 Begin = GetFirstWord(Primitive);
		const int32 End = Begin + GetNumWords(Primitive);
		UTEST_TRUE(TEXT("The location of a uniform is inside the primitive buffer"), Begin >= 0 && Begin < End && End <= NumBufferWords);
		for (int32 OtherIndex = Index + 1; OtherIndex < UniformTable.Primitives.Num(); ++OtherIndex)
		{
			const MIR::FPrimitiveUniform& Other = UniformTable.Primitives[OtherIndex];
			const int32 OtherBegin = GetFirstWord(Other);
			UTEST_TRUE(TEXT("The locations of two uniforms do not overlap"), End <= OtherBegin || OtherBegin + GetNumWords(Other) <= Begin);
		}
	}

	// Textures are numbered among the live ones of their type.
	const MIR::FTextureUniformRef* TextureUniform = Texture->As<MIR::FTextureUniformRef>();
	UTEST_TRUE(TEXT("A live texture uniform is allocated"), TextureUniform->Analysis_Uniform.IsValid());
	UTEST_EQUAL(TEXT("The only live texture of its type is the first one"), Module.GetUniform(TextureUniform->Analysis_Uniform).Index, 0);

	UTEST_TRUE(TEXT("The reads of a texture resolve its precision"), TextureUniform->Analysis_ReadPrecision != MIR::ETextureUniformPrecision::Unresolved);

	return true;
}

// A module has the uniform tables its frontend adds. Each one has its own uniforms, settings, buffer and preshader. An
// entry point reads the uniforms of its table only: a uniform, or an extern reading uniforms, read by entry points of
// different tables is an error.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRUniformTablesTest, "System.Engine.MIR.UniformTables", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRUniformTablesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	const MIR::FType Float = MIR::FType::MakeFloatScalar();

	// Two pixel entry points, one per table.
	MIR::FModule Module;
	const MIR::FUniformTableId TableA = Module.AddUniformTable({});
	const MIR::FUniformTableId TableB = Module.AddUniformTable({ .bDefaultUniformsHalf = true });
	const int32 EntryPointIndexA = Module.AddEntryPoint(TEXTVIEW("PixelA"), MIR::Stage_Pixel, 1);
	const int32 EntryPointIndexB = Module.AddEntryPoint(TEXTVIEW("PixelB"), MIR::Stage_Pixel, 3);
	Module.GetEntryPoint(EntryPointIndexB).UniformTable = TableB;
	UTEST_EQUAL(TEXT("The module has the tables added to it"), Module.GetNumUniformTables(), 2);
	UTEST_TRUE(TEXT("A table keeps its settings"), !Module.GetUniformTable(TableA).Settings.bDefaultUniformsHalf && Module.GetUniformTable(TableB).Settings.bDefaultUniformsHalf);
	UTEST_TRUE(TEXT("An entry point reads the first table by default"), Module.GetEntryPoint(EntryPointIndexA).UniformTable == TableA);

	FTestFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };
	MIR::FEmitter& CoreEm = Em;

	const FValueRef UniformA = CoreEm.PrimitiveUniform(Float);
	const FValueRef UniformB = CoreEm.PrimitiveUniform(Float);
	const FValueRef TextureB = CoreEm.TextureUniform(MIR::FType::MakeTexture2D(), GetMutableDefault<UTexture2D>());

	// Each entry point reads values the preshader of its table computes.
	const FValueRef Input = Em.TestInput();
	const FValueRef SumA = Em.Add(UniformA, Em.ConstantFloat(1.0f));
	const FValueRef ProductB = Em.Multiply(UniformB, Em.ConstantFloat(3.0f));
	Em.RootOutput(EntryPointIndexA, TEXTVIEW("A"), Em.Multiply(SumA, Em.Subscript(Input, 0)));
	Em.RootOutput(EntryPointIndexB, TEXTVIEW("B"), Em.Add(ProductB, Em.Subscript(Input, 1)));
	Em.RootOutput(EntryPointIndexB, TEXTVIEW("Sample"), Em.TextureSample(TextureB, Input, false, {}));

	MIR::FPrimitiveUniformId DeclaredUniform;
	Em.RootOutput(EntryPointIndexB, TEXTVIEW("Declared"), Em.Extern<FDeclareUniformTestExtern>({ &DeclaredUniform }));

	MIR::FModuleAnalysisResult Result;
	UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, Frontend, Result));

	// A uniform is allocated in the table of the entry point reading it.
	const MIR::FPrimitiveUniformId IdA = UniformA->As<MIR::FPrimitiveUniformRef>()->Analysis_Uniform;
	const MIR::FPrimitiveUniformId IdB = UniformB->As<MIR::FPrimitiveUniformRef>()->Analysis_Uniform;
	const MIR::FTextureUniformId TextureIdB = TextureB->As<MIR::FTextureUniformRef>()->Analysis_Uniform;
	UTEST_TRUE(TEXT("The live uniforms are allocated"), IdA.IsValid() && IdB.IsValid() && TextureIdB.IsValid() && DeclaredUniform.IsValid());
	UTEST_TRUE(TEXT("The id of a primitive uniform names its table"), IdA.Table == TableA && IdB.Table == TableB);
	UTEST_TRUE(TEXT("The id of a texture uniform names its table"), TextureIdB.Table == TableB);
	UTEST_TRUE(TEXT("The id of a uniform an extern declares names its table"), DeclaredUniform.Table == TableB);
	UTEST_TRUE(TEXT("An id finds its uniform in the module"), Module.GetUniform(IdA).Ref == UniformA.Value && Module.GetUniform(IdB).Ref == UniformB.Value && Module.GetUniform(TextureIdB).Ref == TextureB.Value);

	const MIR::FUniformTable& UniformTableA = Module.GetUniformTable(TableA);
	const MIR::FUniformTable& UniformTableB = Module.GetUniformTable(TableB);
	UTEST_EQUAL(TEXT("The first table lists its primitive uniform"), UniformTableA.Primitives.Num(), 1);
	UTEST_EQUAL(TEXT("The first table lists no texture uniform"), UniformTableA.Textures.Num(), 0);
	UTEST_EQUAL(TEXT("The second table lists its primitive uniforms"), UniformTableB.Primitives.Num(), 2);
	UTEST_EQUAL(TEXT("The second table lists its texture uniform"), UniformTableB.Textures.Num(), 1);

	// The uniforms of a table follow its settings.
	UTEST_FALSE(TEXT("A uniform of a table defaulting to full precision is full"), UniformA->HasFlags(MIR::EValueFlags::Analysis_Half));
	UTEST_TRUE(TEXT("A uniform of a table defaulting to half precision is half"), UniformB->HasFlags(MIR::EValueFlags::Analysis_Half));

	// A value computed from the uniforms of a table is evaluated by the preshader of that table, into its buffer.
	UTEST_TRUE(TEXT("The values computed from uniforms reach the shader"), SumA->HasFlags(MIR::EValueFlags::PreshaderOut) && ProductB->HasFlags(MIR::EValueFlags::PreshaderOut));
	UTEST_TRUE(TEXT("A value computed from uniforms knows their table"), SumA->Analysis_UniformTable() == TableA && ProductB->Analysis_UniformTable() == TableB);
	UTEST_EQUAL(TEXT("The analysis has a result for each table"), Result.UniformTables.Num(), 2);

	auto Evaluate = [&Module, &Result](MIR::FUniformTableId Table, FValueRef Uniform, float UniformValue, FValueRef Output)
	{
		const UE::Shader::FPreshaderData& PreshaderData = Result.UniformTables[Table.Index].Preshader;
		TArray<float> Buffer;
		Buffer.Init(-1.0f, (Module.GetUniformTable(Table).NumFloat4s + PreshaderData.Preshader2TemporarySize) * 4);
		Buffer[Uniform->Analysis_PreshaderOffset - 1] = UniformValue;

		UE::Shader::FPreshaderDataContext DataContext(PreshaderData, Buffer);
		UE::Preshader2::Evaluate(DataContext);
		return Buffer[Output->Analysis_PreshaderOffset - 1];
	};
	UTEST_EQUAL(TEXT("The preshader of the first table computes its value"), Evaluate(TableA, UniformA, 2.0f, SumA), 3.0f);
	UTEST_EQUAL(TEXT("The preshader of the second table computes its value"), Evaluate(TableB, UniformB, 2.0f, ProductB), 6.0f);

	// A uniform read by two entry points of the same stage with different tables, directly, through a value computed
	// from it, or through an extern reading it, is an error reported once, on the uniform or on the extern. The second
	// entry point is analyzed after the first one gave the uniform its table. Mixed computes a value from the leaked
	// uniform and a uniform of the second table, which no preshader can evaluate.
	enum class ELeak { Uniform, Computed, DeclaringExtern, ReadingExtern, Mixed };
	for (const ELeak Leak : { ELeak::Uniform, ELeak::Computed, ELeak::DeclaringExtern, ELeak::ReadingExtern, ELeak::Mixed })
	{
		MIR::FModule LeakModule;
		LeakModule.AddUniformTable({});
		const MIR::FUniformTableId Other = LeakModule.AddUniformTable({});
		const int32 FirstEntryPointIndex = LeakModule.AddEntryPoint(TEXTVIEW("First"), MIR::Stage_Pixel, 1);
		const int32 SecondEntryPointIndex = LeakModule.AddEntryPoint(TEXTVIEW("Second"), MIR::Stage_Pixel, 1);
		LeakModule.GetEntryPoint(SecondEntryPointIndex).UniformTable = Other;
		FTestFrontend LeakFrontend;
		FTestEmitter LeakEm{ { .Module = &LeakModule, .Frontend = &LeakFrontend }, /*bCompatibilityMode*/ false };
		MIR::FEmitter& LeakCoreEm = LeakEm;

		MIR::FPrimitiveUniformId Declared;
		const FValueRef Shared = LeakCoreEm.PrimitiveUniform(Float);
		LeakFrontend.UniformNames.Add(Shared.Value, TEXT("Shared"));
		const FValueRef Dynamic = LeakEm.Subscript(LeakEm.TestInput(), 0);
		FValueRef First;
		FValueRef Second;
		switch (Leak)
		{
			case ELeak::Uniform:
				First = Shared;
				Second = Shared;
				break;
			case ELeak::Computed:
				First = LeakEm.Multiply(Shared, LeakEm.ConstantFloat(2.0f));
				Second = First;
				break;
			case ELeak::DeclaringExtern:
				First = LeakEm.Extern<FDeclareUniformTestExtern>({ &Declared });
				Second = First;
				break;
			case ELeak::ReadingExtern:
				First = LeakEm.Extern<FDeclareUniformTestExtern>({ &Declared });
				Second = LeakEm.Extern<FReadUniformTestExtern>({ &Declared });
				break;
			case ELeak::Mixed:
				First = Shared;
				Second = LeakEm.Add(Shared, LeakCoreEm.PrimitiveUniform(Float));
				break;
		}
		LeakEm.RootOutput(FirstEntryPointIndex, TEXTVIEW("First"), LeakEm.Multiply(First, Dynamic));
		LeakEm.RootOutput(SecondEntryPointIndex, TEXTVIEW("Second"), LeakEm.Add(Second, Dynamic));

		const bool bExtern = Leak == ELeak::DeclaringExtern || Leak == ELeak::ReadingExtern;
		UTEST_FALSE(TEXT("The analysis rejects a uniform read by entry points of different tables"), Analyze(LeakModule, LeakFrontend));
		UTEST_EQUAL(TEXT("The uniform is reported once"), LeakFrontend.Errors.Num(), 1);
		UTEST_TRUE(TEXT("The error names the uniform of a uniform ref"), LeakFrontend.Errors[0].Message.StartsWith(bExtern ? TEXT("A uniform is read by the code of two uniform tables.") : TEXT("Uniform 'Shared' is read by the code of two uniform tables.")));
		UTEST_TRUE(TEXT("The error is attributed to the uniform or the extern"), LeakFrontend.Errors[0].Value == (bExtern ? Second.Value : Shared.Value));
		UTEST_TRUE(TEXT("The first entry point gave the uniform its table"), bExtern ? Declared.Table.Index == 0 : Shared->As<MIR::FPrimitiveUniformRef>()->Analysis_Uniform.Table.Index == 0);
		if (Leak == ELeak::Mixed)
		{
			UTEST_FALSE(TEXT("A value computed from uniforms of two tables is computed by the shader"), Second->HasFlags(MIR::EValueFlags::Uniform));
		}
	}

	return true;
}

// The buffer of each uniform table is laid out on its own, by the settings of the table.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMIRUniformTableLayoutsTest, "System.Engine.MIR.UniformTableLayouts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMIRUniformTableLayoutsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MIRCoreTests;

	FMemMark MemMark{ FMemStack::Get() };

	const MIR::FType Float = MIR::FType::MakeFloatScalar();
	const MIR::FType Texture2D = MIR::FType::MakeTexture2D();

	MIR::FModule Module;
	const MIR::FUniformTableId Packed = Module.AddUniformTable({});
	const MIR::FUniformTableId Padded = Module.AddUniformTable({ .bPadUniforms = true });
	const MIR::FUniformTableId VertexFirst = Module.AddUniformTable({ .bVertexStageUniformsFirst = true });
	const MIR::FUniformTableId Unused = Module.AddUniformTable({});

	FTestFrontend Frontend;
	FTestEmitter Em{ { .Module = &Module, .Frontend = &Frontend }, /*bCompatibilityMode*/ false };
	MIR::FEmitter& CoreEm = Em;

	// Each table in use has a vertex and a pixel entry point, reading a uniform each. Returns the pixel entry point.
	auto DeclareUniforms = [&Em, &CoreEm, &Module, Float](MIR::FUniformTableId Table, FStringView VertexOutput, FStringView PixelOutput, FStageUniforms& OutUniforms)
	{
		const int32 VertexEntryPointIndex = Module.AddEntryPoint(VertexOutput, MIR::Stage_Vertex, 1);
		const int32 PixelEntryPointIndex = Module.AddEntryPoint(PixelOutput, MIR::Stage_Pixel, 3);
		Module.GetEntryPoint(VertexEntryPointIndex).UniformTable = Table;
		Module.GetEntryPoint(PixelEntryPointIndex).UniformTable = Table;
		OutUniforms = { CoreEm.PrimitiveUniform(Float), CoreEm.PrimitiveUniform(Float) };
		Em.RootOutput(VertexEntryPointIndex, VertexOutput, OutUniforms.Vertex);
		Em.RootOutput(PixelEntryPointIndex, PixelOutput, OutUniforms.Pixel);
		return PixelEntryPointIndex;
	};
	const MIR::FUniformTableId UsedTables[] = { Packed, Padded, VertexFirst };
	FStageUniforms UsedUniforms[UE_ARRAY_COUNT(UsedTables)];
	const int32 PackedPixelEntryPointIndex = DeclareUniforms(Packed, TEXTVIEW("PackedVertex"), TEXTVIEW("PackedPixel"), UsedUniforms[0]);
	const int32 PaddedPixelEntryPointIndex = DeclareUniforms(Padded, TEXTVIEW("PaddedVertex"), TEXTVIEW("PaddedPixel"), UsedUniforms[1]);
	DeclareUniforms(VertexFirst, TEXTVIEW("VertexFirstVertex"), TEXTVIEW("VertexFirstPixel"), UsedUniforms[2]);

	// Two tables have textures of the same type.
	const FValueRef Input = Em.TestInput();
	const FValueRef PackedTextures[] = { CoreEm.TextureUniform(Texture2D, GetMutableDefault<UTexture2D>()), CoreEm.TextureUniform(Texture2D, GetMutableDefault<UTexture2D>()) };
	const FValueRef PaddedTexture = CoreEm.TextureUniform(Texture2D, GetMutableDefault<UTexture2D>());
	Em.RootOutput(PackedPixelEntryPointIndex, TEXTVIEW("PackedSample0"), Em.TextureSample(PackedTextures[0], Input, false, {}));
	Em.RootOutput(PackedPixelEntryPointIndex, TEXTVIEW("PackedSample1"), Em.TextureSample(PackedTextures[1], Input, false, {}));
	Em.RootOutput(PaddedPixelEntryPointIndex, TEXTVIEW("PaddedSample"), Em.TextureSample(PaddedTexture, Input, false, {}));

	// No entry point reads the last table.
	const FValueRef UnusedUniform = CoreEm.PrimitiveUniform(Float);

	MIR::FModuleAnalysisResult Result;
	UTEST_TRUE(TEXT("The analysis succeeds"), Analyze(Module, Frontend, Result));
	UTEST_EQUAL(TEXT("The analysis has a result for each table"), Result.UniformTables.Num(), 4);

	auto GetUniformId = [](FValueRef Value) { return Value->As<MIR::FPrimitiveUniformRef>()->Analysis_Uniform; };

	// The uniforms of a table are located in the buffer of that table.
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(UsedTables); ++Index)
	{
		const MIR::FUniformTableId Table = UsedTables[Index];
		const MIR::FUniformTable& UniformTable = Module.GetUniformTable(Table);
		const MIR::FPrimitiveUniformId VertexId = GetUniformId(UsedUniforms[Index].Vertex);
		const MIR::FPrimitiveUniformId PixelId = GetUniformId(UsedUniforms[Index].Pixel);
		UTEST_TRUE(TEXT("The uniforms of a table are allocated in it"), VertexId.IsValid() && PixelId.IsValid() && VertexId.Table == Table && PixelId.Table == Table);
		UTEST_EQUAL(TEXT("A table lists its own primitive uniforms"), UniformTable.Primitives.Num(), 2);

		const MIR::FPrimitiveUniform& Vertex = Module.GetUniform(VertexId);
		const MIR::FPrimitiveUniform& Pixel = Module.GetUniform(PixelId);
		UTEST_TRUE(TEXT("A uniform knows the stage reading it"), Vertex.Stages == MIR::EStageMask::Vertex && Pixel.Stages == MIR::EStageMask::Pixel);
		UTEST_TRUE(TEXT("The locations are inside the buffer of the table"), Vertex.Location < UniformTable.NumFloat4s * 4 && Pixel.Location < UniformTable.NumFloat4s * 4);
		UTEST_TRUE(TEXT("The locations do not overlap"), Vertex.Location != Pixel.Location);
		UTEST_TRUE(TEXT("The preshader of a table outputs its uniforms"), Result.UniformTables[Table.Index].NumPreshaderOutputs > 0);
	}

	// Each buffer follows the settings of its table.
	const MIR::FUniformTable& PackedTable = Module.GetUniformTable(Packed);
	const MIR::FUniformTable& PaddedTable = Module.GetUniformTable(Padded);
	const MIR::FUniformTable& VertexFirstTable = Module.GetUniformTable(VertexFirst);
	UTEST_EQUAL(TEXT("The two uniforms of a packed table share a float4"), PackedTable.NumFloat4s, 1);
	UTEST_TRUE(TEXT("The two uniforms of a padded table do not"), PaddedTable.NumFloat4s > PackedTable.NumFloat4s);
	UTEST_EQUAL(TEXT("A table laying out the vertex stage uniforms first counts their float4s"), VertexFirstTable.NumVertexStageFloat4s, 1);
	UTEST_TRUE(TEXT("Its vertex stage uniform is in them"), Module.GetUniform(GetUniformId(UsedUniforms[2].Vertex)).Location < VertexFirstTable.NumVertexStageFloat4s * 4);
	UTEST_TRUE(TEXT("The other tables count none"), PackedTable.NumVertexStageFloat4s == 0 && PaddedTable.NumVertexStageFloat4s == 0);

	// Textures are numbered among the live ones of their type in their table.
	auto GetTextureIndex = [&Module](FValueRef Texture) { return Module.GetUniform(Texture->As<MIR::FTextureUniformRef>()->Analysis_Uniform).Index; };
	const int32 PackedTextureIndices[] = { GetTextureIndex(PackedTextures[0]), GetTextureIndex(PackedTextures[1]) };
	UTEST_TRUE(TEXT("A table lists its own texture uniforms"), PackedTable.Textures.Num() == 2 && PaddedTable.Textures.Num() == 1 && VertexFirstTable.Textures.IsEmpty());
	UTEST_TRUE(TEXT("The textures of a table are numbered together"), (PackedTextureIndices[0] == 0 && PackedTextureIndices[1] == 1) || (PackedTextureIndices[0] == 1 && PackedTextureIndices[1] == 0));
	UTEST_EQUAL(TEXT("The texture of another table is the first one of its table"), GetTextureIndex(PaddedTexture), 0);

	// A table nothing reads has no uniform, an empty buffer and no preshader.
	const MIR::FUniformTable& UnusedTable = Module.GetUniformTable(Unused);
	UTEST_FALSE(TEXT("A uniform nothing reads is not allocated"), GetUniformId(UnusedUniform).IsValid());
	UTEST_TRUE(TEXT("A table nothing reads lists no uniform"), UnusedTable.Primitives.IsEmpty() && UnusedTable.Textures.IsEmpty());
	UTEST_EQUAL(TEXT("Its buffer is empty"), UnusedTable.NumFloat4s, 0);
	UTEST_TRUE(TEXT("Its preshader is empty"), Result.UniformTables[Unused.Index].Preshader.Data.IsEmpty() && Result.UniformTables[Unused.Index].NumPreshaderOutputs == 0);

	// The dump tells the tables and their uniforms apart.
	const FString Dump = MIR::DebugDumpIR(TEXTVIEW("UniformTableLayouts"), Module, &Result);
	UTEST_TRUE(TEXT("The dump has a section for each table"), Dump.Contains(TEXT("; Uniform table 0")) && Dump.Contains(TEXT("; Uniform table 3")));
	UTEST_TRUE(TEXT("The dump names the uniforms of the first table by their index"), Dump.Contains(TEXT("[Uniform #0 ")) && Dump.Contains(TEXT("[Uniform #T0 ")));
	UTEST_TRUE(TEXT("The dump names the uniforms of the other tables by table and index"), Dump.Contains(TEXT("[Uniform #1.0 ")) && Dump.Contains(TEXT("[Uniform #2.0 ")) && Dump.Contains(TEXT("[Uniform #T1.0 ")));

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

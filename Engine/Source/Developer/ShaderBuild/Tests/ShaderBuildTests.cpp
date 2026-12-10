// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Async/Async.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildFunction.h"
#include "DerivedDataBuildFunctionFactory.h"
#include "DerivedDataBuildFunctionRegistry.h"
#include "Features/IModularFeatures.h"
#include "HAL/Event.h"
#include "Hash/Blake3.h"
#include "Interfaces/IShaderFormat.h"
#include "Math/Vector4.h"
#include "Memory/SharedBuffer.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderBuildFunction.h"
#include "ShaderBuildSchema.h"
#include "ShaderCompileWorkerUtil.h"
#include "ShaderCompilerJobTypes.h"
#include "ShaderParameterMetadata.h"
#include "ShaderParameterMetadataBuilder.h"
#include "Templates/Function.h"
#include "TestHarness.h"
#include "Tests/ExpectedLogs.h"

namespace UE::ShaderBuild
{

// Defined in ShaderBuildFunction.cpp, which keeps the function types private.
void TestShaderBuildFunction(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion, TFunctionRef<void (const DerivedData::IBuildFunction&)> Visitor);
void TestShaderPipelineBuildFunction(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion, TFunctionRef<void (const DerivedData::IBuildFunction&)> Visitor);
bool TestCheckShaderBuildFunctionFormat(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, FName JobFormat, uint32 HostFormatVersion, FString& OutError);
FGuid TestComposeShaderBuildFunctionVersion(const FGuid& KindVersion, const FGuid& ModuleVersion, FName Format, uint32 FormatVersion);
void TestExecuteAndReportShaderCompilerFailure(DerivedData::FBuildContext& Context, TFunctionRef<void ()> Execute);

} // UE::ShaderBuild

namespace UE::ShaderBuild::Private
{

class FFakeShaderFormat final : public IShaderFormat
{
public:
	/** The formats and their versions. */
	TMap<FName, uint32> Versions;
	bool bCanCompileBinaryShaders = true;

	uint32 GetVersion(FName Format) const final { return Versions.FindRef(Format); }
	void GetSupportedFormats(TArray<FName>& OutFormats) const final { Versions.GenerateKeyArray(OutFormats); }
	bool CanCompileBinaryShaders() const final { return bCanCompileBinaryShaders; }
	const TCHAR* GetPlatformIncludeDirectory() const final { return TEXT("Fake"); }
};

/** A build context with no constants and no inputs, which records the errors of the build and discards its other outputs. */
class FFakeBuildContext final : public DerivedData::FBuildContext
{
public:
	TArray<FString> Errors;
	bool bAsync = false;
	FEventRef AsyncBuildEnded{EEventMode::ManualReset};

	const FSharedString& GetName() const final { return Name; }
	FCbObject FindConstant(FUtf8StringView Key) const final { return FCbObject(); }
	FSharedBuffer FindInput(FUtf8StringView Key) const final { return FSharedBuffer(); }
	void AddMeta(FUtf8StringView Key, const FCbField& Meta) final {}
	void AddValue(const DerivedData::FValueId& Id, const DerivedData::FValue& Value) final {}
	void AddValue(const DerivedData::FValueId& Id, const FCompressedBuffer& Buffer) final {}
	void AddValue(const DerivedData::FValueId& Id, const FCompositeBuffer& Buffer, uint64 BlockSize) final {}
	void AddValue(const DerivedData::FValueId& Id, const FSharedBuffer& Buffer, uint64 BlockSize) final {}
	void AddValue(const DerivedData::FValueId& Id, const FCbObject& Object) final {}
	void AddError(FStringView Message) final { Errors.Emplace(Message); }
	void AddWarning(FStringView Message) final {}
	void AddMessage(FStringView Message) final {}
	void SetCachePolicyMask(DerivedData::ECachePolicy Policy) final {}
	uint64 GetRequiredMemory() const final { return 0; }
	void BeginAsyncBuild() final { bAsync = true; }
	void EndAsyncBuild() final { AsyncBuildEnded->Trigger(); }

private:
	FSharedString Name{TEXTVIEW("FakeBuild")};
};

/** Returns the number of build functions with the name that are registered by a factory, which is where the registry discovers them. */
static int32 CountRegisteredFunctions(FUtf8StringView Name)
{
	using DerivedData::IBuildFunctionFactory;
	int32 Count = 0;
	for (IBuildFunctionFactory* Factory : IModularFeatures::Get().GetModularFeatureImplementations<IBuildFunctionFactory>(IBuildFunctionFactory::FeatureName))
	{
		if (FUtf8StringView(Factory->GetFunction().GetName()).Equals(Name, ESearchCase::CaseSensitive))
		{
			++Count;
		}
	}
	return Count;
}

static bool IsFunctionRegistered(FUtf8StringView Name)
{
	return CountRegisteredFunctions(Name) > 0;
}

static FGuid GetFunctionVersion(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion, EShaderBuildFunction Kind)
{
	FGuid Version;
	auto Visitor = [&Version](const DerivedData::IBuildFunction& Function) { Version = Function.GetVersion(); };
	if (Kind == EShaderBuildFunction::Pipeline)
	{
		TestShaderPipelineBuildFunction(ShaderFormat, Format, FormatVersion, ModuleVersion, Visitor);
	}
	else
	{
		TestShaderBuildFunction(ShaderFormat, Format, FormatVersion, ModuleVersion, Visitor);
	}
	return Version;
}

TEST_CASE("Shaders::ShaderBuild::ScopedCompilerErrors", "[ShaderBuild]")
{
	const FSCWErrorCode::ECode OriginalCode = FSCWErrorCode::Get();
	const FString OriginalInfo = FSCWErrorCode::GetInfo();
	{
		FSCWErrorCode::FScope Outer;
		FSCWErrorCode::Report(FSCWErrorCode::CrashInsidePlatformCompiler, TEXT("outer"));
		{
			FSCWErrorCode::FScope Inner;
			CHECK_FALSE(FSCWErrorCode::IsSet());
			FSCWErrorCode::Report(FSCWErrorCode::OutOfMemory, TEXT("inner"));
			FSCWErrorCode::Reset();
			CHECK_FALSE(FSCWErrorCode::IsSet());
			CHECK(FSCWErrorCode::GetInfo().IsEmpty());
		}
		const bool bIsolated = Async(EAsyncExecution::Thread, [OriginalCode, OriginalInfo]
		{
			const bool bUnscoped = FSCWErrorCode::Get() == OriginalCode && FSCWErrorCode::GetInfo() == OriginalInfo;
			FSCWErrorCode::FScope Other;
			FSCWErrorCode::Report(FSCWErrorCode::OutOfMemory, TEXT("other"));
			return bUnscoped && FSCWErrorCode::GetInfo() == TEXT("other");
		}).Get();
		CHECK(bIsolated);
		CHECK(FSCWErrorCode::Get() == FSCWErrorCode::CrashInsidePlatformCompiler);
		CHECK(FSCWErrorCode::GetInfo() == TEXT("outer"));
	}
	CHECK(FSCWErrorCode::Get() == OriginalCode);
	CHECK(FSCWErrorCode::GetInfo() == OriginalInfo);
}

TEST_CASE("Shaders::ShaderBuild::CompilerFailureIsBuildError", "[ShaderBuild]")
{
	// The caller has an error of its own, which a build must neither see nor change.
	FSCWErrorCode::FScope Caller;
	FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, TEXT("caller"));

	FFakeBuildContext Context;

	SECTION("A reported failure is added to the build")
	{
		TestExecuteAndReportShaderCompilerFailure(Context, []
		{
			CHECK_FALSE(FSCWErrorCode::IsSet());
			FSCWErrorCode::Report(FSCWErrorCode::OutOfMemory, TEXT("out of memory in the compiler"));
		});
		REQUIRE(Context.Errors.Num() == 1);
		CHECK(Context.Errors[0].Contains(*WriteToString<16>(TEXT("code "), int32(FSCWErrorCode::OutOfMemory))));
		CHECK(Context.Errors[0].Contains(TEXT("out of memory in the compiler")));
	}

	SECTION("A failure that the compiler recovered from is not")
	{
		TestExecuteAndReportShaderCompilerFailure(Context, []
		{
			FSCWErrorCode::Report(FSCWErrorCode::OutOfMemory);
			FSCWErrorCode::Reset();
		});
		CHECK(Context.Errors.IsEmpty());
	}

	SECTION("A build that reports nothing has no error")
	{
		TestExecuteAndReportShaderCompilerFailure(Context, [] {});
		CHECK(Context.Errors.IsEmpty());
	}

	CHECK(FSCWErrorCode::Get() == FSCWErrorCode::BadInputFile);
	CHECK(FSCWErrorCode::GetInfo() == TEXT("caller"));
}

TEST_CASE("Shaders::ShaderBuild::BuildKeepsCompilerErrorsOfCaller", "[ShaderBuild]")
{
	FFakeShaderFormat ShaderFormat;
	const FName Format(TEXT("FakeA"));
	ShaderFormat.Versions.Add(Format, 7);

	FSCWErrorCode::FScope Caller;
	FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, TEXT("caller"));

	// The context has no constants, so the build fails before it compiles. This is as far as a build gets without a
	// preprocessed job, which only a real shader format can produce.
	const TCHAR* ExpectedError = nullptr;
	auto Build = [&ExpectedError](const DerivedData::IBuildFunction& Function)
	{
		FFakeBuildContext Context;
		Function.Build(Context);
		if (Context.bAsync)
		{
			Context.AsyncBuildEnded->Wait();
		}
		REQUIRE(Context.Errors.Num() == 1);
		CHECK(Context.Errors[0].Contains(ExpectedError));
	};

	SECTION("Single")
	{
		ExpectedError = TEXT("input version");
		TestShaderBuildFunction(ShaderFormat, Format, 7, FGuid(), Build);
	}

	SECTION("Pipeline")
	{
		ExpectedError = TEXT("no stages");
		TestShaderPipelineBuildFunction(ShaderFormat, Format, 7, FGuid(), Build);
	}

	CHECK(FSCWErrorCode::Get() == FSCWErrorCode::BadInputFile);
	CHECK(FSCWErrorCode::GetInfo() == TEXT("caller"));
}

TEST_CASE("Shaders::ShaderBuild::ComposeVersion", "[ShaderBuild]")
{
	const FGuid KindVersion(1, 1, 1, 1);
	const FGuid ModuleVersion(2, 2, 2, 2);
	const FName Format(TEXT("FakeA"));
	const FGuid Base = TestComposeShaderBuildFunctionVersion(KindVersion, ModuleVersion, Format, 7);

	CHECK(Base.IsValid());
	CHECK(TestComposeShaderBuildFunctionVersion(KindVersion, ModuleVersion, Format, 7) == Base);

	CHECK(TestComposeShaderBuildFunctionVersion(KindVersion, ModuleVersion, Format, 8) != Base);
	CHECK(TestComposeShaderBuildFunctionVersion(KindVersion, ModuleVersion, FName(TEXT("FakeB")), 7) != Base);
	CHECK(TestComposeShaderBuildFunctionVersion(KindVersion, FGuid(4, 3, 2, 1), Format, 7) != Base);
	CHECK(TestComposeShaderBuildFunctionVersion(FGuid(4, 3, 2, 1), ModuleVersion, Format, 7) != Base);

}

TEST_CASE("Shaders::ShaderBuild::FunctionName", "[ShaderBuild]")
{
	auto MakeName = [](const TCHAR* Format, EShaderBuildFunction Kind)
	{
		return FString(FUtf8StringView(MakeShaderBuildFunctionName(FName(Format), Kind)));
	};

	CHECK(MakeName(TEXT("PCD3D_SM6"), EShaderBuildFunction::Shader) == TEXT("CompilePCD3DSM6Shader"));
	CHECK(MakeName(TEXT("PCD3D_SM6"), EShaderBuildFunction::Pipeline) == TEXT("CompilePCD3DSM6ShaderPipeline"));
	CHECK(MakeName(TEXT("VVM_1_0"), EShaderBuildFunction::Shader) == TEXT("CompileVVM10Shader"));
	CHECK(MakeName(TEXT("SF_VULKAN_ES3_1_ANDROID"), EShaderBuildFunction::Pipeline) == TEXT("CompileSFVULKANES31ANDROIDShaderPipeline"));

	SECTION("Keeps the casing of the format")
	{
		CHECK(MakeName(TEXT("Pcd3d_Sm6"), EShaderBuildFunction::Shader) == TEXT("CompilePcd3dSm6Shader"));
	}

	SECTION("Is a valid build function name")
	{
		for (const TCHAR* Format : { TEXT("GLSL_150_ES3_1"), TEXT("SF_METAL_SIM"), TEXT("A-b c.d"), TEXT("SF_PS5") })
		{
			for (EShaderBuildFunction Kind : { EShaderBuildFunction::Shader, EShaderBuildFunction::Pipeline })
			{
				for (const TCHAR Char : MakeName(Format, Kind))
				{
					CHECK(((Char >= 'A' && Char <= 'Z') || (Char >= 'a' && Char <= 'z') || (Char >= '0' && Char <= '9')));
				}
			}
		}
	}
}

TEST_CASE("Shaders::ShaderBuild::Version", "[ShaderBuild]")
{
	const FName FakeA(TEXT("FakeA"));
	FFakeShaderFormat ShaderFormat;
	ShaderFormat.Versions.Add(FakeA, 1);
	ShaderFormat.Versions.Add(FName(TEXT("FakeB")), 1);
	const FGuid ModuleVersion(1, 2, 3, 4);

	const FGuid Base = GetFunctionVersion(ShaderFormat, FakeA, 1, ModuleVersion, EShaderBuildFunction::Shader);
	CHECK(Base.IsValid());
	CHECK(GetFunctionVersion(ShaderFormat, FakeA, 1, ModuleVersion, EShaderBuildFunction::Shader) == Base);

	SECTION("Is named for its format")
	{
		TestShaderBuildFunction(ShaderFormat, FakeA, 1, ModuleVersion, [](const DerivedData::IBuildFunction& Function)
		{
			CHECK(FUtf8StringView(Function.GetName()) == UTF8TEXTVIEW("CompileFakeAShader"));
		});
	}

	SECTION("Differs between the shader and pipeline functions")
	{
		TestShaderPipelineBuildFunction(ShaderFormat, FakeA, 1, ModuleVersion, [&Base](const DerivedData::IBuildFunction& Function)
		{
			CHECK(FUtf8StringView(Function.GetName()) == UTF8TEXTVIEW("CompileFakeAShaderPipeline"));
			CHECK(Function.GetVersion() != Base);
		});
	}

	SECTION("Differs between formats with the same version")
	{
		CHECK(GetFunctionVersion(ShaderFormat, FName(TEXT("FakeB")), 1, ModuleVersion, EShaderBuildFunction::Shader) != Base);
	}

	SECTION("Changes with the format version")
	{
		CHECK(GetFunctionVersion(ShaderFormat, FakeA, 2, ModuleVersion, EShaderBuildFunction::Shader) != Base);
	}

	SECTION("Changes with the module version")
	{
		CHECK(GetFunctionVersion(ShaderFormat, FakeA, 1, FGuid(4, 3, 2, 1), EShaderBuildFunction::Shader) != Base);
	}

	SECTION("Uses the format version it was constructed with")
	{
		TestShaderBuildFunction(ShaderFormat, FakeA, 1, ModuleVersion, [&ShaderFormat, &FakeA, &Base](const DerivedData::IBuildFunction& Function)
		{
			ShaderFormat.Versions.Add(FakeA, 3);
			CHECK(Function.GetVersion() == Base);
		});
		CHECK(GetFunctionVersion(ShaderFormat, FakeA, 1, ModuleVersion, EShaderBuildFunction::Shader) == Base);
	}
}

TEST_CASE("Shaders::ShaderBuild::CheckFormat", "[ShaderBuild]")
{
	const FName FakeA(TEXT("FakeA"));
	FFakeShaderFormat ShaderFormat;
	// Differs from the registered version, as it does on a worker for a function registered with the full Metal version.
	ShaderFormat.Versions.Add(FakeA, 1);
	FString Error;

	SECTION("Passes when the host version matches the registered version")
	{
		CHECK(TestCheckShaderBuildFunctionFormat(ShaderFormat, FakeA, 2, FakeA, 2, Error));
	}

	SECTION("Fails when the host version matches only the version of the shader format")
	{
		CHECK_FALSE(TestCheckShaderBuildFunctionFormat(ShaderFormat, FakeA, 2, FakeA, 1, Error));
		CHECK(Error.Contains(TEXT("Mismatched shader version")));
	}

	SECTION("Fails for a job of another format")
	{
		CHECK_FALSE(TestCheckShaderBuildFunctionFormat(ShaderFormat, FakeA, 2, FName(TEXT("FakeB")), 2, Error));
		CHECK(Error.Contains(TEXT("does not match")));
	}
}

TEST_CASE("Shaders::ShaderBuild::Registration", "[ShaderBuild]")
{
	FFakeShaderFormat ShaderFormat;
	ShaderFormat.Versions.Add(FName(TEXT("RegA")), 1);
	ShaderFormat.Versions.Add(FName(TEXT("RegB")), 2);
	const FGuid ModuleVersion(1, 2, 3, 4);

	FShaderBuildFunctions Functions;

	SECTION("Registers a shader and a pipeline function for every format")
	{
		Functions.Register(&ShaderFormat, ModuleVersion);
		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShaderPipeline")));
		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegBShader")));
		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegBShaderPipeline")));

		Functions.Unregister();
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShaderPipeline")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegBShader")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegBShaderPipeline")));
	}

	SECTION("Unregisters when destroyed")
	{
		{
			FShaderBuildFunctions Scoped;
			Scoped.Register(&ShaderFormat, ModuleVersion);
			CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		}
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
	}

	SECTION("Registers nothing for a format that cannot compile binary shaders")
	{
		ShaderFormat.bCanCompileBinaryShaders = false;
		Functions.Register(&ShaderFormat, ModuleVersion);
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegBShader")));
	}

	SECTION("Rejects a format whose name collides with a registered one")
	{
		FFakeShaderFormat Colliding;
		Colliding.Versions.Add(FName(TEXT("Reg_A")), 1);
		Colliding.Versions.Add(FName(TEXT("RegC")), 1);

		Functions.Register(&ShaderFormat, ModuleVersion);
		FShaderBuildFunctions Other;
		{
			// "Reg_A" normalizes to the same name as "RegA", so both of its functions are rejected.
			EXPECT_LOG(LogShaderBuild, Error, TEXT("Build function CompileRegAShader is already registered. Shader formats must have distinct names after normalization."), FExpectedLogCount::AtLeastOnce());
			EXPECT_LOG(LogShaderBuild, Error, TEXT("Build function CompileRegAShaderPipeline is already registered. Shader formats must have distinct names after normalization."), FExpectedLogCount::AtLeastOnce());
			Other.Register(&Colliding, ModuleVersion);
		}

		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegCShader")));
		Other.Unregister();
		// The rejected function did not take the name from the first registration.
		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegCShader")));
	}

	SECTION("Registers a function for every version of a format")
	{
		const FName RegA(TEXT("RegA"));
		const FShaderBuildFunctionFormat Formats[] = { { RegA, 1 }, { RegA, 2 } };
		Functions.Register(&ShaderFormat, ModuleVersion, Formats);
		CHECK(CountRegisteredFunctions(UTF8TEXTVIEW("CompileRegAShader")) == 2);
		CHECK(CountRegisteredFunctions(UTF8TEXTVIEW("CompileRegAShaderPipeline")) == 2);
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegBShader")));

		const DerivedData::IBuildFunctionRegistry& Registry = DerivedData::GetBuild().GetFunctionRegistry();
		for (EShaderBuildFunction Kind : { EShaderBuildFunction::Shader, EShaderBuildFunction::Pipeline })
		{
			const FUtf8SharedString Name = MakeShaderBuildFunctionName(RegA, Kind);
			const FGuid Version1 = GetFunctionVersion(ShaderFormat, RegA, 1, ModuleVersion, Kind);
			const FGuid Version2 = GetFunctionVersion(ShaderFormat, RegA, 2, ModuleVersion, Kind);
			CHECK(Version1 != Version2);

			const DerivedData::IBuildFunction* Function1 = Registry.FindFunction(FUtf8StringView(Name), Version1);
			const DerivedData::IBuildFunction* Function2 = Registry.FindFunction(FUtf8StringView(Name), Version2);
			REQUIRE(Function1);
			REQUIRE(Function2);
			CHECK(Function1->GetVersion() == Version1);
			CHECK(Function2->GetVersion() == Version2);

			// The name is not unique, so a process with both versions cannot create actions for it.
			CHECK_FALSE(Registry.FindFunction(FUtf8StringView(Name)));
			CHECK_FALSE(Registry.FindFunctionVersion(FUtf8StringView(Name)).IsValid());
		}
	}

	SECTION("Registers equal versions of a format once")
	{
		const FShaderBuildFunctionFormat Formats[] = { { FName(TEXT("RegA")), 1 }, { FName(TEXT("RegA")), 1 } };
		Functions.Register(&ShaderFormat, ModuleVersion, Formats);
		CHECK(CountRegisteredFunctions(UTF8TEXTVIEW("CompileRegAShader")) == 1);
		CHECK(CountRegisteredFunctions(UTF8TEXTVIEW("CompileRegAShaderPipeline")) == 1);

		Functions.Unregister();
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
	}

	SECTION("Registers the version of every format from the shader format")
	{
		Functions.Register(&ShaderFormat, ModuleVersion);
		const DerivedData::IBuildFunctionRegistry& Registry = DerivedData::GetBuild().GetFunctionRegistry();
		CHECK(Registry.FindFunctionVersion(UTF8TEXTVIEW("CompileRegBShader")) ==
			GetFunctionVersion(ShaderFormat, FName(TEXT("RegB")), 2, ModuleVersion, EShaderBuildFunction::Shader));
	}

	SECTION("Unregisters every version of a format")
	{
		const FName RegA(TEXT("RegA"));
		const FShaderBuildFunctionFormat Formats[] = { { RegA, 1 }, { RegA, 2 } };
		Functions.Register(&ShaderFormat, ModuleVersion, Formats);
		Functions.Unregister();
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShaderPipeline")));

		const DerivedData::IBuildFunctionRegistry& Registry = DerivedData::GetBuild().GetFunctionRegistry();
		for (uint32 FormatVersion : { 1u, 2u })
		{
			const FGuid Version = GetFunctionVersion(ShaderFormat, RegA, FormatVersion, ModuleVersion, EShaderBuildFunction::Shader);
			CHECK_FALSE(Registry.FindFunction(UTF8TEXTVIEW("CompileRegAShader"), Version));
		}

		// The name was released with its last function, so another format can take it.
		FFakeShaderFormat Colliding;
		Colliding.Versions.Add(FName(TEXT("Reg_A")), 1);
		FShaderBuildFunctions Other;
		Other.Register(&Colliding, ModuleVersion);
		CHECK(CountRegisteredFunctions(UTF8TEXTVIEW("CompileRegAShader")) == 1);
	}

	SECTION("Rejects another version from a format whose name collides with a registered one")
	{
		const FShaderBuildFunctionFormat Formats[] = { { FName(TEXT("RegA")), 1 }, { FName(TEXT("RegA")), 2 } };
		Functions.Register(&ShaderFormat, ModuleVersion, Formats);

		FFakeShaderFormat Colliding;
		const FShaderBuildFunctionFormat CollidingFormats[] = { { FName(TEXT("Reg_A")), 3 } };
		FShaderBuildFunctions Other;
		{
			EXPECT_LOG(LogShaderBuild, Error, TEXT("Build function CompileRegAShader is already registered. Shader formats must have distinct names after normalization."), FExpectedLogCount::AtLeastOnce());
			EXPECT_LOG(LogShaderBuild, Error, TEXT("Build function CompileRegAShaderPipeline is already registered. Shader formats must have distinct names after normalization."), FExpectedLogCount::AtLeastOnce());
			Other.Register(&Colliding, ModuleVersion, CollidingFormats);
		}
		CHECK(CountRegisteredFunctions(UTF8TEXTVIEW("CompileRegAShader")) == 2);
	}
}

TEST_CASE("Shaders::ShaderBuild::StageKey", "[ShaderBuild]")
{
	CHECK(FUtf8StringView(MakeStageKey(SourceKey, 0)) == UTF8TEXTVIEW("Source0"));
	CHECK(FUtf8StringView(MakeStageKey(OutputKey, 12)) == UTF8TEXTVIEW("Output12"));
}

TEST_CASE("Shaders::ShaderBuild::Constants", "[ShaderBuild]")
{
	FShaderCompileJob Job;
	Job.Input.ShaderFormat = FName(TEXT("FakeA"));
	Job.Input.ShaderName = TEXT("TestShader");
	Job.Input.EntryPointName = TEXT("MainPS");
	Job.Input.Hash = FBlake3::HashBuffer("TestHash", 8);

	const FCbObject Constants = WriteConstants(Job, /*FormatVersion*/ 7);

	FShaderCompileJob Read;
	uint32 FormatVersion = 0;
	FString Error;
	REQUIRE(ReadConstants(Constants, Read, FormatVersion, Error));
	CHECK(FormatVersion == 7);
	CHECK(Read.Input.ShaderFormat == Job.Input.ShaderFormat);
	CHECK(Read.Input.ShaderName == Job.Input.ShaderName);
	CHECK(Read.Input.EntryPointName == Job.Input.EntryPointName);
	CHECK(Read.Input.Hash == Job.Input.Hash);

	SECTION("Rejects a missing object")
	{
		FShaderCompileJob Rejected;
		CHECK_FALSE(ReadConstants(FCbObject(), Rejected, FormatVersion, Error));
		CHECK_FALSE(Error.IsEmpty());
	}
}

TEST_CASE("Shaders::ShaderBuild::PipelineConstants", "[ShaderBuild]")
{
	FShaderPipelineCompileJob Job(2);
	for (int32 StageIndex = 0; StageIndex < 2; ++StageIndex)
	{
		FShaderCompileJob& Stage = *Job.StageJobs[StageIndex];
		Stage.Input.ShaderFormat = FName(TEXT("FakeA"));
		Stage.Input.EntryPointName = StageIndex == 0 ? TEXT("MainVS") : TEXT("MainPS");
		Stage.Input.Target.Frequency = StageIndex == 0 ? SF_Vertex : SF_Pixel;
	}

	const FCbObject Constants = WritePipelineConstants(Job, /*FormatVersion*/ 7);

	FString PipelineName;
	uint32 FormatVersion = 0;
	FString Error;
	TUniquePtr<FShaderPipelineCompileJob> Read = ReadPipelineConstants(Constants, PipelineName, FormatVersion, Error);
	REQUIRE(Read);
	CHECK(FormatVersion == 7);
	REQUIRE(Read->StageJobs.Num() == 2);
	CHECK(Read->StageJobs[0]->Input.EntryPointName == TEXT("MainVS"));
	CHECK(Read->StageJobs[0]->Input.bCompilingForShaderPipeline);
	CHECK(Read->StageJobs[1]->Input.EntryPointName == TEXT("MainPS"));
	CHECK(Read->StageJobs[1]->Input.Target.GetFrequency() == SF_Pixel);

	SECTION("Rejects stages of different formats")
	{
		Job.StageJobs[1]->Input.ShaderFormat = FName(TEXT("FakeB"));
		CHECK_FALSE(ReadPipelineConstants(WritePipelineConstants(Job, 7), PipelineName, FormatVersion, Error));
		CHECK(Error.Contains(TEXT("stage 1")));
	}

	SECTION("Rejects a pipeline without stages")
	{
		FShaderPipelineCompileJob Empty(0);
		CHECK_FALSE(ReadPipelineConstants(WritePipelineConstants(Empty, 7), PipelineName, FormatVersion, Error));
		CHECK(Error.Contains(TEXT("no stages")));
	}
}

TEST_CASE("Shaders::ShaderBuild::SharedInputHeader", "[ShaderBuild]")
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	BeginExternalizedSharedInput(Writer, FExternalizedSharedInputHeader::EnvironmentMagic);
	int32 Payload = 12345;
	Writer << Payload;
	FinalizeExternalizedSharedInput(Writer, Bytes, FExternalizedSharedInputHeader::EnvironmentMagic);

	FString Error;
	CHECK(ValidateExternalizedSharedInput(MakeMemoryView(Bytes), FExternalizedSharedInputHeader::EnvironmentMagic, TEXTVIEW("Test"), Error));

	CHECK_FALSE(ValidateExternalizedSharedInput(MakeMemoryView(Bytes), FExternalizedSharedInputHeader::ParameterStructureMagic, TEXTVIEW("Test"), Error));
	CHECK(Error.Contains(TEXT("wrong content")));

	CHECK_FALSE(ValidateExternalizedSharedInput(MakeMemoryView(Bytes).Left(4), FExternalizedSharedInputHeader::EnvironmentMagic, TEXTVIEW("Test"), Error));
	CHECK(Error.Contains(TEXT("smaller")));

	CHECK_FALSE(ValidateExternalizedSharedInput(MakeMemoryView(Bytes).LeftChop(1), FExternalizedSharedInputHeader::EnvironmentMagic, TEXTVIEW("Test"), Error));
	CHECK(Error.Contains(TEXT("truncated")));

	Bytes.Last() ^= 0xff;
	CHECK_FALSE(ValidateExternalizedSharedInput(MakeMemoryView(Bytes), FExternalizedSharedInputHeader::EnvironmentMagic, TEXTVIEW("Test"), Error));
	CHECK(Error.Contains(TEXT("corrupt")));
}

TEST_CASE("Shaders::ShaderBuild::ParameterStructures", "[ShaderBuild]")
{
	FShaderParametersMetadataBuilder InnerBuilder;
	InnerBuilder.AddParam<FVector4f>(TEXT("InnerColor"));
	InnerBuilder.AddParam<float>(TEXT("InnerScale"));
	const FShaderParametersMetadata* Inner = InnerBuilder.Build(FShaderParametersMetadata::EUseCase::ShaderParameterStruct, TEXT("InnerStruct"));

	FShaderParametersMetadataBuilder RootBuilder;
	RootBuilder.AddParam<float>(TEXT("Exposure"));
	RootBuilder.AddNestedStruct(TEXT("Nested"), Inner);
	const FShaderParametersMetadata* Root = RootBuilder.Build(FShaderParametersMetadata::EUseCase::ShaderParameterStruct, TEXT("RootStruct"));

	const FSharedBuffer Blob = WriteParameterStructures(*Root);
	CHECK(WriteParameterStructures(*Root).GetView().EqualBytes(Blob.GetView()));

	FString Error;
	TSharedPtr<const FParameterStructures> Read = FParameterStructures::Read(Blob.GetView(), Error);
	REQUIRE(Read);
	const FShaderParametersMetadata* ReadRoot = Read->GetRoot();
	REQUIRE(ReadRoot);

	CHECK(ReadRoot->GetSize() == Root->GetSize());
	CHECK(FString(ReadRoot->GetStructTypeName()) == FString(Root->GetStructTypeName()));
	REQUIRE(ReadRoot->GetMembers().Num() == 2);
	CHECK(FString(ReadRoot->GetMembers()[0].GetName()) == TEXT("Exposure"));
	CHECK(ReadRoot->GetMembers()[0].GetOffset() == Root->GetMembers()[0].GetOffset());

	const FShaderParametersMetadata* ReadInner = ReadRoot->GetMembers()[1].GetStructMetadata();
	REQUIRE(ReadInner);
	CHECK(ReadInner != Inner);
	REQUIRE(ReadInner->GetMembers().Num() == 2);
	CHECK(FString(ReadInner->GetMembers()[1].GetName()) == TEXT("InnerScale"));
	CHECK(ReadInner->GetSize() == Inner->GetSize());

	SECTION("Rejects corrupt content")
	{
		TArray<uint8> Corrupt(static_cast<const uint8*>(Blob.GetData()), int32(Blob.GetSize()));
		Corrupt.Last() ^= 0xff;
		CHECK_FALSE(FParameterStructures::Read(MakeMemoryView(Corrupt), Error));
		CHECK_FALSE(Error.IsEmpty());
	}

	SECTION("Rejects a reference to a structure that is not earlier in the closure")
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		BeginExternalizedSharedInput(Writer, FExternalizedSharedInputHeader::ParameterStructureMagic);
		int32 NumStructures = 1;
		Writer << NumStructures;
		WriteParameterStructure(Writer, Root, [](FArchive& Ar, const FShaderParametersMetadata* NestedStruct)
		{
			int32 StructIndex = NestedStruct ? 0 : INDEX_NONE;
			Ar << StructIndex;
		});
		FinalizeExternalizedSharedInput(Writer, Bytes, FExternalizedSharedInputHeader::ParameterStructureMagic);

		CHECK_FALSE(FParameterStructures::Read(MakeMemoryView(Bytes), Error));
		CHECK(Error.Contains(TEXT("corrupt")));
	}
}

} // UE::ShaderBuild::Private

#endif // WITH_LOW_LEVEL_TESTS

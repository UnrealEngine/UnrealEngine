// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DerivedDataBuildFunction.h"
#include "DerivedDataBuildFunctionFactory.h"
#include "Features/IModularFeatures.h"
#include "Hash/Blake3.h"
#include "Interfaces/IShaderFormat.h"
#include "Math/Vector4.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderBuildFunction.h"
#include "ShaderBuildSchema.h"
#include "ShaderCompileWorkerUtil.h"
#include "ShaderCompilerJobTypes.h"
#include "ShaderParameterMetadata.h"
#include "ShaderParameterMetadataBuilder.h"
#include "Templates/Function.h"
#include "TestHarness.h"
#include "Tests/WarnFilterScope.h"

namespace UE::ShaderBuild
{

// Defined in ShaderBuildFunction.cpp, which keeps the function types private.
void TestShaderBuildFunction(
	const IShaderFormat& ShaderFormat,
	FName Format,
	const FGuid& ModuleVersion,
	TFunctionRef<void (const DerivedData::IBuildFunction&)> Visitor);
void TestShaderPipelineBuildFunction(
	const IShaderFormat& ShaderFormat,
	FName Format,
	const FGuid& ModuleVersion,
	TFunctionRef<void (const DerivedData::IBuildFunction&)> Visitor);
FGuid TestComposeShaderBuildFunctionVersion(const FGuid& KindVersion, const FGuid& ModuleVersion, FName Format, uint32 FormatVersion);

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

/** Returns whether a build function with the name is registered by a factory, which is where the registry discovers it. */
static bool IsFunctionRegistered(FUtf8StringView Name)
{
	using DerivedData::IBuildFunctionFactory;
	for (IBuildFunctionFactory* Factory : IModularFeatures::Get().GetModularFeatureImplementations<IBuildFunctionFactory>(IBuildFunctionFactory::FeatureName))
	{
		if (FUtf8StringView(Factory->GetFunction().GetName()).Equals(Name, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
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
	FFakeShaderFormat ShaderFormat;
	ShaderFormat.Versions.Add(FName(TEXT("FakeA")), 1);
	ShaderFormat.Versions.Add(FName(TEXT("FakeB")), 2);
	const FGuid ModuleVersion(1, 2, 3, 4);

	auto GetVersion = [&ShaderFormat](FName Format, const FGuid& FunctionModuleVersion)
	{
		FGuid Version;
		TestShaderBuildFunction(ShaderFormat, Format, FunctionModuleVersion,
			[&Version](const DerivedData::IBuildFunction& Function) { Version = Function.GetVersion(); });
		return Version;
	};

	const FGuid Base = GetVersion(FName(TEXT("FakeA")), ModuleVersion);
	CHECK(Base.IsValid());
	CHECK(GetVersion(FName(TEXT("FakeA")), ModuleVersion) == Base);

	SECTION("Is named for its format")
	{
		TestShaderBuildFunction(ShaderFormat, FName(TEXT("FakeA")), ModuleVersion, [](const DerivedData::IBuildFunction& Function)
		{
			CHECK(FUtf8StringView(Function.GetName()) == UTF8TEXTVIEW("CompileFakeAShader"));
		});
	}

	SECTION("Differs between the shader and pipeline functions")
	{
		TestShaderPipelineBuildFunction(ShaderFormat, FName(TEXT("FakeA")), ModuleVersion, [&Base](const DerivedData::IBuildFunction& Function)
		{
			CHECK(FUtf8StringView(Function.GetName()) == UTF8TEXTVIEW("CompileFakeAShaderPipeline"));
			CHECK(Function.GetVersion() != Base);
		});
	}

	SECTION("Differs between formats of one module")
	{
		CHECK(GetVersion(FName(TEXT("FakeB")), ModuleVersion) != Base);
	}

	SECTION("Changes with the version of its format")
	{
		ShaderFormat.Versions.Add(FName(TEXT("FakeA")), 3);
		CHECK(GetVersion(FName(TEXT("FakeA")), ModuleVersion) != Base);
	}

	SECTION("Does not change with the version of another format")
	{
		ShaderFormat.Versions.Add(FName(TEXT("FakeB")), 3);
		CHECK(GetVersion(FName(TEXT("FakeA")), ModuleVersion) == Base);
	}

	SECTION("Does not change with the formats of the module")
	{
		ShaderFormat.Versions.Add(FName(TEXT("FakeC")), 5);
		CHECK(GetVersion(FName(TEXT("FakeA")), ModuleVersion) == Base);
	}

	SECTION("Changes with the module version")
	{
		CHECK(GetVersion(FName(TEXT("FakeA")), FGuid(4, 3, 2, 1)) != Base);
	}

	SECTION("Is composed once")
	{
		TestShaderBuildFunction(ShaderFormat, FName(TEXT("FakeA")), ModuleVersion, [&ShaderFormat, &Base](const DerivedData::IBuildFunction& Function)
		{
			CHECK(Function.GetVersion() == Base);
			ShaderFormat.Versions.Add(FName(TEXT("FakeA")), 3);
			CHECK(Function.GetVersion() == Base);
		});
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
			CHECK_LOG_SCOPE(LogShaderBuild, Error, "Build function CompileRegAShader is already registered. Shader formats must have distinct names after normalization.");
			CHECK_LOG_SCOPE(LogShaderBuild, Error, "Build function CompileRegAShaderPipeline is already registered. Shader formats must have distinct names after normalization.");
			Other.Register(&Colliding, ModuleVersion);
		}

		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegCShader")));
		Other.Unregister();
		// The rejected function did not take the name from the first registration.
		CHECK(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegAShader")));
		CHECK_FALSE(IsFunctionRegistered(UTF8TEXTVIEW("CompileRegCShader")));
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

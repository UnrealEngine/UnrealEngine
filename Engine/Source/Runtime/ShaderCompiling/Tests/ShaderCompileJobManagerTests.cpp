// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ShaderCompileJobManager.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "TestHarness.h"

namespace UE::ShaderCompilingTests
{

class FValidPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FValidPS);
	FValidPS() = default;
	FValidPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}
};
IMPLEMENT_GLOBAL_SHADER(FValidPS, "/ShaderCompilingTests/Valid.usf", "MainPS", SF_Pixel);

class FBrokenPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FBrokenPS);
	FBrokenPS() = default;
	FBrokenPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}
};
IMPLEMENT_GLOBAL_SHADER(FBrokenPS, "/ShaderCompilingTests/Broken.usf", "MainPS", SF_Pixel);

class FMissingIncludePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMissingIncludePS);
	FMissingIncludePS() = default;
	FMissingIncludePS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}
};
IMPLEMENT_GLOBAL_SHADER(FMissingIncludePS, "/ShaderCompilingTests/MissingInclude.usf", "MainPS", SF_Pixel);

class FValidVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FValidVS);
	FValidVS() = default;
	FValidVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}
};
IMPLEMENT_GLOBAL_SHADER(FValidVS, "/ShaderCompilingTests/Valid.usf", "MainVS", SF_Vertex);

IMPLEMENT_SHADERPIPELINE_TYPE_VSPS(GValidPipeline, FValidVS, FValidPS, true);

static const EShaderPlatform GPlatform = SP_PCD3D_SM6;

// The sources live in a directory of their own, so the tests do not depend on what the engine shaders contain
// beyond the platform header every shader has to include.
static void MapTestShaders()
{
	if (AllShaderSourceDirectoryMappings().Contains("/ShaderCompilingTests"))
	{
		return;
	}
	const FString Directory = FPaths::EngineIntermediateDir() / "ShaderCompilingTests";
	IFileManager::Get().MakeDirectory(*Directory, true);
	const TCHAR* Header = TEXT("#include \"/Engine/Public/Platform.ush\"\n");
	verify(FFileHelper::SaveStringToFile(FString(Header)
		+ TEXT("void MainVS(in float4 InPosition : ATTRIBUTE0, out float4 OutPosition : SV_POSITION) { OutPosition = InPosition; }\n")
		+ TEXT("void MainPS(out float4 OutColor : SV_Target0) { OutColor = 1; }\n"), *(Directory / "Valid.usf")));
	verify(FFileHelper::SaveStringToFile(FString(Header) + TEXT("#include \"/ShaderCompilingTests/Missing.ush\"\n"), *(Directory / "MissingInclude.usf")));
	verify(FFileHelper::SaveStringToFile(FString(Header) + TEXT("void MainPS(out float4 OutColor : SV_Target0) { OutColor = Undeclared; }\n"), *(Directory / "Broken.usf")));
	AddShaderSourceDirectoryMapping("/ShaderCompilingTests", Directory);
}

// A manager that keeps the finished jobs instead of building shader maps from them.
class FTestManager : public FShaderCompileJobManager
{
public:
	FTestManager()
	{
		MapTestShaders();
	}

	// The part of GlobalBeginCompileShader a global shader without parameters needs.
	static void FillInput(FShaderCompilerInput& Input, const FShaderType& Type)
	{
		Input.Target = FShaderTarget(Type.GetFrequency(), GPlatform);
		Input.ShaderPlatformName = FDataDrivenShaderPlatformInfo::GetName(GPlatform);
		Input.ShaderFormat = LegacyShaderPlatformToShaderFormat(GPlatform);
		Input.VirtualSourceFilePath = Type.GetShaderFilename();
		Input.EntryPointName = Type.GetFunctionName();
		Input.ShaderName = Type.GetName();
		Input.DebugGroupName = Type.GetName();
		Input.Environment.CompilerFlags.Add(CFLAG_HLSL2021);
		SET_SHADER_DEFINE(Input.Environment, PIXELSHADER, Type.GetFrequency() == SF_Pixel);
		SET_SHADER_DEFINE(Input.Environment, VERTEXSHADER, Type.GetFrequency() == SF_Vertex);
		SET_SHADER_DEFINE(Input.Environment, COMPILER_DEFINE, TEXT("#define"));
		GetTargetPlatformManagerRef().FindShaderFormat(Input.ShaderFormat)->ModifyShaderCompilerInput(Input);
	}

	FShaderCommonCompileJobPtr Prepare(uint32 Id, const FShaderType& Type, EShaderCompileJobPriority Priority = EShaderCompileJobPriority::Normal)
	{
		FShaderCompileJob* Job = PrepareShaderCompileJob(Id, FShaderCompileJobKey(&Type, GPlatform), Priority);
		REQUIRE(Job != nullptr);
		FillInput(Job->Input, Type);
		return Job;
	}

	FShaderCommonCompileJobPtr Prepare(uint32 Id, const FShaderPipelineType& Pipeline)
	{
		FShaderPipelineCompileJob* Job = PreparePipelineCompileJob(Id, FShaderPipelineCompileJobKey(&Pipeline, GPlatform), EShaderCompileJobPriority::Normal);
		REQUIRE(Job != nullptr);
		for (int32 Stage = 0; Stage < Job->StageJobs.Num(); ++Stage)
		{
			FillInput(Job->StageJobs[Stage]->Input, *Pipeline.GetStages()[Stage]);
		}
		return Job;
	}

	FShaderCommonCompileJobPtr Submit(FShaderCommonCompileJobPtr Job)
	{
		TArray<FShaderCommonCompileJobPtr> Jobs = { Job };
		SubmitJobs(Jobs, FString());
		return Job;
	}

	FShaderCommonCompileJobPtr Submit(uint32 Id, const FShaderType& Type)
	{
		return Submit(Prepare(Id, Type));
	}

	TArray<FShaderCommonCompileJobPtr> Finished;

private:
	virtual void ProcessCompiledShaderMaps(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, float) override
	{
		for (TPair<int32, FShaderMapFinalizeResults>& Pair : CompiledShaderMaps)
		{
			if (!Pair.Value.bSkipResultProcessing)
			{
				Finished.Append(Pair.Value.FinishedJobs);
			}
		}
		CompiledShaderMaps.Empty();
	}
};

// A worker thread lowers the count just after it hands the last job of a shader map back.
static int32 GetSettledNumOutstandingJobs(const FShaderCompileJobManager& Manager)
{
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	while (Manager.GetNumOutstandingJobs() > 0 && FPlatformTime::Seconds() < Deadline)
	{
		FPlatformProcess::SleepNoStats(0.001f);
	}
	return Manager.GetNumOutstandingJobs();
}

static const FShaderCompilerOutput& GetOutput(const FShaderCommonCompileJobPtr& Job)
{
	return Job->GetSingleShaderJob()->Output;
}

static EShaderCompileJobCompletionMethod GetMethod(const FShaderCommonCompileJobPtr& Job)
{
	return Job->JobStatusPtr->GetCompletionMethod();
}

static std::string GetErrors(const FShaderCommonCompileJobPtr& Job)
{
	FString Errors;
	for (const FShaderCompilerError& Error : GetOutput(Job).Errors)
	{
		Errors += Error.GetErrorStringWithLineMarker() + TEXT("\n");
	}
	return TCHAR_TO_UTF8(*Errors);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::Global", "[ShaderCompiling]")
{
	CHECK(GShaderCompileJobManager == nullptr);
	{
		FTestManager Manager;
		CHECK(GShaderCompileJobManager == &Manager);
		CHECK(!Manager.IsShaderCompilationSkipped());
		CHECK(Manager.GetNumOutstandingJobs() == 0);
	}
	CHECK(GShaderCompileJobManager == nullptr);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::FinishCompilation", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(1, FValidPS::GetStaticType());
	CHECK(Manager.IsCompilingShaderMap(1));

	Manager.FinishCompilation(TEXT("Test"), { 1 });
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(Manager.Finished[0] == Job);
	INFO(GetErrors(Job));
	CHECK(Job->bSucceeded);
	CHECK(Job->GetStatus() == EShaderCompileJobStatus::Completed);
	CHECK(GetOutput(Job).ShaderCode.GetShaderCodeSize() > 0);
	CHECK(GetOutput(Job).Errors.Num() == 0);
	CHECK(!Manager.IsCompilingShaderMap(1));
	CHECK(GetSettledNumOutstandingJobs(Manager) == 0);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::FinishCompilationOfOneMap", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr First = Manager.Submit(1, FValidPS::GetStaticType());
	const FShaderCommonCompileJobPtr Second = Manager.Submit(2, FBrokenPS::GetStaticType());

	Manager.FinishCompilation(nullptr, { 1 });
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(Manager.Finished[0] == First);
	CHECK(Manager.IsCompilingShaderMap(2));

	Manager.FinishAllCompilation();
	CHECK(Manager.Finished.Num() == 2);
	CHECK(!Manager.IsCompilingShaderMap(2));
}

TEST_CASE("Shaders::ShaderCompiling::Manager::FailedJob", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(1, FBrokenPS::GetStaticType());

	Manager.FinishCompilation(nullptr, { 1 });
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(!Job->bSucceeded);
	REQUIRE(GetOutput(Job).Errors.Num() > 0);
	CHECK(GetOutput(Job).Errors[0].StrippedErrorMessage.Contains(TEXT("Undeclared")));
}

TEST_CASE("Shaders::ShaderCompiling::Manager::SameInputCompilesOnce", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr First = Manager.Submit(1, FValidPS::GetStaticType());
	Manager.FinishCompilation(nullptr, { 1 });
	const FShaderCommonCompileJobPtr Second = Manager.Submit(2, FValidPS::GetStaticType());
	Manager.FinishCompilation(nullptr, { 2 });

	REQUIRE(Manager.Finished.Num() == 2);
	CHECK(First->JobStatusPtr->GetCompletionMethod() == EShaderCompileJobCompletionMethod::LocalExecution);
	CHECK(Second->JobStatusPtr->GetCompletionMethod() == EShaderCompileJobCompletionMethod::CacheHit);
	CHECK(Second->bSucceeded);
	CHECK(GetOutput(Second).OutputHash == GetOutput(First).OutputHash);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::CancelCompilation", "[ShaderCompiling]")
{
	FTestManager Manager;
	Manager.Submit(1, FValidPS::GetStaticType());
	Manager.CancelCompilation(nullptr, { 1 });
	CHECK(!Manager.IsCompilingShaderMap(1));

	Manager.FinishAllCompilation();
	CHECK(Manager.Finished.Num() == 0);
	CHECK(GetSettledNumOutstandingJobs(Manager) == 0);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::ProcessAsyncResults", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(1, FValidPS::GetStaticType());

	const double Deadline = FPlatformTime::Seconds() + 60.0;
	while (Manager.Finished.IsEmpty() && FPlatformTime::Seconds() < Deadline)
	{
		Manager.ProcessAsyncResults(false, false);
		FPlatformProcess::SleepNoStats(0.001f);
	}
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(Job->bSucceeded);
	CHECK(!Manager.IsCompilingShaderMap(1));
}

TEST_CASE("Shaders::ShaderCompiling::Manager::SkipShaderCompilation", "[ShaderCompiling]")
{
	FTestManager Manager;
	Manager.SkipShaderCompilation(true);
	CHECK(Manager.IsShaderCompilationSkipped());
	Manager.SkipShaderCompilation(false);
	CHECK(!Manager.IsShaderCompilationSkipped());
}

TEST_CASE("Shaders::ShaderCompiling::Manager::JobCounts", "[ShaderCompiling]")
{
	FTestManager Manager;
	CHECK(!Manager.HasShaderJobs());
	CHECK(!Manager.IsCompiling());

	Manager.SetExternalJobs(3);
	CHECK(Manager.GetNumRemainingJobs() == 3);
	CHECK(Manager.IsCompiling());
	Manager.SetExternalJobs(0);

	Manager.Submit(1, FValidPS::GetStaticType());
	Manager.Submit(2, FBrokenPS::GetStaticType());
	CHECK(Manager.HasShaderJobs());
	CHECK(Manager.IsCompiling());

	Manager.FinishAllCompilation();
	CHECK(GetSettledNumOutstandingJobs(Manager) == 0);
	CHECK(Manager.GetNumPendingJobs() == 0);
	CHECK(!Manager.HasShaderJobs());
	CHECK(!Manager.IsCompiling());
}

TEST_CASE("Shaders::ShaderCompiling::Manager::Priority", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(Manager.Prepare(1, FValidPS::GetStaticType(), EShaderCompileJobPriority::High));
	CHECK(Job->Priority == EShaderCompileJobPriority::High);

	Manager.FinishCompilation(nullptr, { 1 });
	CHECK(Job->bSucceeded);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::SameInputInFlightCompilesOnce", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr First = Manager.Submit(1, FValidPS::GetStaticType());
	const FShaderCommonCompileJobPtr Second = Manager.Submit(2, FValidPS::GetStaticType());
	Manager.FinishAllCompilation();

	REQUIRE(Manager.Finished.Num() == 2);
	const bool bFirstCompiled = GetMethod(First) == EShaderCompileJobCompletionMethod::LocalExecution;
	CHECK(GetMethod(bFirstCompiled ? First : Second) == EShaderCompileJobCompletionMethod::LocalExecution);
	// A duplicate while the other is in flight, a cache hit if it already finished.
	CHECK(GetMethod(bFirstCompiled ? Second : First) != EShaderCompileJobCompletionMethod::LocalExecution);
	CHECK(First->bSucceeded);
	CHECK(Second->bSucceeded);
	CHECK(GetOutput(Second).OutputHash == GetOutput(First).OutputHash);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::PreprocessFailure", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(1, FMissingIncludePS::GetStaticType());

	Manager.FinishCompilation(nullptr, { 1 });
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(GetMethod(Job) == EShaderCompileJobCompletionMethod::PreprocessFailure);
	CHECK(!Job->bSucceeded);
	CHECK(GetOutput(Job).Errors.Num() > 0);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::PreprocessOnly", "[ShaderCompiling]")
{
	IConsoleVariable* PreprocessOnly = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ShaderCompiler.PreprocessOnly"));
	REQUIRE(PreprocessOnly != nullptr);
	PreprocessOnly->Set(true);
	ON_SCOPE_EXIT { PreprocessOnly->Set(false); };

	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(1, FValidPS::GetStaticType());

	Manager.FinishCompilation(nullptr, { 1 });
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(GetMethod(Job) == EShaderCompileJobCompletionMethod::Skipped);
	CHECK(GetOutput(Job).ShaderCode.GetShaderCodeSize() == 0);
	CHECK(GetOutput(Job).Errors.Num() == 0);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::Pipeline", "[ShaderCompiling]")
{
	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Submit(Manager.Prepare(1, GValidPipeline));

	Manager.FinishCompilation(nullptr, { 1 });
	REQUIRE(Manager.Finished.Num() == 1);
	CHECK(Manager.Finished[0] == Job);
	CHECK(Job->bSucceeded);

	const FShaderPipelineCompileJob* Pipeline = Job->GetShaderPipelineJob();
	REQUIRE(Pipeline != nullptr);
	REQUIRE(Pipeline->StageJobs.Num() == 2);
	for (const TRefCountPtr<FShaderCompileJob>& Stage : Pipeline->StageJobs)
	{
		CHECK(Stage->bSucceeded);
		CHECK(Stage->Output.ShaderCode.GetShaderCodeSize() > 0);
	}
}

TEST_CASE("Shaders::ShaderCompiling::Manager::DumpDebugInfo", "[ShaderCompiling]")
{
	const FString Directory = FPaths::EngineIntermediateDir() / "ShaderCompilingTests" / "DebugInfo";
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	IFileManager::Get().MakeDirectory(*Directory, true);

	FTestManager Manager;
	const FShaderCommonCompileJobPtr Job = Manager.Prepare(1, FValidPS::GetStaticType());
	Job->GetSingleShaderJob()->Input.DumpDebugInfoPath = Directory;
	Manager.Submit(Job);

	Manager.FinishCompilation(nullptr, { 1 });
	CHECK(Job->bSucceeded);
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *Directory, TEXT(".usf"));
	CHECK(Files.Num() > 0);
}

TEST_CASE("Shaders::ShaderCompiling::Manager::Stats", "[ShaderCompiling]")
{
	FTestManager Manager;
	FShaderCompilerStats Before;
	Manager.GetLocalStats(Before);

	Manager.Submit(1, FValidPS::GetStaticType());
	Manager.FinishCompilation(nullptr, { 1 });

	FShaderCompilerStats After;
	Manager.GetLocalStats(After);
	CHECK(After.GetTotalShadersCompiled() == Before.GetTotalShadersCompiled() + 1);
	Manager.PrintStats();
}

} // namespace UE::ShaderCompilingTests

#endif // WITH_LOW_LEVEL_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The global shader entry points are editor code. The editor tests them on its own global shader map:
// Automation RunTests Shaders.ShaderCompiling.Global
// ShaderCompilingTests built with -CompileAgainstEditor tests them without Engine or an RHI, on the global shaders it links.
#define UE_SHADERCOMPILINGTESTS_OWN_PROCESS (WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION)
#if WITH_EDITOR && (WITH_DEV_AUTOMATION_TESTS || UE_SHADERCOMPILINGTESTS_OWN_PROCESS)

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "GlobalShaderMapCompiling.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "ShaderCompileJobManager.h"
#include "ShaderGenerationUtil.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::ShaderCompilingTests
{

#if UE_SHADERCOMPILINGTESTS_OWN_PROCESS

// No RHI picks a platform here, and the shaders of the RHI's platform would be created on it.
static const EShaderPlatform GPlatform = SP_PCD3D_SM6;

// Stands in for the engine's manager: finished global shaders go into the global shader map.
class FScopedManager final : public FShaderCompileJobManager
{
	virtual void ProcessCompiledShaderMaps(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, float) override
	{
		if (FShaderMapFinalizeResults* Results = CompiledShaderMaps.Find(GlobalShaderMapId))
		{
			ProcessCompiledGlobalShaders(Results->FinishedJobs);
			FScopeLock Lock(&CompileQueueSection);
			for (FShaderCommonCompileJobPtr& Job : Results->FinishedJobs)
			{
				ReleaseJob(Job);
			}
		}
		CompiledShaderMaps.Empty();
	}
};

#else

static const EShaderPlatform& GPlatform = GMaxRHIShaderPlatform;

struct FScopedManager
{
	FScopedManager() {}
};

#endif // UE_SHADERCOMPILINGTESTS_OWN_PROCESS

static FGlobalShaderMap* GetCompiledMap()
{
	CompileGlobalShaderMap(GPlatform, nullptr, false);
	GShaderCompileJobManager->FinishCompilation(TEXT("Global"), { GlobalShaderMapId });
	return GetGlobalShaderMap(GPlatform);
}

// Any pixel shader the process already has: a type of our own would end up in every editor's global shader map.
static FGlobalShaderType* FindCompiledType(const FGlobalShaderMap& Map)
{
	for (FShaderType* Type : FShaderType::GetSortedTypes(FShaderType::EShaderTypeForDynamicCast::Global))
	{
		if (Type->GetFrequency() == SF_Pixel && Map.HasShader(Type, 0))
		{
			return Type->GetGlobalShaderType();
		}
	}
	return nullptr;
}

TEST_CASE_NAMED(FGlobalCompileGlobalShaderMapTest, "Shaders::ShaderCompiling::Global::CompileGlobalShaderMap", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	FGlobalShaderMap* Map = GetCompiledMap();
	REQUIRE(Map != nullptr);

	FString FailureReason;
	const bool bComplete = IsGlobalShaderMapComplete(nullptr, Map, GPlatform, &FailureReason);
	INFO(FailureReason);
	CHECK(bComplete);
	CHECK(FindCompiledType(*Map) != nullptr);
	CHECK(!GShaderCompileJobManager->IsCompilingShaderMap(GlobalShaderMapId));
}

TEST_CASE_NAMED(FGlobalBeginCompileShaderTest, "Shaders::ShaderCompiling::Global::BeginCompileShader", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	FGlobalShaderMap* Map = GetCompiledMap();
	FGlobalShaderType* Type = FindCompiledType(*Map);
	REQUIRE(Type != nullptr);

	FlushRenderingCommands();
	Map->RemoveShaderTypePermutation(Type, 0);

	TArray<FShaderCommonCompileJobPtr> Jobs;
	FGlobalShaderTypeCompiler::BeginCompileShader(Type, 0, GPlatform, Map->GetFirstSection()->GetPermutationFlags(), Jobs);
	REQUIRE(Jobs.Num() == 1);

	const FShaderCompileJob* Job = Jobs[0]->GetSingleShaderJob();
	REQUIRE(Job != nullptr);
	CHECK(Job->bIsGlobalShader);
	CHECK(Job->Input.Target.GetPlatform() == GPlatform);
	CHECK(Job->Input.Target.GetFrequency() == SF_Pixel);
	CHECK(Job->Input.ShaderFormat == LegacyShaderPlatformToShaderFormat(GPlatform));
	CHECK(Job->Input.VirtualSourceFilePath == Type->GetShaderFilename());
	CHECK(Job->Input.EntryPointName == Type->GetFunctionName());
	CHECK(Job->Input.DebugGroupName.StartsWith(TEXT("Global")));

	GShaderCompileJobManager->SubmitJobs(Jobs, "Globals");
	GShaderCompileJobManager->FinishCompilation(TEXT("Global"), { GlobalShaderMapId });
	CHECK(Jobs[0]->bSucceeded);
	CHECK(Map->HasShader(Type, 0));
}

TEST_CASE_NAMED(FGlobalRecompileTest, "Shaders::ShaderCompiling::Global::Recompile", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	FGlobalShaderMap* Map = GetCompiledMap();
	FGlobalShaderType* Type = FindCompiledType(*Map);
	REQUIRE(Type != nullptr);

	BeginRecompileGlobalShaders({ Type }, {}, GPlatform);
	FinishRecompileGlobalShaders();

	CHECK(GetGlobalShaderMap(GPlatform) == Map);
	CHECK(Map->HasShader(Type, 0));
	CHECK(IsGlobalShaderMapComplete(nullptr, Map, GPlatform));
	CHECK(!GShaderCompileJobManager->IsCompilingShaderMap(GlobalShaderMapId));
}

TEST_CASE_NAMED(FGlobalRemoteRecompileTest, "Shaders::ShaderCompiling::Global::RemoteRecompile", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	FGlobalShaderType* Type = FindCompiledType(*GetCompiledMap());
	REQUIRE(Type != nullptr);

	TArray<uint8> Data;
	CompileGlobalShaderMapForRemote({ Type }, {}, GPlatform, nullptr, nullptr, &Data);
	REQUIRE(Data.Num() > 1);

	FMemoryReader Reader(Data, true);
	FNameAsStringProxyArchive Ar(Reader);
	uint8 bIsValid = 0;
	Ar << bIsValid;
	REQUIRE(bIsValid == 1);

	FGlobalShaderMap Loaded(GPlatform);
	Loaded.LoadFromGlobalArchive(Ar);
	CHECK(Loaded.HasShader(Type, 0));
	CHECK(IsGlobalShaderMapComplete(nullptr, &Loaded, GPlatform));
}

TEST_CASE_NAMED(FGlobalSaveGlobalShaderFileTest, "Shaders::ShaderCompiling::Global::SaveGlobalShaderFile", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	GetCompiledMap();
	const FString File = SaveGlobalShaderFile(GPlatform, FPaths::EngineIntermediateDir() / "ShaderCompilingTests");
	CHECK(IFileManager::Get().FileSize(*File) > 0);
}

TEST_CASE_NAMED(FGlobalMapKeyTest, "Shaders::ShaderCompiling::Global::MapKey", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	FGlobalShaderType* Type = FindCompiledType(*GetCompiledMap());
	REQUIRE(Type != nullptr);

	const FGlobalShaderMapId Id(GPlatform, nullptr);
	const TArray<FShaderTypeDependency>* Dependencies = Id.GetShaderFilenameToDependeciesMap().Find(Type->GetShaderFilename());
	REQUIRE(Dependencies != nullptr);

	const FUtf8String Key = GetGlobalShaderMapKeyString(Id, GPlatform, *Dependencies);
	CHECK(Key.StartsWith(UTF8TEXT("GSM_")));
	CHECK(Key == GetGlobalShaderMapKeyString(FGlobalShaderMapId(GPlatform, nullptr), GPlatform, *Dependencies));
}

TEST_CASE_NAMED(FGlobalGenerateBrdfHeadersTest, "Shaders::ShaderCompiling::Global::GenerateBrdfHeaders", "[EditorContext][EngineFilter]")
{
	FScopedManager Manager;
	FShaderCompileUtilities::GenerateBrdfHeaders(GPlatform);
	const FString Header = FPaths::ProjectIntermediateDir() / "ShaderAutogen" / FDataDrivenShaderPlatformInfo::GetName(GPlatform).ToString() / "AutogenShaderHeaders.ush";
	CHECK(IFileManager::Get().FileSize(*Header) > 0);
}

} // namespace UE::ShaderCompilingTests

#endif // WITH_EDITOR && (WITH_DEV_AUTOMATION_TESTS || UE_SHADERCOMPILINGTESTS_OWN_PROCESS)
#undef UE_SHADERCOMPILINGTESTS_OWN_PROCESS

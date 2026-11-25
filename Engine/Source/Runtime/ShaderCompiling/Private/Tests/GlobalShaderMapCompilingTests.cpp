// Copyright Epic Games, Inc. All Rights Reserved.

// The global shader entry points are editor code that needs a started engine, so they are tested inside the editor
// on its own global shader map: Automation RunTests Shaders.ShaderCompiling.Global
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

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

static FGlobalShaderMap* GetCompiledMap()
{
	CompileGlobalShaderMap(GMaxRHIShaderPlatform, nullptr, false);
	GShaderCompileJobManager->FinishCompilation(TEXT("Global"), { GlobalShaderMapId });
	return GetGlobalShaderMap(GMaxRHIShaderPlatform);
}

// Any pixel shader the editor already has: a type of our own would end up in every editor's global shader map.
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
	FGlobalShaderMap* Map = GetCompiledMap();
	REQUIRE(Map != nullptr);

	FString FailureReason;
	const bool bComplete = IsGlobalShaderMapComplete(nullptr, Map, GMaxRHIShaderPlatform, &FailureReason);
	INFO(FailureReason);
	CHECK(bComplete);
	CHECK(FindCompiledType(*Map) != nullptr);
	CHECK(!GShaderCompileJobManager->IsCompilingShaderMap(GlobalShaderMapId));
}

TEST_CASE_NAMED(FGlobalBeginCompileShaderTest, "Shaders::ShaderCompiling::Global::BeginCompileShader", "[EditorContext][EngineFilter]")
{
	FGlobalShaderMap* Map = GetCompiledMap();
	FGlobalShaderType* Type = FindCompiledType(*Map);
	REQUIRE(Type != nullptr);

	FlushRenderingCommands();
	Map->RemoveShaderTypePermutation(Type, 0);

	TArray<FShaderCommonCompileJobPtr> Jobs;
	FGlobalShaderTypeCompiler::BeginCompileShader(Type, 0, GMaxRHIShaderPlatform, Map->GetFirstSection()->GetPermutationFlags(), Jobs);
	REQUIRE(Jobs.Num() == 1);

	const FShaderCompileJob* Job = Jobs[0]->GetSingleShaderJob();
	REQUIRE(Job != nullptr);
	CHECK(Job->bIsGlobalShader);
	CHECK(Job->Input.Target.GetPlatform() == GMaxRHIShaderPlatform);
	CHECK(Job->Input.Target.GetFrequency() == SF_Pixel);
	CHECK(Job->Input.ShaderFormat == LegacyShaderPlatformToShaderFormat(GMaxRHIShaderPlatform));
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
	FGlobalShaderMap* Map = GetCompiledMap();
	FGlobalShaderType* Type = FindCompiledType(*Map);
	REQUIRE(Type != nullptr);

	BeginRecompileGlobalShaders({ Type }, {}, GMaxRHIShaderPlatform);
	FinishRecompileGlobalShaders();

	CHECK(GetGlobalShaderMap(GMaxRHIShaderPlatform) == Map);
	CHECK(Map->HasShader(Type, 0));
	CHECK(IsGlobalShaderMapComplete(nullptr, Map, GMaxRHIShaderPlatform));
	CHECK(!GShaderCompileJobManager->IsCompilingShaderMap(GlobalShaderMapId));
}

TEST_CASE_NAMED(FGlobalRemoteRecompileTest, "Shaders::ShaderCompiling::Global::RemoteRecompile", "[EditorContext][EngineFilter]")
{
	FGlobalShaderType* Type = FindCompiledType(*GetCompiledMap());
	REQUIRE(Type != nullptr);

	TArray<uint8> Data;
	CompileGlobalShaderMapForRemote({ Type }, {}, GMaxRHIShaderPlatform, nullptr, nullptr, &Data);
	REQUIRE(Data.Num() > 1);

	FMemoryReader Reader(Data, true);
	FNameAsStringProxyArchive Ar(Reader);
	uint8 bIsValid = 0;
	Ar << bIsValid;
	REQUIRE(bIsValid == 1);

	FGlobalShaderMap Loaded(GMaxRHIShaderPlatform);
	Loaded.LoadFromGlobalArchive(Ar);
	CHECK(Loaded.HasShader(Type, 0));
	CHECK(IsGlobalShaderMapComplete(nullptr, &Loaded, GMaxRHIShaderPlatform));
}

TEST_CASE_NAMED(FGlobalSaveGlobalShaderFileTest, "Shaders::ShaderCompiling::Global::SaveGlobalShaderFile", "[EditorContext][EngineFilter]")
{
	GetCompiledMap();
	const FString File = SaveGlobalShaderFile(GMaxRHIShaderPlatform, FPaths::EngineIntermediateDir() / "ShaderCompilingTests");
	CHECK(IFileManager::Get().FileSize(*File) > 0);
}

TEST_CASE_NAMED(FGlobalMapKeyTest, "Shaders::ShaderCompiling::Global::MapKey", "[EditorContext][EngineFilter]")
{
	FGlobalShaderType* Type = FindCompiledType(*GetCompiledMap());
	REQUIRE(Type != nullptr);

	const FGlobalShaderMapId Id(GMaxRHIShaderPlatform, nullptr);
	const TArray<FShaderTypeDependency>* Dependencies = Id.GetShaderFilenameToDependeciesMap().Find(Type->GetShaderFilename());
	REQUIRE(Dependencies != nullptr);

	const FUtf8String Key = GetGlobalShaderMapKeyString(Id, GMaxRHIShaderPlatform, *Dependencies);
	CHECK(Key.StartsWith(UTF8TEXT("GSM_")));
	CHECK(Key == GetGlobalShaderMapKeyString(FGlobalShaderMapId(GMaxRHIShaderPlatform, nullptr), GMaxRHIShaderPlatform, *Dependencies));
}

TEST_CASE_NAMED(FGlobalGenerateBrdfHeadersTest, "Shaders::ShaderCompiling::Global::GenerateBrdfHeaders", "[EditorContext][EngineFilter]")
{
	FShaderCompileUtilities::GenerateBrdfHeaders(GMaxRHIShaderPlatform);
	const FString Header = FPaths::ProjectIntermediateDir() / "ShaderAutogen" / FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform).ToString() / "AutogenShaderHeaders.ush";
	CHECK(IFileManager::Get().FileSize(*Header) > 0);
}

} // namespace UE::ShaderCompilingTests

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

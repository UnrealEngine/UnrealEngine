// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The material shader compile job manager without Engine. Finalizing a material's shader map needs a material with a
// translated shader map; editor runs that compile materials cover it.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "GlobalShader.h"
#include "GlobalShaderMapCompiling.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialShaderCompileJobManager.h"
#include "TestHarness.h"

namespace UE::MaterialBuild::Tests
{

// No RHI picks a platform here, and the shaders of the RHI's platform would be created on it.
static const EShaderPlatform GPlatform = SP_PCD3D_SM6;

// Counts the hooks a host overrides, and opens the finalize step to the tests.
class FTestManager final : public FMaterialShaderCompileJobManager
{
public:
	int32 NumMaterialUpdates = 0;
	int32 NumGlobalShaderUpdates = 0;

	void Process(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps)
	{
		ProcessCompiledShaderMaps(CompiledShaderMaps, 1.0f);
	}

	const TCHAR* GetName(int32 ShaderMapId, bool& bOutSpecialEngineMaterial) const
	{
		return GetCompilingShaderMapName(ShaderMapId, bOutSpecialEngineMaterial);
	}

	FShaderCommonCompileJobPtr Prepare(uint32 ShaderMapId, const FShaderType& Type)
	{
		FShaderCompileJob* Job = PrepareShaderCompileJob(ShaderMapId, FShaderCompileJobKey(&Type, GPlatform), EShaderCompileJobPriority::Normal);
		REQUIRE(Job != nullptr);
		return Job;
	}

private:
	virtual void OnMaterialShaderMapsUpdated(TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>>& MaterialsToUpdate) override
	{
		++NumMaterialUpdates;
		ApplyMaterialShaderMaps(MaterialsToUpdate, 0);
	}

	virtual void OnGlobalShadersCompiled() override
	{
		++NumGlobalShaderUpdates;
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

static const FShaderType* FindGlobalPixelShaderType()
{
	for (FShaderType* Type : FShaderType::GetSortedTypes(FShaderType::EShaderTypeForDynamicCast::Global))
	{
		if (Type->GetFrequency() == SF_Pixel)
		{
			return Type;
		}
	}
	return nullptr;
}

TEST_CASE("MaterialBuild::MaterialShaderCompileJobManager::CompilesGlobalShaderMap", "[MaterialBuild][ShaderCompileJobManager]")
{
	FTestManager Manager;
	CompileGlobalShaderMap(GPlatform, nullptr, false);
	Manager.FinishCompilation(TEXT("Global"), { GlobalShaderMapId });

	FGlobalShaderMap* Map = GetGlobalShaderMap(GPlatform);
	REQUIRE(Map != nullptr);
	FString FailureReason;
	const bool bComplete = IsGlobalShaderMapComplete(nullptr, Map, GPlatform, &FailureReason);
	INFO(TCHAR_TO_UTF8(*FailureReason));
	CHECK(bComplete);
	CHECK(Manager.NumGlobalShaderUpdates > 0);
	CHECK(Manager.NumMaterialUpdates == 0);
	CHECK(!Manager.IsCompilingShaderMap(GlobalShaderMapId));
	CHECK(GetSettledNumOutstandingJobs(Manager) == 0);
}

TEST_CASE("MaterialBuild::MaterialShaderCompileJobManager::ResultsWithoutMaterialAreReleased", "[MaterialBuild][ShaderCompileJobManager]")
{
	const FShaderType* Type = FindGlobalPixelShaderType();
	REQUIRE(Type != nullptr);

	// No material is compiling these ids, and the skipped result is dropped whatever its id.
	const int32 UnknownId = 0x7FFF0001;
	const int32 SkippedId = 0x7FFF0002;
	FTestManager Manager;
	TMap<int32, FShaderMapFinalizeResults> CompiledShaderMaps;
	CompiledShaderMaps.Add(UnknownId).FinishedJobs.Add(Manager.Prepare(UnknownId, *Type));
	FShaderMapFinalizeResults& Skipped = CompiledShaderMaps.Add(SkippedId);
	Skipped.bSkipResultProcessing = true;
	Skipped.FinishedJobs.Add(Manager.Prepare(SkippedId, *Type));

	Manager.Process(CompiledShaderMaps);

	CHECK(CompiledShaderMaps.IsEmpty());
	CHECK(Manager.NumMaterialUpdates == 0);
	CHECK(Manager.NumGlobalShaderUpdates == 0);

	bool bSpecialEngineMaterial = false;
	CHECK(Manager.GetName(UnknownId, bSpecialEngineMaterial) == nullptr);
	CHECK(!bSpecialEngineMaterial);
}

} // namespace UE::MaterialBuild::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

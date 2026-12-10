// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Baking/AOBakeGPU.h"
#include "Baking/CurvatureBakeGPU.h"
#include "Baking/GraphStepsPrivate.h"
#include "Baking/HeadBakeSettings.h"
#include "Baking/HeadLightingCache.h"
#include "Baking/LayerStackGPU.h"
#include "Baking/LayerStackGPUPrivate.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Algo/Count.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIShaderPlatform.h"
#include "RHIStrings.h"
#include "Stylization/BaseStylizationSettings.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ResourceSource.h"
#include "Stylization/FNv1Reprojection.h"
#include "Stylization/LipCoverage.h"
#include "Stylization/StylizationPipeline.h"
#include "Stylization/TextureRequest.h"
#include "Tasks/Task.h"
#include "TextureSynthesisShaderUtils.h"

#include <atomic>

namespace UE::TextureSynthesis::ShadersTests
{
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
/** The global shader types that the module declares. */
constexpr int32 ExpectedNumShaderTypes = 39;

FString MissingShaderError(const FShaderType& Type)
{
	return FString::Printf(TEXT("The texture synthesis compute shader %s is not in the global shader map. A cooked project needs ")
		TEXT("r.TextureSynthesis.CookShaders=1 in [SystemSettings] of its DefaultEngine.ini and a recook."), Type.GetName());
}

/** A valid shader platform that supports SM5 and is neither a desktop nor a preview platform, or SP_NumPlatforms when this editor knows none. */
EShaderPlatform FindNonDesktopSM5Platform()
{
	for (int32 Index = 0; Index < SP_NumPlatforms; ++Index)
	{
		const EShaderPlatform Platform = static_cast<EShaderPlatform>(Index);
		if (FDataDrivenShaderPlatformInfo::IsValid(Platform) && !FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(Platform) && !IsPCPlatform(Platform)
			&& IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM5))
		{
			return Platform;
		}
	}
	return SP_NumPlatforms;
}

/** One triangle over the lower-left half of the UV square whose area is the reference head area, so that the size guard passes. */
Baking::FAOBakeMesh MakeReferenceTriangle()
{
	const float Leg = static_cast<float>(FMath::Sqrt(2.0 * Baking::FHeadSizeReference::SurfaceArea));
	Baking::FAOBakeMesh Mesh;
	Mesh.Positions = {FVector3f(0.0f, 0.0f, 0.0f), FVector3f(Leg, 0.0f, 0.0f), FVector3f(0.0f, Leg, 0.0f)};
	Mesh.Normals = {FVector3f(0.0f, 0.0f, 1.0f), FVector3f(0.0f, 0.0f, 1.0f), FVector3f(0.0f, 0.0f, 1.0f)};
	Mesh.UVs = {FVector2f(0.0f, 0.0f), FVector2f(1.0f, 0.0f), FVector2f(0.0f, 1.0f)};
	return Mesh;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisShadersCompileGateTest, "TextureSynthesis.Shaders.CompileGate", UE::TextureSynthesis::ShadersTests::TestFlags)

bool FTextureSynthesisShadersCompileGateTest::RunTest(const FString& Parameters)
{
	using UE::TextureSynthesis::ShouldCompileTextureSynthesisShader;
	const EShaderPermutationFlags EditorFlags = EShaderPermutationFlags::HasEditorOnlyData;
	const EShaderPermutationFlags CookedFlags = EShaderPermutationFlags::None;

	const EShaderPlatform Desktop = SP_VULKAN_SM5;
	if (TestTrue(TEXT("SP_VULKAN_SM5 is known to this editor"), FDataDrivenShaderPlatformInfo::IsValid(Desktop)))
	{
		TestTrue(TEXT("Desktop SM5, editor shader map, CookShaders 0"), ShouldCompileTextureSynthesisShader(Desktop, EditorFlags, false));
		TestTrue(TEXT("Desktop SM5, editor shader map, CookShaders 1"), ShouldCompileTextureSynthesisShader(Desktop, EditorFlags, true));
		TestFalse(TEXT("Desktop SM5, cooked shader map, CookShaders 0"), ShouldCompileTextureSynthesisShader(Desktop, CookedFlags, false));
		TestTrue(TEXT("Desktop SM5, cooked shader map, CookShaders 1"), ShouldCompileTextureSynthesisShader(Desktop, CookedFlags, true));
	}

	const EShaderPlatform DesktopES31 = SP_VULKAN_PCES3_1;
	if (TestTrue(TEXT("SP_VULKAN_PCES3_1 is known to this editor"), FDataDrivenShaderPlatformInfo::IsValid(DesktopES31)))
	{
		TestFalse(TEXT("Desktop without SM5, editor shader map"), ShouldCompileTextureSynthesisShader(DesktopES31, EditorFlags, true));
		TestFalse(TEXT("Desktop without SM5, cooked shader map, CookShaders 1"), ShouldCompileTextureSynthesisShader(DesktopES31, CookedFlags, true));
	}

	const EShaderPlatform NonDesktop = UE::TextureSynthesis::ShadersTests::FindNonDesktopSM5Platform();
	if (NonDesktop == SP_NumPlatforms)
	{
		AddInfo(TEXT("This editor knows no SM5 shader platform outside the desktop platforms; the non-desktop cases are skipped."));
	}
	else
	{
		const FString Name = LegacyShaderPlatformToShaderFormat(NonDesktop).ToString();
		TestTrue(FString::Printf(TEXT("Non-desktop SM5 platform %s, editor shader map"), *Name), ShouldCompileTextureSynthesisShader(NonDesktop, EditorFlags, false));
		TestFalse(FString::Printf(TEXT("Non-desktop SM5 platform %s, cooked shader map, CookShaders 1"), *Name), ShouldCompileTextureSynthesisShader(NonDesktop, CookedFlags, true));
	}

	// For the running platform the per-platform value is the running CVar value.
	const IConsoleVariable* CookShaders = IConsoleManager::Get().FindConsoleVariable(TEXT("r.TextureSynthesis.CookShaders"));
	if (TestNotNull(TEXT("r.TextureSynthesis.CookShaders is registered"), CookShaders))
	{
		TestTrue(TEXT("r.TextureSynthesis.CookShaders is read-only"), (CookShaders->GetFlags() & ECVF_ReadOnly) != 0);
		TestEqual(TEXT("The value for the running shader platform is the CVar value"), UE::TextureSynthesis::ShouldCookTextureSynthesisShaders(GMaxRHIShaderPlatform),
			CookShaders->GetBool());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisShadersMissingShadersTest, "TextureSynthesis.Shaders.MissingShaders", UE::TextureSynthesis::ShadersTests::TestFlags)

bool FTextureSynthesisShadersMissingShadersTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::ShadersTests;

	const TArray<FShaderType*>& Types = Baking::GetTextureSynthesisShaderTypes();
	TestEqual(TEXT("Global shader types of the module"), Types.Num(), ExpectedNumShaderTypes);
	if (Types.IsEmpty())
	{
		return false;
	}
	const FString ExpectedError = MissingShaderError(*Types[0]);

	FString Error = TEXT("unchanged");
	const bool bNullMap = Baking::HasTextureSynthesisShaders(nullptr, Error);
	TestFalse(TEXT("No shader map"), bNullMap);
	TestEqual(TEXT("No shader map: error"), Error, ExpectedError);

	FGlobalShaderMap EmptyMap(GMaxRHIShaderPlatform);
	Error = TEXT("unchanged");
	const bool bEmptyMap = Baking::HasTextureSynthesisShaders(&EmptyMap, Error);
	TestFalse(TEXT("Empty shader map"), bEmptyMap);
	TestEqual(TEXT("Empty shader map: error"), Error, ExpectedError);

	Error.Reset();
	if (!Baking::CanRunComputeGraphs(Error))
	{
		AddInfo(FString::Printf(TEXT("The entry points are not tested without a GPU: %s"), *Error));
		return true;
	}
	Error = TEXT("unchanged");
	const bool bEditorMap = Baking::HasTextureSynthesisShaders(GetGlobalShaderMap(GMaxRHIShaderPlatform), Error);
	TestTrue(TEXT("The editor's global shader map holds every shader"), bEditorMap);
	TestEqual(TEXT("The editor's global shader map: error untouched"), Error, FString(TEXT("unchanged")));

	// A cache and the request inputs made with the real shaders, so that only the shader check differs below.
	const Baking::FAOBakeMesh Mesh = MakeReferenceTriangle();
	const FIntPoint AtlasSize(Stylization::PreparedImageSize, Stylization::PreparedImageSize);
	const Baking::FHeadBakeSettings BakeSettings;
	const Baking::FLayerStackSettings Preset;
	const Baking::FHeadLightingCacheOptions CacheOptions;
	TSharedPtr<const Baking::FHeadLightingCache> Cache;
	const bool bBaked = Baking::BakeHeadLightingCache(Mesh, BakeSettings, Preset, AtlasSize, CacheOptions, Cache, Error);
	if (!TestTrue(FString::Printf(TEXT("Bake with the global shader map: %s"), *Error), bBaked) || !TestTrue(TEXT("Baked cache"), Cache.IsValid()))
	{
		return false;
	}
	Stylization::FStylizationPipelineSettings Settings;
	Settings.bApplyLips = false;
	Settings.bReproject = false;
	const Stylization::FStylizationStaticGPUData Static;
	Stylization::FTextureRequestLayout Layout;
	Layout.AtlasSize = AtlasSize;
	Layout.bReproject = false;
	const Stylization::FTextureRequestOptions RequestOptions;
	TArray<uint8> Input;
	Input.Init(128, Stylization::FBaseStylizationSettings::RequiredInputSize * Stylization::FBaseStylizationSettings::RequiredInputSize * 3);
	const FColor Sentinel(1, 2, 3, 4);
	TArray<FColor> Pixels;
	Pixels.Init(Sentinel, AtlasSize.X * AtlasSize.Y);
	Stylization::FTextureRequestResult Result;
	const bool bRequest = Stylization::RunTextureRequestGPU(Input, Settings, Static, *Cache, Layout, RequestOptions, Pixels, Result, Error);
	TestTrue(FString::Printf(TEXT("Request with the global shader map: %s"), *Error), bRequest);

	{
		const Baking::FScopedShaderMapOverrideForTests Override(EmptyMap);

		Error.Reset();
		const bool bCanRun = Baking::CanRunComputeGraphs(Error);
		TestFalse(TEXT("CanRunComputeGraphs without the shaders"), bCanRun);
		TestEqual(TEXT("CanRunComputeGraphs without the shaders: error"), Error, ExpectedError);

		Error.Reset();
		bool bBuildRan = false;
		double Seconds = -1.0;
		const bool bGraph = Baking::RunBlockingGraph([&bBuildRan](FRDGBuilder&, TArray<Baking::FBufferReadbackRequest>&) { bBuildRan = true; }, Seconds, Error);
		TestFalse(TEXT("RunBlockingGraph without the shaders"), bGraph);
		TestEqual(TEXT("RunBlockingGraph without the shaders: error"), Error, ExpectedError);
		TestFalse(TEXT("RunBlockingGraph without the shaders: the graph is not built"), bBuildRan);
		TestEqual(TEXT("RunBlockingGraph without the shaders: seconds untouched"), Seconds, -1.0);

		Error.Reset();
		TSharedPtr<const Baking::FHeadLightingCache> MissingCache = Cache;
		const bool bMissingBake = Baking::BakeHeadLightingCache(Mesh, BakeSettings, Preset, AtlasSize, CacheOptions, MissingCache, Error);
		TestFalse(TEXT("Bake without the shaders"), bMissingBake);
		TestEqual(TEXT("Bake without the shaders: error"), Error, ExpectedError);
		TestFalse(TEXT("Bake without the shaders: no cache"), MissingCache.IsValid());

		Error.Reset();
		Pixels.Init(Sentinel, AtlasSize.X * AtlasSize.Y);
		const bool bMissingRequest = Stylization::RunTextureRequestGPU(Input, Settings, Static, *Cache, Layout, RequestOptions, Pixels, Result, Error);
		TestFalse(TEXT("Request without the shaders"), bMissingRequest);
		TestEqual(TEXT("Request without the shaders: error"), Error, ExpectedError);
		TestTrue(TEXT("Request without the shaders: output pixels untouched"), !Pixels.ContainsByPredicate([Sentinel](const FColor& Pixel) { return Pixel != Sentinel; }));
		TestEqual(TEXT("Request without the shaders: no steps"), Result.Steps.Num(), 0);
	}

	Error.Reset();
	const bool bCanRunAfter = Baking::CanRunComputeGraphs(Error);
	TestTrue(FString::Printf(TEXT("CanRunComputeGraphs after the override: %s"), *Error), bCanRunAfter);
	return true;
}

namespace UE::TextureSynthesis::ShadersTests
{
/**
 * Sets a string console variable for the scope and restores its previous value. TGuardConsoleVariable takes numbers and
 * bools only: IConsoleVariable has no string Set with a set context.
 */
struct FScopedStringVariable
{
	IConsoleVariable* Variable = nullptr;
	FString Previous;

	FScopedStringVariable(const TCHAR* Name, const FString& Value)
		: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		if (Variable)
		{
			Previous = Variable->GetString();
			Variable->Set(*Value, ECVF_SetByCode);
		}
	}

	~FScopedStringVariable()
	{
		if (Variable)
		{
			Variable->Set(*Previous, ECVF_SetByCode);
		}
	}

	UE_NONCOPYABLE(FScopedStringVariable);
};

/** Writes every file of Source under Directory; false with the reason when a file does not list, read or write. */
bool WriteSourceToFolder(const IResourceSource& Source, const FString& Directory, FString& OutError)
{
	TArray<FString> Paths;
	if (!Source.GetFilePaths(Paths, OutError))
	{
		return false;
	}
	for (const FString& Path : Paths)
	{
		TArray<uint8> Bytes;
		if (!Source.Read(Path, Bytes, OutError))
		{
			return false;
		}
		if (!FFileHelper::SaveArrayToFile(Bytes, *(Directory / Path)))
		{
			OutError = FString::Printf(TEXT("Cannot write %s"), *(Directory / Path));
			return false;
		}
	}
	return true;
}

/**
 * Runs RunBlockingGraph on a worker thread with a graph that clears a buffer to Value and reads it back, and waits for
 * the task without running it here: a wait of the game thread would retract it, and the game-thread path would run.
 */
bool RunClearGraphOnWorker(uint32 Value, int32 NumValues, TArray<uint32>& OutValues, bool& bOutOnWorker, FString& OutError)
{
	OutValues.Init(0, NumValues);
	bool bResult = false;
	std::atomic<bool> bOnWorker{false};
	const UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Value, NumValues, &OutValues, &bResult, &bOnWorker, &OutError]()
	{
		bOnWorker = !IsInGameThread();
		double Seconds = 0.0;
		bResult = Baking::RunBlockingGraph([Value, NumValues, &OutValues](FRDGBuilder& GraphBuilder, TArray<Baking::FBufferReadbackRequest>& OutReadbacks)
		{
			const FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumValues), TEXT("TextureSynthesis.Tests.Clear"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Buffer, PF_R32_UINT), Value);
			OutReadbacks.Add(Baking::FBufferReadbackRequest{Buffer, OutValues.GetData(), static_cast<uint32>(NumValues * sizeof(uint32))});
		}, Seconds, OutError);
	});
	while (!Task.IsCompleted())
	{
		FPlatformProcess::SleepNoStats(0.001f);
	}
	bOutOnWorker = bOnWorker.load();
	return bResult;
}
}

/**
 * RunBlockingGraph from a worker thread: the graph's readback arrives through one fence poll per render command, with
 * the default poll budget and with none (every poll about 4 ms apart); with a timeout of 0 the call fails with the
 * message that names the timeout and does not run the graph after it gave up. Needs a GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisShadersWorkerReadbackTest, "TextureSynthesis.Shaders.WorkerReadback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisShadersWorkerReadbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::ShadersTests;

	FString Error;
	if (!Baking::CanRunComputeGraphs(Error))
	{
		AddInfo(FString::Printf(TEXT("The compute graphs cannot run here (%s); skipping."), *Error));
		return true;
	}
	constexpr int32 NumValues = 4096;
	struct FCase
	{
		const TCHAR* Name;
		int32 PollsBeforeWait;
		float TimeoutSeconds;
		uint32 Value;
	};
	const FCase Cases[] = {
		{TEXT("the default poll budget"), 100, 60.0f, 0x12345678u},
		{TEXT("no fast polls"), 0, 60.0f, 0x9abcdef0u},
	};
	for (const FCase& Case : Cases)
	{
		const TGuardConsoleVariable<int32> Polls(TEXT("TextureSynthesis.WorkerReadbackPollsBeforeWait"), Case.PollsBeforeWait);
		const TGuardConsoleVariable<float> Timeout(TEXT("TextureSynthesis.WorkerReadbackTimeoutSeconds"), Case.TimeoutSeconds);
		TArray<uint32> Values;
		bool bOnWorker = false;
		Error.Reset();
		const double Start = FPlatformTime::Seconds();
		const bool bRan = RunClearGraphOnWorker(Case.Value, NumValues, Values, bOnWorker, Error);
		TestTrue(FString::Printf(TEXT("With %s the graph ran on a worker thread"), Case.Name), bOnWorker);
		TestTrue(FString::Printf(TEXT("With %s the graph and its readback complete: %s"), Case.Name, *Error), bRan);
		const int32 NumWrong = Values.Num() - static_cast<int32>(Algo::Count(Values, Case.Value));
		TestEqual(FString::Printf(TEXT("With %s every value is read back"), Case.Name), NumWrong, 0);
		AddInfo(FString::Printf(TEXT("TSShaders worker readback with %s: %.1f ms"), Case.Name, (FPlatformTime::Seconds() - Start) * 1000.0));
	}

	{
		const TGuardConsoleVariable<float> Timeout(TEXT("TextureSynthesis.WorkerReadbackTimeoutSeconds"), 0.0f);
		TArray<uint32> Values;
		bool bOnWorker = false;
		Error.Reset();
		const bool bRan = RunClearGraphOnWorker(0x5au, NumValues, Values, bOnWorker, Error);
		TestFalse(TEXT("With a timeout of 0 the call fails"), bRan);
		TestEqual(TEXT("With a timeout of 0 the error names the timeout"), Error,
			FString(TEXT("The GPU work or a readback of a render graph did not complete within 0 s (TextureSynthesis.WorkerReadbackTimeoutSeconds).")));
		// The graph's command may still run on the render thread: it was abandoned, so it must not touch the values.
		FlushRenderingCommands();
		TestEqual(TEXT("With a timeout of 0 the abandoned graph does not write the values"), Values.Num() - static_cast<int32>(Algo::Count(Values, 0u)), 0);
	}
	return true;
}

/**
 * The process caches of the default model source (the lip coverage, the FNv1 sampling map and the curvature kernels)
 * serve only the source they were made from: the same source gives the same object, and another default source (here
 * an override folder with the default asset's files instead of the asset, as after a re-import) gives the data of the
 * new source, made again.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisShadersDefaultCachesTest, "TextureSynthesis.Shaders.DefaultCachesFollowTheSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisShadersDefaultCachesTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::ShadersTests;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("An override is set for the process; not tested."));
		return true;
	}
	FString Error;
	const TSharedPtr<const IResourceSource> Default = GetDefaultResourceSource(Error);
	if (!TestTrue(FString::Printf(TEXT("The default source resolves: %s"), *Error), Default.IsValid()))
	{
		return false;
	}
	// The override folder holds the default source's files, so that the caches made of it give the same data.
	const FString Exported = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TextureSynthesisShadersDefaultCaches") / FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Exported, /*RequireExists*/ false, /*Tree*/ true);
	};
	const bool bExported = WriteSourceToFolder(*Default, Exported, Error);
	if (!TestTrue(FString::Printf(TEXT("The default source's files are written to %s: %s"), *Exported, *Error), bExported))
	{
		return false;
	}
	const TSharedPtr<const Stylization::FLipCoverage> Lip = Stylization::GetDefaultLipCoverage(Error);
	const TSharedPtr<const Stylization::FFNv1SamplingMap> Map = Stylization::GetDefaultFNv1SamplingMap(Error);
	const TSharedPtr<const Baking::FCurvatureGeneratorKernels> Kernels = Baking::GetDefaultCurvatureGeneratorKernels(Error);
	if (!TestTrue(FString::Printf(TEXT("The default caches load: %s"), *Error), Lip.IsValid() && Map.IsValid() && Kernels.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("The same source gives the same lip coverage"), Stylization::GetDefaultLipCoverage(Error) == Lip);
	TestTrue(TEXT("The same source gives the same FNv1 map"), Stylization::GetDefaultFNv1SamplingMap(Error) == Map);
	TestTrue(TEXT("The same source gives the same curvature kernels"), Baking::GetDefaultCurvatureGeneratorKernels(Error) == Kernels);

	TSharedPtr<const Stylization::FLipCoverage> FolderLip;
	TSharedPtr<const Stylization::FFNv1SamplingMap> FolderMap;
	TSharedPtr<const Baking::FCurvatureGeneratorKernels> FolderKernels;
	{
		const FScopedStringVariable Override(TEXT("TextureSynthesis.ModelSource"), Exported);
		const TSharedPtr<const IResourceSource> Folder = GetDefaultResourceSource(Error);
		TestTrue(TEXT("The override makes the folder the default source"), Folder.IsValid() && Folder != Default);
		FolderLip = Stylization::GetDefaultLipCoverage(Error);
		FolderMap = Stylization::GetDefaultFNv1SamplingMap(Error);
		FolderKernels = Baking::GetDefaultCurvatureGeneratorKernels(Error);
	}
	TestTrue(TEXT("The folder's lip coverage is made again, with the same mask"), FolderLip.IsValid() && FolderLip != Lip && FolderLip->MaskSha256 == Lip->MaskSha256);
	TestTrue(TEXT("The folder's FNv1 map is built again, from the same assets"), FolderMap.IsValid() && FolderMap != Map && FolderMap->AssetSha256.OrderIndependentCompareEqual(Map->AssetSha256));
	TestTrue(TEXT("The folder's curvature kernels are read again"), FolderKernels.IsValid() && FolderKernels != Kernels);

	const TSharedPtr<const Stylization::FLipCoverage> LipAgain = Stylization::GetDefaultLipCoverage(Error);
	TestTrue(TEXT("Back on the default asset, its lip coverage is made again"), LipAgain.IsValid() && LipAgain != FolderLip);
	TestTrue(TEXT("Back on the default asset, its FNv1 map is built again"), Stylization::GetDefaultFNv1SamplingMap(Error) != FolderMap);
	TestTrue(TEXT("Back on the default asset, its curvature kernels are read again"), Baking::GetDefaultCurvatureGeneratorKernels(Error) != FolderKernels);
	return true;
}

#endif

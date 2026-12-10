// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AssetCompilingManager.h"
#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif
#include "AsyncCompilationHelpers.h"
#include "AutoRTFM.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "StaticMeshCompiler.h"
#include "TextureCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::AsyncCompilationTests
{

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** Number of assets each test queues. */
constexpr int32 NumAssets = 4;

/** How long a test waits for work that is expected to complete. */
constexpr double TimeoutSeconds = 120.0;

/** How long a test keeps ticking to show that paused work does not run. */
constexpr double QuietSeconds = 0.25;

/** Values of the Editor.Async<Type>Compilation console variables. */
enum class ECompilationMode : int32
{
	Disabled = 0,
	Enabled = 1,
	Paused = 2,
};

/** What a scenario needs to know about one asset type, so each scenario is written once. */
class IAssetKind
{
public:
	virtual ~IAssetKind() = default;

	/** Name of the console variable that enables async compilation for this asset type. */
	virtual const TCHAR* GetCVarName() const = 0;
	/** Creates the thread pool of the compiling manager, which is what binds it to the console variables. */
	virtual void EnsureThreadPool() const = 0;
	/** Creates an asset that is not compiling and that StartBuild can build. */
	virtual UObject* Create(int32 Index) const = 0;
	/** Starts a build the way an edit does: PreEditChange cancels any pending build of the asset, PostEditChange schedules the new one. */
	void StartBuild(UObject* Asset) const
	{
		Asset->PreEditChange(nullptr);
		Asset->PostEditChange();
	}
	/** Whether the compiling manager is still tracking the asset. */
	virtual bool IsCompiling(UObject* Asset) const = 0;
	/** Whether the asset has usable derived data. Only called on assets that are not compiling. */
	virtual bool IsBuilt(UObject* Asset) const = 0;
	/** Number of assets of this type the compiling manager is tracking. */
	virtual int32 GetNumRemaining() const = 0;
};

class FStaticMeshKind final : public IAssetKind
{
public:
	const TCHAR* GetCVarName() const override
	{
		return TEXT("Editor.AsyncStaticMeshCompilation");
	}

	void EnsureThreadPool() const override
	{
		AutoRTFM::UnreachableIfClosed("Async compilation tests do not run within a transaction");
		FStaticMeshCompilingManager::Get().GetThreadPool();
	}

	UObject* Create(int32 Index) const override
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (Cube == nullptr)
		{
			return nullptr;
		}

		FStaticMeshCompilingManager::Get().FinishCompilation({ Cube });
		UStaticMesh* StaticMesh = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
		FStaticMeshCompilingManager::Get().FinishCompilation({ StaticMesh });
		return StaticMesh;
	}

	bool IsCompiling(UObject* Asset) const override
	{
		return CastChecked<UStaticMesh>(Asset)->IsCompiling();
	}

	bool IsBuilt(UObject* Asset) const override
	{
		return CastChecked<UStaticMesh>(Asset)->HasValidRenderData();
	}

	int32 GetNumRemaining() const override
	{
		return FStaticMeshCompilingManager::Get().GetNumRemainingMeshes();
	}
};

class FTextureKind final : public IAssetKind
{
public:
	const TCHAR* GetCVarName() const override
	{
		return TEXT("Editor.AsyncTextureCompilation");
	}

	void EnsureThreadPool() const override
	{
		FTextureCompilingManager::Get().GetThreadPool();
	}

	UObject* Create(int32 Index) const override
	{
		constexpr int32 Size = 64;

		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage());
		Texture->GetPartial<FTextureBuildData>().Source.Init2DWithMipChain(Size, Size, ETextureSourceFormat::TSF_BGRA8);
		if (uint8* MipData = Texture->GetPartial<FTextureBuildData>().Source.LockMip(0))
		{
			FMemory::Memset(MipData, static_cast<uint8>(0x40 + Index), Size * Size * 4);
			Texture->GetPartial<FTextureBuildData>().Source.UnlockMip(0);
		}
		return Texture;
	}

	bool IsCompiling(UObject* Asset) const override
	{
		return FTextureCompilingManager::Get().IsCompilingTexture(CastChecked<UTexture2D>(Asset));
	}

	bool IsBuilt(UObject* Asset) const override
	{
		UTexture2D* Texture = CastChecked<UTexture2D>(Asset);
		const FTexturePlatformData* PlatformData = Texture->GetPlatformData();
		return Texture->IsAsyncCacheComplete() && PlatformData != nullptr && PlatformData->Mips.Num() > 0;
	}

	int32 GetNumRemaining() const override
	{
		return FTextureCompilingManager::Get().GetNumRemainingTextures();
	}
};

/**
 * Finishes all compilation in progress, then sets the compilation mode of one asset type until the end of the scope.
 * On exit, finishes what the test queued and restores the mode.
 */
class FCompilationModeScope
{
public:
	FCompilationModeScope(const IAssetKind& InKind, ECompilationMode Mode)
	{
		FAssetCompilingManager::Get().FinishAllCompilation();

		InKind.EnsureThreadPool();
		ModeCVar = IConsoleManager::Get().FindConsoleVariable(InKind.GetCVarName());
		ResumeCVar = IConsoleManager::Get().FindConsoleVariable(*(FString(InKind.GetCVarName()) + TEXT("Resume")));
		check(ModeCVar && ResumeCVar);

		SavedMode = ModeCVar->GetInt();
		SetMode(Mode);
	}

	~FCompilationModeScope()
	{
		FAssetCompilingManager::Get().FinishAllCompilation();
		ResumeCVar->SetWithCurrentPriority(0);
		ModeCVar->SetWithCurrentPriority(SavedMode);
	}

	void SetMode(ECompilationMode Mode)
	{
		ModeCVar->SetWithCurrentPriority(static_cast<int32>(Mode));
	}

	/** Lets the given number of queued builds run while paused. */
	void Resume(int32 NumBuilds)
	{
		ResumeCVar->SetWithCurrentPriority(0);
		ResumeCVar->SetWithCurrentPriority(NumBuilds);
	}

private:
	IConsoleVariable* ModeCVar = nullptr;
	IConsoleVariable* ResumeCVar = nullptr;
	int32 SavedMode = 0;
};

/** The assets one test builds, kept alive for the duration of the test. */
class FTestAssets
{
public:
	FTestAssets(FAutomationTestBase& InTest, const IAssetKind& InKind)
		: Test(InTest)
		, Kind(InKind)
	{
		for (int32 Index = 0; Index < NumAssets; ++Index)
		{
			if (UObject* Asset = Kind.Create(Index))
			{
				Assets.Emplace(Asset);
			}
		}
		Test.TestEqual(TEXT("Number of test assets created"), Assets.Num(), NumAssets);
	}

	bool IsValid() const
	{
		return Assets.Num() == NumAssets;
	}

	UObject* Get(int32 Index) const
	{
		return Assets[Index].Get();
	}

	void StartBuilds() const
	{
		for (const TStrongObjectPtr<UObject>& Asset : Assets)
		{
			Kind.StartBuild(Asset.Get());
		}
	}

	int32 GetNumCompiling() const
	{
		int32 NumCompiling = 0;
		for (const TStrongObjectPtr<UObject>& Asset : Assets)
		{
			NumCompiling += Kind.IsCompiling(Asset.Get()) ? 1 : 0;
		}
		return NumCompiling;
	}

	/** Ticks the compiling managers for a fixed time, to give work that should not run a chance to run. */
	void TickQuietly() const
	{
		const double EndTime = FPlatformTime::Seconds() + QuietSeconds;
		while (FPlatformTime::Seconds() < EndTime)
		{
			FAssetCompilingManager::Get().ProcessAsyncTasks();
			FPlatformProcess::Sleep(0.005f);
		}
	}

	/** Ticks the compiling managers until the given number of test assets are still compiling. Reports an error on timeout. */
	bool TickUntilNumCompiling(int32 ExpectedNumCompiling) const
	{
		const double EndTime = FPlatformTime::Seconds() + TimeoutSeconds;
		while (GetNumCompiling() != ExpectedNumCompiling)
		{
			if (FPlatformTime::Seconds() > EndTime)
			{
				Test.AddError(FString::Printf(TEXT("Timed out with %d assets compiling, expected %d"), GetNumCompiling(), ExpectedNumCompiling));
				return false;
			}
			FAssetCompilingManager::Get().ProcessAsyncTasks();
			FPlatformProcess::Sleep(0.005f);
		}
		return true;
	}

	/** Checks that every test asset that is not compiling has usable derived data. */
	void TestFinishedAssetsAreBuilt() const
	{
		for (const TStrongObjectPtr<UObject>& Asset : Assets)
		{
			if (!Kind.IsCompiling(Asset.Get()))
			{
				Test.TestTrue(TEXT("An asset that finished compiling is built"), Kind.IsBuilt(Asset.Get()));
			}
		}
	}

private:
	FAutomationTestBase& Test;
	const IAssetKind& Kind;
	TArray<TStrongObjectPtr<UObject>> Assets;
};

/** With async compilation disabled, a build completes before it returns. */
static bool RunDisabled(FAutomationTestBase& Test, const IAssetKind& Kind)
{
	FTestAssets Assets(Test, Kind);
	if (!Assets.IsValid())
	{
		return false;
	}

	FCompilationModeScope ModeScope(Kind, ECompilationMode::Disabled);
	Assets.StartBuilds();

	Test.TestEqual(TEXT("Assets compiling after a synchronous build"), Assets.GetNumCompiling(), 0);
	Assets.TestFinishedAssetsAreBuilt();
	return true;
}

/** While paused, builds are queued, reported as remaining, and do not run. */
static bool RunPausedStaysQueued(FAutomationTestBase& Test, const IAssetKind& Kind)
{
	FTestAssets Assets(Test, Kind);
	if (!Assets.IsValid())
	{
		return false;
	}

	FCompilationModeScope ModeScope(Kind, ECompilationMode::Paused);
	const int32 NumRemainingBefore = Kind.GetNumRemaining();
	Assets.StartBuilds();

	Test.TestEqual(TEXT("Assets compiling after starting builds while paused"), Assets.GetNumCompiling(), NumAssets);
	Test.TestEqual(TEXT("Remaining assets reported by the compiling manager"), Kind.GetNumRemaining() - NumRemainingBefore, NumAssets);

	Assets.TickQuietly();
	Test.TestEqual(TEXT("Assets compiling after ticking while paused"), Assets.GetNumCompiling(), NumAssets);
	return true;
}

/** While paused, resuming N builds completes exactly N of them, and enabling compilation completes the rest. */
static bool RunResumeInSteps(FAutomationTestBase& Test, const IAssetKind& Kind)
{
	FTestAssets Assets(Test, Kind);
	if (!Assets.IsValid())
	{
		return false;
	}

	FCompilationModeScope ModeScope(Kind, ECompilationMode::Paused);
	Assets.StartBuilds();

	ModeScope.Resume(1);
	if (!Assets.TickUntilNumCompiling(NumAssets - 1))
	{
		return false;
	}
	Assets.TickQuietly();
	Test.TestEqual(TEXT("Assets compiling after resuming 1 build"), Assets.GetNumCompiling(), NumAssets - 1);

	ModeScope.Resume(2);
	if (!Assets.TickUntilNumCompiling(NumAssets - 3))
	{
		return false;
	}
	Assets.TickQuietly();
	Test.TestEqual(TEXT("Assets compiling after resuming 2 more builds"), Assets.GetNumCompiling(), NumAssets - 3);
	Assets.TestFinishedAssetsAreBuilt();

	ModeScope.SetMode(ECompilationMode::Enabled);
	if (!Assets.TickUntilNumCompiling(0))
	{
		return false;
	}
	Assets.TestFinishedAssetsAreBuilt();
	return true;
}

/** While paused, waiting on one asset completes that asset only, and records the stack that waited. */
static bool RunFinishCompilationWhilePaused(FAutomationTestBase& Test, const IAssetKind& Kind)
{
	FTestAssets Assets(Test, Kind);
	if (!Assets.IsValid())
	{
		return false;
	}

	FCompilationModeScope ModeScope(Kind, ECompilationMode::Paused);
	Assets.StartBuilds();

	UObject* AssetsToFinish[] = { Assets.Get(0) };
	FAssetCompilingManager::Get().FinishCompilationForObjects(AssetsToFinish);

	Test.TestFalse(TEXT("The asset that was waited on is still compiling"), Kind.IsCompiling(Assets.Get(0)));
	Test.TestTrue(TEXT("The asset that was waited on is built"), Kind.IsBuilt(Assets.Get(0)));

	Assets.TickQuietly();
	Test.TestEqual(TEXT("Assets compiling after waiting on one of them while paused"), Assets.GetNumCompiling(), NumAssets - 1);

	Test.AddExpectedMessagePlain(TEXT("Async Compilation Stall Stack"), ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 0 /* At least 1 occurrence */);
	AsyncCompilationHelpers::DumpStallStacks();
	return true;
}

/** While paused, canceling a queued build stops tracking it without running it. */
static bool RunCancelWhilePaused(FAutomationTestBase& Test, const IAssetKind& Kind)
{
	FTestAssets Assets(Test, Kind);
	if (!Assets.IsValid())
	{
		return false;
	}

	FCompilationModeScope ModeScope(Kind, ECompilationMode::Paused);
	Assets.StartBuilds();

	UObject* AssetsToCancel[] = { Assets.Get(0) };
	FAssetCompilingManager::Get().MarkCompilationAsCanceled(AssetsToCancel);

	Test.TestFalse(TEXT("The canceled asset is still compiling"), Kind.IsCompiling(Assets.Get(0)));
	Test.TestEqual(TEXT("Assets compiling after canceling one of them"), Assets.GetNumCompiling(), NumAssets - 1);
	return true;
}

/** With async compilation enabled, every asset completes and is announced by the post-compile event. */
static bool RunPostCompileEvent(FAutomationTestBase& Test, const IAssetKind& Kind)
{
	FTestAssets Assets(Test, Kind);
	if (!Assets.IsValid())
	{
		return false;
	}

	FCompilationModeScope ModeScope(Kind, ECompilationMode::Enabled);

	TSet<UObject*> AnnouncedAssets;
	FDelegateHandle Handle = FAssetCompilingManager::Get().OnAssetPostCompileEvent().AddLambda(
		[&AnnouncedAssets](const TArray<FAssetCompileData>& CompiledAssets)
		{
			for (const FAssetCompileData& CompiledAsset : CompiledAssets)
			{
				AnnouncedAssets.Add(CompiledAsset.Asset.Get());
			}
		});

	Assets.StartBuilds();
	const bool bCompleted = Assets.TickUntilNumCompiling(0);
	FAssetCompilingManager::Get().OnAssetPostCompileEvent().Remove(Handle);

	if (!bCompleted)
	{
		return false;
	}

	Assets.TestFinishedAssetsAreBuilt();
	for (int32 Index = 0; Index < NumAssets; ++Index)
	{
		Test.TestTrue(TEXT("The post-compile event announced the asset"), AnnouncedAssets.Contains(Assets.Get(Index)));
	}
	return true;
}

typedef FAutomationTestBase FStaticMeshTestBase;

/** Textures are only built when the application can render, so the texture tests cannot run with -nullrhi. */
class FTextureTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

protected:
	bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
	{
		if (!FApp::CanEverRender())
		{
			if (OutReason)
			{
				*OutReason = FString::Printf(TEXT("Test %s needs a renderer: textures are not built with -nullrhi."), *GetTestName());
			}
			return false;
		}

		return true;
	}
};

#define UE_ASYNC_COMPILATION_TEST(AssetType, Scenario) \
	IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FAsyncCompilationTest_##AssetType##_##Scenario, F##AssetType##TestBase, "System.Engine.AsyncCompilation." #AssetType "." #Scenario, TestFlags) \
	bool FAsyncCompilationTest_##AssetType##_##Scenario::RunTest(const FString& Parameters) \
	{ \
		return Run##Scenario(*this, F##AssetType##Kind()); \
	}

UE_ASYNC_COMPILATION_TEST(StaticMesh, Disabled)
UE_ASYNC_COMPILATION_TEST(StaticMesh, PausedStaysQueued)
UE_ASYNC_COMPILATION_TEST(StaticMesh, ResumeInSteps)
UE_ASYNC_COMPILATION_TEST(StaticMesh, FinishCompilationWhilePaused)
UE_ASYNC_COMPILATION_TEST(StaticMesh, CancelWhilePaused)
UE_ASYNC_COMPILATION_TEST(StaticMesh, PostCompileEvent)

UE_ASYNC_COMPILATION_TEST(Texture, Disabled)
UE_ASYNC_COMPILATION_TEST(Texture, PausedStaysQueued)
UE_ASYNC_COMPILATION_TEST(Texture, ResumeInSteps)
UE_ASYNC_COMPILATION_TEST(Texture, FinishCompilationWhilePaused)
UE_ASYNC_COMPILATION_TEST(Texture, CancelWhilePaused)
UE_ASYNC_COMPILATION_TEST(Texture, PostCompileEvent)

#undef UE_ASYNC_COMPILATION_TEST

} // namespace UE::AsyncCompilationTests

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

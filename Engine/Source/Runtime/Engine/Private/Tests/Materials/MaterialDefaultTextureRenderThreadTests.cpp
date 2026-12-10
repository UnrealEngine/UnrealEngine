// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Texture2D.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MaterialCachedData.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>

/**
 * UE-396515: the render thread reads a material's default textures from its cached expression data while it evaluates uniform
 * expressions (FScene::Update -> FMaterialRenderProxy::UpdateDeferredCachedUniformExpressions -> FUniformExpressionSet::FillUniformBuffer
 * -> GetIndexedTexture -> UMaterial::GetDefaultTextureAtIdx). In the Material Editor, UpdatePreviewMaterial enqueues that evaluation and
 * RefreshExpressionPreviews then calls UMaterial::UpdateCachedExpressionData on the game thread, which replaces the cached expression data.
 * If it frees the old data while the render thread is between taking the texture array view and indexing it, the render thread reads
 * freed memory and dereferences whatever it finds there.
 *
 * This test holds the render thread at that point while the game thread replaces the data. Before indexing the view, the render thread
 * checks whether the data it points into is still alive. If it was freed, the render thread skips the read and the test fails, instead
 * of reading freed memory and crashing the way UE-396515 does.
 */
namespace MaterialDefaultTextureRenderThreadTests
{
	/** How long the render thread stays between taking the view and indexing it: long enough for the game thread to replace the data. */
	static constexpr float ReaderHoldSeconds = 0.2f;
	/**
	 * The game thread must start replacing the data within this time after the render thread starts holding, so that the replacement
	 * can finish inside the hold. A later start, after a hitch, may land after the read, and then the test can't tell whether the read is safe.
	 */
	static constexpr double MaxUpdateStartDelaySeconds = ReaderHoldSeconds * 0.5;
	static constexpr double ReaderStartTimeoutSeconds = 30.0;

	struct FTestMaterial
	{
		TStrongObjectPtr<UMaterial> Material;
		TArray<TStrongObjectPtr<UTexture2D>> Textures;
	};

	static UMaterialExpressionTextureSample* AddTextureSample(UMaterial& Material, UTexture2D* Texture)
	{
		UMaterialExpressionTextureSample* Sample = NewObject<UMaterialExpressionTextureSample>(&Material);
		Material.GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Sample);
		Sample->Material = &Material;
		Sample->Texture = Texture;
		return Sample;
	}

	/** Builds BaseColor = Sample(Texture 0), EmissiveColor = Sample(Texture 1): a material with two default textures. */
	static FTestMaterial CreateTestMaterial()
	{
		FTestMaterial Result;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			Result.Textures.Emplace(NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient));
		}

		Result.Material.Reset(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		UMaterial& Material = *Result.Material;
		Material.GetEditorOnlyData()->BaseColor.Connect(0, AddTextureSample(Material, Result.Textures[0].Get()));
		Material.GetEditorOnlyData()->EmissiveColor.Connect(0, AddTextureSample(Material, Result.Textures[1].Get()));

		// Only the cached expression data matters here, so skip PostEditChange and its shader compilation.
		Material.UpdateCachedExpressionData();
		return Result;
	}

	/** Written by the render thread; the game thread reads it after a flush. Shared so the render command never outlives it. */
	struct FReaderState
	{
		/** Written before bStarted is set, so the game thread can read it once it sees bStarted. */
		double HoldStartSeconds = 0.0;
		std::atomic<bool> bStarted = false;
		bool bDataFreedBeforeRead = false;
		bool bReadExpectedTexture = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialDefaultTextureRenderThreadReadTest,
	"System.Engine.Materials.CachedExpressionData.DefaultTextureReadDuringUpdate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialDefaultTextureRenderThreadReadTest::RunTest(const FString& Parameters)
{
	using namespace MaterialDefaultTextureRenderThreadTests;

	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("Skipped: needs a rendering thread, render commands run inline on the game thread otherwise."));
		return true;
	}

	FTestMaterial TestMaterial = CreateTestMaterial();
	UMaterial* Material = TestMaterial.Material.Get();

	const TArrayView<const TObjectPtr<UObject>> ReferencedTextures = Material->GetReferencedTextures();
	UTEST_EQUAL(TEXT("The material references both textures"), ReferencedTextures.Num(), 2);
	UObject* const ExpectedTexture = ReferencedTextures[0];
	UTEST_NOT_NULL(TEXT("The first referenced texture is set"), ExpectedTexture);

	// The old data owns the only reference to its editor-only part once the material has replaced it, so this tells when it was freed.
	const TWeakPtr<FMaterialCachedExpressionEditorOnlyData> DataBeingRead = Material->GetCachedExpressionData().EditorOnlyData;
	UTEST_TRUE(TEXT("The material has cached expression data"), DataBeingRead.IsValid());

	TSharedRef<FReaderState> State = MakeShared<FReaderState>();
	// Runs on any early return below, while the render command may still use the material.
	ON_SCOPE_EXIT
	{
		FlushRenderingCommands();
	};

	// Stands in for the render command FMaterialUpdateContext enqueues through UpdateStaticMeshesForMaterials, stopped inside
	// UMaterial::GetDefaultTextureAtIdx between taking the view of the referenced textures and indexing it.
	ENQUEUE_RENDER_COMMAND(MaterialDefaultTextureReader)(
		[Material, ExpectedTexture, DataBeingRead, State](FRHICommandListImmediate&)
		{
			// The first half of UMaterial::GetDefaultTextureAtIdx.
			const TArrayView<const TObjectPtr<UObject>> UsedDefaultTextures = Material->GetReferencedTextures();
			const bool bValidIndex = UsedDefaultTextures.IsValidIndex(0);
			State->HoldStartSeconds = FPlatformTime::Seconds();
			State->bStarted = true;

			FPlatformProcess::Sleep(ReaderHoldSeconds);

			// The second half would read the view and dereference the texture it holds (`return UsedDefaultTextures[InIdx];`, then the
			// Cast<UTexture> of GetIndexedTexture). If the data behind the view was freed meanwhile, that is the read of freed memory of
			// UE-396515, so stop here instead.
			State->bDataFreedBeforeRead = !DataBeingRead.IsValid();
			if (!State->bDataFreedBeforeRead && bValidIndex)
			{
				State->bReadExpectedTexture = Cast<UTexture>(UsedDefaultTextures[0]) == ExpectedTexture;
			}
		});

	const double StartTime = FPlatformTime::Seconds();
	while (!State->bStarted && FPlatformTime::Seconds() - StartTime < ReaderStartTimeoutSeconds)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	UTEST_TRUE(TEXT("The render thread started the reader command"), State->bStarted.load());

	// What FMaterialEditor::RefreshExpressionPreviews does on the game thread while the render command above may still run.
	const double UpdateStartDelaySeconds = FPlatformTime::Seconds() - State->HoldStartSeconds;
	Material->UpdateCachedExpressionData();
	FlushRenderingCommands();

	UTEST_FALSE(TEXT("The cached expression data was freed while the render thread was about to read its default textures"), State->bDataFreedBeforeRead);
	UTEST_TRUE(TEXT("The render thread read the texture the data held when it started"), State->bReadExpectedTexture);
	if (UpdateStartDelaySeconds > MaxUpdateStartDelaySeconds)
	{
		AddWarning(FString::Printf(TEXT("The game thread started replacing the data %.0f ms into the render thread's %.0f ms hold, so the replacement may have come after the read and this run doesn't show that the read is safe."),
			UpdateStartDelaySeconds * 1000.0, ReaderHoldSeconds * 1000.0));
	}
	UTEST_EQUAL(TEXT("The material still references both textures"), Material->GetReferencedTextures().Num(), 2);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

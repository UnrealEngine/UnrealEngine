// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Brushes/SlateImageBrush.h"
#include "Engine/Texture2D.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "SlatePostProcessor.h"
#include "SlateRHIRendererSettings.h"
#include "SlateRHIResourceManager.h"
#include "SlateUTextureResource.h"
#include "UObject/Package.h"

// Defined in SlatePostProcessor.cpp (not declared in a header).
FScreenPassTexture AddSlatePostProcessOldGaussianBlur(FRDGBuilder& GraphBuilder, const FSlatePostProcessBlurPassInputs& Inputs);

/** Test access to private FSlateRHIResourceManager members (friend of the class). */
struct FSlateRHIResourceManagerTestAccess
{
	static void OnAppExit(FSlateRHIResourceManager& Manager)
	{
		Manager.OnAppExit();
	}

	/** A manager that leaves the global console commands to the renderer's manager. */
	static TUniquePtr<FSlateRHIResourceManager> MakeManager()
	{
		return TUniquePtr<FSlateRHIResourceManager>(new FSlateRHIResourceManager(/*bRegisterConsoleCommands*/ false));
	}
};

namespace UE::SlateRHIRenderer::Test
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
		EAutomationTestFlags::LowPriority | EAutomationTestFlags::EngineFilter;

	/** Test managers must not replace, then unregister, the renderer's Slate.DeleteResources command. */
	void TestConsoleCommandKept(FAutomationTestBase& Test, const IConsoleObject* CommandBefore)
	{
		Test.TestTrue(TEXT("Slate.DeleteResources still resolves to the command registered before the test"),
			IConsoleManager::Get().FindConsoleObject(TEXT("Slate.DeleteResources")) == CommandBefore);
	}

	/** ensureMsgf reports a heading, blank lines, the message and a callstack, all at Error verbosity. */
	void ExpectEnsureMessages(FAutomationTestBase& Test, const TCHAR* Message)
	{
		Test.AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT(""), EAutomationExpectedErrorFlags::Exact, -1);
		Test.AddExpectedError(TEXT("Ensure condition failed: false"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedErrorPlain(Message, EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("stack for UAT"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("callstack disabled due to ASAN"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedMessage(TEXT("Script Stack"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	}
}

// The atlas visualizer (SAtlasVisualizer::OnMouseMove) queries slot info for its selected page without checking the page count.
// A fresh resource manager has no precached atlases and no vector atlas pages, so any page index is out of range.
#if WITH_ATLAS_DEBUGGING
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateRHIResourceManagerAtlasSlotInfoInvalidPageTest,
	"Slate.RHIRenderer.ResourceManager.AtlasSlotInfoForInvalidPage", UE::SlateRHIRenderer::Test::TestFlags)
bool FSlateRHIResourceManagerAtlasSlotInfoInvalidPageTest::RunTest(const FString& Parameters)
{
	const IConsoleObject* CommandBefore = IConsoleManager::Get().FindConsoleObject(TEXT("Slate.DeleteResources"));
	TUniquePtr<FSlateRHIResourceManager> Manager = FSlateRHIResourceManagerTestAccess::MakeManager();
	const int32 NumPages = Manager->GetNumAtlasPages();
	TestEqual(TEXT("A new resource manager has no atlas pages"), NumPages, 0);

	const FAtlasSlotInfo PastEndInfo = Manager->GetAtlasSlotInfoAtPosition(FIntPoint(1, 1), NumPages);
	TestTrue(TEXT("Slot info past the last page is empty"), PastEndInfo.TextureName.IsNone());

	const FAtlasSlotInfo NegativeInfo = Manager->GetAtlasSlotInfoAtPosition(FIntPoint(1, 1), -1);
	TestTrue(TEXT("Slot info for a negative page is empty"), NegativeInfo.TextureName.IsNone());

	Manager.Reset();
	UE::SlateRHIRenderer::Test::TestConsoleCommandKept(*this, CommandBefore);
	return true;
}
#endif // WITH_ATLAS_DEBUGGING

// OnAppExit (bound to FCoreDelegates::OnPreExit) resets the vector graphics cache; later atlas queries, atlas updates and vector
// brush lookups must not dereference it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateRHIResourceManagerAfterAppExitTest,
	"Slate.RHIRenderer.ResourceManager.QueriesAfterAppExit", UE::SlateRHIRenderer::Test::TestFlags)
bool FSlateRHIResourceManagerAfterAppExitTest::RunTest(const FString& Parameters)
{
	const IConsoleObject* CommandBefore = IConsoleManager::Get().FindConsoleObject(TEXT("Slate.DeleteResources"));
	TUniquePtr<FSlateRHIResourceManager> Manager = FSlateRHIResourceManagerTestAccess::MakeManager();
	FSlateRHIResourceManagerTestAccess::OnAppExit(*Manager);

	TestEqual(TEXT("No atlas pages after app exit"), Manager->GetNumAtlasPages(), 0);
	TestNull(TEXT("No atlas page resource after app exit"), Manager->GetAtlasPageResource(0));

	Manager->UpdateTextureAtlases();
	Manager->ConditionalFlushAtlases();

	const FSlateVectorImageBrush VectorBrush(TEXT("SlateRHIRendererTest_DoesNotExist.svg"), FVector2f(16.0f, 16.0f));
	TestNull(TEXT("No vector resource after app exit"), Manager->GetShaderResource(VectorBrush, FVector2f(16.0f, 16.0f), 1.0f));

#if WITH_ATLAS_DEBUGGING
	TestTrue(TEXT("Slot info after app exit is empty"), Manager->GetAtlasSlotInfoAtPosition(FIntPoint(1, 1), 0).TextureName.IsNone());
#endif

	Manager.Reset();
	UE::SlateRHIRenderer::Test::TestConsoleCommandKept(*this, CommandBefore);
	return true;
}

// The getters are BlueprintCallable and take any ESlatePostRT value (None, All, Num), which has no entry in the settings map.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateRHIRendererSettingsInvalidPostBufferTest,
	"Slate.RHIRenderer.Settings.InvalidPostBufferKey", UE::SlateRHIRenderer::Test::TestFlags)
bool FSlateRHIRendererSettingsInvalidPostBufferTest::RunTest(const FString& Parameters)
{
	UE::SlateRHIRenderer::Test::ExpectEnsureMessages(*this, TEXT("no Slate post settings for ESlatePostRT value"));

	USlateRHIRendererSettings* Settings = NewObject<USlateRHIRendererSettings>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("Settings object"), Settings))
	{
		return false;
	}

	TestFalse(TEXT("A valid key still returns its configured settings"),
		Settings->GetSlatePostSetting(ESlatePostRT::ESlatePostRT_0).GetPathToSlatePostRT().IsEmpty());

	for (const ESlatePostRT InvalidKey : { ESlatePostRT::None, ESlatePostRT::All, ESlatePostRT::Num })
	{
		const FString KeyText = FString::Printf(TEXT("ESlatePostRT %d"), (int32)InvalidKey);

		TestFalse(*(KeyText + TEXT(": const getter returns disabled settings")), (bool)Settings->GetSlatePostSetting(InvalidKey).bEnabled);

		FSlatePostSettings& Mutable = Settings->GetMutableSlatePostSetting(InvalidKey);
		TestFalse(*(KeyText + TEXT(": mutable getter returns disabled settings")), (bool)Mutable.bEnabled);
		Mutable.bEnabled = true;
		TestFalse(*(KeyText + TEXT(": writes to the placeholder do not persist")), (bool)Settings->GetMutableSlatePostSetting(InvalidKey).bEnabled);

		TestNull(*(KeyText + TEXT(": TryGetPostBufferRT")), Settings->TryGetPostBufferRT(InvalidKey));
		TestNull(*(KeyText + TEXT(": LoadGetPostBufferRT")), Settings->LoadGetPostBufferRT(InvalidKey));
		TestEqual(*(KeyText + TEXT(": downscale factor")), Settings->GetSlatePostBufferDownscaleFactor(InvalidKey), 1);
	}

	Settings->MarkAsGarbage();
	return true;
}

// FSlateUTextureResource objects are recycled from the free list for other textures through UpdateTexture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateUTextureResourceVirtualTextureStateTest,
	"Slate.RHIRenderer.UTextureResource.UpdateTextureRefreshesVirtualTextureState", UE::SlateRHIRenderer::Test::TestFlags)
bool FSlateUTextureResourceVirtualTextureStateTest::RunTest(const FString& Parameters)
{
	UTexture2D* RegularTexture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	UTexture2D* VirtualTexture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	VirtualTexture->VirtualTextureStreaming = true;

	// Same condition as FSlateBaseUTextureResource.
#if WITH_EDITOR
	const bool bVirtualTexturingEnabled = UseVirtualTexturing(GMaxRHIShaderPlatform);
#else
	const bool bVirtualTexturingEnabled = VirtualTexture->IsCurrentlyVirtualTextured();
#endif
	AddInfo(FString::Printf(TEXT("Expected virtual texture feedback = %d"), bVirtualTexturingEnabled ? 1 : 0));

	{
		FSlateUTextureResource Resource(VirtualTexture);
		TestEqual(TEXT("Constructed for a virtual texture"), Resource.RequiresVirtualTextureFeedback(), bVirtualTexturingEnabled);

		Resource.UpdateTexture(RegularTexture);
		TestFalse(TEXT("Recycled for a regular texture"), Resource.RequiresVirtualTextureFeedback());

		Resource.UpdateTexture(VirtualTexture);
		TestEqual(TEXT("Recycled for a virtual texture"), Resource.RequiresVirtualTextureFeedback(), bVirtualTexturingEnabled);

		Resource.ResetTexture();
		TestFalse(TEXT("Reset"), Resource.RequiresVirtualTextureFeedback());
	}

	RegularTexture->MarkAsGarbage();
	VirtualTexture->MarkAsGarbage();
	return true;
}

// SBackgroundBlur can request kernel sizes up to 255 (more with Slate.BackgroundBlurMaxKernelSize), but the Gaussian blur shader
// parameters hold MAX_BLUR_SAMPLES (63) float4 entries, i.e. a kernel of at most 251.
// Larger and even sizes are reduced to an odd kernel that fits in the weights array.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlatePostProcessGaussianBlurKernelSizeTest,
	"Slate.RHIRenderer.PostProcess.GaussianBlurOutOfRangeKernelSize", UE::SlateRHIRenderer::Test::TestFlags)
bool FSlatePostProcessGaussianBlurKernelSizeTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender() || GetGlobalShaderMap(GMaxRHIShaderPlatform) == nullptr)
	{
		AddInfo(TEXT("Rendering is not available; skipping."));
		return true;
	}

	for (const uint32 KernelSize : { 255u, 253u, 300u, 4u, 0u, 251u, 3u })
	{
		bool bBuilt = false;
		ENQUEUE_RENDER_COMMAND(SlateGaussianBlurKernelSizeTest)([KernelSize, &bBuilt](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);

			const FIntPoint Extent(32, 32);
			FRDGTextureRef InputTexture = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(Extent, PF_B8G8R8A8, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable),
				TEXT("SlateGaussianBlurTestInput"));
			AddClearRenderTargetPass(GraphBuilder, InputTexture, FLinearColor::Black);

			FSlatePostProcessBlurPassInputs Inputs;
			Inputs.InputTexture = InputTexture;
			Inputs.InputRect = FIntRect(FIntPoint::ZeroValue, Extent);
			Inputs.OutputRect = Inputs.InputRect;
			Inputs.KernelSize = KernelSize;
			Inputs.Strength = 40.0f;

			const FScreenPassTexture Output = AddSlatePostProcessOldGaussianBlur(GraphBuilder, Inputs);
			bBuilt = Output.IsValid();

			GraphBuilder.Execute();
		});
		FlushRenderingCommands();

		TestTrue(*FString::Printf(TEXT("Blur pass built for kernel size %u"), KernelSize), bBuilt);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

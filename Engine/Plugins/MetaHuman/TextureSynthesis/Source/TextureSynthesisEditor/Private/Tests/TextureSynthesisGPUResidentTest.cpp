// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "RHICommandList.h"
#include "ResourceSource.h"
#include "RenderingThread.h"
#include "Stylization/TextureRequest.h"
#include "Tests/TextureSynthesisTestHooks.h"
#include "TextureModel.h"
#include "TextureResource.h"
#include "TextureSynthesisGPUImage.h"
#include "TextureSynthesisSession.h"
#include "TextureSynthesisSessionTestTypes.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::TextureSynthesis::Tests::GPUResident
{
	constexpr float GPUResidentTimeoutSeconds = 60.0f;

	/** The pixels of InTexture's GPU texture, read back on the render thread; empty without a resource. */
	TArray<FColor> ReadGPUResidentPixels(UTexture* InTexture)
	{
		TArray<FColor> Pixels;
		FTextureResource* Resource = InTexture ? InTexture->GetResource() : nullptr;
		if (!Resource)
		{
			return Pixels;
		}
		ENQUEUE_RENDER_COMMAND(TextureSynthesisGPUResidentTestRead)([Resource, &Pixels](FRHICommandListImmediate& RHICmdList)
		{
			if (FRHITexture* Texture = Resource->GetTextureRHI())
			{
				RHICmdList.ReadSurfaceData(Texture, FIntRect(0, 0, Texture->GetSizeX(), Texture->GetSizeY()), Pixels, FReadSurfaceDataFlags());
			}
		});
		FlushRenderingCommands();
		return Pixels;
	}

	/** Runs the game-thread tasks and the core ticker until InCondition holds or InSeconds pass, as frames would. Returns InCondition. */
	bool RunUntilReady(TFunctionRef<bool()> InCondition, double InSeconds = 10.0)
	{
		const double EndTime = FPlatformTime::Seconds() + InSeconds;
		while (!InCondition() && FPlatformTime::Seconds() < EndTime)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(0.0f);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return InCondition();
	}

	bool GPUResidentPixelsEqual(TConstArrayView<FColor> InPixels, const FImage& InImage)
	{
		return InPixels.Num() * InPixels.GetTypeSize() == InImage.RawData.Num() && FMemory::Memcmp(InPixels.GetData(), InImage.RawData.GetData(), InImage.RawData.Num()) == 0;
	}

	/** The state of the latent steps of the stylized model test. */
	struct FStylizedRun : public TSharedFromThis<FStylizedRun>
	{
		FAutomationTestBase* Test = nullptr;
		FHeadMesh Head;
		FTextureModel Model;
		FSynthesizeParams Params;
		TArray<FColor> Expected;
		TSharedPtr<FTextureRequestTask> Task;
		TSharedPtr<const FTextureSynthesisGPUImage> GPUImage;
		int32 ReadbacksBefore = 0;
		bool bReadBack = false;
		int32 NumSharedCallbacks = 0;
		FImage ReadBackImage;
	};
}

/**
 * A request of the stylized model that keeps its output on the GPU reads nothing back: FinishTexture gives a GPU image and
 * no pixels, and no readback starts until one is asked for. Its readback gives the pixels of the blocking GetTexture, once
 * for any number of callers, and a GPU copy of it into a texture made like the tool's gives the same pixels on the GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisGPUResidentStylizedTest, "TextureSynthesis.GPUResident.StylizedMatchesCPU",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisGPUResidentStylizedTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::GPUResident;

	if (!Stylization::CanOutputRequestToTexture())
	{
		AddInfo(TEXT("The RHI has no typed UAV stores of PF_B8G8R8A8: requests read their output back, as before; skipping."));
		return true;
	}
	const TSharedRef<FStylizedRun> Run = MakeShared<FStylizedRun>();
	Run->Test = this;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Run->Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Run->Model.Load(FString(), Error), Error)
		|| !TestTrueWithError(*this, TEXT("SetHeadMesh"), Run->Model.SetHeadMesh(Run->Head.GetView(), EHeadLayout::FNv1, Error), Error)
		|| !TestTrueWithError(*this, TEXT("Picker colors"), Run->Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, Run->Params.SkinColor, Error)
			&& Run->Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, Run->Params.LipColor, Error), Error))
	{
		return false;
	}
	Run->Params.HFIndex = 19;
	Run->Params.Resolution = Run->Model.GetTextureSize();
	Run->Expected.SetNumUninitialized(Run->Params.Resolution.X * Run->Params.Resolution.Y);
	if (!TestTrueWithError(*this, TEXT("GetTexture"), Run->Model.GetTexture(Run->Expected, Run->Params, Error), Error))
	{
		return false;
	}

	Run->ReadbacksBefore = FTextureSynthesisGPUImage::GetNumReadbacksStarted();
	Run->Task = Run->Model.StartTexture(Run->Params, Error, /*bKeepOnGPU*/ true);
	if (!TestTrueWithError(*this, TEXT("StartTexture on the GPU"), Run->Task.IsValid(), Error))
	{
		return false;
	}
	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([Run]()
	{
		if (!Run->Task->IsDone())
		{
			return false;
		}
		FAutomationTestBase& Test = *Run->Test;
		FImage Image;
		FString FinishError;
		const bool bFinished = Run->Model.FinishTexture(*Run->Task, Image, Run->GPUImage, FinishError);
		TestTrueWithError(Test, TEXT("FinishTexture"), bFinished, FinishError);
		Test.TestTrue(TEXT("The output stays on the GPU"), Run->GPUImage.IsValid() && Image.GetNumPixels() == 0);
		if (!Run->GPUImage.IsValid())
		{
			return true;
		}
		Test.TestEqual(TEXT("The GPU image has the texture size"), Run->GPUImage->GetSize(), Run->Params.Resolution);
		Test.TestEqual(TEXT("The GPU image is encoded sRGB"), Run->GPUImage->GetGammaSpace(), EGammaSpace::sRGB);
		Test.TestEqual(TEXT("Nothing is read back for a request whose output stays on the GPU"), FTextureSynthesisGPUImage::GetNumReadbacksStarted(), Run->ReadbacksBefore);

		// A copy into a transient sRGB texture, as the tool shows a result.
		TStrongObjectPtr<UTexture2D> Texture(UTexture2D::CreateTransient(Run->Params.Resolution.X, Run->Params.Resolution.Y, PF_B8G8R8A8));
		Texture->SRGB = true;
		Texture->UpdateResource();
		Test.TestTrue(TEXT("The GPU image copies into the texture"), Run->GPUImage->EnqueueCopyTo(Texture.Get()));
		const TArray<FColor> Shown = ReadGPUResidentPixels(Texture.Get());
		Test.TestTrue(TEXT("The texture holds the pixels of GetTexture on the GPU"), Shown.Num() == Run->Expected.Num()
			&& FMemory::Memcmp(Shown.GetData(), Run->Expected.GetData(), Run->Expected.Num() * sizeof(FColor)) == 0);
		TStrongObjectPtr<UTexture2D> OtherSize(UTexture2D::CreateTransient(8, 8, PF_B8G8R8A8));
		OtherSize->UpdateResource();
		Test.TestFalse(TEXT("A texture of another size is not copied into"), Run->GPUImage->EnqueueCopyTo(OtherSize.Get()));
		Test.TestEqual(TEXT("Showing reads nothing back"), FTextureSynthesisGPUImage::GetNumReadbacksStarted(), Run->ReadbacksBefore);

		Run->GPUImage->ReadBackAsync([Run](const FImage& InImage)
		{
			Run->bReadBack = true;
			Run->ReadBackImage = InImage;
		});
		Run->GPUImage->ReadBackAsync([Run](const FImage&)
		{
			++Run->NumSharedCallbacks;
		});
		Test.TestEqual(TEXT("Two callers share one readback"), FTextureSynthesisGPUImage::GetNumReadbacksStarted(), Run->ReadbacksBefore + 1);
		Test.TestTrue(TEXT("The readback started"), Run->GPUImage->IsReadBackStarted());
		Test.TestEqual(TEXT("The second caller is called with the first, later"), Run->NumSharedCallbacks, GIsThreadedRendering ? 0 : 1);
		return true;
	}, [Run]()
	{
		Run->Test->AddError(FString::Printf(TEXT("The GPU request did not complete within %.0f s."), GPUResidentTimeoutSeconds));
		return true;
	}, GPUResidentTimeoutSeconds));
	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([Run]()
	{
		if (!Run->GPUImage.IsValid())
		{
			return true;
		}
		if (!Run->bReadBack)
		{
			return false;
		}
		FAutomationTestBase& Test = *Run->Test;
		Test.TestTrue(TEXT("The readback gives the pixels of GetTexture"), GPUResidentPixelsEqual(Run->Expected, Run->ReadBackImage));
		Test.TestEqual(TEXT("The second caller was called"), Run->NumSharedCallbacks, 1);
		Test.TestTrue(TEXT("The read back image is BGRA8 sRGB"), Run->ReadBackImage.Format == ERawImageFormat::BGRA8 && Run->ReadBackImage.GammaSpace == EGammaSpace::sRGB);
		Test.TestTrue(TEXT("The GPU image keeps the read back pixels"), Run->GPUImage->GetReadBackImage() && GPUResidentPixelsEqual(Run->Expected, *Run->GPUImage->GetReadBackImage()));
		bool bLateCalled = false;
		// Called within ReadBackAsync, as the readback is done.
		Run->GPUImage->ReadBackAsync([&bLateCalled](const FImage&)
		{
			bLateCalled = true;
		});
		Test.TestTrue(TEXT("A caller after the readback is called at once"), bLateCalled);
		Test.TestEqual(TEXT("No other readback starts"), FTextureSynthesisGPUImage::GetNumReadbacksStarted(), Run->ReadbacksBefore + 1);
		Run->GPUImage.Reset();
		return true;
	}, [Run]()
	{
		Run->Test->AddError(FString::Printf(TEXT("The readback did not complete within %.0f s."), GPUResidentTimeoutSeconds));
		return true;
	}, GPUResidentTimeoutSeconds));
	return true;
}

/**
 * A model that makes its outputs on the CPU serves a request for GPU outputs with CPU images, also in a process that
 * cannot render (-nullrhi): the result is valid, has no GPU image and reads nothing back.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisGPUResidentCPUModelTest, "TextureSynthesis.GPUResident.CPUModelGivesCPUImages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisGPUResidentCPUModelTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::GPUResident;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}
	TStrongObjectPtr<UTextureSynthesisSessionTestConfig> Config(NewObject<UTextureSynthesisSessionTestConfig>(GetTransientPackage()));
	const TSharedRef<FTextureSynthesisSessionTestControl> Control = MakeShared<FTextureSynthesisSessionTestControl>();
	Config->Control = Control;
	FString Error;
	const FString Folder = UTextureSynthesisSessionTestConfig::WriteModelFolder(TEXT("Asset"), TEXT("asset-1"));
	if (!TestTrueWithError(*this, TEXT("The session test model imports"), !Folder.IsEmpty() && Config->ImportModel(Folder, Error), Error))
	{
		return false;
	}
	const TSharedRef<FTextureSynthesisSession> Session = FTextureSynthesisSession::Create(TEXT("GPUResidentTest"));
	TFuture<FText> Loaded = Session->StartLoadAsync(Config.Get(), FConstStructView());
	if (!TestTrue(TEXT("The model loads"), RunUntilReady([&Loaded] { return Loaded.IsReady(); })) || !TestTrue(TEXT("The model loads without error"), Loaded.Get().IsEmpty()))
	{
		return false;
	}
	FHeadMesh Head;
	Head.Positions = { FVector3f(1.0f, 0.0f, 0.0f), FVector3f(1.0f, 0.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f) };
	Head.UVs = { FVector2f(0.0f, 0.0f), FVector2f(1.0f, 0.0f), FVector2f(0.0f, 1.0f) };
	Session->SetHeadMesh(MoveTemp(Head), TEXT("Head"));

	const int32 ReadbacksBefore = FTextureSynthesisGPUImage::GetNumReadbacksStarted();
	FTextureSynthesisSessionTestInputs Inputs;
	Inputs.Value = 7;
	const FName Basecolor(TEXT("Basecolor"));
	TFuture<FTextureSynthesisResult> Request = Session->StartTextureSynthesisRequestAsync(FConstStructView::Make(Inputs), TArray<FName>({ Basecolor }),
		ETextureSynthesisOutputMemory::GPUWhenAvailable);
	if (!TestTrue(TEXT("The request completes"), RunUntilReady([&Request] { return Request.IsReady(); })))
	{
		return false;
	}
	const FTextureSynthesisResult& Result = Request.Get();
	TestTrue(FString::Printf(TEXT("The result is valid (%s)"), *Result.Error.ToString()), Result.IsValid());
	TestTrue(TEXT("A CPU model gives CPU images for a request for GPU outputs"), Result.HasCPUImages() && Result.GPUImages.IsEmpty() && Result.Images.Contains(Basecolor));
	TestEqual(TEXT("The image size is the CPU image's"), Result.GetImageSize(Basecolor), FIntPoint(Result.Images.FindRef(Basecolor).SizeX, Result.Images.FindRef(Basecolor).SizeY));
	TFuture<FTextureSynthesisResult> ReadBack = Result.ReadBackAsync();
	TestTrue(TEXT("Reading back a CPU result completes at once with its images"), ReadBack.IsReady() && ReadBack.Get().IsValid()
		&& ReadBack.Get().Images.FindRef(Basecolor).RawData == Result.Images.FindRef(Basecolor).RawData);
	TestEqual(TEXT("Nothing is read back"), FTextureSynthesisGPUImage::GetNumReadbacksStarted(), ReadbacksBefore);
	if (!FApp::CanEverRender())
	{
		TestFalse(TEXT("Without rendering no GPU image is made"), MakeGPUImageForTests(Result.Images.FindRef(Basecolor)).IsValid());
	}
	Session->Shutdown();
	return true;
}

/**
 * The result of a request for GPU outputs whose model kept them on the GPU: ReadBackAsync reads each GPU image back once
 * and gives a result with every output on the CPU; an output that is on the CPU already is kept as it is.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisGPUResidentResultReadBackTest, "TextureSynthesis.GPUResident.ResultReadBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisGPUResidentResultReadBackTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::GPUResident;

	FImage Albedo(16, 8, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	FImage Normal(16, 8, ERawImageFormat::BGRA8, EGammaSpace::Linear);
	for (int32 Index = 0; Index < Albedo.GetNumPixels(); ++Index)
	{
		Albedo.AsBGRA8()[Index] = FColor(uint8(Index), uint8(Index * 3), uint8(255 - Index), 255);
		Normal.AsBGRA8()[Index] = FColor(128, uint8(Index * 5), 255, uint8(Index));
	}
	const TSharedPtr<const FTextureSynthesisGPUImage> AlbedoOnGPU = MakeGPUImageForTests(Albedo);
	if (!TestTrue(TEXT("A GPU image is made"), AlbedoOnGPU.IsValid()))
	{
		return false;
	}
	FTextureSynthesisResult Result;
	Result.GPUImages.Add(TEXT("Albedo"), AlbedoOnGPU.ToSharedRef());
	Result.Images.Add(TEXT("Normal"), Normal);
	TestTrue(TEXT("A result with a GPU image is valid"), Result.IsValid());
	TestFalse(TEXT("It has not every image on the CPU"), Result.HasCPUImages());
	TestEqual(TEXT("The GPU image's size"), Result.GetImageSize(TEXT("Albedo")), FIntPoint(16, 8));

	const int32 ReadbacksBefore = FTextureSynthesisGPUImage::GetNumReadbacksStarted();
	TFuture<FTextureSynthesisResult> ReadBack = Result.ReadBackAsync();
	TFuture<FTextureSynthesisResult> Again = Result.ReadBackAsync();
	TestEqual(TEXT("Two reads of one result read its GPU image back once"), FTextureSynthesisGPUImage::GetNumReadbacksStarted(), ReadbacksBefore + 1);
	if (!TestTrue(TEXT("The readback completes"), RunUntilReady([&ReadBack, &Again] { return ReadBack.IsReady() && Again.IsReady(); })))
	{
		return false;
	}
	const FTextureSynthesisResult& OnCPU = ReadBack.Get();
	TestTrue(FString::Printf(TEXT("The read back result is valid (%s)"), *OnCPU.Error.ToString()), OnCPU.IsValid() && OnCPU.HasCPUImages());
	TestTrue(TEXT("The GPU image reads back as it was made"), OnCPU.Images.Contains(TEXT("Albedo")) && OnCPU.Images.FindRef(TEXT("Albedo")).RawData == Albedo.RawData
		&& OnCPU.Images.FindRef(TEXT("Albedo")).GammaSpace == EGammaSpace::sRGB);
	TestTrue(TEXT("The CPU image is kept"), OnCPU.Images.FindRef(TEXT("Normal")).RawData == Normal.RawData);
	TestTrue(TEXT("The second read gives the same"), Again.Get().Images.FindRef(TEXT("Albedo")).RawData == Albedo.RawData);
	TestFalse(TEXT("The result read from keeps its GPU image"), Result.HasCPUImages());

	FTextureSynthesisResult Duplicate;
	Duplicate.GPUImages.Add(TEXT("Normal"), AlbedoOnGPU.ToSharedRef());
	Duplicate.Images.Add(TEXT("Normal"), Normal);
	TestFalse(TEXT("An output on the CPU and on the GPU at once is not valid"), Duplicate.IsValid());
	return true;
}

#endif

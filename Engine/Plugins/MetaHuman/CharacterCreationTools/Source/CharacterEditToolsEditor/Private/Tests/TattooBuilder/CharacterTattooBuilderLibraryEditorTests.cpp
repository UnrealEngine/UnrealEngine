// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Algo/IsSorted.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "TattooBuilder/CharacterTattooBuilderThumbnailPasses.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Input/DragAndDrop.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RenderingThread.h"
#include "Framework/Application/NavigationConfig.h"
#include "TattooBuilder/CharacterTattooBuilderArtworkDragDrop.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "TattooBuilder/Thumbnails/CharacterTattooBuilderThumbnailCache.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderGallery.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderUVCanvas.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

/**
 * Library, editor side: thumbnails CPU vs GPU ("Thumbnails / mips") and the gallery widget.
 */
namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests
{
	const FName FaceSurface = TEXT("Face");

	/** A transient BGRA8 gradient texture with GPU data and (editor) the same pixels as source. */
	UTexture2D* MakeGradientTexture(int32 InWidth, int32 InHeight, int32 InSeed, bool bInSRGB = true)
	{
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(InWidth * InHeight);
		for (int32 Y = 0; Y < InHeight; ++Y)
		{
			for (int32 X = 0; X < InWidth; ++X)
			{
				const float U = float(X) / FMath::Max(1, InWidth - 1);
				const float V = float(Y) / FMath::Max(1, InHeight - 1);
				const uint8 R = static_cast<uint8>(255.f * U);
				const uint8 G = static_cast<uint8>(255.f * V);
				const uint8 B = static_cast<uint8>(127.5f + 127.5f * FMath::Sin(0.05f * (X + Y) + InSeed));
				const uint8 A = static_cast<uint8>(255.f * FMath::Clamp(1.5f - 2.f * FVector2f(U - 0.5f, V - 0.5f).Size(), 0.f, 1.f));
				Pixels[Y * InWidth + X] = FColor(R, G, B, A);
			}
		}
		UTexture2D* Texture = UTexture2D::CreateTransient(InWidth, InHeight, PF_B8G8R8A8, NAME_None,
			TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor)));
		Texture->SRGB = bInSRGB;
		Texture->NeverStream = true;
#if WITH_EDITORONLY_DATA
		Texture->GetPartial<FTextureBuildData>().Source.Init(InWidth, InHeight, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
#endif
		Texture->UpdateResource();
		return Texture;
	}

	/** Mean absolute channel difference (0..255) of two equal-size pixel arrays. */
	double MeanAbsDiff(const TArray<FColor>& InA, const TArray<FColor>& InB)
	{
		if (InA.Num() != InB.Num() || InA.IsEmpty())
		{
			return 255.0;
		}
		double Sum = 0.0;
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			Sum += FMath::Abs(int32(InA[Index].R) - int32(InB[Index].R)) + FMath::Abs(int32(InA[Index].G) - int32(InB[Index].G))
				+ FMath::Abs(int32(InA[Index].B) - int32(InB[Index].B)) + FMath::Abs(int32(InA[Index].A) - int32(InB[Index].A));
		}
		return Sum / (4.0 * InA.Num());
	}

	FString GetBaselineDir(const TCHAR* InFallback)
	{
		FString Dir;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir))
		{
			Dir = FPaths::ProjectSavedDir() / InFallback;
		}
		IFileManager::Get().MakeDirectory(*Dir, true);
		return Dir;
	}

	/** A config with the Face surface layout, small CPU outputs, tags "Tattoo" and "Scar" and one preset per texture. */
	TStrongObjectPtr<UCharacterTattooBuilderConfig> MakeConfig(TConstArrayView<UTexture2D*> InPresetTextures = {})
	{
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient));
		FCharacterTattooBuilderSurfaceConfig& Face = Config->Surfaces.AddDefaulted_GetRef();
		Face.Name = FaceSurface;
		Face.DisplayName = FText::FromString(TEXT("Face"));
		Face.MeshName = TEXT("Face");
		Face.UVMode = ECharacterTattooBuilderUVMode::Native;
		Config->Tags.Add({ TEXT("Tattoo"), FText::FromString(TEXT("Tattoo")) });
		Config->Tags.Add({ TEXT("Scar"), FText::FromString(TEXT("Scar")) });
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
		}
		Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
		for (int32 Index = 0; Index < InPresetTextures.Num(); ++Index)
		{
			FCharacterTattooBuilderPreset& Preset = Config->Presets.AddDefaulted_GetRef();
			Preset.Name = *FString::Printf(TEXT("Preset%02d"), Index);
			Preset.DisplayName = FText::FromString(FString::Printf(TEXT("%s %02d"), Index % 3 == 2 ? TEXT("Scar") : TEXT("Rose"), Index));
			Preset.Tags = { Index % 3 == 2 ? FName(TEXT("Scar")) : FName(TEXT("Tattoo")) };
			Preset.Texture = InPresetTextures[Index];
		}
		return Config;
	}

	TStrongObjectPtr<UCharacterEditTattooBuilderTool> MakeTool(UCharacterTattooBuilderConfig* InConfig)
	{
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage(), NAME_None, RF_Transient));
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = InConfig;
		Params.ToolName = TEXT("TattooBuilder");
		Params.TransactionSessionName = FText::FromString(TEXT("Tattoo library test"));
		Tool->Initialize(Params);
		return Tool;
	}

	/** Model + view-model + gallery. */
	struct FGalleryFixture
	{
		TArray<TStrongObjectPtr<UTexture2D>> Presets;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;
		TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
		TSharedPtr<SCharacterTattooBuilderGallery> Gallery;

		explicit FGalleryFixture(int32 InNumPresets = 6)
		{
			TArray<UTexture2D*> Textures;
			for (int32 Index = 0; Index < InNumPresets; ++Index)
			{
				Presets.Emplace(MakeGradientTexture(64 + 16 * Index, 64, Index));
				Textures.Add(Presets.Last().Get());
			}
			Config = MakeConfig(Textures);
			Tool = MakeTool(Config.Get());
			ViewModel = MakeShared<FCharacterTattooBuilderViewModel>(Tool.Get());
			Gallery = SNew(SCharacterTattooBuilderGallery).Model(Tool.Get()).ViewModel(ViewModel);
		}

		~FGalleryFixture()
		{
			Gallery.Reset();
			ViewModel.Reset();
			Tool->Shutdown();
		}
	};

	bool HasRenderer()
	{
		return FApp::CanEverRender() && !FParse::Param(FCommandLine::Get(), TEXT("nullrhi")) && GDynamicRHI && !GUsingNullRHI;
	}
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderLibraryThumbnailsTest, "CharacterCreationTools.TattooBuilder.Library.Thumbnails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderLibraryThumbnailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests;
	constexpr int32 Size = FCharacterTattooBuilderThumbnailCache::DefaultSize;

	// CPU reference: letterboxed by aspect, transparent bars, box-filtered content.
	const TStrongObjectPtr<UTexture2D> Wide(MakeGradientTexture(512, 256, 1));
	TArray<FColor> WidePixels;
	if (!TestTrue(TEXT("CPU thumbnail"), FCharacterTattooBuilderThumbnailCache::MakeCPUPixels(Wide.Get(), Size, WidePixels)) || !TestEqual(TEXT("Size"), WidePixels.Num(), Size * Size))
	{
		return false;
	}
	FIntPoint ContentMin;
	FIntPoint ContentSize;
	FCharacterTattooBuilderThumbnailCache::GetContentRect(512, 256, Size, ContentMin, ContentSize);
	TestEqual(TEXT("2:1 content rect"), ContentSize, FIntPoint(Size, Size / 2));
	TestEqual(TEXT("Centred"), ContentMin, FIntPoint(0, Size / 4));
	TestEqual(TEXT("Top bar transparent"), WidePixels[2 * Size + Size / 2].A, uint8(0));
	TestTrue(TEXT("Content opaque in the middle"), WidePixels[(Size / 2) * Size + Size / 2].A > 200);
	TestTrue(TEXT("Red grows left to right"), WidePixels[(Size / 2) * Size + Size - 8].R > WidePixels[(Size / 2) * Size + 8].R);

	// Transient textures (no source): the CPU reads the uncompressed platform data.
	{
		UTexture2D* NoSource = UTexture2D::CreateTransient(64, 64, PF_B8G8R8A8);
		FTexture2DMipMap& Mip = NoSource->GetPlatformData()->Mips[0];
		FColor* Data = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
		for (int32 Index = 0; Index < 64 * 64; ++Index)
		{
			Data[Index] = FColor(200, 10, 10, 255);
		}
		Mip.BulkData.Unlock();
		NoSource->UpdateResource();
		TArray<FColor> Pixels;
		TestTrue(TEXT("CPU thumbnail of platform data"), FCharacterTattooBuilderThumbnailCache::MakeCPUPixels(NoSource, Size, Pixels) && Pixels.Num() == Size * Size
			&& FMath::Abs(int32(Pixels[Size * Size / 2 + Size / 2].R) - 200) <= 1);
	}

	// LRU.
	{
		FCharacterTattooBuilderThumbnailCache Cache(FCharacterTattooBuilderThumbnailCache::EBackend::CPU, Size, /*Capacity*/ 2);
		const TStrongObjectPtr<UTexture2D> A(MakeGradientTexture(32, 32, 1));
		const TStrongObjectPtr<UTexture2D> B(MakeGradientTexture(32, 32, 2));
		const TStrongObjectPtr<UTexture2D> C(MakeGradientTexture(32, 32, 3));
		TestNotNull(TEXT("A"), Cache.Get(A.Get()));
		TestNotNull(TEXT("B"), Cache.Get(B.Get()));
		Cache.Get(A.Get());
		TestNotNull(TEXT("C"), Cache.Get(C.Get()));
		TestEqual(TEXT("Capacity respected"), Cache.Num(), 2);
		TestFalse(TEXT("Least recently used (B) evicted"), Cache.Contains(B.Get()));
		TestTrue(TEXT("A kept"), Cache.Contains(A.Get()));
		TestEqual(TEXT("Resident bytes"), Cache.GetResidentBytes(), int64(2) * Size * Size * 4);
	}

	if (!UE::CharacterEditTools::Shaders::IsTattooThumbnailShadersAvailable())
	{
		AddInfo(TEXT("No GPU (null RHI or shader unavailable): the CPU vs GPU comparison is skipped."));
		return true;
	}

	// CPU vs GPU: equal within 2/255 mean on several aspects and sizes, both colour spaces.
	struct FCase
	{
		int32 W;
		int32 H;
		bool bSRGB;
	};
	const FCase Cases[] = { { 512, 512, true }, { 512, 256, true }, { 300, 200, true }, { 64, 256, true }, { 1024, 768, false }, { 128, 128, true } };
	for (const FCase& Case : Cases)
	{
		const TStrongObjectPtr<UTexture2D> Artwork(MakeGradientTexture(Case.W, Case.H, Case.W + Case.H, Case.bSRGB));
		TArray<FColor> Cpu;
		TArray<FColor> Gpu;
		TestTrue(TEXT("CPU"), FCharacterTattooBuilderThumbnailCache::MakeCPUPixels(Artwork.Get(), Size, Cpu));
		const TStrongObjectPtr<UTextureRenderTarget2D> Target(FCharacterTattooBuilderThumbnailCache::MakeGPU(Artwork.Get(), Size));
		if (!TestNotNull(TEXT("GPU target"), Target.Get()) || !TestTrue(TEXT("GPU readback"), FCharacterTattooBuilderThumbnailCache::ReadPixels(Target.Get(), Gpu)))
		{
			continue;
		}
		const double Mean = MeanAbsDiff(Cpu, Gpu);
		AddInfo(FString::Printf(TEXT("Thumbnail %dx%d %s: CPU vs GPU mean |diff| %.3f / 255"), Case.W, Case.H, Case.bSRGB ? TEXT("sRGB") : TEXT("linear"), Mean));
		TestTrue(FString::Printf(TEXT("%dx%d %s: CPU vs GPU mean %.3f <= 2/255"), Case.W, Case.H, Case.bSRGB ? TEXT("sRGB") : TEXT("linear"), Mean), Mean <= 2.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkThumbnailsTest, "CharacterCreationTools.TattooBuilder.Benchmark.Thumbnails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderBenchmarkThumbnailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests;
	// "Thumbnails / mips": gallery open with 30 presets + 20 imports, cold (empty cache) and warm (cached), compared with an
	// unscaled-texture brush baseline. Presets are the Fort bundled textures when mounted (/MetaHumanFortClass/TattooBuilderToolPack/Presets, else generated 1024^2), imports 2048x1024.
	TArray<TStrongObjectPtr<UTexture2D>> Artworks;
	FString PresetSource = TEXT("generated");
	{
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPath(TEXT("/MetaHumanFortClass/TattooBuilderToolPack/Presets"), Assets, /*bRecursive*/ false, false);
		Assets.RemoveAll([](const FAssetData& InAsset)
		{
			return InAsset.AssetClassPath != UTexture2D::StaticClass()->GetClassPathName();
		});
		for (int32 Index = 0; Index < FMath::Min(30, Assets.Num()); ++Index)
		{
			if (UTexture2D* Texture = Cast<UTexture2D>(Assets[Index].GetAsset()))
			{
				Artworks.Emplace(Texture);
			}
		}
		if (Artworks.Num() == 30)
		{
			PresetSource = TEXT("fort-bundled");
		}
		else
		{
			Artworks.Reset();
			for (int32 Index = 0; Index < 30; ++Index)
			{
				Artworks.Emplace(MakeGradientTexture(1024, 1024, Index));
			}
		}
	}
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Artworks.Emplace(MakeGradientTexture(2048, 1024, 100 + Index));
	}
	FlushRenderingCommands();

	const bool bGPU = UE::CharacterEditTools::Shaders::IsTattooThumbnailShadersAvailable();
	TArray<FString> Rows;
	Rows.Add(TEXT("backend,pass,artworks,preset_source,game_thread_ms,complete_ms,resident_bytes"));

	auto WaitGPU = []()
		{
			ENQUEUE_RENDER_COMMAND(TattooThumbnailBenchWait)([](FRHICommandListImmediate& RHICmdList)
			{
				RHICmdList.SubmitAndBlockUntilGPUIdle();
			});
			FlushRenderingCommands();
		};

	// Baseline: the full texture is the brush; its resident memory is what the gallery holds.
	{
		int64 Resident = 0;
		const double Start = FPlatformTime::Seconds();
		TArray<FSlateBrush> Brushes;
		for (const TStrongObjectPtr<UTexture2D>& Artwork : Artworks)
		{
			FSlateBrush& Brush = Brushes.AddDefaulted_GetRef();
			Brush.SetResourceObject(Artwork.Get());
			// The full mip chain the brush keeps resident (platform data), not just what streaming has loaded at this moment.
			if (const FTexturePlatformData* PlatformData = Artwork->GetPlatformData())
			{
				for (const FTexture2DMipMap& Mip : PlatformData->Mips)
				{
					Resident += CalculateImageBytes(Mip.SizeX, Mip.SizeY, 0, PlatformData->PixelFormat);
				}
			}
		}
		const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
		Rows.Add(FString::Printf(TEXT("full-texture-baseline,cold,%d,%s,%.3f,%.3f,%lld"), Artworks.Num(), *PresetSource, Ms, Ms, Resident));
	}

	for (int32 BackendIndex = 0; BackendIndex < (bGPU ? 2 : 1); ++BackendIndex)
	{
		const FCharacterTattooBuilderThumbnailCache::EBackend Backend = BackendIndex == 0 ? FCharacterTattooBuilderThumbnailCache::EBackend::CPU : FCharacterTattooBuilderThumbnailCache::EBackend::GPU;
		const TCHAR* Name = BackendIndex == 0 ? TEXT("cpu") : TEXT("gpu");
		FCharacterTattooBuilderThumbnailCache Cache(Backend);
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const double Start = FPlatformTime::Seconds();
			int32 Made = 0;
			for (const TStrongObjectPtr<UTexture2D>& Artwork : Artworks)
			{
				Made += Cache.Get(Artwork.Get()) ? 1 : 0;
			}
			const double GameThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			WaitGPU();
			const double CompleteMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			TestEqual(FString::Printf(TEXT("%s: every thumbnail made"), Name), Made, Artworks.Num());
			Rows.Add(FString::Printf(TEXT("%s,%s,%d,%s,%.3f,%.3f,%lld"), Name, Pass == 0 ? TEXT("cold") : TEXT("warm"), Artworks.Num(), *PresetSource, GameThreadMs, CompleteMs,
				Cache.GetResidentBytes()));
		}
	}
	if (!bGPU)
	{
		AddInfo(TEXT("No GPU: the GPU rows are missing (run with a GPU RHI)."));
	}

	const FString Csv = FString::Join(Rows, TEXT("\n")) + TEXT("\n");
	const FString Path = GetBaselineDir(TEXT("TattooBuilder/Benchmarks")) / TEXT("thumbnails.csv");
	TestTrue(TEXT("thumbnails.csv written"), FFileHelper::SaveStringToFile(Csv, *Path));
	for (const FString& Row : Rows)
	{
		AddInfo(FString::Printf(TEXT("TattooBuilder thumbnails: %s"), *Row));
	}
	return true;
}

// ---------------- Gallery ----------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIGalleryLayoutTest, "CharacterCreationTools.TattooBuilder.UI.Gallery.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIGalleryLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests;
	FGalleryFixture Fixture(6);
	SCharacterTattooBuilderGallery& Gallery = *Fixture.Gallery;

	TestEqual(TEXT("Folders per config tag in config order"), Gallery.GetFolderHeaders().Num(), 2);
	if (Gallery.GetFolderHeaders().Num() == 2)
	{
		TestEqual(TEXT("Tattoo folder"), Gallery.GetFolderHeaders()[0].ToString(), FString(TEXT("Tattoo (4)")));
		TestEqual(TEXT("Scar folder"), Gallery.GetFolderHeaders()[1].ToString(), FString(TEXT("Scar (2)")));
	}
	TestEqual(TEXT("Every preset has a tile"), Gallery.GetVisiblePresets().Num(), 6);

	// Tiles show the cache thumbnail at thumbnail size.
	Gallery.FlushThumbnails();
	const FSlateBrush* PresetBrush = Gallery.GetPresetBrush(TEXT("Preset00"));
	TestTrue(TEXT("Preset without authored thumbnail uses the cache"), PresetBrush && PresetBrush->GetResourceObject() != nullptr
		&& PresetBrush->GetResourceObject() != Fixture.Presets[0].Get());
	TestTrue(TEXT("Brush size is the thumbnail's, not the artwork's"), PresetBrush && PresetBrush->ImageSize.X <= FCharacterTattooBuilderThumbnailCache::DefaultSize);

	// Tiles keep their fixed size at DPI 1 and 1.5 (the thumbnail is scaled into the box, never clipped/offset).
	const TSharedPtr<SWidget> Tile = Gallery.FindPresetTile(TEXT("Preset00"));
	if (TestTrue(TEXT("Preset tile"), Tile.IsValid()))
	{
		for (const float Scale : { 1.f, 1.5f })
		{
			Tile->SlatePrepass(Scale);
			const FVector2D Desired(Tile->GetDesiredSize());
			TestTrue(FString::Printf(TEXT("DPI %.1f: tile width 82 + border (%.1f)"), Scale, Desired.X), FMath::IsNearlyEqual(Desired.X, 86.0, 0.5));
			TestTrue(FString::Printf(TEXT("DPI %.1f: thumbnail box 76 high plus labels (%.1f)"), Scale, Desired.Y), Desired.Y >= 80.0 && Desired.Y < 140.0);
		}
		TestTrue(TEXT("Tooltip text"), Tile->GetToolTip().IsValid());
	}

	// Screenshot (collected with the others).
	if (HasRenderer())
	{
		const FString Dir = GetBaselineDir(TEXT("TattooBuilder/Screenshots"));
		const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2f(380.f, 760.f)).SizingRule(ESizingRule::FixedSize).CreateTitleBar(false)
			.FocusWhenFirstShown(false).ActivationPolicy(EWindowActivationPolicy::Never)[Fixture.Gallery.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window, true);
		TArray<FColor> Pixels;
		FIntVector Size;
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());
		FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size);
		Pixels.Reset();
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());
		if (FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size) && Size.X > 0)
		{
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			const FString Path = Dir / TEXT("TattooBuilderGallery.png");
			if (FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)))
			{
				AddInfo(FString::Printf(TEXT("TattooBuilder screenshot: %s (%d x %d)"), *Path, Size.X, Size.Y));
			}
		}
		FSlateApplication::Get().DestroyWindowImmediately(Window);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIGallerySearchTest, "CharacterCreationTools.TattooBuilder.UI.Gallery.Search",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIGallerySearchTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests;
	FGalleryFixture Fixture(6);
	SCharacterTattooBuilderGallery& Gallery = *Fixture.Gallery;

	Gallery.SetFilterText(TEXT("rose"));
	TestEqual(TEXT("Case-insensitive name match"), Gallery.GetVisiblePresets().Num(), 4);
	TestTrue(TEXT("Empty folder says so"), Gallery.GetFolderHeaders().ContainsByPredicate([](const FText& InHeader)
		{
			return InHeader.ToString() == TEXT("Scar (0)");
		}));
	Gallery.SetFilterText(TEXT("SCAR"));
	TestEqual(TEXT("Tag match"), Gallery.GetVisiblePresets().Num(), 2);
	Gallery.SetFilterText(TEXT("preset01"));
	TestEqual(TEXT("Preset id match"), Gallery.GetVisiblePresets().Num(), 1);
	Gallery.SetFilterText(TEXT("zzz"));
	TestTrue(TEXT("Nothing matches"), Gallery.GetVisiblePresets().IsEmpty());
	Gallery.SetFilterText(FString());
	TestEqual(TEXT("Cleared filter shows everything"), Gallery.GetVisiblePresets().Num(), 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIGalleryClickTest, "CharacterCreationTools.TattooBuilder.UI.Gallery.Click",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIGalleryClickTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests;
	FGalleryFixture Fixture(3);
	SCharacterTattooBuilderGallery& Gallery = *Fixture.Gallery;
	UCharacterEditTattooBuilderTool& Tool = *Fixture.Tool;
	const TStrongObjectPtr<UTexture2D> Wide(MakeGradientTexture(64, 32, 7));

	// UV mode: a preset at the canvas centre, selected.
	const FGuid PresetLayer = Gallery.ActivatePreset(TEXT("Preset00"));
	if (TestTrue(TEXT("Preset click adds a layer"), PresetLayer.IsValid()))
	{
		TestEqual(TEXT("Selected"), Tool.GetSelectedLayer(), PresetLayer);
		TestEqual(TEXT("At the centre"), Tool.GetLayers().Last().UV.Center, FVector2D(0.5, 0.5));
	}
	// A project texture ("Use project texture…"): width .15, height by aspect.
	const FGuid TextureLayer = Gallery.AddTexture(Wide.Get());
	if (TestTrue(FString::Printf(TEXT("A project texture adds a layer (%s)"), *Fixture.ViewModel->GetLastError().ToString()), TextureLayer.IsValid()))
	{
		const FCharacterTattooBuilderLayer Layer = Tool.GetLayers().Last();
		TestTrue(TEXT("Uses the texture"), Layer.Artwork == Wide.Get());
		TestTrue(TEXT("Width .15"), FMath::IsNearlyEqual(Layer.UV.Size.X, 0.15, 1e-4));
		TestTrue(TEXT("Height by aspect"), Layer.UV.Size.Y < Layer.UV.Size.X);
		TestEqual(TEXT("Selected"), Tool.GetSelectedLayer(), TextureLayer);
	}
	// Enter/Space = click: the Accept navigation key on the focused tile.
	const TSharedPtr<SWidget> Tile = Gallery.FindPresetTile(TEXT("Preset01"));
	if (TestTrue(TEXT("Tile"), Tile.IsValid()))
	{
		const int32 Before = Tool.GetLayers().Num();
		const FKey AcceptKey = FSlateApplication::Get().GetNavigationConfig()->KeyActionRules.FindKey(EUINavigationAction::Accept) ?
			*FSlateApplication::Get().GetNavigationConfig()->KeyActionRules.FindKey(EUINavigationAction::Accept) : FKey();
		if (AcceptKey.IsValid())
		{
			Tile->OnKeyDown(FGeometry(), FKeyEvent(AcceptKey, FModifierKeysState(), 0, false, 0, 0));
			TestEqual(TEXT("Accept key adds"), Tool.GetLayers().Num(), Before + 1);
		}
	}

	// Viewport mode: arm (repeated stamping), highlight; no layer.
	Fixture.ViewModel->SetPlacementMode(FCharacterTattooBuilderViewModel::EPlacementMode::Viewport);
	const int32 Before = Tool.GetLayers().Num();
	Gallery.ActivatePreset(TEXT("Preset02"));
	TestTrue(TEXT("Armed preset artwork"), Fixture.ViewModel->GetArmedArtwork() == Fixture.Presets[2].Get());
	TestEqual(TEXT("Armed preset id"), Fixture.ViewModel->GetArmedPreset(), FName(TEXT("Preset02")));
	TestEqual(TEXT("Arming adds no layer"), Tool.GetLayers().Num(), Before);
	Fixture.ViewModel->SetPlacementMode(FCharacterTattooBuilderViewModel::EPlacementMode::UV);
	TestNull(TEXT("UV mode disarms"), Fixture.ViewModel->GetArmedArtwork());

	// Errors go to the status line.
	Gallery.ActivatePreset(TEXT("NoSuchPreset"));
	TestFalse(TEXT("Unknown preset reports an error"), Fixture.ViewModel->GetLastError().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIGalleryDragToCanvasTest, "CharacterCreationTools.TattooBuilder.UI.Gallery.DragToCanvas",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIGalleryDragToCanvasTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::LibraryEditorTests;
	FGalleryFixture Fixture(2);
	UCharacterEditTattooBuilderTool& Tool = *Fixture.Tool;

	// The op: artwork, preset id and view-model, 64x64 decorator.
	UTexture2D* Artwork = Fixture.Gallery->LoadPresetArtwork(TEXT("Preset00"));
	const TSharedRef<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> Op = UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp::New(Artwork, TEXT("Preset00"), Fixture.ViewModel.ToSharedRef());
	TestTrue(TEXT("Op artwork"), Op->GetArtwork() == Artwork);
	TestEqual(TEXT("Op preset"), Op->GetPresetId(), FName(TEXT("Preset00")));
	const TSharedPtr<SWidget> Decorator = Op->GetDefaultDecorator();
	if (TestTrue(TEXT("Decorator"), Decorator.IsValid()))
	{
		Decorator->SlatePrepass(1.f);
		TestEqual(TEXT("64x64 decorator"), FVector2D(Decorator->GetDesiredSize()), FVector2D(64.0, 64.0));
	}

	// Viewport drops go to the view-model's handler: plain select release only.
	int32 HoverCalls = 0;
	int32 Commits = 0;
	Fixture.ViewModel->SetViewportDropHandler([&HoverCalls, &Commits](const FVector2D&, UTexture2D*, FName, bool bInCommit)
		{
			(bInCommit ? Commits : HoverCalls)++;
			return true;
		});
	const FKey Select = Fixture.ViewModel->GetInputSettings().SelectButton;
	const FPointerEvent Plain(0, FVector2f(10.f, 10.f), FVector2f(9.f, 9.f), TSet<FKey>(), Select, 0.f, FModifierKeysState());
	Op->OnDragged(FDragDropEvent(Plain, Op));
	TestEqual(TEXT("Hover feedback outside widgets"), HoverCalls, 1);
	Op->OnDrop(/*bDropWasHandled*/ true, Plain);
	TestEqual(TEXT("A drop taken by a widget doesn't stamp"), Commits, 0);
	const FModifierKeysState Shift(true, false, false, false, false, false, false, false, false);
	Op->OnDrop(false, FPointerEvent(0, FVector2f(10.f, 10.f), FVector2f(9.f, 9.f), TSet<FKey>(), Select, 0.f, Shift));
	TestEqual(TEXT("A drop with a modifier does nothing"), Commits, 0);
	Op->OnDrop(false, Plain);
	TestEqual(TEXT("A plain release outside widgets stamps (S4 handler)"), Commits, 1);
	Fixture.ViewModel->SetViewportDropHandler(nullptr);

	// Canvas drop → UV layer at the drop UV (the canvas takes the op).
	const TSharedRef<SCharacterTattooBuilderUVCanvasView> View = SNew(SCharacterTattooBuilderUVCanvasView).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel);
	const TSharedPtr<SCharacterTattooBuilderUVCanvas> Canvas = View->GetCanvas();
	if (!TestTrue(TEXT("Canvas"), Canvas.IsValid()))
	{
		return false;
	}
	const FVector2D CanvasSize(400.0, 400.0);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(CanvasSize), FSlateLayoutTransform());
	const FVector2D DropUV(0.3, 0.6);
	const FVector2D Local = Canvas->UVToLocal(CanvasSize, DropUV);
	const FPointerEvent AtCanvas(0, FVector2f(Local), FVector2f(Local), TSet<FKey>(), Select, 0.f, FModifierKeysState());
	const FDragDropEvent DropEvent(AtCanvas, Op);
	const int32 Before = Tool.GetLayers().Num();
	Canvas->OnDragEnter(Geometry, DropEvent);
	Canvas->OnDragOver(Geometry, DropEvent);
	const FReply Reply = Canvas->OnDrop(Geometry, DropEvent);
	TestTrue(TEXT("The UV canvas takes the artwork drop"), Reply.IsEventHandled());
	if (TestEqual(TEXT("Canvas drop adds one layer"), Tool.GetLayers().Num(), Before + 1))
	{
		const FCharacterTattooBuilderLayer Layer = Tool.GetLayers().Last();
		TestTrue(TEXT("Preset artwork"), Layer.Artwork == Artwork);
		TestTrue(FString::Printf(TEXT("At the drop UV (%s)"), *Layer.UV.Center.ToString()), Layer.UV.Center.Equals(DropUV, 0.02));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageCore.h"
#include "MeshPaintCore.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSession.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "ScopedTransaction.h"
#include "Tests/MeshPaintGpuTestUtils.h"
#include "VirtualTextureEnum.h"
#include "VT/VirtualTextureAdapter.h"
#include "VT/VirtualTextureBuildSettings.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewTest, "Editor.MeshPainting.Gpu.Preview", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();

	FMeshPaintBrush Brush;
	Brush.Radius = 30.0f;
	Brush.Strength = 0.5f;
	Brush.PaintColor = FLinearColor(1.0f, 0.2f, 0.0f, 1.0f);
	FMeshPaintDab Dab;
	Dab.Normal = FVector::UpVector;

	Tests::FTestPaintScene Scene;
	// Shares the first scene's texture, and is never reached by a dab.
	Tests::FTestPaintScene SharingScene(FTransform(FVector(5000.0, 0.0, 0.0)));
	Tests::FTestPaintScene DoomedScene(FTransform(FVector(0.0, 5000.0, 0.0)));
	if (!Scene.IsValid() || !SharingScene.IsValid() || !DoomedScene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}
	SharingScene.Component->MeshPaintTextureAsset = Scene.Texture;
	TestTrue(TEXT("The sharing component uses the first texture"), SharingScene.Component->GetMeshPaintTexture() == Scene.Texture);

	// Without a session there is no preview.
	{
		UMeshComponent* Components[] = { Scene.Component };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"));
		Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
		Stroke.UpdatePreview();
		TestNull(TEXT("A stroke without a session sets no override"), Scene.Component->MeshPaintTextureOverride.Get());
		Stroke.Cancel();
	}

	{
		FMeshPaintSession Session;
		UMeshComponent* Components[] = { Scene.Component, SharingScene.Component, DoomedScene.Component };
		Session.SetComponents(Components);

		const FImage StartImage = [&Scene]() -> FImage
		{
			FImage Image;
			Scene.Texture->GetPartial<FTextureBuildData>().Source.GetMipImage(Image, 0);
			return Image;
		}();

		UTexture* Override = nullptr;
		{
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"), &Session);
			Stroke.ApplyDabs(MakeArrayView(&Dab, 1));
			TestNull(TEXT("No override before the preview is asked for"), Scene.Component->MeshPaintTextureOverride.Get());
			Stroke.UpdatePreview();

			Override = Scene.Component->MeshPaintTextureOverride;
			UVirtualTextureAdapter* Adapter = Cast<UVirtualTextureAdapter>(Override);
			if (!TestNotNull(TEXT("The painted component shows a virtual texture adapter"), Adapter))
			{
				return false;
			}

			FVirtualTextureBuildSettings BuildSettings;
			Scene.Texture->GetVirtualTextureBuildSettings(BuildSettings);
			TestFalse(TEXT("The adapter uses the paint texture's tile settings"), Adapter->bUseDefaultTileSizes);
			TestEqual(TEXT("Adapter tile size"), Adapter->TileSize, BuildSettings.TileSize);
			TestEqual(TEXT("Adapter tile border size"), Adapter->TileBorderSize, BuildSettings.TileBorderSize);
			TestTrue(TEXT("The adapter takes its format from the paint texture"), Adapter->OverrideWithTextureFormat == Scene.Texture);
			TestNotNull(TEXT("The adapter wraps a render target"), Cast<UTextureRenderTarget2D>(Adapter->Texture));
			TestTrue(TEXT("A component that shares the texture is bound too"), SharingScene.Component->MeshPaintTextureOverride == Override);
			TestNull(TEXT("A component with another texture is not bound"), DoomedScene.Component->MeshPaintTextureOverride.Get());

			// Every mesh paint texture is sampled through one page table and one physical texture, taken from the texture
			// that was allocated last. The texture the session keeps alive must not differ from a real one, or it would
			// point that binding at a pool the painted textures are not in.
			UTexture2D* Placeholder = Cast<UTexture2D>(FMeshPaintPreviewState::FindOrAdd(Session).GetPlaceholderTexture());
			UTexture2D* PaintTexture2D = Cast<UTexture2D>(Scene.Texture);
			if (TestNotNull(TEXT("The session keeps a placeholder mesh paint texture while it previews"), Placeholder) && TestNotNull(TEXT("The paint texture is a 2D texture"), PaintTexture2D))
			{
				Placeholder->BlockOnAnyAsyncBuild();
				PaintTexture2D->BlockOnAnyAsyncBuild();
				TestTrue(TEXT("The placeholder is virtual textured"), Placeholder->IsCurrentlyVirtualTextured());
				TestEqual(TEXT("The placeholder has the pixel format of a mesh paint texture"), (int32)Placeholder->GetPixelFormat(), (int32)PaintTexture2D->GetPixelFormat());
				AddInfo(FString::Printf(TEXT("Placeholder %d x %d format %d, paint texture %d x %d format %d"),
					Placeholder->GetSizeX(), Placeholder->GetSizeY(), (int32)Placeholder->GetPixelFormat(), PaintTexture2D->GetSizeX(), PaintTexture2D->GetSizeY(), (int32)PaintTexture2D->GetPixelFormat()));
			}

			Stroke.End();
		}
		TestTrue(TEXT("The override survives the commit"), Scene.Component->MeshPaintTextureOverride == Override);
		TestEqual(TEXT("After a commit the GPU copy matches the texture"), Scene.CountWorkingTexelsDifferentFromSource(), 0);

		// A second stroke, cancelled.
		{
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"), &Session);
			FMeshPaintDab OtherDab = Dab;
			OtherDab.Location = FVector(20.0, 20.0, 0.0);
			Stroke.ApplyDabs(MakeArrayView(&OtherDab, 1));
			Stroke.UpdatePreview();
			TestTrue(TEXT("The override is not replaced by a second stroke"), Scene.Component->MeshPaintTextureOverride == Override);
			Stroke.Cancel();
		}
		TestTrue(TEXT("The override survives a cancel"), Scene.Component->MeshPaintTextureOverride == Override);

		// An undo of something else on the component leaves the override alone.
		{
			{
				const FScopedTransaction Transaction(INVTEXT("Mesh paint test edit"));
				Scene.Component->Modify();
				Scene.Component->SetRelativeLocation(FVector(1.0, 0.0, 0.0));
			}
			GEditor->UndoTransaction();
			TestTrue(TEXT("Undo of a component edit does not touch the override"), Scene.Component->MeshPaintTextureOverride == Override);
		}

		// The texture goes back to its old content behind the session's back, as the undo of a stroke does.
		Scene.Texture->PreEditChange(nullptr);
		Scene.Texture->GetPartial<FTextureBuildData>().Source.Init(FImageView(StartImage));
		Scene.Texture->PostEditChange();
		TestTrue(TEXT("The GPU copy is out of date right after the texture changed"), Scene.CountWorkingTexelsDifferentFromSource() > 0);
		Session.Tick();
		TestEqual(TEXT("A tick brings the GPU copy back in line with the texture"), Scene.CountWorkingTexelsDifferentFromSource(), 0);
		TestTrue(TEXT("The override is kept through the refresh"), Scene.Component->MeshPaintTextureOverride == Override);

		// Something nulls the override.
		Scene.Component->SetMeshPaintTextureOverride(nullptr);
		Session.Tick();
		TestTrue(TEXT("A tick repairs an override that was removed"), Scene.Component->MeshPaintTextureOverride == Override);

		// A previewed component is destroyed.
		{
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"), &Session);
			FMeshPaintDab DoomedDab = Dab;
			DoomedDab.Location = FVector(0.0, 5000.0, 0.0);
			Stroke.ApplyDabs(MakeArrayView(&DoomedDab, 1));
			Stroke.UpdatePreview();
			TestNotNull(TEXT("The third component is previewed"), DoomedScene.Component->MeshPaintTextureOverride.Get());
			Stroke.End();
		}
		const TWeakObjectPtr<UStaticMeshComponent> DoomedComponent = DoomedScene.Component;
		DoomedScene.DestroyActor();
		Session.Tick();
		Session.Tick();
		// The component is destroyed but not collected yet, and an undo of the delete would bring it back as it is.
		UStaticMeshComponent const* DestroyedComponent = DoomedComponent.Get(/*bEvenIfGarbage*/ true);
		TestTrue(TEXT("A destroyed component does not keep the override"), DestroyedComponent != nullptr && DestroyedComponent->MeshPaintTextureOverride == nullptr);

		// The component stops using the painted texture.
		SharingScene.Component->MeshPaintTextureAsset = nullptr;
		Session.Tick();
		TestNull(TEXT("A component that no longer uses the texture loses the binding"), SharingScene.Component->MeshPaintTextureOverride.Get());
		TestTrue(TEXT("The other component keeps its binding"), Scene.Component->MeshPaintTextureOverride == Override);
	}

	TestNull(TEXT("Ending the session removes the override"), Scene.Component->MeshPaintTextureOverride.Get());

	// The texture is rewritten during the very first stroke of a session on it, when the preview has only just been made.
	{
		Tests::FTestPaintScene FirstStrokeScene(FTransform(FVector(0.0, -5000.0, 0.0)));
		FMeshPaintSession Session;
		UMeshComponent* Components[] = { FirstStrokeScene.Component };
		Session.SetComponents(Components);

		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::MeshPaintTexture, Brush, INVTEXT("Mesh paint test stroke"), &Session);
		FMeshPaintDab FirstDab = Dab;
		FirstDab.Location = FVector(0.0, -5000.0, 0.0);
		Stroke.ApplyDabs(MakeArrayView(&FirstDab, 1));
		Stroke.UpdatePreview();
		TestNotNull(TEXT("The first stroke is previewed"), FirstStrokeScene.Component->MeshPaintTextureOverride.Get());

		FImage OtherImage;
		FirstStrokeScene.Texture->GetPartial<FTextureBuildData>().Source.GetMipImage(OtherImage, 0);
		for (FColor& Texel : OtherImage.AsBGRA8())
		{
			Texel = FColor(200, 10, 10, 255);
		}
		FirstStrokeScene.Texture->PreEditChange(nullptr);
		FirstStrokeScene.Texture->GetPartial<FTextureBuildData>().Source.Init(FImageView(OtherImage));
		FirstStrokeScene.Texture->PostEditChange();

		Session.Tick();
		TestNotNull(TEXT("A texture change during the first stroke does not take the preview down"), FirstStrokeScene.Component->MeshPaintTextureOverride.Get());
		Stroke.Cancel();
	}

	UMeshPaintGpuSubsystem::GetChecked().ReleaseAll();
	TestEqual(TEXT("Nothing is held once the session has ended"), UMeshPaintGpuSubsystem::GetChecked().GetMemorySize(), (uint64)0);
	return true;
}

// The flush rectangle tests are named apart from Editor.MeshPainting.Gpu.Preview: a test whose full path is a prefix of
// another's does not run.
namespace UE::MeshPaintingGpu::Tests
{
	constexpr int32 GFlushTestTileSize = 8;
	constexpr int32 GFlushTestPageSize = 32;

	/** One bit per tile of a texture of InSize texels, set for the tiles at InTileCoords. */
	static TBitArray<> MakeFlushTestTiles(const FIntPoint InSize, TConstArrayView<FIntPoint> InTileCoords)
	{
		const int32 NumTilesPerRow = FMath::DivideAndRoundUp(InSize.X, GFlushTestTileSize);
		TBitArray<> Tiles(false, NumTilesPerRow * FMath::DivideAndRoundUp(InSize.Y, GFlushTestTileSize));
		for (FIntPoint const& TileCoord : InTileCoords)
		{
			Tiles[TileCoord.X + TileCoord.Y * NumTilesPerRow] = true;
		}
		return Tiles;
	}

	static FString FlushRectsToString(TConstArrayView<FIntRect> InRects)
	{
		FString Result;
		for (FIntRect const& Rect : InRects)
		{
			Result += FString::Printf(TEXT("[%d %d, %d %d] "), Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
		}
		return Result;
	}

	/** Checks the rectangles are exactly InExpected, in any order. */
	static void TestFlushRectsEqual(FAutomationTestBase& InOutTest, FString const& InWhat, TConstArrayView<FIntRect> InRects, TConstArrayView<FIntRect> InExpected)
	{
		bool bEqual = InRects.Num() == InExpected.Num();
		for (int32 Index = 0; bEqual && Index < InExpected.Num(); ++Index)
		{
			bEqual = InRects.Contains(InExpected[Index]);
		}
		InOutTest.TestTrue(FString::Printf(TEXT("%s: got %s, expected %s"), *InWhat, *FlushRectsToString(InRects), *FlushRectsToString(InExpected)), bEqual);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsOppositeCornersTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.OppositeCorners", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsOppositeCornersTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	const FIntPoint Size(1024, 1024);
	const FIntPoint TileCoords[] = { FIntPoint(0, 0), FIntPoint(127, 127) };
	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, TileCoords), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	const FIntRect Expected[] = { FIntRect(0, 0, 8, 8), FIntRect(1016, 1016, 1024, 1024) };
	Tests::TestFlushRectsEqual(*this, TEXT("Two tiles in opposite corners flush those two tiles, not the whole texture"), Rects, Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsRowAcrossPagesTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.RowAcrossTwoPages", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsRowAcrossPagesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	// Eight tiles of 8 texels from texel 0 span pages 0 and 1 of the first row of pages.
	const FIntPoint Size(1024, 1024);
	TArray<FIntPoint> TileCoords;
	for (int32 TileX = 0; TileX < 8; ++TileX)
	{
		TileCoords.Emplace(TileX, 0);
	}
	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, TileCoords), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	const FIntRect Expected[] = { FIntRect(0, 0, 64, 8) };
	Tests::TestFlushRectsEqual(*this, TEXT("A row of 8 adjacent tiles over two pages is one rectangle"), Rects, Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsBorderTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.BorderReachesNextPage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsBorderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	// Page (2, 2) spans texels 64 to 95. The tile covers texel columns 24 to 31 and rows 8 to 15 of that page.
	const FIntPoint Size(1024, 1024);
	const FIntPoint TileCoords[] = { FIntPoint((64 + 24) / Tests::GFlushTestTileSize, (64 + 8) / Tests::GFlushTestTileSize) };
	const TBitArray<> Tiles = Tests::MakeFlushTestTiles(Size, TileCoords);

	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tiles, Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	const FIntRect ExpectedWithoutBorder[] = { FIntRect(88, 72, 96, 80) };
	Tests::TestFlushRectsEqual(*this, TEXT("Without a border the rectangle ends at the page's edge"), Rects, ExpectedWithoutBorder);

	BuildPageFlushRects(Tiles, Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 2, Rects);
	const FIntRect ExpectedWithBorder[] = { FIntRect(86, 70, 98, 82) };
	Tests::TestFlushRectsEqual(*this, TEXT("With a border of 2 the rectangle reaches 2 texels into the page to the right"), Rects, ExpectedWithBorder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsRandomTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.RandomTiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsRandomTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	const FIntPoint Size(1024, 1024);
	constexpr int32 TileSize = Tests::GFlushTestTileSize;
	constexpr int32 PageSize = Tests::GFlushTestPageSize;
	const int32 NumTilesPerRow = Size.X / TileSize;
	const int32 NumPagesPerRow = Size.X / PageSize;
	for (int32 Seed = 1; Seed <= 16; ++Seed)
	{
		FRandomStream Random(Seed * 7919);
		const int32 NumTiles = Random.RandRange(1, 400);
		TArray<FIntPoint> TileCoords;
		TSet<int32> PagesWithTiles;
		for (int32 Index = 0; Index < NumTiles; ++Index)
		{
			// Half the tiles land near earlier ones, so neighbouring pages and runs over several page rows are common.
			FIntPoint TileCoord(Random.RandRange(0, NumTilesPerRow - 1), Random.RandRange(0, NumTilesPerRow - 1));
			if (!TileCoords.IsEmpty() && Random.FRand() < 0.5f)
			{
				FIntPoint const& Near = TileCoords[Random.RandRange(0, TileCoords.Num() - 1)];
				TileCoord = FIntPoint(FMath::Clamp(Near.X + Random.RandRange(-4, 4), 0, NumTilesPerRow - 1), FMath::Clamp(Near.Y + Random.RandRange(-4, 4), 0, NumTilesPerRow - 1));
			}
			TileCoords.AddUnique(TileCoord);
			PagesWithTiles.Add((TileCoord.X * TileSize / PageSize) + (TileCoord.Y * TileSize / PageSize) * NumPagesPerRow);
		}

		TArray<FIntRect> Rects;
		BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, TileCoords), Size, TileSize, PageSize, 0, Rects);

		int32 NumUnaligned = 0;
		int32 NumNotBoundingBox = 0;
		int32 NumReachingEmptyPage = 0;
		for (FIntRect const& Rect : Rects)
		{
			const bool bAligned = Rect.Min.X % TileSize == 0 && Rect.Min.Y % TileSize == 0 && Rect.Max.X % TileSize == 0 && Rect.Max.Y % TileSize == 0
				&& Rect.Min.X >= 0 && Rect.Min.Y >= 0 && Rect.Max.X <= Size.X && Rect.Max.Y <= Size.Y && Rect.Min.X < Rect.Max.X && Rect.Min.Y < Rect.Max.Y;
			if (!bAligned)
			{
				++NumUnaligned;
				continue;
			}

			FIntRect Bounds;
			bool bHasBounds = false;
			for (FIntPoint const& TileCoord : TileCoords)
			{
				const FIntRect TileRect(TileCoord * TileSize, (TileCoord + FIntPoint(1, 1)) * TileSize);
				if (Rect.Contains(TileRect.Min))
				{
					if (bHasBounds)
					{
						Bounds.Union(TileRect);
					}
					else
					{
						Bounds = TileRect;
						bHasBounds = true;
					}
				}
			}
			if (!bHasBounds || Bounds != Rect)
			{
				++NumNotBoundingBox;
			}

			for (int32 PageY = Rect.Min.Y / PageSize; PageY <= (Rect.Max.Y - 1) / PageSize; ++PageY)
			{
				for (int32 PageX = Rect.Min.X / PageSize; PageX <= (Rect.Max.X - 1) / PageSize; ++PageX)
				{
					if (!PagesWithTiles.Contains(PageX + PageY * NumPagesPerRow))
					{
						++NumReachingEmptyPage;
					}
				}
			}
		}

		int32 NumTilesNotInExactlyOne = 0;
		for (FIntPoint const& TileCoord : TileCoords)
		{
			const FIntRect TileRect(TileCoord * TileSize, (TileCoord + FIntPoint(1, 1)) * TileSize);
			int32 NumContaining = 0;
			for (FIntRect const& Rect : Rects)
			{
				if (Rect.Contains(TileRect.Min) && TileRect.Max.X <= Rect.Max.X && TileRect.Max.Y <= Rect.Max.Y)
				{
					++NumContaining;
				}
			}
			if (NumContaining != 1)
			{
				++NumTilesNotInExactlyOne;
			}
		}

		int32 NumOverlaps = 0;
		for (int32 IndexA = 0; IndexA < Rects.Num(); ++IndexA)
		{
			for (int32 IndexB = IndexA + 1; IndexB < Rects.Num(); ++IndexB)
			{
				FIntRect Overlap = Rects[IndexA];
				Overlap.Clip(Rects[IndexB]);
				if (Overlap.Area() > 0)
				{
					++NumOverlaps;
				}
			}
		}

		const FString Case = FString::Printf(TEXT("Seed %d, %d tiles, %d rectangles"), Seed, TileCoords.Num(), Rects.Num());
		TestEqual(FString::Printf(TEXT("%s: rectangles are tile aligned, inside the texture and not empty"), *Case), NumUnaligned, 0);
		TestEqual(FString::Printf(TEXT("%s: every set tile is inside exactly one rectangle"), *Case), NumTilesNotInExactlyOne, 0);
		TestEqual(FString::Printf(TEXT("%s: every rectangle is the bounding box of the set tiles it contains"), *Case), NumNotBoundingBox, 0);
		TestEqual(FString::Printf(TEXT("%s: no rectangle reaches into a page without a set tile"), *Case), NumReachingEmptyPage, 0);
		TestEqual(FString::Printf(TEXT("%s: rectangles do not overlap"), *Case), NumOverlaps, 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsAllTilesTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.AllTiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsAllTilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	const FIntPoint Size(1024, 1024);
	const TBitArray<> Tiles(true, (Size.X / Tests::GFlushTestTileSize) * (Size.Y / Tests::GFlushTestTileSize));
	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tiles, Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	const FIntRect Expected[] = { FIntRect(FIntPoint::ZeroValue, Size) };
	Tests::TestFlushRectsEqual(*this, TEXT("All tiles set flush the whole texture as one rectangle"), Rects, Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsReproducedPagesTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.ReproducedPages", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsReproducedPagesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	// The virtual texture system re-produces every page whose rectangle, grown by the page border, overlaps or touches a flushed
	// rectangle. Page (2, 2) spans texels 64 to 95, the border of a mesh paint texture page is 2.
	const FIntPoint Size(1024, 1024);
	constexpr int32 PageBorder = 2;
	const FIntPoint MiddleTile[] = { FIntPoint((64 + 8) / Tests::GFlushTestTileSize, (64 + 8) / Tests::GFlushTestTileSize) };
	const FIntPoint RightEdgeTile[] = { FIntPoint((64 + 24) / Tests::GFlushTestTileSize, (64 + 8) / Tests::GFlushTestTileSize) };

	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, MiddleTile), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	TestEqual(TEXT("A tile in the middle of a page re-produces that page only"), CountPagesReproducedByFlush(Rects, Size, Tests::GFlushTestPageSize, PageBorder), 1);

	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, RightEdgeTile), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	TestEqual(TEXT("A tile at the right edge of a page also re-produces the page to its right"), CountPagesReproducedByFlush(Rects, Size, Tests::GFlushTestPageSize, PageBorder), 2);

	const FIntPoint CornerTile[] = { FIntPoint((64 + 24) / Tests::GFlushTestTileSize, (64 + 24) / Tests::GFlushTestTileSize) };
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, CornerTile), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	TestEqual(TEXT("A tile in a page's corner re-produces the four pages around the corner"), CountPagesReproducedByFlush(Rects, Size, Tests::GFlushTestPageSize, PageBorder), 4);

	// Pages (2, 2) and (4, 2) both reach page (3, 2).
	const FIntPoint TilesAroundOnePage[] = { RightEdgeTile[0], FIntPoint(128 / Tests::GFlushTestTileSize, (64 + 8) / Tests::GFlushTestTileSize) };
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, TilesAroundOnePage), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	TestEqual(TEXT("Two separate tiles give two rectangles"), Rects.Num(), 2);
	TestEqual(TEXT("A page two rectangles reach counts once"), CountPagesReproducedByFlush(Rects, Size, Tests::GFlushTestPageSize, PageBorder), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsMergeAddsNoPageTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.MergeAddsNoPage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsMergeAddsNoPageTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	// Page A (2, 2) spans texels 64 to 95, its right neighbour B (3, 2) texels 96 to 127. A has a tile in its top tile row,
	// B one in its bottom tile row. One rectangle around both would span the full page height over both columns, and also
	// re-produce the page above B, (3, 1), and the page below A, (2, 3).
	const FIntPoint Size(1024, 1024);
	constexpr int32 PageBorder = 2;
	const FIntPoint TileCoords[] = { FIntPoint((64 + 8) / Tests::GFlushTestTileSize, 64 / Tests::GFlushTestTileSize), FIntPoint((96 + 8) / Tests::GFlushTestTileSize, (64 + 24) / Tests::GFlushTestTileSize) };
	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, TileCoords), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);
	const FIntRect Expected[] = { FIntRect(72, 64, 80, 72), FIntRect(104, 88, 112, 96) };
	Tests::TestFlushRectsEqual(*this, TEXT("Tiles at different heights of neighbouring pages stay two rectangles"), Rects, Expected);
	// A alone re-produces (2, 1) and (2, 2), B alone (3, 2) and (3, 3).
	TestEqual(TEXT("The flush re-produces the pages of each tile alone, not the page above B or the page below A"), CountPagesReproducedByFlush(Rects, Size, Tests::GFlushTestPageSize, PageBorder), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintPreviewFlushRectsClampedTest, "Editor.MeshPainting.Gpu.PreviewFlushRects.ClampedToTexture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintPreviewFlushRectsClampedTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	// 13 x 8 tiles: the last column of tiles crosses the right edge at texel 100, the last row crosses the bottom at 60.
	const FIntPoint Size(100, 60);
	const FIntPoint TileCoords[] = { FIntPoint(12, 7), FIntPoint(12, 2) };
	TArray<FIntRect> Rects;
	BuildPageFlushRects(Tests::MakeFlushTestTiles(Size, TileCoords), Size, Tests::GFlushTestTileSize, Tests::GFlushTestPageSize, 0, Rects);

	int32 NumOutside = 0;
	for (FIntRect const& Rect : Rects)
	{
		if (Rect.Min.X < 0 || Rect.Min.Y < 0 || Rect.Max.X > Size.X || Rect.Max.Y > Size.Y || Rect.IsEmpty())
		{
			++NumOutside;
		}
	}
	TestEqual(FString::Printf(TEXT("Every rectangle is inside the texture (%s)"), *Tests::FlushRectsToString(Rects)), NumOutside, 0);

	for (FIntPoint const& TileCoord : TileCoords)
	{
		FIntRect TileTexels(TileCoord * Tests::GFlushTestTileSize, (TileCoord + FIntPoint(1, 1)) * Tests::GFlushTestTileSize);
		TileTexels.Clip(FIntRect(FIntPoint::ZeroValue, Size));
		const bool bContained = Rects.ContainsByPredicate([&TileTexels](FIntRect const& InRect) -> bool
		{
			return InRect.Contains(TileTexels.Min) && TileTexels.Max.X <= InRect.Max.X && TileTexels.Max.Y <= InRect.Max.Y;
		});
		TestTrue(FString::Printf(TEXT("The texels of tile (%d, %d) inside the texture are flushed"), TileCoord.X, TileCoord.Y), bContained);
	}

	// Both tiles are in page column 3, on page rows 0 and 1, but they don't touch, so they stay apart.
	const FIntRect Expected[] = { FIntRect(96, 16, 100, 24), FIntRect(96, 56, 100, 60) };
	Tests::TestFlushRectsEqual(*this, TEXT("The two clamped tiles"), Rects, Expected);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Math/Color.h"
#include "MeshPaintBrushAlpha.h"
#include "MeshPaintSession.h"
#include "MeshPaintTextureCpuBackend.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** A transient texture whose source has the given red values, row by row, and no render resource. */
	static UTexture2D* MakeAlphaTexture(const FIntPoint InSize, TConstArrayView<uint8> InRed, const bool bInSRGB = false)
	{
		check(InRed.Num() == InSize.X * InSize.Y);
		TArray<FColor> Texels;
		Texels.Reserve(InRed.Num());
		for (const uint8 Red : InRed)
		{
			Texels.Add(FColor(Red, 0, 0, 255));
		}

		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->SRGB = bInSRGB;
		// FColor is laid out as BGRA.
		Texture->GetPartial<FTextureBuildData>().Source.Init(InSize.X, InSize.Y, 1, 1, TSF_BGRA8, (uint8 const*)Texels.GetData());
		return Texture;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintBrushAlphaTest, "Editor.MeshPainting.Core.BrushAlpha", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintBrushAlphaTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	// 2 x 2: 1 0 / 0 1.
	{
		const uint8 Red[] = { 255, 0, 0, 255 };
		const TSharedPtr<const FMeshPaintBrushAlpha> Alpha = FMeshPaintBrushAlpha::Create(Tests::MakeAlphaTexture(FIntPoint(2, 2), Red));
		if (!TestTrue(TEXT("A 2 x 2 source decodes"), Alpha.IsValid()))
		{
			return false;
		}
		TestEqual(TEXT("A 2 x 2 source has two mips"), Alpha->GetNumMips(), 2);
		TestEqual(TEXT("The centre of the top left texel is 1"), Alpha->Sample(FVector2f(0.25f, 0.25f), 0.0f), 1.0f);
		TestEqual(TEXT("The centre of the top right texel is 0"), Alpha->Sample(FVector2f(0.75f, 0.25f), 0.0f), 0.0f);
		TestEqual(TEXT("The middle of mip 0 is 0.5"), Alpha->Sample(FVector2f(0.5f, 0.5f), 0.0f), 0.5f);
		const FVector2f MipOneUVs[] = { FVector2f(0.0f, 0.0f), FVector2f(0.25f, 0.25f), FVector2f(0.9f, 0.1f), FVector2f(1.0f, 1.0f) };
		for (FVector2f const& UV : MipOneUVs)
		{
			TestEqual(FString::Printf(TEXT("Mip 1 is 0.5 at %s"), *UV.ToString()), Alpha->Sample(UV, 1.0f), 0.5f);
		}
		TestEqual(TEXT("Half way between mip 0 and mip 1 at the top left centre"), Alpha->Sample(FVector2f(0.25f, 0.25f), 0.5f), 0.75f);
		TestEqual(TEXT("A mip past the last one is the last one"), Alpha->Sample(FVector2f(0.25f, 0.25f), 5.0f), 0.5f);

		// Clamped addressing: outside 0..1 the edge texels repeat.
		TestEqual(TEXT("Left of the texture on the top row"), Alpha->Sample(FVector2f(-3.0f, 0.25f), 0.0f), 1.0f);
		TestEqual(TEXT("Right of the texture on the top row"), Alpha->Sample(FVector2f(4.0f, 0.25f), 0.0f), 0.0f);
		TestEqual(TEXT("Above the top right texel"), Alpha->Sample(FVector2f(0.75f, -2.0f), 0.0f), 0.0f);
		TestEqual(TEXT("Below and right of the bottom right texel"), Alpha->Sample(FVector2f(1.0e6f, 1.0e6f), 0.0f), 1.0f);
	}

	// 6 x 3, not square and not a power of two.
	{
		TArray<uint8> Red;
		for (int32 Y = 0; Y < 3; ++Y)
		{
			for (int32 X = 0; X < 6; ++X)
			{
				Red.Add((uint8)(X * 51));
			}
		}
		const TSharedPtr<const FMeshPaintBrushAlpha> Alpha = FMeshPaintBrushAlpha::Create(Tests::MakeAlphaTexture(FIntPoint(6, 3), Red));
		if (!TestTrue(TEXT("A 6 x 3 source decodes"), Alpha.IsValid()))
		{
			return false;
		}
		if (TestEqual(TEXT("A 6 x 3 source has three mips"), Alpha->GetNumMips(), 3))
		{
			TestEqual(TEXT("Mip 0 is 6 x 3"), Alpha->GetMipSize(0), FIntPoint(6, 3));
			TestEqual(TEXT("Mip 1 is 3 x 1"), Alpha->GetMipSize(1), FIntPoint(3, 1));
			TestEqual(TEXT("Mip 2 is 1 x 1"), Alpha->GetMipSize(2), FIntPoint(1, 1));
			TestEqual(TEXT("Mip 1 holds 3 texels"), Alpha->GetMip(1).Num(), 3);
			TestEqual(TEXT("Mip 1 averages two columns"), Alpha->GetMip(1)[0], 0.1f, 1.e-6f);
			TestEqual(TEXT("Mip 2 is the average of the source"), Alpha->GetMip(2)[0], 0.5f, 1.e-6f);
		}
	}

	// An sRGB source is converted to linear.
	{
		const uint8 Red[] = { 128 };
		const TSharedPtr<const FMeshPaintBrushAlpha> Alpha = FMeshPaintBrushAlpha::Create(Tests::MakeAlphaTexture(FIntPoint(1, 1), Red, true));
		if (TestTrue(TEXT("An sRGB source decodes"), Alpha.IsValid()))
		{
			TestEqual(TEXT("An sRGB source is linear"), Alpha->GetMip(0)[0], FLinearColor::FromSRGBColor(FColor(128, 0, 0)).R, 1.e-4f);
		}
	}

	// A source larger than 1024 starts from the first mip that fits.
	{
		TArray<uint8> Red;
		Red.SetNumZeroed(2048 * 4);
		const TSharedPtr<const FMeshPaintBrushAlpha> Alpha = FMeshPaintBrushAlpha::Create(Tests::MakeAlphaTexture(FIntPoint(2048, 4), Red));
		if (TestTrue(TEXT("A large source decodes"), Alpha.IsValid()))
		{
			TestEqual(TEXT("Mip 0 of a 2048 x 4 source is 1024 x 2"), Alpha->GetMipSize(0), FIntPoint(1024, 2));
		}
	}

	TestFalse(TEXT("A null texture gives no alpha"), FMeshPaintBrushAlpha::Create(nullptr).IsValid());
	TestFalse(TEXT("A texture without a source gives no alpha"), FMeshPaintBrushAlpha::Create(NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient)).IsValid());

	// The session decodes once, and again when the source changes.
	{
		FMeshPaintSession Session;
		const uint8 Black[] = { 0 };
		UTexture2D* Texture = Tests::MakeAlphaTexture(FIntPoint(1, 1), Black);
		const TSharedPtr<const FMeshPaintBrushAlpha> First = Session.FindOrAddBrushAlpha(Texture);
		if (!TestTrue(TEXT("The session decodes the alpha"), First.IsValid()))
		{
			return false;
		}
		TestTrue(TEXT("Asking again gives the same alpha"), Session.FindOrAddBrushAlpha(Texture) == First);
		TestEqual(TEXT("The first source is black"), First->GetMip(0)[0], 0.0f);

		const FColor White(255, 255, 255, 255);
		Texture->GetPartial<FTextureBuildData>().Source.Init(1, 1, 1, 1, TSF_BGRA8, (uint8 const*)&White);
		const TSharedPtr<const FMeshPaintBrushAlpha> Edited = Session.FindOrAddBrushAlpha(Texture);
		if (TestTrue(TEXT("The session decodes the edited alpha"), Edited.IsValid()))
		{
			TestEqual(TEXT("After the edit the session gives the new values"), Edited->GetMip(0)[0], 1.0f);
		}
		TestEqual(TEXT("An alpha decoded before the edit keeps its values"), First->GetMip(0)[0], 0.0f);
		TestFalse(TEXT("The session gives no alpha for a null texture"), Session.FindOrAddBrushAlpha(nullptr).IsValid());

		// The decode depends on the sRGB flag, which changes without a new source id.
		const uint8 Grey[] = { 128 };
		UTexture2D* GreyTexture = Tests::MakeAlphaTexture(FIntPoint(1, 1), Grey);
		const TSharedPtr<const FMeshPaintBrushAlpha> Linear = Session.FindOrAddBrushAlpha(GreyTexture);
		GreyTexture->SRGB = true;
		const TSharedPtr<const FMeshPaintBrushAlpha> SRGB = Session.FindOrAddBrushAlpha(GreyTexture);
		if (TestTrue(TEXT("The session decodes the grey alpha"), Linear.IsValid() && SRGB.IsValid()))
		{
			TestEqual(TEXT("A linear grey source is read as stored"), Linear->GetMip(0)[0], 128.0f / 255.0f, 1.e-4f);
			TestEqual(TEXT("After turning sRGB on the session gives the linear value of the sRGB grey"), SRGB->GetMip(0)[0], FLinearColor::FromSRGBColor(FColor(128, 0, 0)).R, 1.e-4f);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintCpuAlphaFootprintTest, "Editor.MeshPainting.Core.CpuAlphaFootprint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintCpuAlphaFootprintTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	UWorld* World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr;
	UStaticMesh* PlaneMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (World == nullptr || PlaneMesh == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no editor world or no plane mesh."));
		return true;
	}

	// The engine plane is two triangles over 100 x 100 units. With a 2048 x 2048 texture a texel is about 0.05 units.
	const int32 TextureSize = 2048;
	TArray<uint8> Grey;
	Grey.Init(64, TextureSize * TextureSize);
	UTexture2D* PaintTexture = Tests::MakeAlphaTexture(FIntPoint(TextureSize, TextureSize), Grey);

	const bool bLevelWasDirty = World->GetOutermost()->IsDirty();
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, SpawnParameters);
	if (!TestNotNull(TEXT("The test actor spawned"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyActor(Actor);
		World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
	};
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(PlaneMesh);
	Component->SetMeshPaintTexture(PaintTexture);

	const uint8 White[] = { 255 };
	UTexture2D* Alpha = Tests::MakeAlphaTexture(FIntPoint(1, 1), White);

	FMeshPaintBrush Brush;
	Brush.Radius = 2.0f;
	Brush.Strength = 1.0f;

	FMeshPaintDab Dab;
	Dab.Location = FVector(10.0, 10.0, 0.0);
	Dab.Normal = FVector::UpVector;

	Private::FTextureCpuBackend Backend;
	if (!TestTrue(TEXT("The CPU backend takes the plane"), Backend.BeginTarget(FMeshPaintTargetKey(Component))))
	{
		return false;
	}
	Backend.SetBrushAlpha(Alpha, {});
	Backend.ApplyDabs(MakeArrayView(&Dab, 1), Brush);
	const int32 NumGathered = Backend.GetLargestDabGatherCount();
	Backend.Cancel();

	// The square of the alpha covers (2 R / texel size) texels on a side. Its bounds, the zero coverage texels kept inside the
	// triangles and the one texel gutter stay within a small multiple of it.
	const double TexelsPerUnit = (double)TextureSize / 100.0;
	const int32 SquareTexels = FMath::CeilToInt32(FMath::Square(2.0 * Brush.Radius * TexelsPerUnit));
	TestTrue(FString::Printf(TEXT("One alpha dab gathers texels (%d)"), NumGathered), NumGathered >= SquareTexels / 2);
	TestTrue(FString::Printf(TEXT("One small alpha dab gathers a few times its square, not the whole triangles (%d texels gathered, the square covers %d)"), NumGathered, SquareTexels),
		NumGathered <= 4 * SquareTexels);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

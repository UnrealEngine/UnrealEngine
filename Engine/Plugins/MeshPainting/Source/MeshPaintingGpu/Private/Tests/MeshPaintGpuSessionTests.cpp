// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/AutomationTest.h"
#include "Tests/MeshPaintGpuTestUtils.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	static void InitSource(UTexture2D* InOutTexture, const FColor InColor)
	{
		constexpr int32 Size = 16;
		TArray<FColor> Texels;
		Texels.Init(InColor, Size * Size);
		InOutTexture->GetPartial<FTextureBuildData>().Source.Init(Size, Size, 1, 1, TSF_BGRA8, (uint8 const*)Texels.GetData());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintGpuSessionTest, "Editor.MeshPainting.Gpu.Session", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintGpuSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();
	const FIntRect WholeTexture(0, 0, 16, 16);
	// The source is 8 bit sRGB, the working texture 16 bit or float linear.
	constexpr float Tolerance = 1.e-3f;

	UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	Texture->SRGB = true;
	Tests::InitSource(Texture, FColor(128, 64, 32, 255));

	FGpuWorkingTexture* WorkingTexture = Session.AcquireWorkingTexture(Texture);
	if (!TestNotNull(TEXT("Working texture created"), WorkingTexture))
	{
		return false;
	}
	TestEqual(TEXT("8 bit sources use the working format this GPU can load for them"), (int32)WorkingTexture->Format, (int32)GetWorkingTextureFormat(false));
	{
		const TArray<FLinearColor> Texels = Session.ReadRect(*WorkingTexture, WholeTexture);
		TestEqual(TEXT("The whole working texture is read back"), Texels.Num(), 16 * 16);
		TestTrue(TEXT("Holds the decoded linear source"), Texels.Num() > 0 && Texels[0].Equals(FLinearColor(FColor(128, 64, 32, 255)), Tolerance));
		TestTrue(TEXT("Holds the decoded linear source in the last texel"), Texels.Num() > 0 && Texels.Last().Equals(FLinearColor(FColor(128, 64, 32, 255)), Tolerance));
	}
	Session.ReleaseWorkingTexture(WorkingTexture);

	TestTrue(TEXT("Same entry when the source is unchanged"), Session.AcquireWorkingTexture(Texture) == WorkingTexture);
	Session.ReleaseWorkingTexture(WorkingTexture);

	// A partial upload only changes its rect.
	{
		const FLinearColor Patch[] = { FLinearColor(1.0f, 0.0f, 0.0f, 1.0f), FLinearColor(0.0f, 1.0f, 0.0f, 1.0f) };
		Session.UploadRect(*WorkingTexture, FIntRect(3, 5, 5, 6), Patch);
		const TArray<FLinearColor> Texels = Session.ReadRect(*WorkingTexture, WholeTexture);
		if (TestTrue(TEXT("The working texture was read back after the upload"), Texels.Num() == 16 * 16))
		{
			TestTrue(TEXT("Uploaded rect, first texel"), Texels[5 * 16 + 3].Equals(Patch[0], Tolerance));
			TestTrue(TEXT("Uploaded rect, second texel"), Texels[5 * 16 + 4].Equals(Patch[1], Tolerance));
			TestTrue(TEXT("Texels outside the rect are untouched"), Texels[5 * 16 + 5].Equals(FLinearColor(FColor(128, 64, 32, 255)), Tolerance));
		}
	}

	// The texture changes behind the session's back, as an undo or another tool would do.
	Tests::InitSource(Texture, FColor(10, 20, 30, 255));
	TestTrue(TEXT("Still the same entry after the source changed"), Session.AcquireWorkingTexture(Texture) == WorkingTexture);
	{
		const TArray<FLinearColor> Texels = Session.ReadRect(*WorkingTexture, WholeTexture);
		TestTrue(TEXT("Uploaded again after the source changed"), Texels.Num() > 0 && Texels[5 * 16 + 3].Equals(FLinearColor(FColor(10, 20, 30, 255)), Tolerance));
	}

	// A stale working texture is uploaded again even though the source is the same.
	WorkingTexture->bStale = true;
	Session.UploadRect(*WorkingTexture, FIntRect(0, 0, 1, 1), MakeArrayView(&FLinearColor::White, 1));
	Session.ReleaseWorkingTexture(WorkingTexture);
	Session.AcquireWorkingTexture(Texture);
	{
		const TArray<FLinearColor> Texels = Session.ReadRect(*WorkingTexture, WholeTexture);
		TestTrue(TEXT("Uploaded again when stale"), Texels.Num() > 0 && Texels[0].Equals(FLinearColor(FColor(10, 20, 30, 255)), Tolerance));
	}

	// In use entries survive a release.
	Session.ReleaseAll();
	TestTrue(TEXT("A working texture in use is kept"), Session.GetMemorySize() > 0);
	Session.ReleaseWorkingTexture(WorkingTexture);

	// Atlas cache.
	{
		Tests::FTestPaintScene Scene;
		if (Scene.IsValid())
		{
			UE::MeshPaintingCore::Private::FAdapterCache AdapterCache;
			const TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Scene.Component, 0);
			if (TestTrue(TEXT("The test scene has a paint adapter"), Adapter.IsValid()))
			{
				const FIntPoint AtlasSize(64, 64);
				TSharedPtr<FMeshPaintUVAtlas> Atlas = Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize);
				if (TestTrue(TEXT("Atlas baked from the component"), Atlas.IsValid()))
				{
					TestTrue(TEXT("Atlas is cached"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize) == Atlas);
					TestTrue(TEXT("Another size is another atlas"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, FIntPoint(32, 32)) != Atlas);

					// The mesh is rebuilt. The session must not hand out the atlas of the old geometry.
					FMeshPaintUVAtlas const* OldAtlas = Atlas.Get();
					Scene.Component->GetStaticMesh()->OnPostMeshBuild().Broadcast(Scene.Component->GetStaticMesh());
					const TSharedPtr<FMeshPaintUVAtlas> NewAtlas = Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize);
					TestTrue(TEXT("Atlas is baked again after the mesh was rebuilt"), NewAtlas.IsValid() && NewAtlas.Get() != OldAtlas);
				}
			}
		}
		else
		{
			AddInfo(TEXT("The atlas cache checks were skipped, the test scene could not be set up."));
		}
	}

	Session.ReleaseAll();
	TestEqual(TEXT("Release frees everything"), Session.GetMemorySize(), (uint64)0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintGpuAtlasCacheGutterWidthTest, "Editor.MeshPainting.Gpu.AtlasCache.GutterWidth", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintGpuAtlasCacheGutterWidthTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
	Session.ReleaseAll();

	Tests::FTestPaintScene Scene;
	if (!Scene.IsValid())
	{
		AddInfo(TEXT("Skipped, the test scene could not be set up."));
		return true;
	}
	UE::MeshPaintingCore::Private::FAdapterCache AdapterCache;
	const TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Scene.Component, 0);
	if (!TestTrue(TEXT("The test scene has a paint adapter"), Adapter.IsValid()))
	{
		return false;
	}

	const FIntPoint AtlasSize(64, 64);
	const TSharedPtr<FMeshPaintUVAtlas> Width1Atlas = Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, 1);
	if (!TestTrue(TEXT("Atlas with a 1 texel gutter baked"), Width1Atlas.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("The same width is served from the cache"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, 1) == Width1Atlas);
	TestTrue(TEXT("The default width is the 1 texel atlas"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize) == Width1Atlas);

	const TSharedPtr<FMeshPaintUVAtlas> Width2Atlas = Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, 2);
	TestTrue(TEXT("Another width is another atlas"), Width2Atlas.IsValid() && Width2Atlas != Width1Atlas);
	TestTrue(TEXT("The other width is served from the cache too"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, 2) == Width2Atlas);
	TestTrue(TEXT("The first width is still cached after the other was baked"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, 1) == Width1Atlas);

	const TSharedPtr<FMeshPaintUVAtlas> Width0Atlas = Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, 0);
	TestTrue(TEXT("No gutter is a third atlas"), Width0Atlas.IsValid() && Width0Atlas != Width1Atlas && Width0Atlas != Width2Atlas);
	TestTrue(TEXT("A negative width is the atlas without a gutter"), Session.FindOrBakeAtlas(Scene.Component, *Adapter, 0, AtlasSize, -1) == Width0Atlas);

	Session.ReleaseAll();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintGpuWorkingFormatChoiceTest, "Editor.MeshPainting.Gpu.WorkingFormat.Choice", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintGpuWorkingFormatChoiceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	// The arguments are the float source flag, then typed loads of PF_A16B16G16R16, then typed loads of PF_A32B32G32R32F.
	TestEqual(TEXT("An 8 or 16 bit source uses the 16 bit format when the GPU can load it"), (int32)ChooseWorkingTextureFormat(false, true, true), (int32)PF_A16B16G16R16);
	TestEqual(TEXT("An 8 or 16 bit source uses the float format when the GPU can't load the 16 bit one, as on Metal"), (int32)ChooseWorkingTextureFormat(false, false, true), (int32)PF_A32B32G32R32F);
	TestEqual(TEXT("A float source uses the float format"), (int32)ChooseWorkingTextureFormat(true, true, true), (int32)PF_A32B32G32R32F);
	TestEqual(TEXT("A float source uses the float format whatever the 16 bit support"), (int32)ChooseWorkingTextureFormat(true, false, true), (int32)PF_A32B32G32R32F);
	TestEqual(TEXT("A float source has no format without float typed loads"), (int32)ChooseWorkingTextureFormat(true, true, false), (int32)PF_Unknown);
	TestEqual(TEXT("An 8 or 16 bit source has no format without either typed load"), (int32)ChooseWorkingTextureFormat(false, false, false), (int32)PF_Unknown);
	TestEqual(TEXT("An 8 or 16 bit source keeps the 16 bit format without float typed loads"), (int32)ChooseWorkingTextureFormat(false, true, false), (int32)PF_A16B16G16R16);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintGpuLayerMaskFormatChoiceTest, "Editor.MeshPainting.Gpu.WorkingFormat.LayerMaskChoice", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintGpuLayerMaskFormatChoiceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	TestEqual(TEXT("A 16 bit working texture has a 16 bit stroke mask"), (int32)GetLayerMaskFormat(PF_A16B16G16R16), (int32)PF_G16);
	TestEqual(TEXT("A float working texture has a float stroke mask, a 16 bit one would be coarser than the texture"), (int32)GetLayerMaskFormat(PF_A32B32G32R32F), (int32)PF_R32_FLOAT);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

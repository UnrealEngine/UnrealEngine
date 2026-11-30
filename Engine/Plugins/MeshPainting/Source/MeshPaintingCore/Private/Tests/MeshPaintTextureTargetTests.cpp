// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Texture2D.h"
#include "MeshPaintCore.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureAssets.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureTargetTest, "Editor.MeshPainting.Core.TextureTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureTargetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	AddExpectedMessage(TEXT("A texture asset stroke was started without a texture, it paints nothing."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

	const int32 QueueLength = GEditor->Trans->GetQueueLength();
	{
		FMeshPaintStroke Stroke(TConstArrayView<UMeshComponent*>(), FMeshPaintTextureTarget(), FMeshPaintBrush(), INVTEXT("Test"));
		Stroke.ApplyDab(FMeshPaintDab());
		TestEqual(TEXT("A stroke without a texture paints no component"), Stroke.GetPaintedComponents().Num(), 0);
		Stroke.End();
	}
	TestEqual(TEXT("A stroke without a texture leaves no undo entry"), GEditor->Trans->GetQueueLength(), QueueLength);

	TestTrue(TEXT("The CPU has a texture asset backend"), CreateCpuBackend(EMeshPaintStrokeTarget::TextureAsset, FMeshPaintBackendParams()).IsValid());
	TestEqual(TEXT("TextureAsset keeps its value"), StaticEnum<EMeshPaintStrokeTarget>()->GetValueByName("TextureAsset"), (int64)2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintTextureAssetRulesTest, "Editor.MeshPainting.Core.TextureAssetRules", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintTextureAssetRulesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	// Only the source is read, so the textures are never built.
	const auto MakeTexture = [](const int32 InSizeX, const int32 InSizeY, const int32 InNumSlices, const ETextureSourceFormat InFormat) -> UTexture2D*
	{
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->GetPartial<FTextureBuildData>().Source.Init(InSizeX, InSizeY, InNumSlices, 1, InFormat);
		return Texture;
	};

	TestTrue(TEXT("Null is NoTexture"), GetTextureAssetPaintSupport(nullptr) == ETextureAssetPaintSupport::NoTexture);
	TestTrue(TEXT("A texture without source is NoSource"), GetTextureAssetPaintSupport(NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient)) == ETextureAssetPaintSupport::NoSource);
	TestTrue(TEXT("BGRA8 4 x 4 is Paintable"), GetTextureAssetPaintSupport(MakeTexture(4, 4, 1, TSF_BGRA8)) == ETextureAssetPaintSupport::Paintable);
	TestTrue(TEXT("RGBA16F 4 x 4 is Paintable"), GetTextureAssetPaintSupport(MakeTexture(4, 4, 1, TSF_RGBA16F)) == ETextureAssetPaintSupport::Paintable);
	TestTrue(TEXT("G16 4 x 4 is Paintable"), GetTextureAssetPaintSupport(MakeTexture(4, 4, 1, TSF_G16)) == ETextureAssetPaintSupport::Paintable);

	UTexture2D* NormalMap = MakeTexture(4, 4, 1, TSF_BGRA8);
	NormalMap->CompressionSettings = TC_Normalmap;
	TestTrue(TEXT("A normal map is NormalMap"), GetTextureAssetPaintSupport(NormalMap) == ETextureAssetPaintSupport::NormalMap);

	TestTrue(TEXT("8192 x 1 is Paintable"), GetTextureAssetPaintSupport(MakeTexture(GMaxTextureAssetPaintSize, 1, 1, TSF_BGRA8)) == ETextureAssetPaintSupport::Paintable);
	TestTrue(TEXT("8193 x 1 is TooLarge"), GetTextureAssetPaintSupport(MakeTexture(GMaxTextureAssetPaintSize + 1, 1, 1, TSF_BGRA8)) == ETextureAssetPaintSupport::TooLarge);
	TestTrue(TEXT("2 slices is UnsupportedLayout"), GetTextureAssetPaintSupport(MakeTexture(4, 4, 2, TSF_BGRA8)) == ETextureAssetPaintSupport::UnsupportedLayout);

	const ETextureAssetPaintSupport Unpaintable[] = { ETextureAssetPaintSupport::NoTexture, ETextureAssetPaintSupport::NoSource, ETextureAssetPaintSupport::UnsupportedLayout, ETextureAssetPaintSupport::NormalMap, ETextureAssetPaintSupport::TooLarge };
	for (const ETextureAssetPaintSupport Support : Unpaintable)
	{
		TestTrue(FString::Printf(TEXT("Support %d has a text"), (int32)Support), !GetTextureAssetPaintSupportText(Support).IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

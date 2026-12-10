// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/BillboardComponent.h"
#include "Engine/Texture2D.h"
#include "Sprite/MassEngineSpriteFragments.h"
#include "Sprite/MassSpriteRenderStateHelper.h"
#include "SpriteSceneProxyDesc.h"

#define UE_MASS_SPRITE_TEST_ROOT "System.Engine.Mass.MassEngine.Sprite"

// The sprite desc build and the sprite bounds are pure functions of the authored fragments,
// so these tests need no world, no scene and never construct a proxy.
namespace MassEngineSpriteTests
{

/** Deliberately non-square, so a bounds computation that took the wrong axis fails. */
constexpr int32 TextureSizeX = 64;
constexpr int32 TextureSizeY = 32;
constexpr float LargerTextureDimension = 64.0f;

} // namespace MassEngineSpriteTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineSpriteDescFromFragmentsTest, UE_MASS_SPRITE_TEST_ROOT ".DescFromFragments"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineSpriteDescFromFragmentsTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineSpriteTests;

	UTexture2D* Texture = UTexture2D::CreateTransient(TextureSizeX, TextureSizeY);
	UTEST_NOT_NULL(TEXT("The transient sprite texture"), Texture);

	FMassEditorSpriteFragment SpriteFragment;
	SpriteFragment.Sprite = Texture;
	SpriteFragment.SpriteCategory = FName(TEXT("MassEngineSpriteTestCategory"));
	SpriteFragment.Color = FLinearColor(0.25f, 0.5f, 0.75f, 1.0f);
	SpriteFragment.ScreenSize = 0.01f;
	SpriteFragment.SpriteScale = 0.5f;
	SpriteFragment.bIsScreenSizeScaled = true;

	FSpriteSceneProxyDesc Desc;
	FMassSpriteRenderStateHelper::InitializeSpriteSceneProxyDescFromFragments(SpriteFragment, /*VisualizationFragment*/nullptr, Desc);

	TestTrue(TEXT("The texture reaches the desc"), Desc.Sprite == Texture);
	TestEqual(TEXT("The category reaches the desc"), Desc.SpriteCategory, SpriteFragment.SpriteCategory);
	TestTrue(TEXT("The tint reaches the desc"), Desc.Color == SpriteFragment.Color);
	TestEqual(TEXT("The screen size reaches the desc"), Desc.ScreenSize, SpriteFragment.ScreenSize);
	TestEqual(TEXT("The sprite scale reaches the desc"), Desc.SpriteScale, SpriteFragment.SpriteScale);
	TestTrue(TEXT("Screen size scaling reaches the desc"), Desc.bIsScreenSizeScaled);
	TestEqual(TEXT("The editor scale comes from the global billboard scale"), Desc.EditorScale, UBillboardComponent::EditorScale);
	TestEqual(TEXT("The icon ignores the entity's scale, as an absolute-scale billboard does"), Desc.TransformScale, 1.0f);
	TestTrue(TEXT("The icon is hidden in game, as UBillboardComponent::bHiddenInGame is"), Desc.bIsHidden != 0);
	TestTrue(TEXT("The icon is selectable, which is the whole reason it exists"), Desc.bSelectable != 0);
	TestFalse(TEXT("Without an editor visualization fragment the icon is not selected"), Desc.bShouldRenderSelected != 0);
	TestTrue(TEXT("Without an editor visualization fragment the icon is visible in editor views"), Desc.bIsVisibleEditor != 0);

	// Selection and hidden-in-editor state come from the sprite's own visualization fragment, never from the mesh's.
	FMassEditorSpriteVisualizationFragment VisualizationFragment;
	VisualizationFragment.bShouldRenderSelected = true;
	VisualizationFragment.bHiddenInEditor = true;
	FMassSpriteRenderStateHelper::InitializeSpriteSceneProxyDescFromFragments(SpriteFragment, &VisualizationFragment, Desc);

	TestTrue(TEXT("Selection reaches the desc"), Desc.bShouldRenderSelected != 0);
	TestTrue(TEXT("Hidden in editor reaches the desc"), Desc.bIsHiddenEd != 0);
	TestFalse(TEXT("Hidden in editor clears the desc's editor visibility"), Desc.bIsVisibleEditor != 0);
	TestFalse(TEXT("An icon never renders in level instance editing state, which the editor drives on meshes only"), Desc.bLevelInstanceEditingState != 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineSpriteBoundsTest, UE_MASS_SPRITE_TEST_ROOT ".BoundsFollowTheTransform"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineSpriteBoundsTest::RunTest(const FString& Parameters)
{
	using namespace MassEngineSpriteTests;

	UTexture2D* Texture = UTexture2D::CreateTransient(TextureSizeX, TextureSizeY);
	UTEST_NOT_NULL(TEXT("The transient sprite texture"), Texture);

	FMassEditorSpriteFragment SpriteFragment;
	SpriteFragment.Sprite = Texture;

	// The scale is deliberately not one: an absolute-scale billboard must ignore the entity's own scale.
	const FTransform Transform(FQuat::Identity, FVector(100.0, 200.0, 300.0), FVector(4.0));

	FBoxSphereBounds LocalBounds;
	FBoxSphereBounds WorldBounds;
	FMassSpriteRenderStateHelper::CalculateSpriteBounds(SpriteFragment, Transform, LocalBounds, WorldBounds);

	TestEqual(TEXT("The local box extent is the larger texture dimension"), static_cast<float>(LocalBounds.BoxExtent.X), LargerTextureDimension);
	TestTrue(TEXT("The world bounds sit at the entity's location"), WorldBounds.Origin.Equals(Transform.GetLocation()));
	TestEqual(TEXT("The entity's scale does not grow the icon's bounds"), static_cast<float>(WorldBounds.BoxExtent.X), LargerTextureDimension);

	// A textureless sprite gets no proxy; the unit fallback only keeps the bounds non-degenerate for whoever computes them anyway.
	SpriteFragment.Sprite = nullptr;
	FMassSpriteRenderStateHelper::CalculateSpriteBounds(SpriteFragment, Transform, LocalBounds, WorldBounds);
	TestEqual(TEXT("A textureless sprite falls back to unit bounds"), static_cast<float>(LocalBounds.BoxExtent.X), 1.0f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassEngineSpriteUsedMaterialsTest, UE_MASS_SPRITE_TEST_ROOT ".DescReportsNoMaterialsWithoutAComponent"
	, EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMassEngineSpriteUsedMaterialsTest::RunTest(const FString& Parameters)
{
	// The base desc asks its UPrimitiveComponent for materials, which a Mass sprite never has.
	// The proxy constructor asks in every build for world-position-offset detection,
	// and again in editor builds for verification.
	FSpriteSceneProxyDesc Desc;
	TArray<UMaterialInterface*> Materials;
	Materials.Add(nullptr);
	Desc.GetUsedMaterials(Materials, /*bGetDebugMaterials*/ true);
	TestEqual(TEXT("A componentless sprite desc adds no material and leaves the caller's list alone"), Materials.Num(), 1);

	return true;
}

#undef UE_MASS_SPRITE_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

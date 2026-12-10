// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"

/** Port of the prototype's TattooBuilder.UV.DirectHandles (TattooUVInteractionTests.cpp) with its golden values. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVDirectHandlesTest, "CharacterCreationTools.TattooBuilder.UV.DirectHandles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVDirectHandlesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::UVUtils;

	const FVector2D Center(0.5, 0.5);
	const FVector2D Size(0.2, 0.1);

	TestTrue(TEXT("Rotation handle follows the rotated layer"),
		HandlePoint(Center, Size, 90.0, FVector2D(0.5, -0.18)).Equals(FVector2D(0.568, 0.5), 1e-9));

	const FVector2D Pointer = Center + Rotate(FVector2D(0.2, 0.03), 90.0);
	TestTrue(TEXT("Unlocked rotated edge only changes width"),
		Resize(Center, Size, 90.0, FVector2D(1.0, 0.5), Pointer, false).Equals(FVector2D(0.4, 0.1), 1e-9));
	TestTrue(TEXT("Locked rotated edge preserves the layer ratio"),
		Resize(Center, Size, 90.0, FVector2D(1.0, 0.5), Pointer, true).Equals(FVector2D(0.4, 0.2), 1e-9));

	TestTrue(TEXT("Unlocked corner changes width and height independently"),
		Resize(Center, Size, 0.0, FVector2D(1.0, 1.0), Center + FVector2D(0.2, 0.15), false).Equals(FVector2D(0.4, 0.3), 1e-9));
	TestTrue(TEXT("Locked corner follows the dominant axis"),
		Resize(Center, Size, 0.0, FVector2D(1.0, 1.0), Center + FVector2D(0.2, 0.15), true).Equals(FVector2D(0.6, 0.3), 1e-9));
	TestTrue(TEXT("Locked corner shrinks when only one axis moves inward"),
		Resize(Center, FVector2D(1.0, 1.0), 0.0, FVector2D(1.0, 1.0), Center + FVector2D(0.25, 0.5), true).Equals(FVector2D(0.5, 0.5), 1e-9));
	TestTrue(TEXT("Incompatible locked aspect ratio still respects both size limits"),
		Resize(Center, FVector2D(4.0, 0.001), 0.0, FVector2D(1.0, 1.0), Center + FVector2D(1.0, 0.00025), true, 0.005, 2.0)
			.Equals(FVector2D(2.0, 0.005), 1e-9));

	const FVector2D Tiny = Resize(Center, Size, 0.0, FVector2D(1.0, 1.0), Center, true);
	TestTrue(TEXT("Minimum locked size stays positive and preserves ratio"), Tiny.Equals(FVector2D(0.01, 0.005), 1e-9));

	const FVector2D Large = Resize(Center, Size, 0.0, FVector2D(1.0, 1.0), Center + FVector2D(20.0, 20.0), true);
	TestTrue(TEXT("Maximum locked size preserves ratio"), Large.Equals(FVector2D(2.0, 1.0), 1e-9));

	// Beyond the prototype test: the clamp range is a parameter (config Limits.HandleUVSizeRange).
	TestTrue(TEXT("Unlocked axis clamps to the given range"),
		Resize(Center, Size, 0.0, FVector2D(1.0, 0.5), Center + FVector2D(5.0, 0.0), false, 0.01, 1.0).Equals(FVector2D(1.0, 0.1), 1e-9));

	TestTrue(TEXT("Rotate is clockwise on the V-down canvas"), Rotate(FVector2D(1.0, 0.0), 90.0).Equals(FVector2D(0.0, 1.0), 1e-12));
	return true;
}

/**
 * Port of the prototype's TattooBuilder.Surface.SharedLayerSelection (TattooLayerSelection::AtUV), plus surface filtering,
 * Contains and Bounds.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVHitTestTest, "CharacterCreationTools.TattooBuilder.UV.HitTest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVHitTestTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo;
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	FCharacterTattooBuilderState State;
	const FGuid LowerId = State.Layers.Add_GetRef(MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.1), 0.f, nullptr, 0.f)).Id;
	const FGuid TopId = State.Layers.Add_GetRef(MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.1), 90.f, nullptr, 0.f)).Id;
	State.Layers.Add(MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.1), 0.f, nullptr, 1.f, /*bVisible*/ false));

	TestEqual(TEXT("Highest visible layer wins, even at zero opacity like the prototype"),
		UVUtils::FindTopmostUVLayer(State, BodySurface, FVector2D(0.5, 0.5)), TopId);
	TestEqual(TEXT("Rotated rectangle exposes the lower layer"),
		UVUtils::FindTopmostUVLayer(State, BodySurface, FVector2D(0.65, 0.5)), LowerId);
	TestEqual(TEXT("Rotation follows canonical UV"),
		UVUtils::FindTopmostUVLayer(State, BodySurface, FVector2D(0.5, 0.65)), TopId);
	TestFalse(TEXT("Empty skin has no selection"),
		UVUtils::FindTopmostUVLayer(State, BodySurface, FVector2D(0.9, 0.9)).IsValid());
	TestFalse(TEXT("NaN has no selection"),
		UVUtils::FindTopmostUVLayer(State, BodySurface, FVector2D(NAN, 0.5)).IsValid());

	// Hidden layers are skipped: a hidden layer alone on top of an empty spot doesn't hit.
	FCharacterTattooBuilderState HiddenOnly;
	HiddenOnly.Layers.Add(MakeLayer(BodySurface, FVector2D(0.2, 0.2), FVector2D(0.1, 0.1), 0.f, nullptr, 1.f, /*bVisible*/ false));
	TestFalse(TEXT("Hidden layers are skipped"), UVUtils::FindTopmostUVLayer(HiddenOnly, BodySurface, FVector2D(0.2, 0.2)).IsValid());

	// Other surfaces are skipped, even when they sit on top.
	const FGuid FaceId = State.Layers.Add_GetRef(MakeLayer(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.4))).Id;
	TestEqual(TEXT("A Face layer doesn't hide Body layers"), UVUtils::FindTopmostUVLayer(State, BodySurface, FVector2D(0.5, 0.5)), TopId);
	TestEqual(TEXT("A Face pick sees only Face layers"), UVUtils::FindTopmostUVLayer(State, FaceSurface, FVector2D(0.5, 0.5)), FaceId);
	TestFalse(TEXT("A surface without layers has no selection"), UVUtils::FindTopmostUVLayer(State, TEXT("Chest"), FVector2D(0.5, 0.5)).IsValid());

	// Stamps never hit the UV canvas.
	FCharacterTattooBuilderState StampOnly;
	FCharacterTattooBuilderLayer& Stamp = StampOnly.Layers.Add_GetRef(MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.4, 0.4)));
	Stamp.Kind = ECharacterTattooBuilderLayerKind::Stamp;
	TestFalse(TEXT("Stamp layers are skipped"), UVUtils::FindTopmostUVLayer(StampOnly, BodySurface, FVector2D(0.5, 0.5)).IsValid());

	// Contains: boundary inclusive, rotation-aware.
	FCharacterTattooBuilderUVPlacement Placement;
	Placement.Surface = BodySurface;
	Placement.Center = FVector2D(0.5, 0.5);
	Placement.Size = FVector2D(0.4, 0.1);
	Placement.RotationDegrees = 0.f;
	TestTrue(TEXT("Contains the edge"), UVUtils::Contains(Placement, FVector2D(0.7, 0.5)));
	TestFalse(TEXT("Outside the edge"), UVUtils::Contains(Placement, FVector2D(0.71, 0.5)));
	Placement.RotationDegrees = 90.f;
	TestTrue(TEXT("Rotated: long axis is vertical"), UVUtils::Contains(Placement, FVector2D(0.5, 0.69)));
	TestFalse(TEXT("Rotated: short axis is horizontal"), UVUtils::Contains(Placement, FVector2D(0.56, 0.5)));

	// Bounds: rx = (|cos| w + |sin| h) / 2, ry = (|sin| w + |cos| h) / 2.
	const FBox2D Rotated = UVUtils::Bounds(Placement);
	TestTrue(TEXT("90° bounds swap the extents"),
		Rotated.Min.Equals(FVector2D(0.45, 0.3), 1e-6) && Rotated.Max.Equals(FVector2D(0.55, 0.7), 1e-6));
	Placement.RotationDegrees = 45.f;
	Placement.Size = FVector2D(0.2, 0.2);
	const double Half = 0.2 * FMath::Sqrt(2.0) * 0.5;
	const FBox2D Diagonal = UVUtils::Bounds(Placement);
	TestTrue(TEXT("45° bounds of a square"),
		Diagonal.Min.Equals(FVector2D(0.5 - Half, 0.5 - Half), 1e-6) && Diagonal.Max.Equals(FVector2D(0.5 + Half, 0.5 + Half), 1e-6));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

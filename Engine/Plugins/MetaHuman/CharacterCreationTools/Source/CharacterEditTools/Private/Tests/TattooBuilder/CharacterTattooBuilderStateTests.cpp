// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::CharacterEditTools::Tattoo::Tests::StateTests
{
	/** A state with a UV layer per surface and a stamp, every field away from its default. */
	FCharacterTattooBuilderState MakeRichState(UTexture2D* InArtwork)
	{
		FCharacterTattooBuilderState State;
		FCharacterTattooBuilderLayer& Rose = State.Layers.Add_GetRef(MakeLayer(BodySurface, FVector2D(0.25, 0.75), FVector2D(0.1, 0.3), 33.5f, InArtwork, 0.8f, true, TEXT("Rose")));
		Rose.bAspectLocked = false;
		State.Layers.Add(MakeLayer(FaceSurface, FVector2D(-0.1, 1.2), FVector2D(0.123456789, 0.05), -720.f, nullptr, 0.f, false, TEXT("Quote \"\\ and\ttab")));

		FCharacterTattooBuilderLayer& Stamp = State.Layers.AddDefaulted_GetRef();
		Stamp.Id = FGuid::NewGuid();
		Stamp.Name = TEXT("Star");
		Stamp.Kind = ECharacterTattooBuilderLayerKind::Stamp;
		Stamp.Artwork = InArtwork;
		Stamp.Stamp.Anchor.Surface = BodySurface;
		Stamp.Stamp.Anchor.SurfaceRevision = TEXT("abc123");
		Stamp.Stamp.Anchor.Triangle = 4711;
		Stamp.Stamp.Anchor.Barycentric = FVector(0.2, 0.3, 0.5);
		Stamp.Stamp.SizeCm = FVector2D(8.0, 4.5);
		Stamp.Stamp.DepthCm = 2.5f;
		Stamp.Stamp.RotationDegrees = 12.f;
		Stamp.Stamp.MinFacing = 0.4f;
		Stamp.Stamp.Scope = ECharacterTattooBuilderStampScope::PrimarySurface;
		return State;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStateValidateTest, "CharacterCreationTools.TattooBuilder.State.Validate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderStateValidateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	FText Error;
	TestTrue(TEXT("An empty state is valid"), FCharacterTattooBuilderState().Validate(Error));

	const FCharacterTattooBuilderState Valid = StateTests::MakeRichState(nullptr);
	TestTrue(TEXT("A rich state is valid"), Valid.Validate(Error));
	TestTrue(TEXT("A valid state has no error"), Error.IsEmpty());

	auto ExpectInvalid = [this](const TCHAR* InWhat, const FCharacterTattooBuilderState& InState, const TCHAR* InExpectedText)
	{
		FText InvalidError;
		TestFalse(InWhat, InState.Validate(InvalidError));
		TestTrue(FString::Printf(TEXT("%s: error '%s' mentions '%s'"), InWhat, *InvalidError.ToString(), InExpectedText), InvalidError.ToString().Contains(InExpectedText));
	};

	FCharacterTattooBuilderState Duplicate = Valid;
	Duplicate.Layers[1].Id = Duplicate.Layers[0].Id;
	ExpectInvalid(TEXT("Duplicate Ids"), Duplicate, TEXT("same Id"));

	FCharacterTattooBuilderState NoId = Valid;
	NoId.Layers[0].Id.Invalidate();
	ExpectInvalid(TEXT("Invalid Id"), NoId, TEXT("no valid Id"));

	FCharacterTattooBuilderState NaN = Valid;
	NaN.Layers[0].UV.Center.X = std::numeric_limits<double>::quiet_NaN();
	ExpectInvalid(TEXT("NaN centre"), NaN, TEXT("finite"));

	FCharacterTattooBuilderState Infinite = Valid;
	Infinite.Layers[0].UV.RotationDegrees = std::numeric_limits<float>::infinity();
	ExpectInvalid(TEXT("Infinite rotation"), Infinite, TEXT("finite"));

	FCharacterTattooBuilderState ZeroSize = Valid;
	ZeroSize.Layers[0].UV.Size.Y = 0.0;
	ExpectInvalid(TEXT("Zero size"), ZeroSize, TEXT("greater than 0"));

	FCharacterTattooBuilderState NegativeSize = Valid;
	NegativeSize.Layers[0].UV.Size.X = -0.1;
	ExpectInvalid(TEXT("Negative size"), NegativeSize, TEXT("greater than 0"));

	FCharacterTattooBuilderState Opaque = Valid;
	Opaque.Layers[0].Opacity = 1.4f;
	ExpectInvalid(TEXT("Opacity above 1"), Opaque, TEXT("Opacity 1.4 of layer 'Rose' ("));
	Opaque.Layers[0].Opacity = -0.1f;
	ExpectInvalid(TEXT("Opacity below 0"), Opaque, TEXT("between 0 and 1"));

	FCharacterTattooBuilderState NoSurface = Valid;
	NoSurface.Layers[0].UV.Surface = NAME_None;
	ExpectInvalid(TEXT("UV layer without surface"), NoSurface, TEXT("no surface"));

	FCharacterTattooBuilderState NoAnchor = Valid;
	NoAnchor.Layers[2].Stamp.Anchor.Triangle = INDEX_NONE;
	ExpectInvalid(TEXT("Stamp without anchor"), NoAnchor, TEXT("no anchor"));

	TestTrue(TEXT("Errors name the layer by its short Id"), Valid.Layers[0].Describe().ToString()
		.StartsWith(FString::Printf(TEXT("'Rose' (%s"), *Valid.Layers[0].Id.ToString(EGuidFormats::Digits).Left(8))));

	// Contributes: visible, opacity > 0 and artwork set.
	UTexture2D* Artwork = MakeSolidTexture(FColor::Red);
	FCharacterTattooBuilderLayer Layer = MakeLayer(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.1, 0.1), 0.f, Artwork);
	TestTrue(TEXT("A visible, opaque layer with artwork contributes"), Layer.Contributes());
	Layer.bVisible = false;
	TestFalse(TEXT("A hidden layer doesn't contribute"), Layer.Contributes());
	Layer.bVisible = true;
	Layer.Opacity = 0.f;
	TestFalse(TEXT("A transparent layer doesn't contribute"), Layer.Contributes());
	Layer.Opacity = 1.f;
	Layer.Artwork = nullptr;
	TestFalse(TEXT("A layer without artwork doesn't contribute"), Layer.Contributes());

	// Lookups by Id.
	TestEqual(TEXT("IndexOfLayer finds the second layer"), Valid.IndexOfLayer(Valid.Layers[1].Id), 1);
	TestEqual(TEXT("IndexOfLayer of an unknown Id"), Valid.IndexOfLayer(FGuid::NewGuid()), static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("FindLayer finds the stamp"), Valid.FindLayer(Valid.Layers[2].Id) == &Valid.Layers[2]);
	TestTrue(TEXT("ToString lists every layer"), Valid.ToString().Contains(TEXT("3 layer(s)")) && Valid.ToString().Contains(TEXT("'Star'")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStateEqualityTest, "CharacterCreationTools.TattooBuilder.State.Equality",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderStateEqualityTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	UTexture2D* Artwork = MakeSolidTexture(FColor::Blue);
	const FCharacterTattooBuilderState A = StateTests::MakeRichState(Artwork);
	FCharacterTattooBuilderState B = A;
	TestTrue(TEXT("A copy is equal"), A == B);

	B.Layers[0].UV.RotationDegrees += 1.f;
	TestFalse(TEXT("A changed rotation is different"), A == B);
	B = A;
	B.Layers[2].Stamp.Anchor.Barycentric.Z = 0.6;
	TestFalse(TEXT("A changed stamp anchor is different"), A == B);
	B = A;
	B.Layers[1].Artwork = Artwork;
	TestFalse(TEXT("A changed artwork is different"), A == B);
	B = A;
	B.Layers.Swap(0, 1);
	TestFalse(TEXT("Order matters"), A == B);
	B = A;
	B.Layers[0].Id = FGuid::NewGuid();
	TestFalse(TEXT("Ids matter"), A == B);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderStateSerializeRoundTripTest, "CharacterCreationTools.TattooBuilder.State.SerializeRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderStateSerializeRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	// The state is saved as a UPROPERTY of the character: round-trip it through its reflected struct.
	UTexture2D* Artwork = MakeSolidTexture(FColor::Green);
	FCharacterTattooBuilderState Source = StateTests::MakeRichState(Artwork);

	TArray<uint8> Bytes;
	FObjectWriter Writer(Bytes);
	FCharacterTattooBuilderState::StaticStruct()->SerializeItem(Writer, &Source, nullptr);
	TestTrue(TEXT("The state serializes"), Bytes.Num() > 0);

	FCharacterTattooBuilderState Read;
	FObjectReader Reader(Bytes);
	FCharacterTattooBuilderState::StaticStruct()->SerializeItem(Reader, &Read, nullptr);

	TestTrue(TEXT("The state round-trips unchanged"), Read == Source);
	if (TestEqual(TEXT("All layers come back"), Read.Layers.Num(), 3))
	{
		TestTrue(TEXT("The artwork reference survives"), Read.Layers[0].Artwork == Artwork);
		TestTrue(TEXT("The Ids survive"), Read.Layers[2].Id == Source.Layers[2].Id);
		TestTrue(TEXT("Stamp fields survive"), Read.Layers[2].Stamp == Source.Layers[2].Stamp);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

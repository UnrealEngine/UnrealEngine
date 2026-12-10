// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderPrototypeRecipeConverter.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Algo/Reverse.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTestSupport.h"
#include "UObject/StrongObjectPtr.h"
#include "VectorTypes.h"

/**
 * Prototype recipe converter and the reference comparisons through the tool API: prototype documents (schemas 1-3)
 * are read with the prototype's rules, then replayed through SetState -> GenerateOutputs on the CPU and GPU backends.
 * Fixture texts are the prototype's own (TattooRecipeDocumentTests.cpp, TattooSkinDocumentFixtures.h, test_*.py).
 */
namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipeTests
{
	using UE::CharacterEditTools::Tattoo::CompositorTests::ReadTarget;

	/** validation.py / body_validation.py / integration_validation.py tolerance. */
	constexpr float GoldenTolerance = 0.003f;

	const FString RevisionA = TEXT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

	/** TattooRecipeDocumentTests.cpp MixedFixture (schema 2: one UV layer, one stamp). */
	const TCHAR* const MixedFixture = TEXT(R"({"schema":2,"layout_id":"layout","reference_revision":"revision","layers":[
		{"kind":"uv","id":"uv","source":"/Test/Red","name":"UV","u":0.5,"v":0.5,"width":0.4,"height":0.4,"rotation":0,"opacity":0.5,"visible":true,"aspect_locked":true},
		{"kind":"stamp","id":"stamp","source":"/Test/Blue","name":"Stamp","width_cm":12,"height_cm":12,"depth_cm":4,"min_facing":0.25,"rotation":0,"opacity":0.5,"visible":true,"aspect_locked":true,"version":1,
		 "anchor":{"mesh":"/Test/Body","revision":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","triangle":4,"barycentric":[0.2,0.3,0.5],"right":[1,0,0],"up":[0,1,0],"normal":[0,0,1],"lod":0,"space":"reference_cm","version":2,"handedness":1}}]})");

	/** TattooSkinDocumentFixtures.h (generated from the Python test contracts). */
	const TCHAR* const SkinLegacy = TEXT(R"FIXTURE({"layers":[{"aspect_locked":true,"height":1.0,"id":"old","name":"Tattoo","opacity":0.4,"rotation":37,"source":"/Test/Old","u":0.5,"v":0.5,"visible":true,"width":1.0}],"layout_id":"body-layout","reference_revision":"body-layout-rev","schema":1})FIXTURE");
	const TCHAR* const SkinFirst = TEXT(R"FIXTURE({"layers":[{"aspect_locked":true,"height":1.0,"id":"old","kind":"uv","name":"Tattoo","opacity":0.4,"region":"body","rotation":37,"source":"/Test/Old","u":0.5,"v":0.5,"visible":true,"width":1.0},{"anchor":{"barycentric":[0.0,0.5,0.5],"handedness":-1,"lod":0,"normal":[0.0,0.0,1.0],"reference_revision":"f99fbf266876c0f58ace01ec261437cd58db313924d412b59ac3399eae0507f3","right":[1.0,0.0,0.0],"space":"reference_cm","triangle":13,"up":[0.0,-1.0,0.0],"version":2},"aspect_locked":true,"depth_cm":3.6,"height_cm":12.0,"id":"placed","kind":"stamp","min_facing":0.25,"name":"Botanical","opacity":1.0,"primary_region":"body","rotation":0.0,"scope":"skin","source":"/Test/Art","version":1,"visible":true,"width_cm":12.0}],"profiles":[{"layout_id":"body-layout","layout_revision":"body-layout-rev","reference":{"asset":"/Test/Body","geometry_revision":"86602991cdf7eaf6e3727045286b92ddf0470548ff6fe0f372fc9232fa0b8e67","kind":"skeletal_mesh","state_revision":"5c53a02eb62cd7143ed945c30943402b285936702e307dd6dcbe52bbf18c77c9"},"region":"body","uv_channel":0,"uv_mode":"transfer"},{"layout_id":"face_native_uv0","layout_revision":"427979230657729ee6d664e98e7fe88c6c7c4d7ce1a56172f5ef0ad0de3baa8f","reference":{"asset":"/Test/Character.Character","geometry_revision":"427979230657729ee6d664e98e7fe88c6c7c4d7ce1a56172f5ef0ad0de3baa8f","kind":"character_face","state_revision":"79c6d0c611f801d35b79a6e76549521bfb517bcd9a125f4f5b17e652b006b9d4"},"region":"face","uv_channel":0,"uv_mode":"native"}],"schema":3})FIXTURE");
	const TCHAR* const SkinMoved = TEXT(R"FIXTURE({"layers":[{"aspect_locked":true,"height":1.0,"id":"old","kind":"uv","name":"Tattoo","opacity":0.4,"region":"body","rotation":37,"source":"/Test/Old","u":0.5,"v":0.5,"visible":true,"width":1.0},{"anchor":{"barycentric":[0.5,0.0,0.5],"handedness":-1,"lod":0,"normal":[0.0,0.0,1.0],"reference_revision":"fba07fec0cfba0b32d07749bc574baa852bc3bc94d3319d3b9e9e6ccc2a6875f","right":[1.0,0.0,0.0],"space":"reference_cm","triangle":27,"up":[0.0,-1.0,0.0],"version":2},"aspect_locked":true,"depth_cm":2.7,"height_cm":9.0,"id":"placed","kind":"stamp","min_facing":0.25,"name":"Botanical","opacity":1.0,"primary_region":"face","rotation":15.0,"scope":"skin","source":"/Test/Art","version":1,"visible":true,"width_cm":7.0}],"profiles":[{"layout_id":"body-layout","layout_revision":"body-layout-rev","reference":{"asset":"/Test/Body","geometry_revision":"86602991cdf7eaf6e3727045286b92ddf0470548ff6fe0f372fc9232fa0b8e67","kind":"skeletal_mesh","state_revision":"5c53a02eb62cd7143ed945c30943402b285936702e307dd6dcbe52bbf18c77c9"},"region":"body","uv_channel":0,"uv_mode":"transfer"},{"layout_id":"face_native_uv0","layout_revision":"427979230657729ee6d664e98e7fe88c6c7c4d7ce1a56172f5ef0ad0de3baa8f","reference":{"asset":"/Test/Character.Character","geometry_revision":"427979230657729ee6d664e98e7fe88c6c7c4d7ce1a56172f5ef0ad0de3baa8f","kind":"character_face","state_revision":"79c6d0c611f801d35b79a6e76549521bfb517bcd9a125f4f5b17e652b006b9d4"},"region":"face","uv_channel":0,"uv_mode":"native"}],"schema":3})FIXTURE");
	const TCHAR* const SkinMixed = TEXT(R"FIXTURE({"layers":[{"aspect_locked":true,"height":1.0,"id":"old","kind":"uv","name":"Tattoo","opacity":0.4,"rotation":37,"source":"/Test/Old","u":0.5,"v":0.5,"visible":true,"width":1.0},{"anchor":{"barycentric":[0.0,0.5,0.5],"handedness":1,"lod":0,"mesh":"/Test/Body","normal":[0.0,0.0,1.0],"revision":"340030908a9d01d6488ce973b08e2d20243175846a0b8274ab56e26f7fb872bb","right":[1.0,0.0,0.0],"space":"reference_cm","triangle":13,"up":[0.0,1.0,0.0],"version":2},"aspect_locked":true,"depth_cm":4.0,"height_cm":12.0,"id":"old-stamp","kind":"stamp","min_facing":0.25,"name":"Surface tattoo","opacity":1.0,"rotation":0.0,"source":"/Test/OldStamp","version":1,"visible":true,"width_cm":12.0}],"layout_id":"body-layout","reference_revision":"body-layout-rev","schema":2})FIXTURE");
	const TCHAR* const SkinMigrated = TEXT(R"FIXTURE({"layers":[{"aspect_locked":true,"height":1.0,"id":"old","kind":"uv","name":"Tattoo","opacity":0.4,"region":"body","rotation":37,"source":"/Test/Old","u":0.5,"v":0.5,"visible":true,"width":1.0},{"anchor":{"barycentric":[0.0,0.5,0.5],"handedness":1,"lod":0,"normal":[0.0,0.0,1.0],"reference_revision":"f99fbf266876c0f58ace01ec261437cd58db313924d412b59ac3399eae0507f3","right":[1.0,0.0,0.0],"space":"reference_cm","triangle":13,"up":[0.0,1.0,0.0],"version":2},"aspect_locked":true,"depth_cm":4.0,"height_cm":12.0,"id":"old-stamp","kind":"stamp","min_facing":0.25,"name":"Surface tattoo","opacity":1.0,"primary_region":"body","rotation":0.0,"scope":"primary","source":"/Test/OldStamp","version":1,"visible":true,"width_cm":12.0},{"anchor":{"barycentric":[0.0,0.5,0.5],"handedness":-1,"lod":0,"normal":[0.0,0.0,1.0],"reference_revision":"f99fbf266876c0f58ace01ec261437cd58db313924d412b59ac3399eae0507f3","right":[1.0,0.0,0.0],"space":"reference_cm","triangle":13,"up":[0.0,-1.0,0.0],"version":2},"aspect_locked":true,"depth_cm":3.6,"height_cm":12.0,"id":"placed","kind":"stamp","min_facing":0.25,"name":"Botanical","opacity":1.0,"primary_region":"body","rotation":0.0,"scope":"skin","source":"/Test/Art","version":1,"visible":true,"width_cm":12.0}],"profiles":[{"layout_id":"body-layout","layout_revision":"body-layout-rev","reference":{"asset":"/Test/Body","geometry_revision":"86602991cdf7eaf6e3727045286b92ddf0470548ff6fe0f372fc9232fa0b8e67","kind":"skeletal_mesh","state_revision":"5c53a02eb62cd7143ed945c30943402b285936702e307dd6dcbe52bbf18c77c9"},"region":"body","uv_channel":0,"uv_mode":"transfer"},{"layout_id":"face_native_uv0","layout_revision":"427979230657729ee6d664e98e7fe88c6c7c4d7ce1a56172f5ef0ad0de3baa8f","reference":{"asset":"/Test/Character.Character","geometry_revision":"427979230657729ee6d664e98e7fe88c6c7c4d7ce1a56172f5ef0ad0de3baa8f","kind":"character_face","state_revision":"79c6d0c611f801d35b79a6e76549521bfb517bcd9a125f4f5b17e652b006b9d4"},"region":"face","uv_channel":0,"uv_mode":"native"}],"schema":3})FIXTURE");

	/** Prototype body / face reference fingerprints of the skin fixtures (sha256 of the canonical reference JSON). */
	const FString BodyReferenceFingerprint = TEXT("f99fbf266876c0f58ace01ec261437cd58db313924d412b59ac3399eae0507f3");
	const FString FaceReferenceFingerprint = TEXT("fba07fec0cfba0b32d07749bc574baa852bc3bc94d3319d3b9e9e6ccc2a6875f");

	/** In-memory artwork by prototype path, plus the converter context around it. */
	struct FArtwork
	{
		TMap<FString, TStrongObjectPtr<UTexture2D>> Textures;

		UTexture2D* Add(const FString& InPath, const FColor& InColor)
		{
			// The compositor test-support texture: platform data uploaded before the source is set, so the GPU never samples the
			// placeholder of an async texture build (TestUtils' MakeSolidTexture sets the source first).
			TArray<FColor> Pixels;
			Pixels.Init(InColor, 16);
			UTexture2D* Texture = UE::CharacterEditTools::Tattoo::CompositorTests::MakeTexture(Pixels, 4);
			Textures.Add(InPath, TStrongObjectPtr<UTexture2D>(Texture));
			return Texture;
		}

		UTexture2D* Get(const FString& InPath) const
		{
			const TStrongObjectPtr<UTexture2D>* Found = Textures.Find(InPath);
			return Found ? Found->Get() : nullptr;
		}

		FPrototypeRecipeContext MakeContext(const UCharacterTattooBuilderSurfaceData* InBodyData) const
		{
			FPrototypeRecipeContext Context;
			Context.BodySurfaceData = InBodyData;
			Context.LoadArtwork = [this](const FString& InPath) { return Get(InPath); };
			return Context;
		}
	};

	/** Surface data that only carries the layout identity the converter checks. */
	UCharacterTattooBuilderSurfaceData* MakeLayoutData(const TCHAR* InLayoutId, const TCHAR* InLayoutRevision)
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->LayoutId = InLayoutId;
		Data->LayoutRevision = InLayoutRevision;
		Data->Revision = InLayoutRevision;
		Data->MappingRevision = InLayoutRevision;
		return Data;
	}

	TSharedPtr<FJsonObject> ParseObject(const FString& InText)
	{
		TSharedPtr<FJsonObject> Root;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InText), Root);
		return Root;
	}

	FString Encode(const TSharedPtr<FJsonObject>& InRoot)
	{
		FString Text;
		FJsonSerializer::Serialize(InRoot.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
		return Text;
	}

	TSharedPtr<FJsonObject> LayerAt(const TSharedPtr<FJsonObject>& InRoot, int32 InIndex)
	{
		return InRoot->GetArrayField(TEXT("layers"))[InIndex]->AsObject();
	}

	TSharedPtr<FJsonObject> ProfileAt(const TSharedPtr<FJsonObject>& InRoot, int32 InIndex)
	{
		return InRoot->GetArrayField(TEXT("profiles"))[InIndex]->AsObject();
	}

	const FCharacterTattooBuilderLayer* FindByName(const FCharacterTattooBuilderState& InState, const FString& InName)
	{
		return InState.Layers.FindByPredicate([&InName](const FCharacterTattooBuilderLayer& InLayer) { return InLayer.Name == InName; });
	}

	/** Composites the committed state of InTool on InBackend and reads InSurface back. False (with an error) when it can't. */
	bool GenerateAndRead(FAutomationTestBase& InTest, TNotNull<UCharacterEditTattooBuilderTool*> InTool, ECharacterTattooBuilderBackend InBackend, int32 InResolution, FName InSurface,
		TArray<FLinearColor>& OutColor, TArray<FLinearColor>& OutAlpha, bool* bOutHasContent = nullptr)
	{
		FText Error;
		if (!InTool->SetCompositorBackend(InBackend, Error))
		{
			InTest.AddError(FString::Printf(TEXT("SetCompositorBackend(%s): %s"), *UEnum::GetValueAsString(InBackend), *Error.ToString()));
			return false;
		}
		TArray<FCharacterTattooBuilderSurfaceOutput> Outputs;
		if (!InTool->GenerateOutputs(InResolution, GetTransientPackage(), Outputs, Error))
		{
			InTest.AddError(FString::Printf(TEXT("%s GenerateOutputs(%d): %s"), *UEnum::GetValueAsString(InBackend), InResolution, *Error.ToString()));
			return false;
		}
		const FCharacterTattooBuilderSurfaceOutput* Output = Outputs.FindByPredicate([InSurface](const FCharacterTattooBuilderSurfaceOutput& InEntry) { return InEntry.Surface == InSurface; });
		if (!Output || !ReadTarget(Output->Color, OutColor) || !ReadTarget(Output->Alpha, OutAlpha))
		{
			InTest.AddError(FString::Printf(TEXT("%s: the %s output could not be read back."), *UEnum::GetValueAsString(InBackend), *InSurface.ToString()));
			return false;
		}
		if (bOutHasContent)
		{
			*bOutHasContent = Output->bHasContent;
		}
		return true;
	}

	FLinearColor Sample(const TArray<FLinearColor>& InColor, const TArray<FLinearColor>& InAlpha, int32 InResolution, int32 InX, int32 InY)
	{
		const int32 Index = InY * InResolution + InX;
		return FLinearColor(InColor[Index].R, InColor[Index].G, InColor[Index].B, InAlpha[Index].R);
	}

	float MaxError(const FLinearColor& InA, const FLinearColor& InB)
	{
		return FMath::Max(FMath::Max(FMath::Abs(InA.R - InB.R), FMath::Abs(InA.G - InB.G)), FMath::Max(FMath::Abs(InA.B - InB.B), FMath::Abs(InA.A - InB.A)));
	}

	TStrongObjectPtr<UCharacterEditTattooBuilderTool> MakeTool(UCharacterTattooBuilderConfig* InConfig, FName InBodyId = NAME_None)
	{
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = InConfig;
		Params.BodyId = InBodyId;
		Params.ToolName = TEXT("TattooBuilder");
		Tool->Initialize(Params);
		return Tool;
	}

	/** Backends the pixel checks run on: CPU and GPU (the tool's SetCompositorBackend). */
	const ECharacterTattooBuilderBackend Backends[] = { ECharacterTattooBuilderBackend::CPU, ECharacterTattooBuilderBackend::GPU };

	/** Pixel parts need a renderer: render targets are read back. */
	bool CanReadBack(FAutomationTestBase& InTest)
	{
		if (!FApp::CanEverRender())
		{
			InTest.AddWarning(TEXT("Skipped the pixel comparisons: no renderer (-nullrhi); only the conversion checks ran. Run on a GPU RHI for the goldens."));
			return false;
		}
		return true;
	}
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPrototypeRecipeSchema1Test, "CharacterCreationTools.TattooBuilder.PrototypeRecipe.Schema1",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPrototypeRecipeSchema1Test::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipeTests;

	FArtwork Artwork;
	UTexture2D* A = Artwork.Add(TEXT("/Game/Art/A"), FColor::Red);
	UTexture2D* B = Artwork.Add(TEXT("/Game/Art/B"), FColor::Blue);
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Layout(MakeLayoutData(TEXT("shared-body-layout"), TEXT("revision-1")));

	// test_recipe.test_roundtrip_preserves_editing_state_and_order: Recipe.to_json() of the prototype's recipe (sorted, compact).
	const FString Id0 = TEXT("4f1e2d3c-1a2b-4c3d-9e8f-0123456789ab");
	const FString Id1 = TEXT("9A8B7C6D-5E4F-4A3B-8C2D-1E0F9A8B7C6D");
	const FString Json = FString::Printf(TEXT(R"({"layers":[{"aspect_locked":false,"height":0.3,"id":"%s","name":"Tattoo","opacity":0.1,"rotation":-37,"source":"/Game/Art/A","u":0.21,"v":0.63,"visible":true,"width":0.1},{"aspect_locked":true,"height":1.0,"id":"%s","name":"Tattoo","opacity":1.0,"rotation":0.0,"source":"/Game/Art/B","u":0.5,"v":0.5,"visible":false,"width":1.0}],"layout_id":"shared-body-layout","reference_revision":"revision-1","schema":1})"),
		*Id0, *Id1);
	FCharacterTattooBuilderState State;
	FText Error;
	const bool bConverted2 = FPrototypeRecipeConverter::Convert(Json, Artwork.MakeContext(Layout.Get()), State, Error);
	if (!TestTrue(FString::Printf(TEXT("Schema 1 converts (%s)"), *Error.ToString()), bConverted2))
	{
		return false;
	}
	if (TestEqual(TEXT("Two layers"), State.Layers.Num(), 2))
	{
		const FCharacterTattooBuilderLayer& L0 = State.Layers[0];
		TestEqual(TEXT("Order: A is the bottom layer"), L0.Artwork.Get(), A);
		TestEqual(TEXT("Kind UV"), L0.Kind, ECharacterTattooBuilderLayerKind::UV);
		TestEqual(TEXT("Surface Body"), L0.UV.Surface, BodySurface);
		TestEqual(TEXT("Center"), L0.UV.Center, FVector2D(0.21, 0.63));
		TestEqual(TEXT("Size"), L0.UV.Size, FVector2D(0.1, 0.3));
		TestEqual(TEXT("Rotation (degrees, same convention)"), L0.UV.RotationDegrees, -37.f);
		TestEqual(TEXT("Opacity"), L0.Opacity, 0.1f);
		TestFalse(TEXT("aspect_locked false"), L0.bAspectLocked);
		TestTrue(TEXT("visible"), L0.bVisible);
		FGuid Expected0;
		FGuid::Parse(Id0, Expected0);
		TestEqual(TEXT("The hyphenated lowercase UUID is the Id"), L0.Id, Expected0);

		const FCharacterTattooBuilderLayer& L1 = State.Layers[1];
		TestEqual(TEXT("Second artwork"), L1.Artwork.Get(), B);
		TestFalse(TEXT("visible false"), L1.bVisible);
		TestEqual(TEXT("Default size 1 x 1"), L1.UV.Size, FVector2D(1.0, 1.0));
		FGuid Expected1;
		FGuid::Parse(Id1, Expected1);
		TestEqual(TEXT("An uppercase UUID is accepted too"), L1.Id, Expected1);
	}
	FText StateError;
	const bool bValid = State.Validate(StateError);
	TestTrue(FString::Printf(TEXT("The converted state is structurally valid (%s)"), *StateError.ToString()), bValid);

	// Through the tool API: SetState keeps the fields and order.
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = MakeTool(Config.Get());
	const bool bStateSet = Tool->SetState(State, Error);
	TestTrue(FString::Printf(TEXT("SetState (%s)"), *Error.ToString()), bStateSet);
	TestEqual(TEXT("The tool holds the converted state"), Tool->GetState(), State);
	TestEqual(TEXT("The tool keeps both layers"), Tool->GetState().Layers.Num(), 2);
	if (Tool->GetState().Layers.Num() == 2)
	{
		TestEqual(TEXT("The tool keeps the order"), Tool->GetState().Layers[0].Id, State.Layers[0].Id);
		TestEqual(TEXT("The tool keeps the placement"), Tool->GetState().Layers[0].UV, State.Layers[0].UV);
	}
	Tool->Shutdown();

	// test_document.test_legacy_read_preserves_serialization_and_fingerprint: Recipe('layout','revision',[Layer('/Test/Art',id='uv')]).
	Artwork.Add(TEXT("/Test/Art"), FColor::Red);
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Legacy(MakeLayoutData(TEXT("layout"), TEXT("revision")));
	const TCHAR* const LegacyJson = TEXT(R"({"layers":[{"aspect_locked":true,"height":1.0,"id":"uv","name":"Tattoo","opacity":1.0,"rotation":0.0,"source":"/Test/Art","u":0.5,"v":0.5,"visible":true,"width":1.0}],"layout_id":"layout","reference_revision":"revision","schema":1})");
	FCharacterTattooBuilderState LegacyState;
	const bool bConverted3 = FPrototypeRecipeConverter::Convert(LegacyJson, Artwork.MakeContext(Legacy.Get()), LegacyState, Error);
	if (TestTrue(FString::Printf(TEXT("Legacy recipe converts (%s)"), *Error.ToString()), bConverted3)
		&& TestEqual(TEXT("One layer"), LegacyState.Layers.Num(), 1))
	{
		const FCharacterTattooBuilderLayer& Layer = LegacyState.Layers[0];
		TestTrue(TEXT("A non-UUID id gets a new valid Guid"), Layer.Id.IsValid());
		TestEqual(TEXT("Layer values (name)"), Layer.Name, FString(TEXT("Tattoo")));
		TestEqual(TEXT("Layer values (centre)"), Layer.UV.Center, FVector2D(0.5, 0.5));
		TestEqual(TEXT("Layer values (size)"), Layer.UV.Size, FVector2D(1.0, 1.0));
		TestEqual(TEXT("Layer values (opacity)"), Layer.Opacity, 1.f);
		TestTrue(TEXT("Layer values (flags)"), Layer.bVisible && Layer.bAspectLocked);
	}

	// Defaults of omitted fields (recipe.Layer dataclass) and the TattooSkinDocumentFixtures Legacy text.
	Artwork.Add(TEXT("/Test/Old"), FColor::Red);
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> SkinLayout(MakeLayoutData(TEXT("body-layout"), TEXT("body-layout-rev")));
	FCharacterTattooBuilderState Minimal;
	if (TestTrue(TEXT("Only source is required on a layer"), FPrototypeRecipeConverter::Convert(TEXT(R"({"schema":1,"layout_id":"body-layout","reference_revision":"body-layout-rev","layers":[{"source":"/Test/Old"}]})"),
		Artwork.MakeContext(SkinLayout.Get()), Minimal, Error)) && Minimal.Layers.Num() == 1)
	{
		TestEqual(TEXT("Default name"), Minimal.Layers[0].Name, FString(TEXT("Tattoo")));
		TestEqual(TEXT("Default size"), Minimal.Layers[0].UV.Size, FVector2D(1.0, 1.0));
	}
	FCharacterTattooBuilderState NoLayers;
	TestTrue(TEXT("layers is optional in schema 1"), FPrototypeRecipeConverter::Convert(TEXT(R"({"schema":1,"layout_id":"body-layout","reference_revision":"body-layout-rev"})"),
		Artwork.MakeContext(SkinLayout.Get()), NoLayers, Error) && NoLayers.Layers.IsEmpty());
	FCharacterTattooBuilderState SkinLegacyState;
	TestTrue(TEXT("Skin fixture Legacy converts"), FPrototypeRecipeConverter::Convert(SkinLegacy, Artwork.MakeContext(SkinLayout.Get()), SkinLegacyState, Error)
		&& SkinLegacyState.Layers.Num() == 1 && SkinLegacyState.Layers[0].UV.RotationDegrees == 37.f && FMath::IsNearlyEqual(SkinLegacyState.Layers[0].Opacity, 0.4f));

	// The older asset style (LayoutRevision empty, Revision = canonical digest) is accepted on Revision.
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> LegacyLayout(MakeLayoutData(TEXT("body-layout"), TEXT("")));
	LegacyLayout->Revision = TEXT("body-layout-rev");
	TestTrue(TEXT("S1-style surface data: reference_revision checked against Revision"), FPrototypeRecipeConverter::Convert(SkinLegacy, Artwork.MakeContext(LegacyLayout.Get()), SkinLegacyState, Error));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPrototypeRecipeSchema2Test, "CharacterCreationTools.TattooBuilder.PrototypeRecipe.Schema2",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPrototypeRecipeSchema2Test::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipeTests;

	FArtwork Artwork;
	UTexture2D* Red = Artwork.Add(TEXT("/Test/Red"), FColor::Red);
	UTexture2D* Blue = Artwork.Add(TEXT("/Test/Blue"), FColor::Blue);
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Layout(MakeLayoutData(TEXT("layout"), TEXT("revision")));
	FPrototypeRecipeContext Context = Artwork.MakeContext(Layout.Get());
	FText Error;

	// Without a native surface for the anchor revision the stamp is refused (the stamp tests fill the map).
	FCharacterTattooBuilderState State;
	TestFalse(TEXT("A stamp without a mapped revision is refused"), FPrototypeRecipeConverter::Convert(MixedFixture, Context, State, Error));
	TestEqual(TEXT("Refusal text"), Error.ToString(), FString::Printf(TEXT("Stamp anchor revision %s has no native surface data"), *RevisionA));

	// Document.KindsAndDependencies: both kinds, order, stamp fields and anchor frame.
	Context.AnchorRevisionMap.Add(RevisionA, TEXT("native-topology-1"));
	const bool bConverted4 = FPrototypeRecipeConverter::Convert(MixedFixture, Context, State, Error);
	if (!TestTrue(FString::Printf(TEXT("Mixed fixture converts (%s)"), *Error.ToString()), bConverted4)
		|| !TestEqual(TEXT("Two layers"), State.Layers.Num(), 2))
	{
		return false;
	}
	const FCharacterTattooBuilderLayer& UV = State.Layers[0];
	TestEqual(TEXT("Layer 0 is the UV layer"), UV.Kind, ECharacterTattooBuilderLayerKind::UV);
	TestEqual(TEXT("UV name"), UV.Name, FString(TEXT("UV")));
	TestEqual(TEXT("UV artwork"), UV.Artwork.Get(), Red);
	TestEqual(TEXT("UV size"), UV.UV.Size, FVector2D(0.4, 0.4));
	TestEqual(TEXT("UV surface"), UV.UV.Surface, BodySurface);
	const FCharacterTattooBuilderLayer& Stamp = State.Layers[1];
	TestEqual(TEXT("Layer 1 is the stamp"), Stamp.Kind, ECharacterTattooBuilderLayerKind::Stamp);
	TestEqual(TEXT("Stamp artwork"), Stamp.Artwork.Get(), Blue);
	TestEqual(TEXT("Stamp size (cm)"), Stamp.Stamp.SizeCm, FVector2D(12.0, 12.0));
	TestEqual(TEXT("Stamp depth"), Stamp.Stamp.DepthCm, 4.f);
	TestEqual(TEXT("Stamp min facing"), Stamp.Stamp.MinFacing, 0.25f);
	TestEqual(TEXT("Stamp opacity"), Stamp.Opacity, 0.5f);
	TestEqual(TEXT("Schema 2 stamps are body-only"), Stamp.Stamp.Scope, ECharacterTattooBuilderStampScope::PrimarySurface);
	TestEqual(TEXT("Anchor surface"), Stamp.Stamp.Anchor.Surface, BodySurface);
	TestEqual(TEXT("Anchor revision is the mapped native revision"), Stamp.Stamp.Anchor.SurfaceRevision, FString(TEXT("native-topology-1")));
	TestEqual(TEXT("Anchor triangle"), Stamp.Stamp.Anchor.Triangle, 4);
	TestEqual(TEXT("Anchor barycentric"), Stamp.Stamp.Anchor.Barycentric, FVector(0.2, 0.3, 0.5));
	TestEqual(TEXT("Anchor right"), Stamp.Stamp.Anchor.Right, FVector(1, 0, 0));
	TestEqual(TEXT("Anchor up"), Stamp.Stamp.Anchor.Up, FVector(0, 1, 0));
	TestEqual(TEXT("Anchor normal"), Stamp.Stamp.Anchor.Normal, FVector(0, 0, 1));
	FText StateError;
	const bool bValid2 = State.Validate(StateError);
	TestTrue(FString::Printf(TEXT("The converted state is structurally valid (%s)"), *StateError.ToString()), bValid2);

	// Hidden layers are kept (test_mixed_read_retains_both_kinds_and_hidden_reference).
	{
		const TSharedPtr<FJsonObject> Root = ParseObject(MixedFixture);
		LayerAt(Root, 1)->SetBoolField(TEXT("visible"), false);
		FCharacterTattooBuilderState Hidden;
		TestTrue(TEXT("A hidden stamp converts"), FPrototypeRecipeConverter::Convert(Encode(Root), Context, Hidden, Error) && Hidden.Layers.Num() == 2 && !Hidden.Layers[1].bVisible);
	}

	// Document.LegacyCompatibility: the UV row alone, without kind, as schema 1.
	{
		const TSharedPtr<FJsonObject> Root = ParseObject(MixedFixture);
		TArray<TSharedPtr<FJsonValue>> Layers = Root->GetArrayField(TEXT("layers"));
		Layers.SetNum(1);
		Layers[0]->AsObject()->RemoveField(TEXT("kind"));
		Root->SetArrayField(TEXT("layers"), Layers);
		Root->SetNumberField(TEXT("schema"), 1);
		FCharacterTattooBuilderState LegacyState;
		const bool bConverted5 = FPrototypeRecipeConverter::Convert(Encode(Root), Context, LegacyState, Error);
		TestTrue(FString::Printf(TEXT("Unchanged schema 1 remains accepted (%s)"), *Error.ToString()), bConverted5);
		TestTrue(TEXT("Legacy document has no stamps"), LegacyState.Layers.Num() == 1 && LegacyState.Layers[0].Kind == ECharacterTattooBuilderLayerKind::UV);
	}

	// The skin fixtures' schema-2 Mixed (old body stamp, handedness 1).
	{
		Artwork.Add(TEXT("/Test/Old"), FColor::Red);
		Artwork.Add(TEXT("/Test/OldStamp"), FColor::Blue);
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> SkinLayout(MakeLayoutData(TEXT("body-layout"), TEXT("body-layout-rev")));
		FPrototypeRecipeContext SkinContext = Artwork.MakeContext(SkinLayout.Get());
		SkinContext.AnchorRevisionMap.Add(TEXT("340030908a9d01d6488ce973b08e2d20243175846a0b8274ab56e26f7fb872bb"), TEXT("body-topology"));
		FCharacterTattooBuilderState Mixed;
		const bool bConverted6 = FPrototypeRecipeConverter::Convert(SkinMixed, SkinContext, Mixed, Error);
		if (TestTrue(FString::Printf(TEXT("Skin fixture Mixed converts (%s)"), *Error.ToString()), bConverted6)
			&& TestEqual(TEXT("Two layers"), Mixed.Layers.Num(), 2))
		{
			TestEqual(TEXT("Default stamp name"), Mixed.Layers[1].Name, FString(TEXT("Surface tattoo")));
			TestEqual(TEXT("Triangle 13"), Mixed.Layers[1].Stamp.Anchor.Triangle, 13);
		}
	}

	// Through the tool: the stamp layer is accepted by SetState (validation only; stamp rendering is covered by the stamp tests).
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = MakeTool(Config.Get());
	const bool bStateSet2 = Tool->SetState(State, Error);
	TestTrue(FString::Printf(TEXT("SetState with a converted stamp (%s)"), *Error.ToString()), bStateSet2);
	TestEqual(TEXT("Both kinds reach the tool in order"), Tool->GetLayers().Num(), 2);
	Tool->Shutdown();
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPrototypeRecipeSchema3Test, "CharacterCreationTools.TattooBuilder.PrototypeRecipe.Schema3",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPrototypeRecipeSchema3Test::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipeTests;

	FArtwork Artwork;
	Artwork.Add(TEXT("/Test/Old"), FColor::Red);
	UTexture2D* Art = Artwork.Add(TEXT("/Test/Art"), FColor::Blue);
	Artwork.Add(TEXT("/Test/OldStamp"), FColor::Green);
	Artwork.Add(TEXT("/Test/FaceArt"), FColor::Green);
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Layout(MakeLayoutData(TEXT("body-layout"), TEXT("body-layout-rev")));
	FPrototypeRecipeContext Context = Artwork.MakeContext(Layout.Get());
	Context.AnchorRevisionMap.Add(BodyReferenceFingerprint, TEXT("body-topology"));
	Context.AnchorRevisionMap.Add(FaceReferenceFingerprint, TEXT("face-topology"));
	FText Error;

	// The reference fingerprint is the prototype's (sha256 of the canonical reference JSON).
	{
		const TSharedPtr<FJsonObject> Root = ParseObject(SkinFirst);
		TestEqual(TEXT("Body reference fingerprint"), FPrototypeRecipeConverter::FingerprintReference(*ProfileAt(Root, 0)->GetObjectField(TEXT("reference"))), BodyReferenceFingerprint);
		TestEqual(TEXT("Face reference fingerprint"), FPrototypeRecipeConverter::FingerprintReference(*ProfileAt(Root, 1)->GetObjectField(TEXT("reference"))), FaceReferenceFingerprint);
	}

	// SkinDocument.ReadAndDependencies: First reads, the shared stamp is one row.
	FCharacterTattooBuilderState First;
	const bool bConverted7 = FPrototypeRecipeConverter::Convert(SkinFirst, Context, First, Error);
	if (TestTrue(FString::Printf(TEXT("Python schema 3 converts (%s)"), *Error.ToString()), bConverted7)
		&& TestEqual(TEXT("Shared stamp is one row"), First.Layers.Num(), 2))
	{
		const FCharacterTattooBuilderLayer& UV = First.Layers[0];
		TestEqual(TEXT("UV region body -> Body"), UV.UV.Surface, BodySurface);
		TestEqual(TEXT("UV rotation"), UV.UV.RotationDegrees, 37.f);
		const FCharacterTattooBuilderLayer& Stamp = First.Layers[1];
		TestEqual(TEXT("Stamp kind"), Stamp.Kind, ECharacterTattooBuilderLayerKind::Stamp);
		TestEqual(TEXT("Stamp name"), Stamp.Name, FString(TEXT("Botanical")));
		TestEqual(TEXT("Stamp artwork"), Stamp.Artwork.Get(), Art);
		TestEqual(TEXT("primary_region body -> Anchor.Surface Body"), Stamp.Stamp.Anchor.Surface, BodySurface);
		TestEqual(TEXT("scope skin -> Skin"), Stamp.Stamp.Scope, ECharacterTattooBuilderStampScope::Skin);
		TestEqual(TEXT("Anchor revision mapped"), Stamp.Stamp.Anchor.SurfaceRevision, FString(TEXT("body-topology")));
		TestEqual(TEXT("Anchor triangle"), Stamp.Stamp.Anchor.Triangle, 13);
		TestEqual(TEXT("Left-handed frame kept (up -Y)"), Stamp.Stamp.Anchor.Up, FVector(0, -1, 0));
		TestTrue(TEXT("Frame determinant is -1 (handedness)"), FMath::IsNearlyEqual(FVector::DotProduct(FVector::CrossProduct(Stamp.Stamp.Anchor.Right, Stamp.Stamp.Anchor.Up), Stamp.Stamp.Anchor.Normal), -1.0));
		TestTrue(TEXT("Depth 3.6"), FMath::IsNearlyEqual(Stamp.Stamp.DepthCm, 3.6f));
	}

	// Moved: the stamp moves to the face (cross-region re-anchor is one row).
	FCharacterTattooBuilderState Moved;
	const bool bConverted8 = FPrototypeRecipeConverter::Convert(SkinMoved, Context, Moved, Error);
	if (TestTrue(FString::Printf(TEXT("Moved converts (%s)"), *Error.ToString()), bConverted8) && Moved.Layers.Num() == 2)
	{
		const FCharacterTattooBuilderLayer& Stamp = Moved.Layers[1];
		TestEqual(TEXT("primary_region face -> Face"), Stamp.Stamp.Anchor.Surface, FaceSurface);
		TestEqual(TEXT("Face anchor revision mapped"), Stamp.Stamp.Anchor.SurfaceRevision, FString(TEXT("face-topology")));
		TestEqual(TEXT("Size 7 x 9"), Stamp.Stamp.SizeCm, FVector2D(7.0, 9.0));
		TestEqual(TEXT("Rotation 15"), Stamp.Stamp.RotationDegrees, 15.f);
		// The prototype id "placed" is not a UUID, so each conversion gives it a new Guid; the row is the same by name.
		TestEqual(TEXT("Same row as in First"), Stamp.Name, FString(TEXT("Botanical")));
	}

	// Migrated (skin_recipe.from_legacy of Mixed + a new stamp): old stamps keep primary-only scope.
	FCharacterTattooBuilderState Migrated;
	const bool bConverted9 = FPrototypeRecipeConverter::Convert(SkinMigrated, Context, Migrated, Error);
	if (TestTrue(FString::Printf(TEXT("Migrated converts (%s)"), *Error.ToString()), bConverted9)
		&& TestEqual(TEXT("Three layers"), Migrated.Layers.Num(), 3))
	{
		TestEqual(TEXT("scope primary -> PrimarySurface"), Migrated.Layers[1].Stamp.Scope, ECharacterTattooBuilderStampScope::PrimarySurface);
		TestEqual(TEXT("scope skin -> Skin"), Migrated.Layers[2].Stamp.Scope, ECharacterTattooBuilderStampScope::Skin);
	}

	// test_skin_recipe.design(): [body UV, shared stamp, face UV]; order and regions kept.
	{
		const TSharedPtr<FJsonObject> Root = ParseObject(SkinFirst);
		TArray<TSharedPtr<FJsonValue>> Layers = Root->GetArrayField(TEXT("layers"));
		const TSharedRef<FJsonObject> FaceRow = MakeShared<FJsonObject>(*Layers[0]->AsObject());
		FaceRow->SetStringField(TEXT("id"), TEXT("face"));
		FaceRow->SetStringField(TEXT("region"), TEXT("face"));
		FaceRow->SetStringField(TEXT("source"), TEXT("/Test/FaceArt"));
		Layers.Add(MakeShared<FJsonValueObject>(FaceRow));
		Root->SetArrayField(TEXT("layers"), Layers);
		FCharacterTattooBuilderState Design;
		const bool bConverted10 = FPrototypeRecipeConverter::Convert(Encode(Root), Context, Design, Error);
		if (TestTrue(FString::Printf(TEXT("Design converts (%s)"), *Error.ToString()), bConverted10)
			&& TestEqual(TEXT("Three rows"), Design.Layers.Num(), 3))
		{
			TestEqual(TEXT("Row order [body, shared, face]"), Design.Layers[2].UV.Surface, FaceSurface);
			TestEqual(TEXT("The stamp stays in the middle"), Design.Layers[1].Kind, ECharacterTattooBuilderLayerKind::Stamp);
		}

		// Profile order has no effect.
		TArray<TSharedPtr<FJsonValue>> Profiles = Root->GetArrayField(TEXT("profiles"));
		Algo::Reverse(Profiles);
		Root->SetArrayField(TEXT("profiles"), Profiles);
		FCharacterTattooBuilderState Reversed;
		TestTrue(TEXT("Reversed profiles convert"), FPrototypeRecipeConverter::Convert(Encode(Root), Context, Reversed, Error) && Reversed.Layers.Num() == 3);
	}

	// test_schema_one_migration_and_wrong_layout_guard: the body profile layout must match the body surface data.
	{
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Other(MakeLayoutData(TEXT("body-layout"), TEXT("changed")));
		FPrototypeRecipeContext OtherContext = Context;
		OtherContext.BodySurfaceData = Other.Get();
		FCharacterTattooBuilderState Refused;
		TestFalse(TEXT("A changed body layout revision is refused"), FPrototypeRecipeConverter::Convert(SkinFirst, OtherContext, Refused, Error));
		TestTrue(FString::Printf(TEXT("Layout refusal names the layout (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("does not match")));
	}

	TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
	TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = MakeTool(Config.Get());
	const bool bStateSet3 = Tool->SetState(Migrated, Error);
	TestTrue(FString::Printf(TEXT("SetState with the converted schema 3 (%s)"), *Error.ToString()), bStateSet3);
	Tool->Shutdown();
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPrototypeRecipeRejectsTest, "CharacterCreationTools.TattooBuilder.PrototypeRecipe.Rejects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPrototypeRecipeRejectsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipeTests;

	FArtwork Artwork;
	for (const TCHAR* Path : { TEXT("/Test/Red"), TEXT("/Test/Blue"), TEXT("/Test/Old"), TEXT("/Test/Art"), TEXT("/Game/A"), TEXT("/Game/B") })
	{
		Artwork.Add(Path, FColor::Red);
	}
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> MixedLayout(MakeLayoutData(TEXT("layout"), TEXT("revision")));
	TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> SkinLayout(MakeLayoutData(TEXT("body-layout"), TEXT("body-layout-rev")));
	FPrototypeRecipeContext MixedContext = Artwork.MakeContext(MixedLayout.Get());
	MixedContext.AnchorRevisionMap.Add(RevisionA, TEXT("native"));
	FPrototypeRecipeContext SkinContext = Artwork.MakeContext(SkinLayout.Get());
	SkinContext.AnchorRevisionMap.Add(BodyReferenceFingerprint, TEXT("body-topology"));
	SkinContext.AnchorRevisionMap.Add(FaceReferenceFingerprint, TEXT("face-topology"));
	const FPrototypeRecipeContext NoCheck = Artwork.MakeContext(nullptr);

	int32 Rejected = 0;
	auto ExpectReject = [this, &Rejected](const FString& InWhat, const FString& InJson, const FPrototypeRecipeContext& InContext)
	{
		FCharacterTattooBuilderState State;
		State.Layers.AddDefaulted();
		FText Error;
		const bool bConverted = FPrototypeRecipeConverter::Convert(InJson, InContext, State, Error);
		TestFalse(*FString::Printf(TEXT("Rejected: %s"), *InWhat), bConverted);
		TestFalse(*FString::Printf(TEXT("Rejected with a message: %s"), *InWhat), Error.IsEmpty());
		TestEqual(*FString::Printf(TEXT("OutState untouched: %s"), *InWhat), State.Layers.Num(), 1);
		AddInfo(FString::Printf(TEXT("%-55s -> %s"), *InWhat, *Error.ToString()));
		Rejected += bConverted ? 0 : 1;
	};

	// The baseline fixtures convert (so each mutation below is what makes it fail).
	{
		FCharacterTattooBuilderState State;
		FText Error;
		const bool bConverted11 = FPrototypeRecipeConverter::Convert(MixedFixture, MixedContext, State, Error);
		TestTrue(FString::Printf(TEXT("Mixed fixture baseline (%s)"), *Error.ToString()), bConverted11);
		const bool bConverted12 = FPrototypeRecipeConverter::Convert(SkinFirst, SkinContext, State, Error);
		TestTrue(FString::Printf(TEXT("Skin fixture baseline (%s)"), *Error.ToString()), bConverted12);
	}

	// Native Document.RejectInvalid: the 11 mutations of the schema-2 fixture.
	const FString Mixed = MixedFixture;
	const TPair<const TCHAR*, const TCHAR*> MixedChanges[] = {
		{ TEXT("\"schema\":2"), TEXT("\"schema\":true") },
		{ TEXT("\"kind\":\"stamp\""), TEXT("\"kind\":\"decal\"") },
		{ TEXT("\"id\":\"stamp\""), TEXT("\"id\":\"uv\"") },
		{ TEXT("\"width_cm\":12"), TEXT("\"width_cm\":0") },
		{ TEXT("\"depth_cm\":4"), TEXT("\"depth_cm\":21") },
		{ TEXT("\"triangle\":4"), TEXT("\"triangle\":4.5") },
		{ TEXT("\"lod\":0"), TEXT("\"lod\":1") },
		{ TEXT("[0.2,0.3,0.5]"), TEXT("[0.2,0.3,0.8]") },
		{ TEXT("\"up\":[0,1,0]"), TEXT("\"up\":[1,0,0]") },
		{ TEXT("\"handedness\":1"), TEXT("\"handedness\":-1") },
		{ TEXT("\"width_cm\":12"), TEXT("\"u\":0.5,\"width_cm\":12") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Change : MixedChanges)
	{
		ExpectReject(FString::Printf(TEXT("Document %s"), Change.Value), Mixed.Replace(Change.Key, Change.Value), MixedContext);
	}
	// Further schema-2 stamp/anchor rules (surface_stamp.Stamp/Anchor.validate).
	const TPair<const TCHAR*, const TCHAR*> StampChanges[] = {
		{ TEXT("\"version\":1,"), TEXT("\"version\":2,") },
		{ TEXT("\"min_facing\":0.25"), TEXT("\"min_facing\":0.95") },
		{ TEXT("\"height_cm\":12"), TEXT("\"height_cm\":61") },
		{ TEXT("\"space\":\"reference_cm\""), TEXT("\"space\":\"world\"") },
		{ TEXT("\"mesh\":\"/Test/Body\""), TEXT("\"mesh\":\"Test/Body\"") },
		{ TEXT("\"revision\":\"aaaa"), TEXT("\"revision\":\"AAAA") },
		{ TEXT("\"normal\":[0,0,1]"), TEXT("\"normal\":[0,0,2]") },
		{ TEXT("\"version\":2,\"handedness\":1"), TEXT("\"version\":1,\"handedness\":-1") },
		{ TEXT("\"triangle\":4"), TEXT("\"triangle\":-1") },
		{ TEXT("\"barycentric\":[0.2,0.3,0.5]"), TEXT("\"barycentric\":[0.2,0.3]") },
		{ TEXT("\"aspect_locked\":true,\"version\":1"), TEXT("\"aspect_locked\":1,\"version\":1") },
		{ TEXT("\"name\":\"Stamp\""), TEXT("\"name\":5") },
		{ TEXT("\"layout_id\":\"layout\","), TEXT("") },
		{ TEXT("\"layout_id\":\"layout\""), TEXT("\"layout_id\":\"layout\",\"extra\":1") },
		{ TEXT("\"source\":\"/Test/Blue\""), TEXT("\"source\":\"Test/Blue\"") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Change : StampChanges)
	{
		ExpectReject(FString::Printf(TEXT("Stamp %s"), Change.Value), Mixed.Replace(Change.Key, Change.Value), MixedContext);
	}
	ExpectReject(TEXT("Schema 2 layout mismatch"), Mixed.Replace(TEXT("\"reference_revision\":\"revision\""), TEXT("\"reference_revision\":\"other\"")), MixedContext);
	ExpectReject(TEXT("Missing artwork names the path"), Mixed.Replace(TEXT("/Test/Blue"), TEXT("/Test/Missing")), MixedContext);

	// test_document.test_unknown_and_boolean_schema_rejected.
	for (const TCHAR* Json : { TEXT("[]"), TEXT("null"), TEXT("{}"), TEXT("{\"schema\":true}"), TEXT("{\"schema\":\"1\"}"), TEXT("{\"schema\":3}"), TEXT("{\"schema\":4}"),
		TEXT("{\"schema\":1.5}"), TEXT("not json") })
	{
		ExpectReject(FString::Printf(TEXT("Document %s"), Json), Json, NoCheck);
	}

	// test_recipe: invalid numerics, duplicate ids, empty layout; recipe.Layer rules; kwargs (unknown keys).
	const TPair<const TCHAR*, const TCHAR*> RecipeChanges[] = {
		{ TEXT("opacity"), TEXT("NaN") }, { TEXT("rotation"), TEXT("Infinity") }, { TEXT("width"), TEXT("0") }, { TEXT("height"), TEXT("-1") },
		{ TEXT("opacity"), TEXT("1.1") }, { TEXT("opacity"), TEXT("-0.1") }, { TEXT("u"), TEXT("true") }, { TEXT("v"), TEXT("\"0.5\"") },
		{ TEXT("visible"), TEXT("1") }, { TEXT("aspect_locked"), TEXT("\"yes\"") }, { TEXT("kind"), TEXT("\"uv\"") }, { TEXT("id"), TEXT("\"\"") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Change : RecipeChanges)
	{
		ExpectReject(FString::Printf(TEXT("Recipe layer %s=%s"), Change.Key, Change.Value),
			FString::Printf(TEXT(R"({"schema":1,"layout_id":"layout","reference_revision":"rev","layers":[{"source":"/Game/A","%s":%s}]})"), Change.Key, Change.Value), NoCheck);
	}
	ExpectReject(TEXT("Recipe duplicate ids"), TEXT(R"({"schema":1,"layout_id":"layout","reference_revision":"rev","layers":[{"source":"/Game/A","id":"same"},{"source":"/Game/B","id":"same"}]})"), NoCheck);
	ExpectReject(TEXT("Recipe layout required even when empty"), TEXT(R"({"schema":1,"layout_id":"","reference_revision":""})"), NoCheck);
	ExpectReject(TEXT("Recipe missing reference_revision"), TEXT(R"({"schema":1,"layout_id":"layout"})"), NoCheck);
	ExpectReject(TEXT("Recipe unknown top-level key"), TEXT(R"({"schema":1,"layout_id":"layout","reference_revision":"rev","extra":1})"), NoCheck);
	ExpectReject(TEXT("Recipe source is not an asset path"), TEXT(R"({"schema":1,"layout_id":"layout","reference_revision":"rev","layers":[{"source":"Game/A"}]})"), NoCheck);
	ExpectReject(TEXT("Recipe layer without source"), TEXT(R"({"schema":1,"layout_id":"layout","reference_revision":"rev","layers":[{"id":"a"}]})"), NoCheck);
	ExpectReject(TEXT("Recipe layers not a list"), TEXT(R"({"schema":1,"layout_id":"layout","reference_revision":"rev","layers":{}})"), NoCheck);
	ExpectReject(TEXT("Recipe layout mismatch"), TEXT(R"({"schema":1,"layout_id":"other","reference_revision":"revision","layers":[]})"), MixedContext);
	{
		// test_future_schema_is_not_silently_downgraded: the schema-1 reader refuses a schema-2 document.
		FCharacterTattooBuilderState State;
		FText Error;
		const TSharedPtr<FJsonObject> Future = ParseObject(TEXT(R"({"schema":2,"layout_id":"a","reference_revision":"b","layers":[]})"));
		TestFalse(TEXT("Schema-1 reader refuses schema 2"), FPrototypeRecipeConverter::ConvertSchema1(Future.ToSharedRef(), NoCheck, State, Error));
		TestTrue(FString::Printf(TEXT("Schema-1 refusal mentions the schema (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("schema")));
		const TSharedPtr<FJsonObject> SkinAsTwo = ParseObject(SkinFirst);
		SkinAsTwo->SetNumberField(TEXT("schema"), 2);
		TestFalse(TEXT("Schema-3 reader refuses schema 2"), FPrototypeRecipeConverter::ConvertSchema3(SkinAsTwo.ToSharedRef(), SkinContext, State, Error));
	}

	// Native SkinDocument.RejectInvalid + test_skin_recipe rejects (on the First fixture).
	auto SkinMutation = [this, &ExpectReject, &SkinContext](const FString& InWhat, TFunctionRef<void(const TSharedPtr<FJsonObject>&)> InMutate)
	{
		const TSharedPtr<FJsonObject> Root = ParseObject(SkinFirst);
		InMutate(Root);
		ExpectReject(InWhat, Encode(Root), SkinContext);
	};
	SkinMutation(TEXT("Skin duplicate region"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 1)->SetStringField(TEXT("region"), TEXT("body")); });
	SkinMutation(TEXT("Skin face must use native UVs"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 1)->SetStringField(TEXT("uv_mode"), TEXT("transfer")); });
	SkinMutation(TEXT("Skin body must use its transfer"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 0)->SetStringField(TEXT("uv_mode"), TEXT("native")); });
	for (const TCHAR* Path : { TEXT("/Engine/Transient.Face"), TEXT("/Temp/Face"), TEXT("/TattooBuilder/SharedSkin"), TEXT("/Game/Host:Face"), TEXT("/Script/Face"), TEXT("/Game/Has Space"), TEXT("Game/NoSlash") })
	{
		SkinMutation(FString::Printf(TEXT("Skin generated face path %s"), Path),
			[Path](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 1)->GetObjectField(TEXT("reference"))->SetStringField(TEXT("asset"), Path); });
	}
	for (const TCHAR* Field : { TEXT("primary_region"), TEXT("scope"), TEXT("anchor") })
	{
		SkinMutation(FString::Printf(TEXT("Skin stamp without %s"), Field), [Field](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->RemoveField(Field); });
	}
	SkinMutation(TEXT("Skin anchor with transient mesh identity"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->GetObjectField(TEXT("anchor"))->SetStringField(TEXT("mesh"), TEXT("/Test/Body")); });
	SkinMutation(TEXT("Skin anchor with a revision"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->GetObjectField(TEXT("anchor"))->SetStringField(TEXT("revision"), FString::ChrN(64, TEXT('a'))); });
	SkinMutation(TEXT("Skin UV row requires region"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 0)->RemoveField(TEXT("region")); });
	SkinMutation(TEXT("Skin schema true"), [](const TSharedPtr<FJsonObject>& InRoot) { InRoot->SetBoolField(TEXT("schema"), true); });
	SkinMutation(TEXT("Skin profiles empty"), [](const TSharedPtr<FJsonObject>& InRoot) { InRoot->SetArrayField(TEXT("profiles"), {}); });
	SkinMutation(TEXT("Skin layers not a list"), [](const TSharedPtr<FJsonObject>& InRoot) { InRoot->SetObjectField(TEXT("layers"), MakeShared<FJsonObject>()); });
	SkinMutation(TEXT("Skin unknown top-level key"), [](const TSharedPtr<FJsonObject>& InRoot) { InRoot->SetStringField(TEXT("layout_id"), TEXT("body-layout")); });
	SkinMutation(TEXT("Skin anchor mesh /Temp/Face"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->GetObjectField(TEXT("anchor"))->SetStringField(TEXT("mesh"), TEXT("/Temp/Face")); });
	SkinMutation(TEXT("Skin region eyes"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 0)->SetStringField(TEXT("region"), TEXT("eyes")); });
	SkinMutation(TEXT("Skin anchor of another reference"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->GetObjectField(TEXT("anchor"))->SetStringField(TEXT("reference_revision"), FString::ChrN(64, TEXT('b'))); });
	SkinMutation(TEXT("Skin anchor on the face reference for a body stamp"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->GetObjectField(TEXT("anchor"))->SetStringField(TEXT("reference_revision"), FaceReferenceFingerprint); });
	SkinMutation(TEXT("Skin uv_channel 1"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 1)->SetNumberField(TEXT("uv_channel"), 1); });
	SkinMutation(TEXT("Skin uv_channel true"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 1)->SetBoolField(TEXT("uv_channel"), true); });
	SkinMutation(TEXT("Skin nontext region"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 0)->SetArrayField(TEXT("region"), {}); });
	SkinMutation(TEXT("Skin nontext primary_region"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->SetArrayField(TEXT("primary_region"), {}); });
	SkinMutation(TEXT("Skin scope unknown"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 1)->SetStringField(TEXT("scope"), TEXT("everywhere")); });
	SkinMutation(TEXT("Skin duplicate profile"), [](const TSharedPtr<FJsonObject>& InRoot)
		{
			TArray<TSharedPtr<FJsonValue>> Profiles = InRoot->GetArrayField(TEXT("profiles"));
			const TSharedPtr<FJsonValue> Copy = Profiles[0];
			Profiles.Add(Copy);
			InRoot->SetArrayField(TEXT("profiles"), Profiles);
		});
	SkinMutation(TEXT("Skin duplicate layer id"), [](const TSharedPtr<FJsonObject>& InRoot)
		{
			TArray<TSharedPtr<FJsonValue>> Layers = InRoot->GetArrayField(TEXT("layers"));
			const TSharedPtr<FJsonValue> Copy = Layers[0];
			Layers.Add(Copy);
			InRoot->SetArrayField(TEXT("layers"), Layers);
		});
	SkinMutation(TEXT("Skin layer without kind"), [](const TSharedPtr<FJsonObject>& InRoot) { LayerAt(InRoot, 0)->RemoveField(TEXT("kind")); });
	SkinMutation(TEXT("Skin reference unknown key"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 0)->GetObjectField(TEXT("reference"))->SetStringField(TEXT("mesh"), TEXT("/Test/Body")); });
	SkinMutation(TEXT("Skin reference state revision not hex"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 0)->GetObjectField(TEXT("reference"))->SetStringField(TEXT("state_revision"), TEXT("x")); });
	SkinMutation(TEXT("Skin reference kind mismatch"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 0)->GetObjectField(TEXT("reference"))->SetStringField(TEXT("kind"), TEXT("character_face")); });
	SkinMutation(TEXT("Skin profile without layout"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 0)->SetStringField(TEXT("layout_id"), TEXT("")); });
	SkinMutation(TEXT("Skin body layout mismatch"), [](const TSharedPtr<FJsonObject>& InRoot) { ProfileAt(InRoot, 0)->SetStringField(TEXT("layout_revision"), TEXT("changed")); });
	SkinMutation(TEXT("Skin face layer without face profile"), [](const TSharedPtr<FJsonObject>& InRoot)
		{
			TArray<TSharedPtr<FJsonValue>> Profiles = InRoot->GetArrayField(TEXT("profiles"));
			Profiles.SetNum(1);
			InRoot->SetArrayField(TEXT("profiles"), Profiles);
			LayerAt(InRoot, 0)->SetStringField(TEXT("region"), TEXT("face"));
		});
	{
		// An unmapped anchor revision (no native surface data is mapped for it).
		FPrototypeRecipeContext Unmapped = SkinContext;
		Unmapped.AnchorRevisionMap.Reset();
		ExpectReject(TEXT("Skin stamp without native surface data"), SkinFirst, Unmapped);
	}

	AddInfo(FString::Printf(TEXT("%d prototype-invalid documents rejected."), Rejected));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderPrototypeRecipeReferenceTest, "CharacterCreationTools.TattooBuilder.PrototypeRecipe.Reference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderPrototypeRecipeReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::PrototypeRecipeTests;

	// validation.py fixtures (fixture(): 4 x 4 sRGB BGRA).
	FArtwork Artwork;
	Artwork.Add(TEXT("/Validation/T_Red"), FColor(255, 0, 0, 255));
	Artwork.Add(TEXT("/Validation/T_Blue"), FColor(0, 0, 255, 255));
	Artwork.Add(TEXT("/Validation/T_TransparentBlue"), FColor(0, 0, 255, 0));
	Artwork.Add(TEXT("/Validation/T_Grey"), FColor(128, 128, 128, 255));
	Artwork.Add(TEXT("/Validation/T_SoftRed"), FColor(255, 0, 0, 51));
	FlushRenderingCommands();
	const bool bPixels = CanReadBack(*this);

	// ---- 1. validation.py: 12 cases at 64 px, schema-1 JSON on a synthetic Native body surface (recipe.Recipe('fixture', '1', ...)).
	{
		struct FCase
		{
			const TCHAR* Name;
			const TCHAR* Layers;
			FLinearColor Expected;
		};
		// recipe.Layer defaults: u = v = .5, width = height = 1 (the whole atlas).
		const FCase Cases[] = {
			{ TEXT("single_10_percent"), TEXT(R"({"source":"/Validation/T_Red","opacity":0.1})"), FLinearColor(1.f, 0.f, 0.f, 0.1f) },
			{ TEXT("linear_srgb"), TEXT(R"({"source":"/Validation/T_Grey","opacity":0.1})"), FLinearColor(0.2158605f, 0.2158605f, 0.2158605f, 0.1f) },
			{ TEXT("source_alpha_times_opacity"), TEXT(R"({"source":"/Validation/T_SoftRed","opacity":0.5})"), FLinearColor(1.f, 0.f, 0.f, 0.1f) },
			{ TEXT("two_50_percent"), TEXT(R"({"source":"/Validation/T_Red","opacity":0.5},{"source":"/Validation/T_Blue","opacity":0.5})"), FLinearColor(1.f / 3.f, 0.f, 2.f / 3.f, 0.5f) },
			{ TEXT("zero_opacity"), TEXT(R"({"source":"/Validation/T_Red"},{"source":"/Validation/T_Blue","opacity":0})"), FLinearColor(1.f, 0.f, 0.f, 1.f) },
			{ TEXT("transparent_source"), TEXT(R"({"source":"/Validation/T_Red"},{"source":"/Validation/T_TransparentBlue"})"), FLinearColor(1.f, 0.f, 0.f, 1.f) },
			{ TEXT("hidden_layer"), TEXT(R"({"source":"/Validation/T_Red"},{"source":"/Validation/T_Blue","visible":false})"), FLinearColor(1.f, 0.f, 0.f, 1.f) },
			{ TEXT("sixty_five"), TEXT(R"({"source":"/Validation/T_Red","opacity":0.6},{"source":"/Validation/T_Blue","opacity":0.05})"), FLinearColor(0.57f / 0.62f, 0.f, 0.05f / 0.62f, 0.6f) },
			{ TEXT("reversed_order"), TEXT(R"({"source":"/Validation/T_Blue","opacity":0.5},{"source":"/Validation/T_Red","opacity":0.5})"), FLinearColor(2.f / 3.f, 0.f, 1.f / 3.f, 0.5f) },
			{ TEXT("empty"), TEXT(""), FLinearColor(0.f, 0.f, 0.f, 0.f) },
			{ TEXT("outside_placement"), TEXT(R"({"source":"/Validation/T_Red","u":0.1,"v":0.1,"width":0.1,"height":0.1})"), FLinearColor(0.f, 0.f, 0.f, 0.f) },
			{ TEXT("repeat_two_50"), TEXT(R"({"source":"/Validation/T_Red","opacity":0.5},{"source":"/Validation/T_Blue","opacity":0.5})"), FLinearColor(1.f / 3.f, 0.f, 2.f / 3.f, 0.5f) },
		};
		constexpr int32 Resolution = 64;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Layout(MakeLayoutData(TEXT("fixture"), TEXT("1")));
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
		Config->Surfaces[0].UVMode = ECharacterTattooBuilderUVMode::Native;   // synthetic Native surface: the layer UV is the output UV
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
		}
		Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
		for (const FCase& Case : Cases)
		{
			const FString Json = FString::Printf(TEXT(R"({"schema":1,"layout_id":"fixture","reference_revision":"1","layers":[%s]})"), Case.Layers);
			FCharacterTattooBuilderState State;
			FText Error;
			const bool bConverted13 = FPrototypeRecipeConverter::Convert(Json, Artwork.MakeContext(Layout.Get()), State, Error);
			if (!TestTrue(FString::Printf(TEXT("%s converts (%s)"), Case.Name, *Error.ToString()), bConverted13))
			{
				continue;
			}
			// A fresh tool per case, like the prototype's fresh Baker per case.
			TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool = MakeTool(Config.Get());
			const bool bStateSet4 = Tool->SetState(State, Error);
			if (!TestTrue(FString::Printf(TEXT("%s SetState (%s)"), Case.Name, *Error.ToString()), bStateSet4) || !bPixels)
			{
				Tool->Shutdown();
				continue;
			}
			for (const ECharacterTattooBuilderBackend Backend : Backends)
			{
				TArray<FLinearColor> Color;
				TArray<FLinearColor> Alpha;
				if (GenerateAndRead(*this, Tool.Get(), Backend, Resolution, BodySurface, Color, Alpha))
				{
					const FLinearColor Actual = Sample(Color, Alpha, Resolution, Resolution / 2, Resolution / 2);
					const float Err = MaxError(Actual, Case.Expected);
					AddInfo(FString::Printf(TEXT("validation %s %-27s expected %s actual %s error %.5f"), *UEnum::GetValueAsString(Backend), Case.Name, *Case.Expected.ToString(), *Actual.ToString(), Err));
					if (Err > GoldenTolerance)
					{
						AddError(FString::Printf(TEXT("validation.py %s on %s: error %.5f > %.3f (expected %s, got %s)."), Case.Name, *UEnum::GetValueAsString(Backend), Err, GoldenTolerance,
							*Case.Expected.ToString(), *Actual.ToString()));
					}
				}
			}
			Tool->Shutdown();
		}
	}

	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

#endif // WITH_DEV_AUTOMATION_TESTS

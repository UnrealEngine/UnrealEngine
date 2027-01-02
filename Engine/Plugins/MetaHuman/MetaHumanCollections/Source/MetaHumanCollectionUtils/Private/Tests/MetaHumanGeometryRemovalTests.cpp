// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanGeometryRemoval.h"

#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshBuildData.h"
#include "SkeletalMeshTypes.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>
#include "RenderCooker/TextureBuildData.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanHiddenFaceMapTest, 
	"MetaHuman.Creator.Pipeline.HiddenFaceMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanHiddenFaceMapTest::RunTest(const FString& InParams)
{
	using namespace UE::MetaHuman::GeometryRemoval;

	constexpr uint8 KeepValue = MAX_uint8;
	constexpr uint8 StripValue = 0;

	FHiddenFaceMapImage DestinationMap;

	TArray<FHiddenFaceMapImage> SourceMaps;
	SourceMaps.AddDefaulted(2);
	FHiddenFaceMapImage& SourceA = SourceMaps[0];
	FHiddenFaceMapImage& SourceB = SourceMaps[1];

	// Initialize SourceA to a 1x1 texture with KeepValue
	{
		SourceA.Image.Init(
			1,
			1,
			ERawImageFormat::G8);

		check(SourceA.Image.GetNumPixels() == 1);

		TArrayView64<uint8> Pixels = SourceA.Image.AsG8();
		Pixels[0] = KeepValue;
	}

	// Initialize SourceB to a 1x1 texture with KeepValue
	{
		SourceB.Image.Init(
			1,
			1,
			ERawImageFormat::G8);

		TArrayView64<uint8> Pixels = SourceB.Image.AsG8();
		Pixels[0] = KeepValue;
	}

	FText FailureReason;
	const bool bResult1 = UE::MetaHuman::GeometryRemoval::TryCombineHiddenFaceMaps(SourceMaps, DestinationMap, FailureReason);
	UTEST_TRUE("Two 1x1 maps can be combined", bResult1);
	UTEST_TRUE("Two 1x1 maps produce a 1x1 map", DestinationMap.Image.GetWidth() == 1 && DestinationMap.Image.GetHeight() == 1);

	{
		TArrayView64<uint8> Pixels = DestinationMap.Image.AsG8();
		UTEST_EQUAL("Destination pixel is set to keep if two source pixels are set to keep", Pixels[0], KeepValue);
	}

	// Write StripValue to SourceA
	{
		TArrayView64<uint8> Pixels = SourceA.Image.AsG8();
		Pixels[0] = StripValue;
	}

	const bool bResult2 = UE::MetaHuman::GeometryRemoval::TryCombineHiddenFaceMaps(SourceMaps, DestinationMap, FailureReason);
	UTEST_TRUE("Two 1x1 maps can be combined a second time", bResult2);

	{
		TArrayView64<uint8> Pixels = DestinationMap.Image.AsG8();
		UTEST_EQUAL("Destination pixel is set to strip if at least one source pixel is set to strip", Pixels[0], StripValue);
	}

	// Initialize SourceA to a 1x2 texture with multiple values
	{
		SourceA.Image.Init(
			1,
			2,
			ERawImageFormat::G8);

		check(SourceA.Image.GetNumPixels() == 2);

		TArrayView64<uint8> Pixels = SourceA.Image.AsG8();
		Pixels[0] = KeepValue;
		Pixels[1] = StripValue;
	}

	const bool bResult3 = UE::MetaHuman::GeometryRemoval::TryCombineHiddenFaceMaps(SourceMaps, DestinationMap, FailureReason);
	UTEST_TRUE("A 1x1 and a 1x2 map can be combined", bResult3);
	UTEST_TRUE("A 1x1 and a 1x2 map produce a 1x2 map", DestinationMap.Image.GetWidth() == 1 && DestinationMap.Image.GetHeight() == 2);

	{
		TArrayView64<uint8> Pixels = DestinationMap.Image.AsG8();
		UTEST_EQUAL("Destination pixel set correctly (keep) when one source map pixel covers multiple destination pixels", Pixels[0], KeepValue);
		UTEST_EQUAL("Destination pixel set correctly (strip) when one source map pixel covers multiple destination pixels", Pixels[1], StripValue);
	}

	return true;
}

#if WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanHiddenGeometryNoOpTest,
	"MetaHuman.Creator.Pipeline.HiddenGeometry.NoOp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanHiddenGeometryNoOpTest::RunTest(const FString& InParams)
{
	using namespace UE::MetaHuman::GeometryRemoval;

	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	UTEST_NOT_NULL("Transient mesh has an imported model", Mesh->GetImportedModel());
	const FGuid OriginalModelGuid = Mesh->GetImportedModel()->SkeletalMeshModelGUID;
	FText FailureReason = FText::FromString(TEXT("Previous failure"));
	UTEST_TRUE("Empty maps succeed without mesh LODs", TryRemoveHiddenGeometry(Mesh.Get(), {}, FailureReason));
	UTEST_TRUE("No-op clears previous failure", FailureReason.IsEmpty());

	TArray<FHiddenFaceMapTexture> Maps;
	Maps.AddDefaulted(2);
	Maps[0].Settings.MaxCullValue = -1.0f;
	UTEST_TRUE("Null maps and their settings are ignored", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Null maps leave no failure", FailureReason.IsEmpty());
	UTEST_EQUAL("No-op does not invalidate imported data", Mesh->GetImportedModel()->SkeletalMeshModelGUID, OriginalModelGuid);
	UTEST_EQUAL("No-op does not create LODs", Mesh->GetLODNum(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanHiddenGeometryInvalidMapsTest,
	"MetaHuman.Creator.Pipeline.HiddenGeometry.InvalidMaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanHiddenGeometryInvalidMapsTest::RunTest(const FString& InParams)
{
	using namespace UE::MetaHuman::GeometryRemoval;

	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	TStrongObjectPtr<UTexture2D> Texture(NewObject<UTexture2D>());
	UTEST_NOT_NULL("Transient mesh has an imported model", Mesh->GetImportedModel());
	const FGuid OriginalModelGuid = Mesh->GetImportedModel()->SkeletalMeshModelGUID;
	TArray<FHiddenFaceMapTexture> Maps;
	Maps.AddDefaulted(2);
	Maps[1].Texture = Texture.Get();
	FText FailureReason;
	UTEST_FALSE("A texture without source data fails beside a null map", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Source failure identifies the texture", FailureReason.ToString().Contains(Texture->GetPathName()));
	UTEST_TRUE("Source failure identifies the mesh", FailureReason.ToString().Contains(Mesh->GetPathName()));

	FImage Image(1, 1, ERawImageFormat::G8, EGammaSpace::Linear);
	Image.AsG8()[0] = 0;
	Texture->GetPartial<FTextureBuildData>().Source.Init(Image);

	const float NaN = std::numeric_limits<float>::quiet_NaN();
	const float Infinity = std::numeric_limits<float>::infinity();
	struct FThresholds
	{
		float MaxCullValue;
		float MinKeepValue;
	};
	const FThresholds InvalidThresholds[] =
	{
		{ -0.1f, 0.9f },
		{ 0.9f, 0.1f },
		{ 0.1f, 1.1f },
		{ NaN, 0.9f },
		{ 0.1f, NaN },
		{ -Infinity, 0.9f },
		{ 0.1f, Infinity }
	};
	for (const FThresholds& Thresholds : InvalidThresholds)
	{
		Maps[1].Settings.MaxCullValue = Thresholds.MaxCullValue;
		Maps[1].Settings.MinKeepValue = Thresholds.MinKeepValue;
		UTEST_FALSE("Invalid thresholds fail for a single usable map", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
		const FString FailureMessage = FailureReason.ToString();
		const FString TexturePath = Texture->GetPathName();
		const FString FailureContext = FString::Printf(
			TEXT("Settings failure identifies texture '%s' (MaxCullValue=%g, MinKeepValue=%g). Actual error: %s"),
			*TexturePath, Thresholds.MaxCullValue, Thresholds.MinKeepValue, *FailureMessage);
		UTEST_TRUE(*FailureContext, FailureMessage.Contains(TexturePath));
		UTEST_TRUE("Settings failure explains the thresholds", FailureReason.ToString().Contains(TEXT("MaxCullValue")));
	}

	Maps[0].Texture = Texture.Get();
	UTEST_FALSE("Invalid thresholds fail before combining maps", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Combined settings failure identifies the texture", FailureReason.ToString().Contains(Texture->GetPathName()));
	Maps[0].Texture = nullptr;
	Maps[1].Settings = FHiddenFaceMapSettings();

	const float InvalidShrinkDistances[] = { -0.1f, NaN, Infinity, -Infinity };
	for (const float ShrinkDistance : InvalidShrinkDistances)
	{
		Maps[1].Settings.MaxShrinkDistance = ShrinkDistance;
		UTEST_FALSE("Invalid shrink distance fails", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
		UTEST_TRUE("Shrink failure identifies the texture", FailureReason.ToString().Contains(Texture->GetPathName()));
		UTEST_TRUE("Shrink failure explains the distance", FailureReason.ToString().Contains(TEXT("MaxShrinkDistance")));
	}

	Maps[1].Settings.MaxShrinkDistance = 0.0f;
	Maps[1].Settings.MaxCullValue = 0.5f;
	Maps[1].Settings.MinKeepValue = 0.5f;
	UTEST_FALSE("Equal thresholds proceed to mesh preflight", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("No LODs are reported after settings validation", FailureReason.ToString().Contains(TEXT("no LODs")));
	UTEST_EQUAL("Invalid inputs do not invalidate imported data", Mesh->GetImportedModel()->SkeletalMeshModelGUID, OriginalModelGuid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanHiddenGeometryPreflightTest,
	"MetaHuman.Creator.Pipeline.HiddenGeometry.Preflight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanHiddenGeometryPreflightTest::RunTest(const FString& InParams)
{
	using namespace UE::MetaHuman::GeometryRemoval;

	TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
	TStrongObjectPtr<UTexture2D> Texture(NewObject<UTexture2D>());
	FImage Image(1, 1, ERawImageFormat::G8, EGammaSpace::Linear);
	Image.AsG8()[0] = 0;
	Texture->GetPartial<FTextureBuildData>().Source.Init(Image);
	TArray<FHiddenFaceMapTexture> Maps;
	Maps.AddDefaulted_GetRef().Texture = Texture.Get();
	Mesh->AddLODInfo();
	FSkeletalMeshModel* ImportedModel = Mesh->GetImportedModel();
	UTEST_NOT_NULL("Transient mesh has an imported model", ImportedModel);
	const FGuid OriginalModelGuid = ImportedModel->SkeletalMeshModelGUID;
	FText FailureReason;

	UTEST_FALSE("Missing imported LOD data fails", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Missing imported data identifies LOD 0", FailureReason.ToString().Contains(TEXT("LOD 0")));
	ImportedModel->LODModels.Add(new FSkeletalMeshLODModel());
	UTEST_FALSE("Missing mesh description fails", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Missing description failure identifies the mesh", FailureReason.ToString().Contains(Mesh->GetPathName()));
	UTEST_TRUE("Missing description is explained", FailureReason.ToString().Contains(TEXT("mesh description")));

	FMeshDescription* FirstDescription = Mesh->CreateMeshDescription(0);
	UTEST_NOT_NULL("Can create an empty mesh description", FirstDescription);
	UTEST_FALSE("Empty mesh description fails", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Empty description identifies LOD 0", FailureReason.ToString().Contains(TEXT("LOD 0")));

	// A later invalid LOD must not cause changes to an earlier LOD.
	FirstDescription->CreateVertex();
	Mesh->AddLODInfo().ReductionSettings.BaseLOD = 1;
	ImportedModel->LODModels.Add(new FSkeletalMeshLODModel());
	UTEST_FALSE("A later missing description fails preflight", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
	UTEST_TRUE("Later failure identifies LOD 1", FailureReason.ToString().Contains(TEXT("LOD 1")));
	UTEST_EQUAL("Later failure leaves the first LOD unchanged", FirstDescription->Vertices().Num(), 1);
	UTEST_EQUAL("Preflight failures do not invalidate imported data", ImportedModel->SkeletalMeshModelGUID, OriginalModelGuid);

	Mesh->GetLODInfo(1)->ReductionSettings.BaseLOD = 0;
	Mesh->GetLODInfo(1)->ReductionSettings.NumOfTrianglesPercentage = 0.5f;
	if (Mesh->GetPartial<FSkeletalMeshBuildData>().IsReductionActive(1))
	{
		UTEST_FALSE("Reduction-generated LODs fail instead of being skipped", TryRemoveHiddenGeometry(Mesh.Get(), Maps, FailureReason));
		UTEST_TRUE("Generated LOD failure identifies LOD 1", FailureReason.ToString().Contains(TEXT("LOD 1")));
		UTEST_TRUE("Generated LOD failure explains reduction", FailureReason.ToString().Contains(TEXT("generated by reduction")));
		UTEST_EQUAL("Generated LOD rejection leaves the first LOD unchanged", FirstDescription->Vertices().Num(), 1);
		UTEST_EQUAL("Generated LOD rejection does not invalidate imported data", ImportedModel->SkeletalMeshModelGUID, OriginalModelGuid);
	}
	else
	{
		AddInfo(TEXT("Reduction-generated LOD check requires an available skeletal mesh reduction interface."));
	}
	return true;
}

#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS

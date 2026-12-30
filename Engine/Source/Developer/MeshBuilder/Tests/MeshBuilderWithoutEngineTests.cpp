// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The mesh builder in a program without Engine, through the provider that the static mesh code calls.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR && !WITH_ENGINE

#include "Common/TargetPlatformBase.h"
#include "Common/TargetPlatformControlsBase.h"
#include "Editor/IEditorMeshBuilderProvider.h"
#include "Engine/StaticMesh.h"
#include "IMeshReduction.h"
#include "Interfaces/ITargetDevice.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshBuildParameters.h"
#include "StaticMeshBuildVersion.h"
#include "StaticMeshDescription.h"
#include "StaticMeshEditorData.h"
#include "StaticMeshLODGroup.h"
#include "StaticMeshLODResources.h"
#include "StaticMeshLODSettingsRegistration.h"
#include "StaticMeshRenderData.h"
#include "UObject/Package.h"
#include "Windows/WindowsPlatformProperties.h"

#include "TestHarness.h"
#include "Tests/ExpectedLogs.h" // needs the Catch2 types of TestHarness.h

namespace UE::MeshBuilder::Tests
{

static const ITargetPlatform* FindWindowsPlatform()
{
	return GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
}

/** A static mesh whose LOD 0 source is a row of cubes, 100 on a side and 200 apart, the first one at the origin. */
static UStaticMesh* MakeCubeMesh(int32 NumCubes = 1, int32 NumLODs = 1)
{
	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	FStaticMeshEditorData& EditorData = StaticMesh->GetPartial<FStaticMeshEditorData>();
	EditorData.SetNumSourceModels(NumLODs);

	UStaticMeshDescription* StaticMeshDescription = UStaticMesh::CreateStaticMeshDescription();
	const FPolygonGroupID PolygonGroupID = StaticMeshDescription->CreatePolygonGroup();
	for (int32 CubeIndex = 0; CubeIndex < NumCubes; ++CubeIndex)
	{
		FPolygonID PolygonIDs[6];
		StaticMeshDescription->CreateCube(FVector(200.0 * CubeIndex, 0.0, 0.0), FVector(50.0), PolygonGroupID,
			PolygonIDs[0], PolygonIDs[1], PolygonIDs[2], PolygonIDs[3], PolygonIDs[4], PolygonIDs[5]);
	}
	*EditorData.CreateMeshDescription(0) = StaticMeshDescription->GetMeshDescription();
	EditorData.CommitMeshDescription(0);
	return StaticMesh;
}

static bool BuildMesh(UStaticMesh* StaticMesh, FStaticMeshRenderData& OutRenderData)
{
	const ITargetPlatform* TargetPlatform = FindWindowsPlatform();
	const FStaticMeshLODGroup& LODGroup = TargetPlatform->GetStaticMeshLODSettings().GetLODGroup(NAME_None);
	FStaticMeshBuildParameters BuildParameters(StaticMesh, TargetPlatform, LODGroup);
	return GetEditorMeshBuilderProvider()->BuildMesh(TargetPlatform, OutRenderData, BuildParameters);
}

// Catches: a program without Engine that has only the default LOD group, and so builds meshes with the wrong LODs, or whose
// running platform, which the mesh code asks whether a LOD is reduced, has no settings. SmallProp is in BaseEngine.ini.
TEST_CASE("MeshBuilder::WithoutEngine::LOD groups come from the platform's config", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	const ITargetPlatform* TargetPlatform = FindWindowsPlatform();
	REQUIRE(TargetPlatform != nullptr);

	const FStaticMeshLODSettings& LODSettings = TargetPlatform->GetStaticMeshLODSettings();
	REQUIRE(LODSettings.GetLODGroupIdx(TEXT("SmallProp")) != INDEX_NONE);
	CHECK(LODSettings.GetLODGroup(TEXT("SmallProp")).GetDefaultNumLODs() == 4);
	CHECK(LODSettings.GetLODGroup(TEXT("SmallProp")).GetDefaultSettings(1).PercentTriangles == 0.5f);
	CHECK(LODSettings.GetLODGroup(NAME_None).GetDefaultNumLODs() == 1);

	const ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	REQUIRE(RunningPlatform != nullptr);
	CHECK(RunningPlatform->GetRegisteredStaticMeshLODSettings() != nullptr);
}

// Catches: a static mesh that can't be built, or is built wrong, without Engine. The cube has 12 triangles in one section.
// The builder splits its corners per face, because each face has its own normal, so it has 24 render vertices.
TEST_CASE("MeshBuilder::WithoutEngine::A cube is built", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	FStaticMeshRenderData RenderData;
	REQUIRE(BuildMesh(MakeCubeMesh(), RenderData));

	REQUIRE(RenderData.LODResources.Num() == 1);
	const FStaticMeshLODResources& LOD0 = RenderData.LODResources[0];
	REQUIRE(LOD0.Sections.Num() == 1);
	CHECK(LOD0.Sections[0].NumTriangles == 12);
	CHECK(LOD0.Sections[0].FirstIndex == 0);
	CHECK(LOD0.IndexBuffer.GetNumIndices() == 36);
	CHECK(LOD0.VertexBuffers.PositionVertexBuffer.GetNumVertices() == 24);
	CHECK(LOD0.VertexBuffers.StaticMeshVertexBuffer.GetNumVertices() == 24);

	CHECK(RenderData.Bounds.Origin.Equals(FVector::ZeroVector));
	CHECK(RenderData.Bounds.BoxExtent.Equals(FVector(50.0)));
}

// Catches: a program without the mesh reduction modules. A generated LOD is then a full copy of its base LOD, with no error.
TEST_CASE("MeshBuilder::WithoutEngine::A generated LOD is reduced", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	// The reducer never goes below 64 triangles, so the mesh needs more than twice as many.
	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 2);
	StaticMesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(1).ReductionSettings.PercentTriangles = 0.5f;

	FStaticMeshRenderData RenderData;
	REQUIRE(BuildMesh(StaticMesh, RenderData));

	REQUIRE(RenderData.LODResources.Num() == 2);
	CHECK(RenderData.LODResources[0].GetNumTriangles() == 192);
	CHECK(RenderData.LODResources[1].GetNumTriangles() > 0);
	CHECK(RenderData.LODResources[1].GetNumTriangles() <= 96);
}

// Catches: a mesh with Nanite enabled that crashes on the missing NaniteBuilder module, or is built without its Nanite data.
TEST_CASE("MeshBuilder::WithoutEngine::A mesh with Nanite enabled fails to build", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh();
	FMeshNaniteSettings NaniteSettings = StaticMesh->GetNaniteSettings();
	NaniteSettings.bEnabled = true;
	StaticMesh->SetNaniteSettings(NaniteSettings);
	REQUIRE(StaticMesh->IsNaniteEnabled());

	EXPECT_LOG(LogStaticMeshBuilder, Error, TEXT("it has Nanite enabled, and a program without Engine doesn't have the NaniteBuilder module."));
	FStaticMeshRenderData RenderData;
	CHECK_FALSE(BuildMesh(StaticMesh, RenderData));
	CHECK(RenderData.LODResources.Num() == 0);
}

/** Controls of a platform whose mesh builder module isn't in this program, as for a console whose builder links Engine. */
class FMissingMeshBuilderControls final : public TTargetPlatformControlsBase<FWindowsPlatformProperties<false, false, false>>
{
public:
	explicit FMissingMeshBuilderControls(const ITargetPlatform& BasePlatform)
		: TTargetPlatformControlsBase(&BasePlatform.GetTargetPlatformInfo(), BasePlatform.GetTargetPlatformSettings())
	{
	}

	virtual FName GetMeshBuilderModuleName() const override
	{
		return FName(TEXT("MissingMeshBuilder"));
	}

	virtual void EnableDeviceCheck(bool) override {}
	virtual void GetAllDevices(TArray<ITargetDevicePtr>&) const override {}
	virtual bool GenerateStreamingInstallManifest(const TMultiMap<FString, int32>&, const TSet<int32>&) const override { return true; }
	virtual ITargetDevicePtr GetDefaultDevice() const override { return nullptr; }
	virtual ITargetDevicePtr GetDevice(const FTargetDeviceId&) override { return nullptr; }
};

// Catches: a mesh build that stops the program because the platform's mesh builder module can't be loaded.
TEST_CASE("MeshBuilder::WithoutEngine::A platform without its mesh builder module fails to build", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	const ITargetPlatform* WindowsPlatform = FindWindowsPlatform();
	REQUIRE(WindowsPlatform != nullptr);
	FMissingMeshBuilderControls Controls(*WindowsPlatform);
	FTargetPlatformMerged TargetPlatform(WindowsPlatform->GetTargetPlatformSettings(), &Controls);

	// One for each of the five calls to the provider
	EXPECT_LOG(LogMeshBuilderModule, Error, TEXT("this program doesn't have its mesh builder module, MissingMeshBuilder."), FExpectedLogCount::Exactly(5));
	IEditorMeshBuilderProvider* Provider = GetEditorMeshBuilderProvider();
	Provider->LoadForPlatform(&TargetPlatform);

	UStaticMesh* StaticMesh = MakeCubeMesh();
	const FStaticMeshLODGroup& LODGroup = TargetPlatform.GetStaticMeshLODSettings().GetLODGroup(NAME_None);
	FStaticMeshRenderData RenderData;
	CHECK_FALSE(Provider->BuildMesh(&TargetPlatform, RenderData, FStaticMeshBuildParameters(StaticMesh, &TargetPlatform, LODGroup)));
	CHECK(RenderData.LODResources.Num() == 0);

	TArray<uint32> Indices;
	TArray<FVector3f> Vertices;
	FStaticMeshSectionArray Sections;
	CHECK_FALSE(Provider->BuildMeshVertexPositions(&TargetPlatform, StaticMesh, Indices, Vertices, Sections));
	CHECK(Vertices.IsEmpty());

	Provider->PostBuildSkeletalMesh(&TargetPlatform, nullptr, nullptr);

	FString Key(TEXT("Prefix_"));
	Provider->AppendToDDCKey(&TargetPlatform, Key, EMeshBuilderDDCKeyFlags::None);
	CHECK(Key == TEXT("Prefix_NoMeshBuilder"));
}

// Catches: a skeletal mesh build without Engine that reports success, or fails without saying why.
TEST_CASE("MeshBuilder::WithoutEngine::Skeletal meshes fail to build", "[MeshBuilder]")
{
	const ITargetPlatform* TargetPlatform = FindWindowsPlatform();
	REQUIRE(TargetPlatform != nullptr);

	// Both types are in Engine. Nothing here reads them, so any address will do.
	uint64 Storage = 0;
	FSkeletalMeshRenderData& RenderData = reinterpret_cast<FSkeletalMeshRenderData&>(Storage);
	const FSkeletalMeshBuildParameters& BuildParameters = reinterpret_cast<const FSkeletalMeshBuildParameters&>(Storage);
	IEditorMeshBuilderProvider* Provider = GetEditorMeshBuilderProvider();

	// One for each of the two builds
	EXPECT_LOG(LogMeshBuilderModule, Error, TEXT("Cannot build skeletal meshes: a program without Engine doesn't have the skeletal mesh builder."), FExpectedLogCount::Exactly(2));
	CHECK_FALSE(Provider->BuildSkeletalMesh(TargetPlatform, RenderData, BuildParameters));
	CHECK_FALSE(Provider->BuildSkeletalMeshLODs(TargetPlatform, RenderData, nullptr));
}

// Catches: a static mesh key without the build version, or a Nanite key that could match one of a real Nanite build.
TEST_CASE("MeshBuilder::WithoutEngine::The build versions in derived data keys", "[MeshBuilder][DDCKey]")
{
	IEditorMeshBuilderProvider* Provider = GetEditorMeshBuilderProvider();
	const IMeshReduction* Reduction = UE::MeshBuild::FindStaticMeshReduction();
	REQUIRE(Reduction != nullptr);

	FString StaticMeshKey(TEXT("Prefix_"));
	Provider->AppendToDDCKey(nullptr, StaticMeshKey, EMeshBuilderDDCKeyFlags::StaticMeshBuildVersion);
	CHECK(StaticMeshKey == TEXT("Prefix_") + UE::MeshBuild::GetBuildVersionString(Reduction->GetVersionString()));

	EXPECT_LOG(LogMeshBuilderModule, Error, TEXT("Cannot get the Nanite build version"));
	FString NaniteKey(TEXT("Prefix_"));
	Provider->AppendToDDCKey(nullptr, NaniteKey, EMeshBuilderDDCKeyFlags::NaniteBuildVersion);
	CHECK(NaniteKey == TEXT("Prefix_NoNaniteBuilder"));
}

} // namespace UE::MeshBuilder::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR && !WITH_ENGINE

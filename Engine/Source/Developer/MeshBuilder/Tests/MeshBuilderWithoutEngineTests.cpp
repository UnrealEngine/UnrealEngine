// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The mesh builder in a program without Engine, through the provider that the static mesh code calls.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR && !WITH_ENGINE

#include "Common/TargetPlatformBase.h"
#include "Common/TargetPlatformControlsBase.h"
#include "Common/TargetPlatformSettingsBase.h"
#include "Editor/IEditorMeshBuilderProvider.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshDerivedDataEvents.h"
#include "Engine/StaticMeshMinLODSettings.h"
#include "IMeshReduction.h"
#include "Interfaces/ITargetDevice.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopedCVar.h"
#include "Misc/ScopeExit.h"
#include "NaniteBuilder.h"
#include "PerQualityLevelProperties.h"
#include "Rendering/NaniteResourceData.h"
#include "Serialization/ArchiveSavePackageData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshBuildParameters.h"
#include "StaticMeshBuildVersion.h"
#include "StaticMeshDerivedData.h"
#include "StaticMeshDescription.h"
#include "StaticMeshEditorData.h"
#include "StaticMeshLODGroup.h"
#include "StaticMeshLODResources.h"
#include "StaticMeshLODSettingsRegistration.h"
#include "StaticMeshNaniteData.h"
#include "StaticMeshRenderData.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectSaveContext.h"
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

// Catches: a program without Engine that can't build a mesh with Nanite enabled, or builds it without its Nanite data or without
// the fallback mesh, which goes in LOD 0.
TEST_CASE("MeshBuilder::WithoutEngine::A mesh with Nanite enabled gets Nanite data", "[MeshBuilder][Nanite]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh();
	FMeshNaniteSettings NaniteSettings = StaticMesh->GetNaniteSettings();
	NaniteSettings.bEnabled = true;
	StaticMesh->SetNaniteSettings(NaniteSettings);
	REQUIRE(StaticMesh->IsNaniteEnabled());

	FStaticMeshRenderData RenderData;
	REQUIRE(BuildMesh(StaticMesh, RenderData));

	const Nanite::FResources& NaniteResources = *RenderData.GetNaniteResources();
	CHECK(NaniteResources.NumInputTriangles == 12);
	CHECK(NaniteResources.NumClusters > 0);
	CHECK(NaniteResources.RootData.Num() > 0);

	REQUIRE(RenderData.LODResources.Num() == 1);
	CHECK(RenderData.LODResources[0].GetNumTriangles() == 12);
	CHECK(RenderData.Bounds.BoxExtent.Equals(FVector(50.0), 0.1));
}

/** Caches the mesh's running render data for Windows, as a cooker does, and returns it. */
static FStaticMeshRenderData& CacheRenderData(UStaticMesh* StaticMesh)
{
	const ITargetPlatform* TargetPlatform = FindWindowsPlatform();
	StaticMesh->SetRenderData(MakeUnique<FStaticMeshRenderData>());
	if (TargetPlatform != nullptr)
	{
		StaticMesh->GetPartial<FStaticMeshDerivedData>().CacheRunningRenderData(TargetPlatform, TargetPlatform->GetStaticMeshLODSettings());
	}
	else
	{
		FAIL("The Windows target platform isn't loaded"); // static analysis doesn't see that REQUIRE checks the pointer
	}
	// Saving must not build other render data for the platform, which the tests wouldn't look at
	REQUIRE(&UStaticMesh::GetPlatformStaticMeshRenderData(StaticMesh, TargetPlatform) == StaticMesh->GetRenderData());
	return *StaticMesh->GetRenderData();
}

/** Returns the bytes that a cook for Windows saves for the mesh's render data. */
static TArray<uint8> SaveCookedRenderData(UStaticMesh* StaticMesh)
{
	FObjectSaveContextData SaveData;
	FObjectSavePackageSerializeContext SaveContext(SaveData);
	FArchiveCookContext CookContext(nullptr, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, FindWindowsPlatform(), nullptr);
	FArchiveSavePackageData PackageData(SaveContext, FindWindowsPlatform(), &CookContext);
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
	Writer.SetSavePackageData(&PackageData);
	Writer.SetFilterEditorOnly(true);
	REQUIRE(Writer.IsCooking());
	StaticMesh->GetRenderData()->Serialize(Writer, StaticMesh, /*bCooked*/ true);
	return Bytes;
}

/** Loads bytes from SaveCookedRenderData, all of whose LODs have to be inlined or cooked out. */
static void LoadCookedRenderData(UStaticMesh* StaticMesh, const TArray<uint8>& Bytes, FStaticMeshRenderData& OutRenderData)
{
	FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
	Reader.SetFilterEditorOnly(true);
	OutRenderData.Serialize(Reader, StaticMesh, /*bCooked*/ true);
	REQUIRE_FALSE(Reader.IsError());
	REQUIRE(Reader.AtEnd());
}

// Catches: render data whose sections ignore the mesh's section settings, or whose LODs have no screen sizes, because the
// settings are resolved only with Engine. They are resolved on each save, because data from the cache can be older than them.
TEST_CASE("MeshBuilder::WithoutEngine::Cooked render data has the mesh's section settings and LOD screen sizes", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 2);
	StaticMesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(1).ReductionSettings.PercentTriangles = 0.5f;
	StaticMesh->SetAutoComputeLODScreenSize(true);
	FMeshSectionInfo SectionInfo;
	SectionInfo.bCastShadow = false;
	SectionInfo.bForceOpaque = true;
	StaticMesh->GetSectionInfoMap().Set(0, 0, SectionInfo);

	const FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 2);
	SaveCookedRenderData(StaticMesh);
	for (const FStaticMeshLODResources& LOD : RenderData.LODResources)
	{
		REQUIRE(LOD.Sections.Num() == 1);
		CHECK_FALSE(LOD.Sections[0].bCastShadow);
		CHECK(LOD.Sections[0].bForceOpaque);
	}
	CHECK(RenderData.ScreenSize[1].Default > 0.0f);
	CHECK(RenderData.ScreenSize[0].Default > RenderData.ScreenSize[1].Default);
	CHECK(RenderData.ScreenSize[2].Default == 0.0f);

	StaticMesh->SetAutoComputeLODScreenSize(false);
	StaticMesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(0).ScreenSize = FPerPlatformFloat(0.75f);
	StaticMesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(1).ScreenSize = FPerPlatformFloat(0.125f);
	SaveCookedRenderData(StaticMesh);
	CHECK(RenderData.ScreenSize[0].Default == 0.75f);
	CHECK(RenderData.ScreenSize[1].Default == 0.125f);
}

// Catches: cooked data that depends on whether the mesh was built or came from the cache. Only a build adds a generated LOD to the
// section settings, so its flags have to come from LOD 0. Its material is its own. A LOD with its own source mesh keeps its own flags.
TEST_CASE("MeshBuilder::WithoutEngine::Only a generated LOD has the section flags of LOD 0", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	// LOD 1 is generated from LOD 0, and LOD 2 has its own source mesh
	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 3);
	FStaticMeshEditorData& EditorData = StaticMesh->GetPartial<FStaticMeshEditorData>();
	EditorData.GetSourceModel(1).ReductionSettings.PercentTriangles = 0.5f;
	const FMeshDescription LOD2Description = *EditorData.GetMeshDescription(0);
	*EditorData.CreateMeshDescription(2) = LOD2Description;
	EditorData.CommitMeshDescription(2);
	EditorData.GetSourceModel(2).ReductionSettings.PercentTriangles = 1.0f;
	EditorData.GetSourceModel(2).ReductionSettings.PercentVertices = 1.0f;
	REQUIRE(EditorData.IsReductionActive(1));
	REQUIRE_FALSE(EditorData.IsReductionActive(2));
	const FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 3);

	// Each flag of LOD 0 is the opposite of the default, which LOD 1 and LOD 2 have
	FMeshSectionInfo LOD0Info;
	LOD0Info.bEnableCollision = false;
	LOD0Info.bCastShadow = false;
	LOD0Info.bVisibleInRayTracing = false;
	LOD0Info.bAffectDistanceFieldLighting = false;
	LOD0Info.bForceOpaque = true;
	StaticMesh->GetSectionInfoMap().Set(0, 0, LOD0Info);
	StaticMesh->GetSectionInfoMap().Set(1, 0, FMeshSectionInfo(1));
	StaticMesh->GetSectionInfoMap().Set(2, 0, FMeshSectionInfo(2));
	SaveCookedRenderData(StaticMesh);

	for (int32 LODIndex = 0; LODIndex < 3; ++LODIndex)
	{
		CAPTURE(LODIndex);
		REQUIRE(RenderData.LODResources[LODIndex].Sections.Num() == 1);
		const FStaticMeshSection& Section = RenderData.LODResources[LODIndex].Sections[0];
		const bool bHasFlagsOfLOD0 = LODIndex < 2;
		CHECK(Section.bEnableCollision == !bHasFlagsOfLOD0);
		CHECK(Section.bCastShadow == !bHasFlagsOfLOD0);
		CHECK(Section.bVisibleInRayTracing == !bHasFlagsOfLOD0);
		CHECK(Section.bAffectDistanceFieldLighting == !bHasFlagsOfLOD0);
		CHECK(Section.bForceOpaque == bHasFlagsOfLOD0);
		CHECK(Section.MaterialIndex == LODIndex);
	}
}

// Catches: automatic screen sizes that ignore how far a LOD is from LOD 0 or the mesh's pixel error, and a LOD that is never drawn
// because the one after it has a larger screen size.
TEST_CASE("MeshBuilder::WithoutEngine::Automatic LOD screen sizes follow the deviation and pixel error", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 3);
	StaticMesh->SetAutoComputeLODScreenSize(true);
	FMeshReductionSettings& ReductionSettings = StaticMesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(1).ReductionSettings;
	FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 3);

	// Without a deviation, each LOD has three quarters of the screen size of the one before
	RenderData.LODResources[1].MaxDeviation = 0.0f;
	RenderData.LODResources[2].MaxDeviation = 0.0f;
	SaveCookedRenderData(StaticMesh);
	CHECK(RenderData.ScreenSize[1].Default == 0.75f);
	CHECK(RenderData.ScreenSize[2].Default == 0.5625f);

	RenderData.LODResources[1].MaxDeviation = 10.0f;
	ReductionSettings.PixelError = 1.0f;
	SaveCookedRenderData(StaticMesh);
	const float StrictScreenSize = RenderData.ScreenSize[1].Default;
	ReductionSettings.PixelError = 8.0f;
	SaveCookedRenderData(StaticMesh);
	const float LooseScreenSize = RenderData.ScreenSize[1].Default;
	CHECK(StrictScreenSize > 0.0f);
	CHECK(LooseScreenSize > StrictScreenSize); // a larger error is accepted from nearer by
	RenderData.LODResources[1].MaxDeviation = 20.0f;
	SaveCookedRenderData(StaticMesh);
	CHECK(RenderData.ScreenSize[1].Default < LooseScreenSize);

	// LOD 2 is as good as LOD 0, so on its own it would get a larger screen size than LOD 1
	RenderData.LODResources[1].MaxDeviation = 1000.0f;
	RenderData.LODResources[2].MaxDeviation = 0.001f;
	SaveCookedRenderData(StaticMesh);
	CHECK(RenderData.ScreenSize[2].Default == RenderData.ScreenSize[1].Default / 2.0f);
}

// Catches: a cooked mesh without its buffers. A LOD that isn't inlined goes to streaming bulk data, which a mesh that doesn't
// stream never loads.
TEST_CASE("MeshBuilder::WithoutEngine::A mesh that doesn't stream is cooked with all LODs inlined", "[MeshBuilder]")
{
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh();
	StaticMesh->NeverStream = true;
	const FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 1);
	const TArray<uint8> Bytes = SaveCookedRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources[0].bBuffersInlined); // a streamed LOD can't be loaded from the bytes alone

	FStaticMeshRenderData Loaded;
	LoadCookedRenderData(StaticMesh, Bytes, Loaded);
	REQUIRE(Loaded.LODResources.Num() == 1);
	CHECK(Loaded.LODResources[0].bBuffersInlined);
	CHECK(Loaded.LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices() == 24);
	CHECK(Loaded.LODResources[0].IndexBuffer.GetNumIndices() == 36);
	CHECK(Loaded.NumInlinedLODs == 1);
}

// Catches: a streamed mesh with no LOD in its package, so that nothing can be drawn until a LOD is streamed in, or one that
// ignores the number of streamed LODs.
TEST_CASE("MeshBuilder::WithoutEngine::A streamed mesh is cooked with its last LODs inlined", "[MeshBuilder]")
{
	const FScopedCVar<int32> MeshStreaming(TEXT("r.MeshStreaming"), 1);
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 3);
	StaticMesh->NeverStream = false;
	StaticMesh->SetLODStreaming(EStaticMeshLODStreaming::Enabled);
	StaticMesh->GetNumStreamedLODs() = FPerPlatformInt(1);
	const FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 3);

	SaveCookedRenderData(StaticMesh);
	CHECK_FALSE(RenderData.LODResources[0].bBuffersInlined);
	CHECK(RenderData.LODResources[1].bBuffersInlined);
	CHECK(RenderData.LODResources[2].bBuffersInlined);
	CHECK(RenderData.NumInlinedLODs == 2);
}

// Catches: a mesh without its own number of streamed LODs that ignores the number of its LOD group, and one whose own number, of
// which 0 is valid, loses to the group's.
TEST_CASE("MeshBuilder::WithoutEngine::The number of streamed LODs comes from the LOD group unless the mesh has its own", "[MeshBuilder]")
{
	const FScopedCVar<int32> MeshStreaming(TEXT("r.MeshStreaming"), 1);
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	REQUIRE(TargetPlatform != nullptr);

	TArray<TPair<FName, FString>> LODGroups;
	LODGroups.Emplace(FName(TEXT("OneStreamedLOD")), TEXT("(NumLODs=3,MaxNumStreamedLODs=1,bSupportLODStreaming=1)"));
	FStaticMeshLODSettings LODSettings;
	LODSettings.Initialize(LODGroups);
	TargetPlatform->RegisterStaticMeshLODSettings(nullptr); // the registration above set the ones of the config
	TargetPlatform->RegisterStaticMeshLODSettings(&LODSettings);
	ON_SCOPE_EXIT { TargetPlatform->RegisterStaticMeshLODSettings(nullptr); };

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 3);
	StaticMesh->NeverStream = false;
	StaticMesh->SetLODStreaming(EStaticMeshLODStreaming::Default);
	StaticMesh->SetLODGroup_Unsafe(TEXT("OneStreamedLOD")); // the running platform doesn't have the group
	REQUIRE(CacheRenderData(StaticMesh).LODResources.Num() == 3);
	SaveCookedRenderData(StaticMesh);
	CHECK(StaticMesh->GetRenderData()->NumInlinedLODs == 2);
	CHECK_FALSE(StaticMesh->GetRenderData()->LODResources[0].bBuffersInlined);

	StaticMesh->GetNumStreamedLODs() = FPerPlatformInt(0);
	REQUIRE(CacheRenderData(StaticMesh).LODResources.Num() == 3);
	SaveCookedRenderData(StaticMesh);
	CHECK(StaticMesh->GetRenderData()->NumInlinedLODs == 3);
	CHECK(StaticMesh->GetRenderData()->LODResources[0].bBuffersInlined);
}

// Catches: a cook that keeps the LODs below the platform's min LOD, and cooked data without the mobile min LOD. A game with
// r.StaticMesh.KeepMobileMinLODSettingOnDesktop reads that value, so without it, it misreads everything after it.
TEST_CASE("MeshBuilder::WithoutEngine::LODs below the min LOD are cooked out and the mobile min LOD is kept", "[MeshBuilder]")
{
	const FScopedCVar<int32> StripMinLOD(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 1);
	const FScopedCVar<int32> KeepMobileMinLOD(TEXT("r.StaticMesh.KeepMobileMinLODSettingOnDesktop"), 1);
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 3);
	StaticMesh->NeverStream = true;
	FPerPlatformInt MinLOD(1);
	MinLOD.PerPlatform.Add(TEXT("Mobile"), 2);
	StaticMesh->SetMinLOD(MinLOD);
	const FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 3);

	int32 MobileMinLOD = INDEX_NONE;
	REQUIRE(IStaticMeshDerivedDataEvents::Get(StaticMesh).GetCookedMobileMinLODIdx(FindWindowsPlatform(), MobileMinLOD));
	CHECK(MobileMinLOD == 1); // relative to the min LOD of Windows

	const TArray<uint8> Bytes = SaveCookedRenderData(StaticMesh);
	REQUIRE(RenderData.GetNumNonStreamingLODs() == 3); // a streamed LOD can't be loaded from the bytes alone

	FStaticMeshRenderData Loaded;
	LoadCookedRenderData(StaticMesh, Bytes, Loaded);
	REQUIRE(Loaded.LODResources.Num() == 3);
	CHECK(Loaded.LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices() == 0);
	CHECK(Loaded.LODResources[1].VertexBuffers.PositionVertexBuffer.GetNumVertices() > 0);
	CHECK(Loaded.LODResources[2].VertexBuffers.PositionVertexBuffer.GetNumVertices() > 0);
}

// Catches: a project with min LODs per quality level whose cook uses the mesh's min LODs per platform. Engine's config gives
// Windows no quality level for static meshes, so the default of the mesh's quality levels is used.
TEST_CASE("MeshBuilder::WithoutEngine::LODs below the min LOD of the quality levels are cooked out", "[MeshBuilder]")
{
	const FScopedCVar<int32> StripMinLOD(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 1);
	const FScopedCVar<int32> KeepMobileMinLOD(TEXT("r.StaticMesh.KeepMobileMinLODSettingOnDesktop"), 1);
	const bool bPerQualityLevel = true;
	UE::StaticMesh::FStaticMeshMinLODSettings::SetPerQualityLevelSetting(&bPerQualityLevel);
	ON_SCOPE_EXIT { UE::StaticMesh::FStaticMeshMinLODSettings::ClearPerQualityLevelSetting(&bPerQualityLevel); };
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(GetTargetPlatformManagerRef());
	REQUIRE(FindWindowsPlatform() != nullptr);

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 16, /*NumLODs*/ 3);
	StaticMesh->NeverStream = true;
	FPerQualityLevelInt QualityLevelMinLOD = StaticMesh->GetQualityLevelMinLOD(); // keeps the names it finds the quality levels with
	QualityLevelMinLOD.Default = 1;
	StaticMesh->SetQualityLevelMinLOD(QualityLevelMinLOD);
	FPerPlatformInt MinLOD(0); // not used
	MinLOD.PerPlatform.Add(TEXT("Mobile"), 2);
	StaticMesh->SetMinLOD(MinLOD);
	const FStaticMeshRenderData& RenderData = CacheRenderData(StaticMesh);
	REQUIRE(RenderData.LODResources.Num() == 3);

	int32 MobileMinLOD = INDEX_NONE;
	REQUIRE(IStaticMeshDerivedDataEvents::Get(StaticMesh).GetCookedMobileMinLODIdx(FindWindowsPlatform(), MobileMinLOD));
	CHECK(MobileMinLOD == 0);

	const TArray<uint8> Bytes = SaveCookedRenderData(StaticMesh);
	REQUIRE(RenderData.GetNumNonStreamingLODs() == 3); // a streamed LOD can't be loaded from the bytes alone

	FStaticMeshRenderData Loaded;
	LoadCookedRenderData(StaticMesh, Bytes, Loaded);
	REQUIRE(Loaded.LODResources.Num() == 3);
	CHECK(Loaded.LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices() == 0);
	CHECK(Loaded.LODResources[1].VertexBuffers.PositionVertexBuffer.GetNumVertices() > 0);
	CHECK(Loaded.LODResources[2].VertexBuffers.PositionVertexBuffer.GetNumVertices() > 0);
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

/** Settings of a Windows platform that supports Nanite, with the switches that decide what a cook strips from a LOD. */
class FStrippingPlatformSettings final : public TTargetPlatformSettingsBase<FWindowsPlatformProperties<false, false, false>>
{
public:
	FStrippingPlatformSettings()
		: TTargetPlatformSettingsBase(nullptr, TEXT("Windows"))
	{
	}

	bool bUsesRayTracing = true;
	bool bStripsNaniteFallback = false;

	virtual FConfigCacheIni* GetConfigSystem() const override { return GConfig; }
	virtual void GetAllPossibleShaderFormats(TArray<FName>& OutFormats) const override { OutFormats.Add(TEXT("PCD3D_SM6")); }
	virtual void GetAllTargetedShaderFormats(TArray<FName>& OutFormats) const override { OutFormats.Add(TEXT("PCD3D_SM6")); }
	virtual bool UsesRayTracing() const override { return bUsesRayTracing; }
	virtual bool ShouldStripNaniteFallbackMeshes() const override { return bStripsNaniteFallback; }
};

/** Returns what a cook for the platform decides for one LOD of the mesh. */
static FStaticMeshLODSerializeParams GetCookParams(UStaticMesh* StaticMesh, int32 LODIndex, const ITargetPlatform& TargetPlatform)
{
	FObjectSaveContextData SaveData;
	FObjectSavePackageSerializeContext SaveContext(SaveData);
	FArchiveCookContext CookContext(nullptr, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, &TargetPlatform, nullptr);
	FArchiveSavePackageData PackageData(SaveContext, &TargetPlatform, &CookContext);
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
	Writer.SetSavePackageData(&PackageData);
	FStaticMeshLODSerializeParams Params;
	IStaticMeshDerivedDataEvents::Get(StaticMesh).GetLODSerializeParams(Writer, LODIndex, Params);
	return Params;
}

// Catches: ray tracing data cooked for a platform or a mesh that doesn't use it, a Nanite fallback mesh kept on a platform that
// strips it, data of LODs below the min LOD stripped when the project keeps it, and optional LODs dropped because the LOD group's
// limit doesn't reach the cook.
TEST_CASE("MeshBuilder::WithoutEngine::What a cook strips from a LOD follows the platform and the mesh", "[MeshBuilder]")
{
	const FScopedCVar<int32> StripMinLOD(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 1);
	const FScopedCVar<int32> MeshStreaming(TEXT("r.MeshStreaming"), 1);
	const ITargetPlatform* WindowsPlatform = FindWindowsPlatform();
	REQUIRE(WindowsPlatform != nullptr);
	FStrippingPlatformSettings PlatformSettings;
	FMissingMeshBuilderControls Controls(*WindowsPlatform); // nothing here builds
	FTargetPlatformMerged TargetPlatform(&PlatformSettings, &Controls);

	TArray<TPair<FName, FString>> LODGroups;
	LODGroups.Emplace(FName(TEXT("OptionalLODs")), TEXT("(NumLODs=3,MaxNumStreamedLODs=2,MaxNumOptionalLODs=1,bSupportLODStreaming=1)"));
	FStaticMeshLODSettings LODSettings;
	LODSettings.Initialize(LODGroups);
	const FStaticMeshLODSettingsRegistration LODSettingsRegistration(TargetPlatform, MoveTemp(LODSettings));
	const FStaticMeshLODSettingsRegistration RunningPlatformRegistration(GetTargetPlatformManagerRef()); // to create the mesh

	UStaticMesh* StaticMesh = MakeCubeMesh(/*NumCubes*/ 1, /*NumLODs*/ 3);
	StaticMesh->SetRenderData(MakeUnique<FStaticMeshRenderData>());
	StaticMesh->NeverStream = true;

	SECTION("Ray tracing data")
	{
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).ClassDataStripFlags == 0);

		StaticMesh->bSupportRayTracing = false;
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).ClassDataStripFlags == FStaticMeshLODResources::GenerateClassStripFlags(false, true));
		CHECK_FALSE(GetCookParams(StaticMesh, 0, TargetPlatform).bStripRayTracingGeometry);

		StaticMesh->bSupportRayTracing = true;
		PlatformSettings.bUsesRayTracing = false;
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).ClassDataStripFlags == FStaticMeshLODResources::GenerateClassStripFlags(false, true));
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).bStripRayTracingGeometry);
	}

	SECTION("The Nanite fallback mesh")
	{
		PlatformSettings.bStripsNaniteFallback = true;
		CHECK_FALSE(GetCookParams(StaticMesh, 0, TargetPlatform).bIsLODCookedOut); // not a Nanite mesh

		StaticMesh->GetRenderData()->NaniteData->Resources.PageStreamingStates.AddDefaulted();
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).bIsLODCookedOut);
		PlatformSettings.bStripsNaniteFallback = false;
		CHECK_FALSE(GetCookParams(StaticMesh, 0, TargetPlatform).bIsLODCookedOut);
	}

	SECTION("LODs below the min LOD")
	{
		StaticMesh->SetMinLOD(FPerPlatformInt(1));
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).ClassDataStripFlags == FStaticMeshLODResources::GenerateClassStripFlags(true, false));
		CHECK(GetCookParams(StaticMesh, 1, TargetPlatform).ClassDataStripFlags == 0);

		const FScopedCVar<int32> KeepMinLOD(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 0);
		CHECK(GetCookParams(StaticMesh, 0, TargetPlatform).ClassDataStripFlags == 0);
	}

	SECTION("Optional LODs")
	{
		StaticMesh->NeverStream = false;
		StaticMesh->SetLODStreaming(EStaticMeshLODStreaming::Default);
		StaticMesh->SetLODGroup_Unsafe(TEXT("OptionalLODs")); // the running platform doesn't have the group
		StaticMesh->SetMinLOD(FPerPlatformInt(2));

		const FStaticMeshLODSerializeParams Params = GetCookParams(StaticMesh, 0, TargetPlatform);
		CHECK_FALSE(Params.bIsLODCookedOut);
		CHECK_FALSE(Params.bInlined);
		CHECK(Params.MaxNumOptionalLODs == 1);
		CHECK(Params.OptionalLODIdx == 2);
		CHECK(Params.ClassDataStripFlags == FStaticMeshLODResources::GenerateClassStripFlags(true, false));
	}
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

// Catches: a static mesh key or a Nanite key without its build version.
TEST_CASE("MeshBuilder::WithoutEngine::The build versions in derived data keys", "[MeshBuilder][DDCKey]")
{
	IEditorMeshBuilderProvider* Provider = GetEditorMeshBuilderProvider();
	const IMeshReduction* Reduction = UE::MeshBuild::FindStaticMeshReduction();
	REQUIRE(Reduction != nullptr);

	FString StaticMeshKey(TEXT("Prefix_"));
	Provider->AppendToDDCKey(nullptr, StaticMeshKey, EMeshBuilderDDCKeyFlags::StaticMeshBuildVersion);
	CHECK(StaticMeshKey == TEXT("Prefix_") + UE::MeshBuild::GetBuildVersionString(Reduction->GetVersionString()));

	const FString& NaniteVersion = Nanite::IBuilderModule::Get().GetVersionString();
	CHECK_FALSE(NaniteVersion.IsEmpty());
	FString NaniteKey(TEXT("Prefix_"));
	Provider->AppendToDDCKey(nullptr, NaniteKey, EMeshBuilderDDCKeyFlags::NaniteBuildVersion);
	CHECK(NaniteKey == TEXT("Prefix_") + NaniteVersion);
}

} // namespace UE::MeshBuilder::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR && !WITH_ENGINE

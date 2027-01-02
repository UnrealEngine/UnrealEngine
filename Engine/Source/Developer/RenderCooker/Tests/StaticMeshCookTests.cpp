// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Static meshes loaded and cooked in a process without Engine.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookDirector.h"
#include "Cooker/CookEvents.h"
#include "Cooker/DefaultCookHost.h"
#include "Editor/IEditorMeshBuilderProvider.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshMinLODSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Hash/Blake3.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MainLoop.h"
#include "MainLoopContext.h"
#include "MainLoopStepIds.h"
#include "MaterialCookFixture.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "RenderAssetsLogs.h"
#include "RenderCooker/StaticMeshCookStepIds.h"
#include "RenderCookerTestShaders.h"
#include "Rendering/NaniteResourceData.h"
#include "Serialization/CustomVersion.h"
#include "SpeedTreeWind.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshBuildGlobals.h"
#include "StaticMeshDerivedData.h"
#include "StaticMeshDescription.h"
#include "StaticMeshEditorData.h"
#include "StaticMeshLODGroup.h"
#include "StaticMeshLODResources.h"
#include "StaticMeshOperations.h"
#include "StaticMeshRenderData.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"
#include "Tests/ExpectedLogs.h"
#include "UObject/DevObjectVersion.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Object.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Cook::Tests::StaticMeshCook
{

// Collects the error lines logged while it lives.
class FErrorLines final : public FOutputDevice
{
public:
	FErrorLines()
	{
		// Lines queued before it lives belong to earlier work.
		GLog->FlushThreadedLogs();
		GLog->AddOutputDevice(this);
	}

	virtual ~FErrorLines() override
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if ((Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Error)
		{
			FScopeLock Lock(&Mutex);
			Lines.Add(Text);
		}
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	int32 NumContaining(const FString& Text) const
	{
		GLog->FlushThreadedLogs();
		FScopeLock Lock(&Mutex);
		return Lines.FilterByPredicate([&Text](const FString& Line) { return Line.Contains(Text); }).Num();
	}

private:
	mutable FCriticalSection Mutex;
	TArray<FString> Lines;
};

// Adds a material slot with UV densities, which an editor saves with the mesh.
static void AddMaterialSlot(UStaticMesh& Mesh, FName SlotName, FName ImportedSlotName)
{
	Mesh.GetStaticMaterials().Add_GetRef(FStaticMaterial(nullptr, SlotName, ImportedSlotName)).UVChannelData.bInitialized = true;
}

// Gives the mesh one LOD whose source is a cube of 100 on a side, centered on the origin, with one material slot. The section
// info is what an editor saves with such a mesh.
static void SetCubeSource(UStaticMesh& Mesh)
{
	FStaticMeshEditorData& EditorData = Mesh.GetPartial<FStaticMeshEditorData>();
	EditorData.SetNumSourceModels(1);

	UStaticMeshDescription* Description = UStaticMesh::CreateStaticMeshDescription();
	FPolygonID Faces[6];
	Description->CreateCube(FVector::ZeroVector, FVector(50.0), Description->CreatePolygonGroup(), Faces[0], Faces[1], Faces[2], Faces[3], Faces[4], Faces[5]);
	*EditorData.CreateMeshDescription(0) = Description->GetMeshDescription();
	EditorData.CommitMeshDescription(0);

	AddMaterialSlot(Mesh, TEXT("Cube"), TEXT("Cube"));
	Mesh.GetSectionInfoMap().Set(0, 0, FMeshSectionInfo(0));
	Mesh.GetOriginalSectionInfoMap().Set(0, 0, FMeshSectionInfo(0));
}

// A mesh with the cube source in a package of the fixture, saved and loaded from its file. Edit changes it before the save.
static UStaticMesh* LoadCube(FMaterialCookFixture& Fixture, const TCHAR* Name, TFunctionRef<void(UStaticMesh&)> Edit = [](UStaticMesh&) {})
{
	UPackage* Package = Fixture.NewPackage(Name);
	UStaticMesh* Mesh = Fixture.NewAsset<UStaticMesh>(*Package, Name);
	SetCubeSource(*Mesh);
	Edit(*Mesh);
	return Fixture.SaveAndReload<UStaticMesh>(*Package, Name);
}

// The render data the mesh cooks for the platform, cached as the cooker caches it.
static FStaticMeshRenderData& CacheForCook(UStaticMesh& Mesh, const ITargetPlatform* Platform)
{
	Mesh.BeginCacheForCookedPlatformData(Platform);
	while (!Mesh.IsCachedCookedPlatformDataLoaded(Platform))
	{
		FPlatformProcess::Sleep(0.001f);
	}
	return UStaticMesh::GetPlatformStaticMeshRenderData(&Mesh, Platform);
}

static int32 GetNumCachedPlatforms(UStaticMesh& Mesh)
{
	int32 Num = 0;
	Mesh.GetPartial<FStaticMeshDerivedData>().ForEachCachedPlatformRenderData([&Num](FStaticMeshRenderData&) { ++Num; });
	return Num;
}

// Cooks the package of the mesh, and only that one, to the directory.
static void CookMeshPackage(const UStaticMesh& Mesh, const FString& CookedDir)
{
	const FString PackageName = Mesh.GetPackage()->GetName();
	IAssetRegistry::GetChecked().ScanModifiedAssetFiles({ FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()) });

	FDefaultCookHost Host;
	FCookDirector Cooker(Host);
	Cooker.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None, CookedDir);
	FCookDirector::FCookByTheBookStartupOptions Options;
	Options.TargetPlatforms.Add(GetTestTargetPlatform());
	Options.CookMaps.Add(PackageName);
	Options.CookOptions = ECookByTheBookOptions::NoGameAlwaysCookPackages | ECookByTheBookOptions::NoAlwaysCookMaps
		| ECookByTheBookOptions::NoDefaultMaps | ECookByTheBookOptions::NoStartupPackages | ECookByTheBookOptions::NoInputPackages;
	InitializeCookGlobals();
	Cooker.StartCookByTheBook(Options);
	while (Cooker.IsCookByTheBookRunning())
	{
		Cooker.TickCookByTheBook(1.f);
	}
}

// Catches: an error for a mesh that needs nothing, and slot names that load differently than with Engine.
TEST_CASE("RenderCooker::StaticMeshCook::A current mesh loads without an error", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	FErrorLines Errors;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_Loaded"), [](UStaticMesh& NewMesh)
	{
		AddMaterialSlot(NewMesh, NAME_None, TEXT("Cube"));
	});
	REQUIRE(Mesh);
	CHECK(Errors.NumContaining(TEXT("SM_Loaded")) == 0);

	const TArray<FStaticMaterial>& Materials = Mesh->GetStaticMaterials();
	REQUIRE(Materials.Num() == 2);
	CHECK(Materials[0].ImportedMaterialSlotName == TEXT("Cube"));
	CHECK(Materials[1].ImportedMaterialSlotName == TEXT("Cube_1"));
	CHECK(Materials[1].MaterialSlotName == TEXT("Cube_1"));
}

// Catches: a load that leaves the mesh without render data or with unprepared source models, and one that builds render data.
TEST_CASE("RenderCooker::StaticMeshCook::A loaded mesh is ready to cook", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_Ready"), [](UStaticMesh& NewMesh)
	{
		// Older meshes were saved without the counts
		FStaticMeshSourceModel& NewSource = NewMesh.GetPartial<FStaticMeshEditorData>().GetSourceModel(0);
		NewSource.CacheMeshDescriptionTrianglesCount = MAX_uint32;
		NewSource.CacheMeshDescriptionVerticesCount = MAX_uint32;
	});
	REQUIRE(Mesh);

	REQUIRE(Mesh->GetRenderData() != nullptr);
	CHECK(Mesh->GetRenderData()->LODResources.IsEmpty());
	CHECK(Mesh->HasCachedNaniteAssemblyReferences());

	CHECK(Mesh->GetPartial<FStaticMeshDerivedData>().GetRenderDataDerivedDataKey().IsEmpty());
	CHECK(GetNumCachedPlatforms(*Mesh) == 0);

	const FStaticMeshSourceModel& Source = Mesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(0);
	CHECK(Source.CacheMeshDescriptionTrianglesCount == 12);
	CHECK(Source.CacheMeshDescriptionVerticesCount == 24);
}

// Catches: no or wrong render data for the cook platform, a build for the running platform, and a second build of what is cached.
// The cube has 12 triangles, and 24 vertices because each face has its own normal.
TEST_CASE("RenderCooker::StaticMeshCook::A cook builds only the cooked platform", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_OnePlatform"));
	REQUIRE(Mesh);

	const ITargetPlatform* Platform = GetTestTargetPlatform();
	const FStaticMeshRenderData& RenderData = CacheForCook(*Mesh, Platform);
	REQUIRE(RenderData.LODResources.Num() == 1);
	const FStaticMeshLODResources& LOD = RenderData.LODResources[0];
	REQUIRE(LOD.Sections.Num() == 1);
	CHECK(LOD.Sections[0].NumTriangles == 12);
	CHECK(LOD.IndexBuffer.GetNumIndices() == 36);
	CHECK(LOD.VertexBuffers.PositionVertexBuffer.GetNumVertices() == 24);
	CHECK(LOD.VertexBuffers.StaticMeshVertexBuffer.GetNumVertices() == 24);

	CHECK(&RenderData != Mesh->GetRenderData());
	CHECK(Mesh->GetRenderData()->LODResources.IsEmpty());
	CHECK(GetNumCachedPlatforms(*Mesh) == 1);

	const FStaticMeshDerivedData& DerivedData = Mesh->GetPartial<FStaticMeshDerivedData>();
	const FStaticMeshRenderDataBuildData* BuildData = DerivedData.FindBuildData(RenderData);
	REQUIRE(BuildData);
	const FString Key = BuildData->DerivedDataKey;
	CHECK_FALSE(Key.IsEmpty());

	CHECK(&CacheForCook(*Mesh, Platform) == &RenderData);
	CHECK(GetNumCachedPlatforms(*Mesh) == 1);

	Mesh->ClearAllCachedCookedPlatformData();
	CHECK(GetNumCachedPlatforms(*Mesh) == 0);

	// From the cache this time, under the same key
	const FStaticMeshRenderData& Reloaded = CacheForCook(*Mesh, Platform);
	REQUIRE(Reloaded.LODResources.Num() == 1);
	CHECK(Reloaded.LODResources[0].IndexBuffer.GetNumIndices() == 36);
	CHECK(Reloaded.LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices() == 24);
	BuildData = DerivedData.FindBuildData(Reloaded);
	REQUIRE(BuildData);
	CHECK(BuildData->DerivedDataKey == Key);
}

// Catches: render data that is built again, or replaced while the cooker saves it, when a mesh's key changes during a cook, and a
// changed key that isn't reported.
TEST_CASE("RenderCooker::StaticMeshCook::A mesh whose key changes during a cook keeps its render data", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_ChangedKey"));
	REQUIRE(Mesh);
	const ITargetPlatform* Platform = GetTestTargetPlatform();
	const FStaticMeshRenderData& RenderData = CacheForCook(*Mesh, Platform);

	Mesh->GetPartial<FStaticMeshEditorData>().GetSourceModel(0).BuildSettings.BuildScale3D = FVector(2.0);
	EXPECT_LOG(LogStaticMesh, Error, TEXT("Indeterminism in GetPlatformStaticMeshRenderData"), FExpectedLogCount::AtLeastOnce());
	CHECK(&UStaticMesh::GetPlatformStaticMeshRenderData(Mesh, Platform) == &RenderData);
	CHECK(GetNumCachedPlatforms(*Mesh) == 1);
}

// Catches: an incremental cook that keeps cooked meshes after the static mesh version changed.
TEST_CASE("RenderCooker::StaticMeshCook::The class schema has the static mesh version", "[RenderCooker][StaticMesh]")
{
	const auto HashOf = [](TFunctionRef<void(FAppendToClassSchemaContext&)> Append)
	{
		FBlake3 Hasher;
		FAppendToClassSchemaContext Context(&Hasher);
		Append(Context);
		return LexToString(Hasher.Finalize());
	};

	FString Version = FDevSystemGuids::GetSystemGuid(FDevSystemGuids::Get().STATICMESH_DERIVEDDATA_VER).ToString() + TEXT("_");
	GetEditorMeshBuilderProvider()->AppendToDDCKey(nullptr, Version, EMeshBuilderDDCKeyFlags::StaticMeshBuildVersion);

	// The class adds the version, then the version of the settings that are cook dependencies, as with Engine
	const FString Expected = HashOf([&Version](FAppendToClassSchemaContext& Context)
	{
		UStaticMesh::Super::AppendToClassSchema(Context);
		Context.Update(*Version, Version.Len() * sizeof(TCHAR));
		const int32 SettingsForCookVersion = 2;
		Context.Update(&SettingsForCookVersion, sizeof(SettingsForCookVersion));
	});
	CHECK(HashOf([](FAppendToClassSchemaContext& Context) { UStaticMesh::AppendToClassSchema(Context); }) == Expected);
}

// Sets a console variable while it lives. One inside another can set the same variable.
class FScopedSetting
{
public:
	FScopedSetting(const TCHAR* Name, int32 Value)
		: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		REQUIRE(Variable);
		if ((Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode)
		{
			OuterValue = Variable->GetInt();
		}
		Variable->Set(Value, ECVF_SetByCode);
		REQUIRE(Variable->GetInt() == Value);
	}

	~FScopedSetting()
	{
		if (OuterValue)
		{
			Variable->Set(*OuterValue, ECVF_SetByCode);
		}
		else
		{
			Variable->Unset(ECVF_SetByCode);
		}
	}

private:
	IConsoleVariable* Variable;
	TOptional<int32> OuterValue;
};

// Gives a platform other LOD groups while it lives, each with its text in [StaticMeshLODSettings].
class FScopedLODGroups
{
public:
	FScopedLODGroups(const ITargetPlatform* Platform, TConstArrayView<TPair<FName, FString>> Groups)
		: Settings(const_cast<FStaticMeshLODSettings&>(Platform->GetStaticMeshLODSettings()))
		, Saved(Settings)
	{
		Settings = FStaticMeshLODSettings();
		Settings.Initialize(Groups);
	}

	~FScopedLODGroups()
	{
		Settings = Saved;
	}

private:
	FStaticMeshLODSettings& Settings;
	FStaticMeshLODSettings Saved;
};

// What an incremental cook compares: the values of the settings that the mesh records when it cooks.
static FString HashRecordedSettings(UStaticMesh& Mesh)
{
	FObjectSaveContextData SaveData;
	SaveData.TargetPlatform = GetTestTargetPlatform();
	FCookEventContext CookContext(SaveData);
	Mesh.OnCookEvent(ECookEvent::PlatformCookDependencies, CookContext);

	// A cook initializes the functions when it starts, and this may run before the first one
	PRAGMA_DISABLE_INTERNAL_WARNINGS
	Dependency::Private::CookInitialize();
	PRAGMA_ENABLE_INTERNAL_WARNINGS
	FBlake3 Hasher;
	FCookDependencyContext Context(&Hasher, [](ELogVerbosity::Type, FString&& Message, bool) { FAIL_CHECK(TCHAR_TO_UTF8(*Message)); }, NAME_None);
	int32 NumFunctions = 0;
	if (const TArray<FCookDependency>* Dependencies = SaveData.BuildResultDependencies.Find(BuildResult::NAME_Load))
	{
		for (const FCookDependency& Dependency : *Dependencies)
		{
			if (Dependency.GetType() == ECookDependency::Function)
			{
				Dependency.UpdateHash(Context);
				++NumFunctions;
			}
		}
	}
	CHECK(NumFunctions == 1);
	return LexToString(Hasher.Finalize());
}

// The cooked files of the mesh.
static FString HashCookedFiles(UStaticMesh& Mesh)
{
	const FString CookedDir = MakeTestOutputDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*CookedDir, false, true); };
	Mesh.ClearAllCachedCookedPlatformData();
	CookMeshPackage(Mesh, CookedDir);

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *CookedDir, *(Mesh.GetName() + TEXT(".*")), true, false);
	CHECK(Files.Num() >= 2);
	Files.Sort();
	FBlake3 Hasher;
	for (const FString& File : Files)
	{
		TArray<uint8> Contents;
		REQUIRE(FFileHelper::LoadFileToArray(Contents, *File));
		Hasher.Update(Contents.GetData(), Contents.Num());
	}
	return LexToString(Hasher.Finalize());
}

enum class EExpected { Changes, Same };

// Cooks a mesh twice, the second time inside Change, and checks that the cooked files and the recorded settings either both change or
// both stay the same.
static void CheckSetting(const TCHAR* Name, EExpected Expected, TFunctionRef<void(UStaticMesh&)> Edit, TFunctionRef<void(TFunctionRef<void()>)> Change)
{
	FMaterialCookFixture Fixture;
	TStrongObjectPtr<UStaticMesh> Mesh(LoadCube(Fixture, Name, [&Edit](UStaticMesh& NewMesh)
	{
		NewMesh.NeverStream = false;
		Edit(NewMesh);
	}));
	REQUIRE(Mesh.IsValid());

	const FString Settings = HashRecordedSettings(*Mesh);
	const FString Files = HashCookedFiles(*Mesh);
	bool bChangedSettings = false;
	bool bChangedFiles = false;
	Change([&]
	{
		bChangedSettings = HashRecordedSettings(*Mesh) != Settings;
		bChangedFiles = HashCookedFiles(*Mesh) != Files;
	});
	CHECK(bChangedFiles == (Expected == EExpected::Changes));
	CHECK(bChangedSettings == (Expected == EExpected::Changes));
	CHECK(HashRecordedSettings(*Mesh) == Settings);
	Mesh->ClearAllCachedCookedPlatformData();
}

static void AddGeneratedLOD(UStaticMesh& Mesh)
{
	FStaticMeshEditorData& EditorData = Mesh.GetPartial<FStaticMeshEditorData>();
	EditorData.SetNumSourceModels(2);
	EditorData.GetSourceModel(1).ReductionSettings.PercentTriangles = 0.5f;
}

// Starts at LOD 1 when the project sets the minimum LOD per quality level, as it does here, and at LOD 0 when it sets it per platform.
static void SetQualityMinLOD(UStaticMesh& Mesh)
{
	AddGeneratedLOD(Mesh);
	FPerQualityLevelInt MinLOD;
	MinLOD.Default = 1;
	Mesh.SetQualityLevelMinLOD(MinLOD);
}

// A wavy grid whose triangles are far from their neighbors in the index buffer. A build can put them in another order and reduce them,
// which it can't with a cube.
static void SetWavyGridSource(UStaticMesh& Mesh)
{
	constexpr int32 Size = 16;
	UStaticMeshDescription* Source = UStaticMesh::CreateStaticMeshDescription();
	FMeshDescription& Description = Source->GetMeshDescription();
	FStaticMeshAttributes Attributes(Description);
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();

	TArray<FVertexInstanceID> Corners;
	for (int32 Index = 0; Index < (Size + 1) * (Size + 1); ++Index)
	{
		const FVertexID Vertex = Description.CreateVertex();
		const float X = float(Index % (Size + 1));
		const float Y = float(Index / (Size + 1));
		Positions[Vertex] = FVector3f(X, Y, 2.f * FMath::Sin(X) * FMath::Cos(Y)) * 10.f;
		Corners.Add(Description.CreateVertexInstance(Vertex));
	}
	const FPolygonGroupID Group = Description.CreatePolygonGroup();
	for (int32 Index = 0; Index < Size * Size; ++Index)
	{
		const int32 Quad = (Index * 97) % (Size * Size); // 97 has no factor in common with the count, so each quad comes once
		const int32 First = (Quad / Size) * (Size + 1) + Quad % Size;
		Description.CreateTriangle(Group, { Corners[First], Corners[First + Size + 1], Corners[First + 1] });
		Description.CreateTriangle(Group, { Corners[First + 1], Corners[First + Size + 1], Corners[First + Size + 2] });
	}

	FStaticMeshEditorData& EditorData = Mesh.GetPartial<FStaticMeshEditorData>();
	*EditorData.CreateMeshDescription(0) = Description;
	EditorData.CommitMeshDescription(0);
}

static void EnableNanite(UStaticMesh& Mesh)
{
	FMeshNaniteSettings Settings = Mesh.GetNaniteSettings();
	Settings.bEnabled = true;
	Mesh.SetNaniteSettings(Settings);
	Mesh.bSupportRayTracing = true;
}

// The values that a test points the setting of the project at. The last one stays: the tests run with quality levels.
static const bool GMinLODPerPlatform = false;
static const bool GMinLODPerQualityLevel = true;

// Catches: an incremental cook that keeps a cooked mesh after a setting changed that changes its files, and one that cooks a mesh again
// for a setting that it doesn't use. r.Nanite.ProjectEnabled and r.Nanite.ForceEnableMeshes aren't here: a process reads them once.
TEST_CASE("RenderCooker::StaticMeshCook::A setting is a cook dependency of the meshes it changes", "[RenderCooker][StaticMesh]")
{
	const auto NoEdit = [](UStaticMesh&) {};
	const ITargetPlatform* Platform = GetTestTargetPlatform();

	SECTION("Nothing changes")
	{
		CheckSetting(TEXT("SM_Unchanged"), EExpected::Same, NoEdit, [](TFunctionRef<void()> Cook) { Cook(); });
	}

	SECTION("Depth-only index buffers")
	{
		CheckSetting(TEXT("SM_DepthOnly"), EExpected::Changes, NoEdit, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Setting(TEXT("r.SupportDepthOnlyIndexBuffers"), 1);
			Cook();
		});
	}

	SECTION("Reversed index buffers")
	{
		CheckSetting(TEXT("SM_Reversed"), EExpected::Changes, NoEdit, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Setting(TEXT("r.SupportReversedIndexBuffers"), 1);
			Cook();
		});
	}

	SECTION("Triangle order")
	{
		CheckSetting(TEXT("SM_TriangleOrder"), EExpected::Changes, SetWavyGridSource, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Setting(TEXT("r.TriangleOrderOptimization"), 2);
			Cook();
		});
	}

	SECTION("Stripping below the minimum LOD")
	{
		CheckSetting(TEXT("SM_Strip"), EExpected::Changes, SetQualityMinLOD, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Setting(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 1);
			Cook();
		});
	}

	SECTION("Stripping below the minimum LOD, for a mesh without one")
	{
		CheckSetting(TEXT("SM_StripNone"), EExpected::Same, AddGeneratedLOD, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Setting(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 1);
			Cook();
		});
	}

	SECTION("Mobile minimum LOD on desktop")
	{
		FScopedSetting Strip(TEXT("r.StaticMesh.StripMinLodDataDuringCooking"), 1);
		CheckSetting(TEXT("SM_Mobile"), EExpected::Changes, NoEdit, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Keep(TEXT("r.StaticMesh.KeepMobileMinLODSettingOnDesktop"), 1);
			Cook();
		});
	}

	SECTION("Minimum LOD per quality level")
	{
		CheckSetting(TEXT("SM_QualityLevel"), EExpected::Changes, SetQualityMinLOD, [](TFunctionRef<void()> Cook)
		{
			UE::StaticMesh::FStaticMeshMinLODSettings::SetPerQualityLevelSetting(&GMinLODPerPlatform);
			ON_SCOPE_EXIT { UE::StaticMesh::FStaticMeshMinLODSettings::SetPerQualityLevelSetting(&GMinLODPerQualityLevel); };
			Cook();
		});
	}

	SECTION("Reduction of the LOD group")
	{
		CheckSetting(TEXT("SM_GroupReduction"), EExpected::Changes, [](UStaticMesh& Mesh) { SetWavyGridSource(Mesh); AddGeneratedLOD(Mesh); }, [Platform](TFunctionRef<void()> Cook)
		{
			FScopedLODGroups Groups(Platform, { { NAME_None, TEXT("(LODPercentTrianglesMult=34)") } });
			Cook();
		});
	}

	SECTION("Distance fields of the platform")
	{
		FScopedSetting On(TEXT("r.DistanceFields"), 1);
		REQUIRE(FStaticMeshRenderData::KeepsDistanceFieldData(Platform));
		CheckSetting(TEXT("SM_DistanceFields"), EExpected::Changes, NoEdit, [](TFunctionRef<void()> Cook)
		{
			FScopedSetting Setting(TEXT("r.DistanceFields"), 0);
			Cook();
		});
	}

	SECTION("Another LOD group")
	{
		FScopedSetting MeshStreaming(TEXT("r.MeshStreaming"), 1);
		CheckSetting(TEXT("SM_OtherGroup"), EExpected::Same, AddGeneratedLOD, [Platform](TFunctionRef<void()> Cook)
		{
			FScopedLODGroups Groups(Platform, { { TEXT("Other"), TEXT("(LODPercentTrianglesMult=34,MaxNumStreamedLODs=8,bSupportLODStreaming=1)") } });
			Cook();
		});
	}

	SECTION("LOD streaming of the LOD group")
	{
		FScopedSetting MeshStreaming(TEXT("r.MeshStreaming"), 1);
		CheckSetting(TEXT("SM_GroupStreams"), EExpected::Changes, AddGeneratedLOD, [Platform](TFunctionRef<void()> Cook)
		{
			FScopedLODGroups Groups(Platform, { { NAME_None, TEXT("(MaxNumStreamedLODs=8,bSupportLODStreaming=1)") } });
			Cook();
		});
	}

	SECTION("LOD streaming of the LOD group, for a mesh that never streams")
	{
		FScopedSetting MeshStreaming(TEXT("r.MeshStreaming"), 1);
		CheckSetting(TEXT("SM_NeverStreams"), EExpected::Same, [](UStaticMesh& Mesh) { AddGeneratedLOD(Mesh); Mesh.NeverStream = true; }, [Platform](TFunctionRef<void()> Cook)
		{
			FScopedLODGroups Groups(Platform, { { NAME_None, TEXT("(MaxNumStreamedLODs=8,bSupportLODStreaming=1)") } });
			Cook();
		});
	}

	SECTION("Settings of LODs that stream")
	{
		FScopedSetting MeshStreaming(TEXT("r.MeshStreaming"), 1);
		FScopedLODGroups Streaming(Platform, { { NAME_None, TEXT("(MaxNumStreamedLODs=8,bSupportLODStreaming=1)") } });

		SECTION("Mesh streaming")
		{
			CheckSetting(TEXT("SM_MeshStreaming"), EExpected::Changes, AddGeneratedLOD, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.MeshStreaming"), 0);
				Cook();
			});
		}

		SECTION("Number of streamed LODs")
		{
			CheckSetting(TEXT("SM_NumStreamed"), EExpected::Changes, AddGeneratedLOD, [Platform](TFunctionRef<void()> Cook)
			{
				FScopedLODGroups Groups(Platform, { { NAME_None, TEXT("(MaxNumStreamedLODs=0,bSupportLODStreaming=1)") } });
				Cook();
			});
		}

		SECTION("Number of optional LODs")
		{
			CheckSetting(TEXT("SM_NumOptional"), EExpected::Changes, SetQualityMinLOD, [Platform](TFunctionRef<void()> Cook)
			{
				FScopedLODGroups Groups(Platform, { { NAME_None, TEXT("(MaxNumStreamedLODs=8,MaxNumOptionalLODs=8,bSupportLODStreaming=1)") } });
				Cook();
			});
		}
	}

	SECTION("Ray tracing proxies")
	{
		FScopedSetting RayTracing(TEXT("r.RayTracing"), 1);
		REQUIRE(UStaticMesh::DoesTargetPlatformUseRayTracing(Platform));

		SECTION("Ray tracing off")
		{
			CheckSetting(TEXT("SM_RayTracing"), EExpected::Changes, NoEdit, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.RayTracing"), 0);
				Cook();
			});
		}

		SECTION("For every mesh")
		{
			CheckSetting(TEXT("SM_ProxyProject"), EExpected::Changes, EnableNanite, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.RayTracing.RayTracingProxies.ProjectEnabled"), 1);
				Cook();
			});
		}

		SECTION("For every mesh, and a mesh without Nanite")
		{
			CheckSetting(TEXT("SM_ProxyNoNanite"), EExpected::Same, NoEdit, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.RayTracing.RayTracingProxies.ProjectEnabled"), 1);
				Cook();
			});
		}

		SECTION("Off")
		{
			FScopedSetting Project(TEXT("r.RayTracing.RayTracingProxies.ProjectEnabled"), 1);
			CheckSetting(TEXT("SM_ProxyOff"), EExpected::Changes, EnableNanite, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.StaticMesh.RayTracingProxies"), 0);
				Cook();
			});
		}

		SECTION("Off, when the triangles of LOD 1 have no limit")
		{
			FScopedSetting Project(TEXT("r.RayTracing.RayTracingProxies.ProjectEnabled"), 1);
			FScopedSetting Limit(TEXT("r.StaticMesh.RayTracingProxies.LOD1MaxNumOfTriangles"), -1);
			CheckSetting(TEXT("SM_ProxyNoLimit"), EExpected::Changes, EnableNanite, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.StaticMesh.RayTracingProxies"), 0);
				Cook();
			});
		}

		SECTION("Triangles of LOD 1")
		{
			FScopedSetting Project(TEXT("r.RayTracing.RayTracingProxies.ProjectEnabled"), 1);
			CheckSetting(TEXT("SM_ProxyLOD1"), EExpected::Changes, [](UStaticMesh& Mesh) { SetWavyGridSource(Mesh); EnableNanite(Mesh); }, [](TFunctionRef<void()> Cook)
			{
				FScopedSetting Setting(TEXT("r.StaticMesh.RayTracingProxies.LOD1MaxNumOfTriangles"), 128);
				Cook();
			});
		}
	}
}

// Catches: an incremental cook that keeps cooked meshes after the project started to update the LOD groups at load, or changed a group
// that it updates. The test of the update itself shows that the mesh gets other LODs.
TEST_CASE("RenderCooker::StaticMeshCook::The LOD groups that are updated at load are cook dependencies", "[RenderCooker][StaticMesh]")
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	const FString NoGroup = HashRecordedSettings(*Mesh);
	Mesh->SetLODGroup_Unsafe(TEXT("SmallProp"));
	const FString Group = HashRecordedSettings(*Mesh);

	const ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	REQUIRE(RunningPlatform);
	TGuardValue<int32> UpdateAtLoad(UE::StaticMesh::Private::GUpdateMeshLODGroupSettingsAtLoad, 1);
	CHECK(HashRecordedSettings(*Mesh) != Group);
	{
		const auto HashWith = [RunningPlatform, Mesh](const TCHAR* SmallProp)
		{
			FScopedLODGroups Groups(RunningPlatform, { { TEXT("SmallProp"), SmallProp } });
			return HashRecordedSettings(*Mesh);
		};
		const FString Base = HashWith(TEXT("(NumLODs=2,LightMapResolution=64,LODPercentTriangles=50)"));
		CHECK(HashWith(TEXT("(NumLODs=3,LightMapResolution=64,LODPercentTriangles=50)")) != Base);
		CHECK(HashWith(TEXT("(NumLODs=2,LightMapResolution=32,LODPercentTriangles=50)")) != Base);
		CHECK(HashWith(TEXT("(NumLODs=2,LightMapResolution=64,LODPercentTriangles=25)")) != Base);
	}
	Mesh->SetLODGroup_Unsafe(NAME_None);
	CHECK(HashRecordedSettings(*Mesh) == NoGroup);
}

// Catches: an assert in the cooked platform data functions for a mesh without render data, and a cooker that waits for it forever.
TEST_CASE("RenderCooker::StaticMeshCook::A mesh without render data has nothing to wait for or clear", "[RenderCooker][StaticMesh]")
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	SetCubeSource(*Mesh);
	REQUIRE(Mesh->GetRenderData() == nullptr);

	const ITargetPlatform* Platform = GetTestTargetPlatform();
	Mesh->BeginCacheForCookedPlatformData(Platform);
	CHECK(Mesh->IsCachedCookedPlatformDataLoaded(Platform));
	Mesh->ClearCachedCookedPlatformData(Platform);
	Mesh->ClearAllCachedCookedPlatformData();
	CHECK(Mesh->GetRenderData() == nullptr);
}

// Catches: a project that updates the LOD groups at load, whose meshes cook with the LODs they were saved with, and a process
// without the mesh reduction, where each generated LOD would be a copy of its base LOD. SmallProp is in BaseEngine.ini.
TEST_CASE("RenderCooker::StaticMeshCook::The LOD group is updated at load when the project asks for it", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	const auto SaveWithOneLOD = [](UStaticMesh& Mesh)
	{
		FStaticMeshEditorData& EditorData = Mesh.GetPartial<FStaticMeshEditorData>();
		EditorData.SetLODGroup(TEXT("SmallProp"));
		EditorData.SetNumSourceModels(1);
	};

	SECTION("Off")
	{
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_GroupOff"), SaveWithOneLOD);
		REQUIRE(Mesh);
		CHECK(Mesh->GetPartial<FStaticMeshEditorData>().GetNumSourceModels() == 1);
	}

	SECTION("On")
	{
		TGuardValue<int32> UpdateAtLoad(UE::StaticMesh::Private::GUpdateMeshLODGroupSettingsAtLoad, 1);
		FErrorLines Errors;
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_GroupOn"), SaveWithOneLOD);
		REQUIRE(Mesh);
		const FStaticMeshEditorData& EditorData = Mesh->GetPartial<FStaticMeshEditorData>();
		REQUIRE(EditorData.GetNumSourceModels() == 4);
		CHECK(EditorData.GetSourceModel(1).ReductionSettings.PercentTriangles == 0.5f);
		CHECK(EditorData.IsReductionActive(1));
		CHECK(Errors.NumContaining(TEXT("SM_GroupOn")) == 0);
	}
}

// Catches: UV densities of zero that count as valid, computed from a running render data that has no LODs. Texture streaming
// would read them from the cooked mesh.
TEST_CASE("RenderCooker::StaticMeshCook::UV densities aren't set from an empty render data", "[RenderCooker][StaticMesh]")
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	SetCubeSource(*Mesh);
	// Not IsInitialized(), which is false for densities of zero whatever the flag says
	bool& bInitialized = Mesh->GetStaticMaterials()[0].UVChannelData.bInitialized;
	bInitialized = false;

	Mesh->SetRenderData(MakeUnique<FStaticMeshRenderData>());
	Mesh->UpdateUVChannelData(false);
	CHECK_FALSE(bInitialized);

	Mesh->GetRenderData()->LODResources.Add(new FStaticMeshLODResources());
	Mesh->UpdateUVChannelData(false);
	CHECK(bInitialized);
}

// Catches: an assert, or a cooked package with an empty mesh, when nothing made render data for a mesh with source data.
TEST_CASE("RenderCooker::StaticMeshCook::A mesh without render data fails its cook", "[RenderCooker][StaticMesh]")
{
	const FString CookedDir = MakeTestOutputDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*CookedDir, false, true); };

	FMaterialCookFixture Fixture;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_NoRenderData"));
	REQUIRE(Mesh);
	Mesh->SetRenderData(nullptr);

	FErrorLines Errors;
	CookMeshPackage(*Mesh, CookedDir);
	CHECK(Errors.NumContaining(TEXT("SM_NoRenderData can't be cooked: it has no render data")) == 1);
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *CookedDir, TEXT("SM_NoRenderData.*"), true, false);
	CHECK(Files.IsEmpty());
}

// Catches: a cook that saves the mesh without the vertices that were built for the cook platform.
TEST_CASE("RenderCooker::StaticMeshCook::A mesh package cooks with its vertices", "[RenderCooker][StaticMesh]")
{
	const FString CookedDir = MakeTestOutputDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*CookedDir, false, true); };

	FMaterialCookFixture Fixture;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_Cooked"));
	REQUIRE(Mesh);

	TArray<uint8> Positions;
	{
		const FStaticMeshRenderData& RenderData = CacheForCook(*Mesh, GetTestTargetPlatform());
		REQUIRE(RenderData.LODResources.Num() == 1);
		const FPositionVertexBuffer& Buffer = RenderData.LODResources[0].VertexBuffers.PositionVertexBuffer;
		for (uint32 Vertex = 0; Vertex < Buffer.GetNumVertices(); ++Vertex)
		{
			Positions.Append(reinterpret_cast<const uint8*>(&Buffer.VertexPosition(Vertex)), sizeof(FVector3f));
		}
		Mesh->ClearAllCachedCookedPlatformData();
	}
	REQUIRE(Positions.Num() == 24 * sizeof(FVector3f));

	FErrorLines Errors;
	CookMeshPackage(*Mesh, CookedDir);
	CHECK(Errors.NumContaining(TEXT("SM_Cooked")) == 0);

	const auto FindCooked = [&CookedDir](const TCHAR* Name)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *CookedDir, Name, true, false);
		return Files;
	};
	CHECK(FindCooked(TEXT("SM_Cooked.uasset")).Num() == 1);
	const TArray<FString> ExportFiles = FindCooked(TEXT("SM_Cooked.uexp"));
	REQUIRE(ExportFiles.Num() == 1);
	TArray<uint8> Exports;
	REQUIRE(FFileHelper::LoadFileToArray(Exports, *ExportFiles[0]));

	int32 NumFound = 0;
	for (int32 Index = 0; Index + Positions.Num() <= Exports.Num(); ++Index)
	{
		NumFound += FMemory::Memcmp(&Exports[Index], Positions.GetData(), Positions.Num()) == 0;
	}
	CHECK(NumFound == 1);
}

// Catches: a cook that fails on a mesh with Nanite enabled, saves it without its Nanite data, or loses the streaming pages when the
// data comes from the cache. The mesh has enough triangles that not all of them fit in the root page.
TEST_CASE("RenderCooker::StaticMeshCook::A mesh with Nanite enabled cooks with its Nanite data", "[RenderCooker][StaticMesh][Nanite]")
{
	const FString CookedDir = MakeTestOutputDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*CookedDir, false, true); };

	constexpr int32 NumRows = 40;
	constexpr int32 NumCubesPerRow = 50;
	constexpr int32 NumCubes = NumRows * NumCubesPerRow;
	FMaterialCookFixture Fixture;
	FErrorLines Errors;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_Nanite"), [](UStaticMesh& NewMesh)
	{
		// CreateCube computes the normals of the whole description each time, so only one row is made with it
		UStaticMeshDescription* Row = UStaticMesh::CreateStaticMeshDescription();
		const FPolygonGroupID Group = Row->CreatePolygonGroup();
		for (int32 Index = 0; Index < NumCubesPerRow; ++Index)
		{
			FPolygonID Faces[6];
			Row->CreateCube(FVector(200.0 * Index, 0.0, 0.0), FVector(50.0), Group, Faces[0], Faces[1], Faces[2], Faces[3], Faces[4], Faces[5]);
		}
		FMeshDescription Description = Row->GetMeshDescription();
		for (int32 Index = 1; Index < NumRows; ++Index)
		{
			FStaticMeshOperations::FAppendSettings Settings;
			Settings.MeshTransform = FTransform(FVector(0.0, 200.0 * Index, 0.0));
			FStaticMeshOperations::AppendMeshDescription(Row->GetMeshDescription(), Description, Settings);
		}
		FStaticMeshEditorData& EditorData = NewMesh.GetPartial<FStaticMeshEditorData>();
		*EditorData.CreateMeshDescription(0) = MoveTemp(Description);
		EditorData.CommitMeshDescription(0);

		FMeshNaniteSettings Settings = NewMesh.GetNaniteSettings();
		Settings.bEnabled = true;
		NewMesh.SetNaniteSettings(Settings);
	});
	REQUIRE(Mesh);
	REQUIRE(Mesh->IsNaniteEnabled());

	const auto GetPages = [](const Nanite::FResources& Resources)
	{
		TArray<uint8> Pages;
		Pages.Append(static_cast<const uint8*>(Resources.StreamablePages.LockReadOnly()), Resources.StreamablePages.GetBulkDataSize());
		Resources.StreamablePages.Unlock();
		return Pages;
	};

	TArray<uint8> RootData;
	TArray<uint8> StreamablePages;
	{
		const Nanite::FResources& Built = *CacheForCook(*Mesh, GetTestTargetPlatform()).GetNaniteResources();
		CHECK(Built.NumInputTriangles == uint32(NumCubes * 12));
		RootData = Built.RootData;
		StreamablePages = GetPages(Built);
		REQUIRE(RootData.Num() > 0);
		REQUIRE(StreamablePages.Num() > 0);
		Mesh->ClearAllCachedCookedPlatformData();
	}
	{
		// From the cache this time
		const Nanite::FResources& Reloaded = *CacheForCook(*Mesh, GetTestTargetPlatform()).GetNaniteResources();
		CHECK(Reloaded.RootData == RootData);
		CHECK(GetPages(Reloaded) == StreamablePages);
		Mesh->ClearAllCachedCookedPlatformData();
	}

	CookMeshPackage(*Mesh, CookedDir);
	CHECK(Errors.NumContaining(TEXT("SM_Nanite")) == 0);

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *CookedDir, TEXT("SM_Nanite.*"), true, false);
	const auto CountInCookedFiles = [&Files](const TArray<uint8>& Bytes)
	{
		int32 Num = 0;
		for (const FString& File : Files)
		{
			TArray<uint8> Contents;
			REQUIRE(FFileHelper::LoadFileToArray(Contents, *File));
			for (int32 Index = 0; Index + Bytes.Num() <= Contents.Num(); ++Index)
			{
				Num += FMemory::Memcmp(&Contents[Index], Bytes.GetData(), Bytes.Num()) == 0;
			}
		}
		return Num;
	};
	CHECK(CountInCookedFiles(RootData) == 1);
	CHECK(CountInCookedFiles(StreamablePages) == 1);
}

// Sets the version of FReleaseObjectVersion in the custom versions of the saved package summary: each key followed by its version.
static bool SetSavedReleaseVersion(const FString& Filename, int32 Version)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Filename))
	{
		return false;
	}

	const FGuid Key = FReleaseObjectVersion::GUID;
	const uint32 KeyParts[4] = { Key.A, Key.B, Key.C, Key.D };
	for (int32 Offset = 0; Offset + 20 <= Bytes.Num(); ++Offset)
	{
		if (FMemory::Memcmp(Bytes.GetData() + Offset, KeyParts, sizeof(KeyParts)) == 0)
		{
			FMemory::Memcpy(Bytes.GetData() + Offset + sizeof(KeyParts), &Version, sizeof(Version));
			return FFileHelper::SaveArrayToFile(Bytes, *Filename);
		}
	}
	return false;
}

// Catches: a mesh that Engine's post-load would change, cooked without that change and without an error. The current mesh of
// "A current mesh loads without an error" is the case without an error.
TEST_CASE("RenderCooker::StaticMeshCook::A mesh that needs Engine's fixups logs an error", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	FErrorLines Errors;

	SECTION("Saved before the extended bounds were fixed")
	{
		// No geometry: its layout depends on the version that this changes. The rest of the mesh reads the same with both.
		UPackage* Package = Fixture.NewPackage(TEXT("SM_Old"));
		Fixture.NewAsset<UStaticMesh>(*Package, TEXT("SM_Old"))->GetPartial<FStaticMeshEditorData>().SetNumSourceModels(1);
		bool bEdited = false;
		REQUIRE(Fixture.SaveEditAndReload<UStaticMesh>(*Package, TEXT("SM_Old"), [&bEdited](const FString& Filename)
		{
			bEdited = SetSavedReleaseVersion(Filename, FReleaseObjectVersion::StaticMeshExtendedBoundsFix - 1);
		}));
		REQUIRE(bEdited);
		CHECK(Errors.NumContaining(TEXT("SM_Old")) == 1);
	}

	SECTION("The minimum LOD is higher than the last LOD")
	{
		REQUIRE(LoadCube(Fixture, TEXT("SM_MinLOD"), [](UStaticMesh& Mesh)
		{
			FPerQualityLevelInt MinLOD;
			MinLOD.Default = 1;
			Mesh.SetQualityLevelMinLOD(MinLOD);
		}));
		CHECK(Errors.NumContaining(TEXT("SM_MinLOD")) == 1);
	}

	SECTION("Only the per-platform minimum LOD is set, and the project uses quality levels")
	{
		REQUIRE(LoadCube(Fixture, TEXT("SM_PlatformMinLOD"), [](UStaticMesh& Mesh)
		{
			FPerPlatformInt MinLOD;
			MinLOD.PerPlatform.Add(TEXT("Windows"), 0);
			Mesh.SetMinLOD(MinLOD);
		}));
		CHECK(Errors.NumContaining(TEXT("SM_PlatformMinLOD")) == 1);
	}
}

// Prepares a loaded mesh again as if its package had been saved with this version of the custom version.
static void PrepareAsSavedWith(UStaticMesh& Mesh, const FGuid& Key, int32 Version)
{
	FLinkerLoad* Linker = Mesh.GetLinker();
	REQUIRE(Linker);
	FCustomVersionContainer Versions = FCurrentCustomVersions::GetAll();
	Versions.SetVersion(Key, Version, NAME_None);
	Linker->Summary.SetCustomVersionContainer(Versions);
	REQUIRE(Mesh.GetLinkerCustomVersion(Key) == Version);
	IStaticMeshDerivedDataEvents::Get(&Mesh).PrepareLoadedMeshForCook();
}

// Catches: one of the checks missing or wrong. Each case changes a loaded mesh that needs nothing in one way, prepares it again and
// expects the error for that reason, and no other. Most of these versions can't be set in the file: geometry is read by them too.
TEST_CASE("RenderCooker::StaticMeshCook::Each fixup of Engine that a mesh needs logs its own error", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_Fixup"));
	REQUIRE(Mesh);
	FStaticMeshEditorData& EditorData = Mesh->GetPartial<FStaticMeshEditorData>();
	FErrorLines Errors;
	const TCHAR* Expected = nullptr;

	SECTION("None")
	{
		PrepareAsSavedWith(*Mesh, FReleaseObjectVersion::GUID, FReleaseObjectVersion::LatestVersion);
	}

	SECTION("Extended bounds, by the engine version")
	{
		REQUIRE(Mesh->GetLinker());
		Mesh->GetLinker()->SetUEVer(FPackageFileVersion::CreateUE4Version(VER_UE4_STATIC_MESH_EXTENDED_BOUNDS - 1));
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("extended bounds");
	}

	SECTION("LOD distances")
	{
		Mesh->SetRequiresLODDistanceConversion(true);
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("LOD screen sizes");
	}

	SECTION("LOD screen areas")
	{
		Mesh->SetRequiresLODScreenSizeConversion(true);
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("LOD screen sizes");
	}

	SECTION("SpeedTree billboard")
	{
		Mesh->SpeedTreeWind = MakeShared<FSpeedTreeWind>();
		EditorData.SetNumSourceModels(2);
		PrepareAsSavedWith(*Mesh, FReleaseObjectVersion::GUID, FReleaseObjectVersion::SpeedTreeBillboardSectionInfoFixup - 1);
		Expected = TEXT("SpeedTree billboard");
	}

	SECTION("Repeated material slots")
	{
		AddMaterialSlot(*Mesh, TEXT("Other"), TEXT("Other"));
		PrepareAsSavedWith(*Mesh, FEditorObjectVersion::GUID, FEditorObjectVersion::RefactorMeshEditorMaterials - 1);
		Expected = TEXT("material slots may repeat");
	}

	SECTION("UV densities")
	{
		PrepareAsSavedWith(*Mesh, FRenderingObjectVersion::GUID, FRenderingObjectVersion::FixedMeshUVDensity - 1);
		Expected = TEXT("UV densities");
	}

	SECTION("No UV densities")
	{
		Mesh->GetStaticMaterials()[0].UVChannelData.bInitialized = false;
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("UV densities");
	}

	SECTION("Non-uniform build scale")
	{
		EditorData.GetSourceModel(0).BuildSettings.BuildScale3D = FVector(1.0, 2.0, 1.0);
		PrepareAsSavedWith(*Mesh, FFortniteMainBranchObjectVersion::GUID, FFortniteMainBranchObjectVersion::FixedTangentTransformForNonuniformBuildScale - 1);
		Expected = TEXT("non-uniform build scale");
	}

	SECTION("Mesh budget")
	{
		const TCHAR* Section = TEXT("/Script/Engine.MeshBudgetProjectSettings");
		GConfig->SetBool(Section, TEXT("bEnableStaticMeshBudget"), true, GEngineIni);
		ON_SCOPE_EXIT { GConfig->RemoveKey(Section, TEXT("bEnableStaticMeshBudget"), GEngineIni); };
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("static mesh budget");
	}

	SECTION("Minimum LOD of one quality level")
	{
		FPerQualityLevelInt MinLOD;
		MinLOD.PerQuality.Add(0, 1);
		Mesh->SetQualityLevelMinLOD(MinLOD);
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("minimum LOD isn't one of its LODs");
	}

	SECTION("Minimum LOD of one platform")
	{
		UE::StaticMesh::FStaticMeshMinLODSettings::SetPerQualityLevelSetting(&GMinLODPerPlatform);
		ON_SCOPE_EXIT { UE::StaticMesh::FStaticMeshMinLODSettings::SetPerQualityLevelSetting(&GMinLODPerQualityLevel); };
		FPerPlatformInt MinLOD;
		MinLOD.PerPlatform.Add(TEXT("Windows"), 1);
		Mesh->SetMinLOD(MinLOD);
		IStaticMeshDerivedDataEvents::Get(Mesh).PrepareLoadedMeshForCook();
		Expected = TEXT("minimum LOD isn't one of its LODs");
	}

	CHECK(Errors.NumContaining(TEXT("SM_Fixup")) == (Expected ? 1 : 0));
	if (Expected)
	{
		CHECK(Errors.NumContaining(Expected) == 1);
	}
}

// Catches: a section that cooks with another material than the editor gives it, without an error. The editor fills in the section
// info after it builds the mesh. The meshes that cook in the other tests are the case without an error.
TEST_CASE("RenderCooker::StaticMeshCook::A built section without a valid material slot logs an error", "[RenderCooker][StaticMesh]")
{
	FMaterialCookFixture Fixture;
	FErrorLines Errors;
	const ITargetPlatform* Platform = GetTestTargetPlatform();

	SECTION("No section info")
	{
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_NoSections"), [](UStaticMesh& NewMesh) { NewMesh.GetSectionInfoMap().Clear(); });
		REQUIRE(Mesh);
		CacheForCook(*Mesh, Platform);
		CHECK(Errors.NumContaining(TEXT("SM_NoSections can't be cooked correctly by this process: section 0 of LOD 0")) == 1);
	}

	SECTION("A material slot that the mesh doesn't have")
	{
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_BadSlot"), [](UStaticMesh& NewMesh) { NewMesh.GetSectionInfoMap().Set(0, 0, FMeshSectionInfo(1)); });
		REQUIRE(Mesh);
		CacheForCook(*Mesh, Platform);
		CHECK(Errors.NumContaining(TEXT("SM_BadSlot can't be cooked correctly by this process: section 0 of LOD 0")) == 1);
	}

	SECTION("A LOD with its own source")
	{
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_OwnLOD"), [](UStaticMesh& NewMesh)
		{
			FStaticMeshEditorData& EditorData = NewMesh.GetPartial<FStaticMeshEditorData>();
			EditorData.SetNumSourceModels(2);
			const FMeshDescription Source = *EditorData.GetMeshDescription(0);
			*EditorData.CreateMeshDescription(1) = Source;
			EditorData.CommitMeshDescription(1);
			EditorData.GetSourceModel(1).ReductionSettings.PercentTriangles = 1.0f;
			EditorData.GetSourceModel(1).ReductionSettings.PercentVertices = 1.0f;
		});
		REQUIRE(Mesh);
		const FStaticMeshEditorData& EditorData = Mesh->GetPartial<FStaticMeshEditorData>();
		CHECK(EditorData.IsMeshDescriptionValid(1));
		CHECK_FALSE(EditorData.IsReductionActive(1));
		CHECK_FALSE(Mesh->GetSectionInfoMap().IsValidSection(1, 0));
		CacheForCook(*Mesh, Platform);
		CHECK(Errors.NumContaining(TEXT("SM_OwnLOD can't be cooked correctly by this process: section 0 of LOD 1")) == 1);
	}

	SECTION("A generated LOD uses the info of the base LOD, unless its original info has another material")
	{
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_Generated"), [](UStaticMesh& NewMesh)
		{
			FStaticMeshEditorData& EditorData = NewMesh.GetPartial<FStaticMeshEditorData>();
			EditorData.SetNumSourceModels(2);
			EditorData.GetSourceModel(1).ReductionSettings.PercentTriangles = 0.5f;
			AddMaterialSlot(NewMesh, TEXT("Other"), TEXT("Other"));
		});
		REQUIRE(Mesh);
		REQUIRE(CacheForCook(*Mesh, Platform).LODResources.Num() == 2);

		// A build adds the info of the LOD, a load from the cache doesn't
		Mesh->ClearAllCachedCookedPlatformData();
		Mesh->GetSectionInfoMap().Remove(1, 0);
		Mesh->GetOriginalSectionInfoMap().Remove(1, 0);
		CacheForCook(*Mesh, Platform);
		CHECK(Errors.NumContaining(TEXT("SM_Generated")) == 0);

		Mesh->ClearAllCachedCookedPlatformData();
		Mesh->GetSectionInfoMap().Remove(1, 0);
		Mesh->GetOriginalSectionInfoMap().Set(1, 0, FMeshSectionInfo(1));
		CacheForCook(*Mesh, Platform);
		CHECK(Errors.NumContaining(TEXT("SM_Generated can't be cooked correctly by this process: section 0 of LOD 1")) == 1);
	}

	SECTION("A generated LOD without info that was built with another material than the base LOD")
	{
		UStaticMesh* Mesh = LoadCube(Fixture, TEXT("SM_GeneratedOther"), [](UStaticMesh& NewMesh)
		{
			FStaticMeshEditorData& EditorData = NewMesh.GetPartial<FStaticMeshEditorData>();
			EditorData.SetNumSourceModels(2);
			// Another value than in the test above, whose cached build would be used otherwise: the material isn't in the key
			EditorData.GetSourceModel(1).ReductionSettings.PercentTriangles = 0.6f;
			AddMaterialSlot(NewMesh, TEXT("Other"), TEXT("Other"));
			NewMesh.GetSectionInfoMap().Set(1, 0, FMeshSectionInfo(1));
			NewMesh.GetOriginalSectionInfoMap().Set(1, 0, FMeshSectionInfo(1));
		});
		REQUIRE(Mesh);
		REQUIRE(CacheForCook(*Mesh, Platform).LODResources.Num() == 2);
		CHECK(Errors.NumContaining(TEXT("SM_GeneratedOther")) == 0);

		Mesh->ClearAllCachedCookedPlatformData();
		Mesh->GetSectionInfoMap().Remove(1, 0);
		Mesh->GetOriginalSectionInfoMap().Remove(1, 0);
		CacheForCook(*Mesh, Platform);
		CHECK(Errors.NumContaining(TEXT("SM_GeneratedOther can't be cooked correctly by this process: section 0 of LOD 1")) == 1);
	}
}

// Whether the cooker used quality levels when it started. A test above points the setting at values of its own.
static bool GStartedWithMinLODPerQualityLevel = false;

static MainLoop::FAutoStep GReadMinLODPerQualityLevel({
	.Id = "RenderCookerTests.ReadMinLODPerQualityLevel",
	.Function = [](MainLoop::FContext&) { GStartedWithMinLODPerQualityLevel = UE::StaticMesh::FStaticMeshMinLODSettings::UsePerQualityLevel(); },
	.After = { Steps::StaticMeshSettings },
}, nullptr);

// Catches: a cooker that ignores the project's setting. RenderCookerTestSetup.cpp turns it on in the engine config of this process.
TEST_CASE("RenderCooker::StaticMeshCook::The minimum LOD per quality level comes from the project's config", "[RenderCooker][StaticMesh]")
{
	CHECK(GStartedWithMinLODPerQualityLevel);
}

// Catches: a target platform without LOD settings, which stops the first build or cook that asks for them.
TEST_CASE("RenderCooker::StaticMeshCook::Every target platform has LOD settings", "[RenderCooker][StaticMesh]")
{
	const TArray<ITargetPlatform*>& Platforms = GetTargetPlatformManagerRef().GetTargetPlatforms();
	REQUIRE_FALSE(Platforms.IsEmpty());
	for (const ITargetPlatform* Platform : Platforms)
	{
		INFO(TCHAR_TO_UTF8(*Platform->PlatformName()));
		CHECK(Platform->GetRegisteredStaticMeshLODSettings() != nullptr);
	}
}

// Catches: LOD settings that are still registered when the target platform modules shut down. It runs when the process exits,
// after the test results, so it stops the process instead of failing a test.
static void CheckLODSettingsCleared(MainLoop::FContext&)
{
	for (const ITargetPlatform* Platform : GetTargetPlatformManagerRef().GetTargetPlatforms())
	{
		UE_CLOGF(Platform->GetRegisteredStaticMeshLODSettings() != nullptr, LogStaticMesh, Fatal,
			"%ls still has static mesh LOD settings when the target platform modules shut down.", *Platform->PlatformName());
	}
}

static MainLoop::FAutoStep GCheckLODSettingsCleared({
	.Id = "RenderCookerTests.CheckLODSettingsCleared",
	.Phase = MainLoop::EPhase::Exit,
	.Function = CheckLODSettingsCleared,
	.After = { Steps::StaticMeshSettings },
	.Before = { MainLoop::Steps::Modules },
}, nullptr);

} // namespace UE::Cook::Tests::StaticMeshCook

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

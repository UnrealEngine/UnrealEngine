// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "DerivedDataCache.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/NaniteResources.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshDescription.h"
#include "StaticMeshNaniteData.h"
#include "StaticMeshNaniteDataCache.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Verifies the NaniteMesh cache record: a rebuild with identical inputs reproduces identical
 * Nanite resources and LOD0 fallback buffers from the record, the record key is decoupled from
 * non-Nanite inputs (LOD reduction settings), and meshes that do not use the Nanite build have
 * no record.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStaticMeshNaniteCacheRecordTest, "Editor.Meshes.StaticMesh.NaniteMeshCacheRecord", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace UE::Private::StaticMeshNaniteCacheRecordTest
{

UStaticMesh* CreateTestStaticMesh(bool bNaniteEnabled)
{
	const FName MaterialSlotName(TEXT("TestMaterialSlot"));

	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	StaticMesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), MaterialSlotName, MaterialSlotName));
	StaticMesh->GetNaniteSettings().bEnabled = bNaniteEnabled;

	StaticMesh->SetNumSourceModels(1);
	UStaticMeshDescription* StaticMeshDescription = UStaticMesh::CreateStaticMeshDescription();
	const FPolygonGroupID PolygonGroupID = StaticMeshDescription->CreatePolygonGroup();
	StaticMeshDescription->SetPolygonGroupMaterialSlotName(PolygonGroupID, MaterialSlotName);
	FPolygonID PolygonIDs[6];
	StaticMeshDescription->CreateCube(FVector::ZeroVector, FVector(50.0), PolygonGroupID,
		PolygonIDs[0], PolygonIDs[1], PolygonIDs[2], PolygonIDs[3], PolygonIDs[4], PolygonIDs[5]);

	FMeshDescription* MeshDescription = StaticMesh->CreateMeshDescription(0);
	*MeshDescription = StaticMeshDescription->GetMeshDescription();

	UStaticMesh::FCommitMeshDescriptionParams Params;
	Params.bUseHashAsGuid = true;
	Params.bMarkPackageDirty = false;
	StaticMesh->CommitMeshDescription(0, Params);

	return StaticMesh;
}

void BuildAndWait(UStaticMesh* StaticMesh)
{
	UStaticMesh::FBuildParameters BuildParameters;
	BuildParameters.bInSilent = true;
	StaticMesh->Build(BuildParameters);

	if (StaticMesh->IsCompiling())
	{
		FStaticMeshCompilingManager::Get().FinishCompilation({ StaticMesh });
	}
}

} // namespace UE::Private::StaticMeshNaniteCacheRecordTest

bool FStaticMeshNaniteCacheRecordTest::RunTest(const FString& Parameters)
{
	using namespace UE::DerivedData;
	using namespace UE::Private::StaticMeshNaniteCacheRecordTest;

	const ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	UTEST_NOT_NULL(TEXT("Running target platform"), RunningPlatform);

	// Allow the salted test build to store its NaniteMesh record so the second build can hit it.
	IConsoleVariable* PutInTestsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.StaticMesh.NaniteMeshCacheRecord.PutInTests"));
	UTEST_NOT_NULL(TEXT("PutInTests console variable"), PutInTestsCVar);
	const bool bSavedPutInTests = PutInTestsCVar->GetBool();
	PutInTestsCVar->Set(true);
	ON_SCOPE_EXIT { PutInTestsCVar->Set(bSavedPutInTests); };

	UStaticMesh* StaticMesh = CreateTestStaticMesh(/*bNaniteEnabled=*/ true);
	StaticMesh->BuildCacheAutomationTestGuid = FGuid::NewGuid();

	// First build: misses both records, runs the Nanite encode, and stores the NaniteMesh record.
	BuildAndWait(StaticMesh);
	UTEST_NOT_NULL(TEXT("RenderData after first build"), StaticMesh->GetRenderData());
	UTEST_TRUE(TEXT("First build produced Nanite data"), StaticMesh->GetRenderData()->HasValidNaniteData());

	FCacheKey NaniteMeshKey;
	UTEST_TRUE(TEXT("Nanite-enabled mesh has a NaniteMesh cache key"), UE::StaticMesh::TryMakeNaniteMeshCacheKey(RunningPlatform, StaticMesh, NaniteMeshKey));

	const Nanite::FResources* FirstResources = StaticMesh->GetRenderData()->GetNaniteResources();
	const TArray<uint8> FirstRootData = FirstResources->RootData;
	const int32 FirstNumPages = FirstResources->PageStreamingStates.Num();
	const FBoxSphereBounds3f FirstMeshBounds = FirstResources->MeshBounds;
	const int32 FirstLOD0Triangles = StaticMesh->GetRenderData()->LODResources[0].GetNumTriangles();
	const FString FirstDerivedDataKey = StaticMesh->GetRenderData()->DerivedDataKey;

	// The record must exist in the cache under the computed key.
	{
		bool bRecordExists = false;
		FCacheGetRequest Request;
		Request.Name = StaticMesh->GetPathName();
		Request.Key = NaniteMeshKey;
		Request.Policy = FCacheRecordPolicy(ECachePolicy::Query | ECachePolicy::SkipData);
		FRequestOwner BlockingOwner(EPriority::Blocking);
		GetCache().Get(MakeArrayView(&Request, 1), BlockingOwner,
			[&bRecordExists](FCacheGetResponse&& Response) { bRecordExists = Response.Status == EStatus::Ok; });
		BlockingOwner.Wait();
		UTEST_TRUE(TEXT("NaniteMesh record exists after the first build"), bRecordExists);
	}

	// Second build: the salted render data record was not stored, so the build re-runs — but the
	// Nanite portion must be satisfied from the record and reproduce identical outputs.
	BuildAndWait(StaticMesh);
	UTEST_TRUE(TEXT("Second build has Nanite data"), StaticMesh->GetRenderData()->HasValidNaniteData());
	{
		const Nanite::FResources* SecondResources = StaticMesh->GetRenderData()->GetNaniteResources();
		UTEST_EQUAL(TEXT("Root data size is identical after a record hit"), SecondResources->RootData.Num(), FirstRootData.Num());
		UTEST_TRUE(TEXT("Root data bytes are identical after a record hit"), FMemory::Memcmp(SecondResources->RootData.GetData(), FirstRootData.GetData(), FirstRootData.Num()) == 0);
		UTEST_EQUAL(TEXT("Page count is identical after a record hit"), SecondResources->PageStreamingStates.Num(), FirstNumPages);
		UTEST_TRUE(TEXT("Mesh bounds are identical after a record hit"), SecondResources->MeshBounds.Origin.Equals(FirstMeshBounds.Origin) && SecondResources->MeshBounds.SphereRadius == FirstMeshBounds.SphereRadius);
		UTEST_EQUAL(TEXT("LOD0 fallback triangle count is identical after a record hit"), StaticMesh->GetRenderData()->LODResources[0].GetNumTriangles(), FirstLOD0Triangles);
	}

	// Decoupling: a generated LOD with reduction settings changes the monolithic key but must
	// not re-key the NaniteMesh record — this is the invalidation split the record exists for.
	{
		FStaticMeshSourceModel& GeneratedLOD = StaticMesh->AddSourceModel();
		GeneratedLOD.ReductionSettings.PercentTriangles = 0.5f;

		FCacheKey KeyAfterLODChange;
		UTEST_TRUE(TEXT("NaniteMesh key still computes after adding a generated LOD"), UE::StaticMesh::TryMakeNaniteMeshCacheKey(RunningPlatform, StaticMesh, KeyAfterLODChange));
		UTEST_TRUE(TEXT("NaniteMesh key is unchanged by LOD reduction settings"), KeyAfterLODChange == NaniteMeshKey);

		BuildAndWait(StaticMesh);
		UTEST_TRUE(TEXT("Monolithic derived data key changed with the added LOD"), StaticMesh->GetRenderData()->DerivedDataKey != FirstDerivedDataKey);

		// The Nanite outputs were reused from the record across the monolithic key change.
		const Nanite::FResources* ThirdResources = StaticMesh->GetRenderData()->GetNaniteResources();
		UTEST_EQUAL(TEXT("Root data size is identical across monolithic key changes"), ThirdResources->RootData.Num(), FirstRootData.Num());
		UTEST_TRUE(TEXT("Root data bytes are identical across monolithic key changes"), FMemory::Memcmp(ThirdResources->RootData.GetData(), FirstRootData.GetData(), FirstRootData.Num()) == 0);
	}

	// Sensitivity: Nanite settings re-key the record.
	{
		StaticMesh->GetNaniteSettings().PositionPrecision = 4;
		FCacheKey KeyAfterNaniteChange;
		UTEST_TRUE(TEXT("NaniteMesh key computes after a Nanite settings change"), UE::StaticMesh::TryMakeNaniteMeshCacheKey(RunningPlatform, StaticMesh, KeyAfterNaniteChange));
		UTEST_FALSE(TEXT("NaniteMesh key changes with Nanite settings"), KeyAfterNaniteChange == NaniteMeshKey);
	}

	// Negative: a mesh that does not use the Nanite build has no record key.
	{
		UStaticMesh* PlainMesh = CreateTestStaticMesh(/*bNaniteEnabled=*/ false);
		FCacheKey PlainKey;
		UTEST_FALSE(TEXT("Non-Nanite mesh has no NaniteMesh cache key"), UE::StaticMesh::TryMakeNaniteMeshCacheKey(RunningPlatform, PlainMesh, PlainKey));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

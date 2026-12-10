// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODImporterData.h"
#include "SkeletalMeshAttributes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshImportDataSparseTrianglesTest, "System.Engine.SkeletalMeshImportData.CreateFromMeshDescription.SparseTriangles",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshImportDataSparseTrianglesTest::RunTest(const FString& Parameters)
{
	FMeshDescription MeshDescription;
	FSkeletalMeshAttributes Attributes(MeshDescription);
	Attributes.Register();

	const FPolygonGroupID PolygonGroupID = MeshDescription.CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[PolygonGroupID] = TEXT("Body");
	const FVector3f Corners[] = { { -50.0f, 0.0f, 0.0f }, { 50.0f, 0.0f, 0.0f }, { 50.0f, 0.0f, 100.0f }, { -50.0f, 0.0f, 100.0f } };
	TArray<FVertexInstanceID> VertexInstanceIDs;
	for (const FVector3f& Corner : Corners)
	{
		const FVertexID VertexID = MeshDescription.CreateVertex();
		Attributes.GetVertexPositions()[VertexID] = Corner;
		VertexInstanceIDs.Add(MeshDescription.CreateVertexInstance(VertexID));
	}
	MeshDescription.CreateTriangle(PolygonGroupID, { VertexInstanceIDs[0], VertexInstanceIDs[1], VertexInstanceIDs[2] });
	MeshDescription.CreateTriangle(PolygonGroupID, { VertexInstanceIDs[0], VertexInstanceIDs[2], VertexInstanceIDs[3] });
	const FTriangleID DeletedTriangleID = MeshDescription.CreateTriangle(PolygonGroupID, { VertexInstanceIDs[1], VertexInstanceIDs[2], VertexInstanceIDs[3] });
	MeshDescription.DeletePolygon(MeshDescription.GetTrianglePolygon(DeletedTriangleID));
	if (!TestTrue(TEXT("The triangle IDs have a gap"), MeshDescription.Triangles().GetArraySize() > MeshDescription.Triangles().Num()))
	{
		return false;
	}

	const FSkeletalMeshImportData ImportData = FSkeletalMeshImportData::CreateFromMeshDescription(MeshDescription);
	TestEqual(TEXT("One face per triangle"), ImportData.Faces.Num(), MeshDescription.Triangles().Num());
	TestEqual(TEXT("Three wedges per face"), ImportData.Wedges.Num(), ImportData.Faces.Num() * 3);
	TSet<uint32> WedgeIndices;
	for (const SkeletalMeshImportData::FTriangle& Face : ImportData.Faces)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			TestTrue(TEXT("Each wedge index is valid"), ImportData.Wedges.IsValidIndex(Face.WedgeIndex[Corner]));
			WedgeIndices.Add(Face.WedgeIndex[Corner]);
		}
	}
	TestEqual(TEXT("Each face has its own wedges"), WedgeIndices.Num(), ImportData.Wedges.Num());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

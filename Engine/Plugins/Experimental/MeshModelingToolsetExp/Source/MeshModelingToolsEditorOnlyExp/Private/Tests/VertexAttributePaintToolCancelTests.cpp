// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/NonManifoldMappingSupport.h"
#include "MeshVertexAttributePaintToolBase.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVertexAttributePaintToolDataCancelChangeTest,
	"ModelingMode.VertexAttributePaintTool.CancelChangeRollsBackStroke",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVertexAttributePaintToolDataCancelChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;

	// One triangle with a single weight layer, all zero, and valid non-manifold vertex mapping data
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	Mesh->EditMesh([](FDynamicMesh3& EditMesh)
	{
		EditMesh.Clear();
		const int32 V0 = EditMesh.AppendVertex(FVector3d(0, 0, 0));
		const int32 V1 = EditMesh.AppendVertex(FVector3d(1, 0, 0));
		const int32 V2 = EditMesh.AppendVertex(FVector3d(0, 1, 0));
		EditMesh.AppendTriangle(V0, V1, V2);
		EditMesh.EnableAttributes();
		EditMesh.Attributes()->SetNumWeightLayers(1);
		const float Zero = 0.0f;
		for (const int32 VertexID : EditMesh.VertexIndicesItr())
		{
			EditMesh.Attributes()->GetWeightLayer(0)->SetValue(VertexID, &Zero);
		}
		FNonManifoldMappingSupport::AttachNonManifoldVertexMappingData({ V0, V1, V2 }, EditMesh);
	});
	auto HasNonManifoldMapping = [Mesh]()
	{
		bool bHasMapping = false;
		Mesh->ProcessMesh([&bHasMapping](const FDynamicMesh3& ReadMesh)
		{
			bHasMapping = FNonManifoldMappingSupport(ReadMesh).IsNonManifoldVertexInSource();
		});
		return bHasMapping;
	};
	UTEST_TRUE("The mesh starts with valid non-manifold mapping data", HasNonManifoldMapping());

	FMeshVertexAttributePaintToolData VertexData;
	VertexData.Setup(Mesh, 0);
	UTEST_TRUE("The weight layer is editable", VertexData.IsValid());

	// A cancel without a begin (missed hit test) has nothing to roll back
	UTEST_FALSE("Cancelling outside a stroke reports no change", VertexData.CancelChange());

	// A stroke that painted nothing leaves the mesh untouched
	VertexData.BeginChange();
	UTEST_TRUE("Cancelling an empty stroke reports a change", VertexData.CancelChange());
	UTEST_TRUE("Cancelling an empty stroke keeps the non-manifold mapping valid", HasNonManifoldMapping());

	VertexData.BeginChange();
	VertexData.SetValue(0, 1.0f);
	UTEST_EQUAL("The stroke painted the vertex", VertexData.GetValue(0), 1.0f);

	UTEST_TRUE("Cancelling a stroke reports a change", VertexData.CancelChange());
	UTEST_EQUAL("A cancelled stroke restores the painted weight", VertexData.GetValue(0), 0.0f);
	UTEST_FALSE("The cancelled stroke's change is gone", VertexData.CancelChange());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

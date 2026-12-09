// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Changes/MeshPolygroupChange.h"
#include "Changes/MeshTriangleLabelChange.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshTriangleAttribute.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "MeshAttributePaintTool.h"
#include "MeshGroupPaintTool.h"
#include "MeshVertexPaintTool.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Sculpting/MeshBrushOpBase.h"
#include "ToolContextInterfaces.h"

// Tests for UE-402414 follow-ups: a brush stroke that is terminated instead of released
// (lost mouse capture, tool shutdown mid-stroke) must discard its in-progress change
// record and close its long undo transaction; tools that keep stroke edits in a change record roll them back.

namespace UE::MeshModelingToolsTests::StrokeToolCancelTestLocals
{

class FTestToolsContextQueries : public IToolsContextQueriesAPI
{
public:
	virtual UWorld* GetCurrentEditingWorld() const override { return nullptr; }
	virtual void GetCurrentSelectionState(FToolBuilderState& StateOut) const override {}
	virtual void GetCurrentViewState(FViewCameraState& StateOut) const override {}
	virtual UMaterialInterface* GetStandardMaterial(EStandardToolContextMaterials MaterialType) const override { return nullptr; }
	virtual FViewport* GetHoveredViewport() const override { return nullptr; }
	virtual FViewport* GetFocusedViewport() const override { return nullptr; }
};

class FTestToolsContextTransactions : public IToolsContextTransactionsAPI
{
public:
	int32 OpenTransactionCount = 0;

	virtual void DisplayMessage(const FText& Message, EToolMessageLevel Level) override {}
	virtual void PostInvalidation() override {}
	virtual void BeginUndoTransaction(const FText& Description) override { ++OpenTransactionCount; }
	virtual void EndUndoTransaction() override { --OpenTransactionCount; }
	virtual void CancelUndoTransaction() override {}
	virtual void AppendChange(UObject* TargetObject, TUniquePtr<FToolCommandChange> Change, const FText& Description) override {}
	virtual bool RequestSelectionChange(const FSelectedObjectsChangeList& SelectionChange) override { return false; }
};

class FTestBrushOp : public FMeshSculptBrushOp
{
public:
	virtual void ApplyStamp(const FDynamicMesh3* Mesh, const FSculptBrushStamp& Stamp, const TArray<int32>& Vertices, TArray<FVector3d>& NewValuesOut) override {}
};

// One triangle in polygroup 1, with one color element per corner
static UE::Geometry::FDynamicMesh3 MakeTriangleMesh(const FVector4f& Color)
{
	UE::Geometry::FDynamicMesh3 Mesh;
	Mesh.EnableTriangleGroups();
	const int32 V0 = Mesh.AppendVertex(FVector3d(0, 0, 0));
	const int32 V1 = Mesh.AppendVertex(FVector3d(1, 0, 0));
	const int32 V2 = Mesh.AppendVertex(FVector3d(0, 1, 0));
	const int32 TriangleID = Mesh.AppendTriangle(V0, V1, V2, 1);
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	UE::Geometry::FDynamicMeshColorOverlay* const Colors = Mesh.Attributes()->PrimaryColors();
	const UE::Geometry::FIndex3i Elements(Colors->AppendElement(Color), Colors->AppendElement(Color), Colors->AppendElement(Color));
	Colors->SetTriangle(TriangleID, Elements);
	return Mesh;
}

} // namespace UE::MeshModelingToolsTests::StrokeToolCancelTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshAttributePaintToolCancelDragTest,
	"ModelingMode.MeshAttributePaintTool.CancelDragDiscardsActiveChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshAttributePaintToolCancelDragTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshModelingToolsTests::StrokeToolCancelTestLocals;

	FTestToolsContextQueries ContextQueries;
	FTestToolsContextTransactions ContextTransactions;
	UInteractiveToolsContext* const ToolsContext = NewObject<UInteractiveToolsContext>();
	ToolsContext->Initialize(&ContextQueries, &ContextTransactions);

	UMeshAttributePaintTool* const Tool = NewObject<UMeshAttributePaintTool>(ToolsContext->ToolManager);

	// One attribute that is not the visible one, so a rollback only writes the tool's value buffer
	Tool->Attributes.SetNum(1);
	Tool->Attributes[0].CurrentValues = { 0.0f, 0.0f };
	Tool->CurrentAttributeIndex = INDEX_NONE;

	// Replicate BeginChange's stroke bookkeeping, then paint vertex 1
	Tool->ActiveChangeBuilder = MakeUnique<TIndexedValuesChangeBuilder<float, FMeshAttributePaintChange>>();
	Tool->ActiveChangeBuilder->BeginNewChange();
	Tool->ActiveChangeBuilder->Change->CustomData = 0;
	Tool->ActiveChangeBuilder->UpdateValue(1, 0.0f, 1.0f);
	Tool->Attributes[0].CurrentValues[1] = 1.0f;
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());
	ON_SCOPE_EXIT
	{
		Tool->LongTransactions.CloseAll(Tool->GetToolManager());
		ToolsContext->Shutdown();
	};

	Tool->OnCancelDrag();
	UTEST_NULL("A cancelled stroke discards its change record", Tool->ActiveChangeBuilder->Change.Get());
	UTEST_EQUAL("A cancelled stroke restores the painted value", Tool->Attributes[0].CurrentValues[1], 0.0f);
	UTEST_EQUAL("A cancelled stroke closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	// Cancelling with no stroke in progress is a no-op; the builder outlives strokes, so this
	// exercises the gate on its in-progress Change
	Tool->OnCancelDrag();
	UTEST_EQUAL("Cancelling outside a stroke opens or closes nothing", ContextTransactions.OpenTransactionCount, 0);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshGroupPaintToolCancelStrokeTest,
	"ModelingMode.MeshGroupPaintTool.CancelStrokeRevertsAndClosesTransaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshGroupPaintToolCancelStrokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshModelingToolsTests::StrokeToolCancelTestLocals;

	FTestToolsContextQueries ContextQueries;
	FTestToolsContextTransactions ContextTransactions;
	UInteractiveToolsContext* const ToolsContext = NewObject<UInteractiveToolsContext>();
	ToolsContext->Initialize(&ContextQueries, &ContextTransactions);

	UMeshGroupPaintTool* const Tool = NewObject<UMeshGroupPaintTool>(ToolsContext->ToolManager);
	Tool->PrimaryBrushOp = MakeUnique<FTestBrushOp>();

	UDynamicMeshComponent* const MeshComponent = NewObject<UDynamicMeshComponent>();
	MeshComponent->SetMesh(MakeTriangleMesh(FVector4f::One()));
	Tool->DynamicMeshComponent = MeshComponent;

	// Replicate the stroke bookkeeping that OnBeginStroke's BeginChange performs, then paint triangle 0 into group 2
	Tool->ActiveGroupEditBuilder = MakeUnique<FDynamicMeshGroupEditBuilder>(MeshComponent->GetMesh());
	Tool->ActiveGroupEditBuilder->SaveTriangle(0, 1, 2);
	MeshComponent->EditMesh([](UE::Geometry::FDynamicMesh3& EditMesh) { EditMesh.SetTriangleGroup(0, 2); });
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());
	ON_SCOPE_EXIT
	{
		Tool->LongTransactions.CloseAll(Tool->GetToolManager());
		ToolsContext->Shutdown();
	};

	Tool->OnCancelStroke();
	UTEST_NULL("A cancelled stroke discards its change record", Tool->ActiveGroupEditBuilder.Get());
	UTEST_EQUAL("A cancelled stroke restores the painted group", MeshComponent->GetMesh()->GetTriangleGroup(0), 1);
	UTEST_EQUAL("A cancelled stroke closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	// A cancel without a begin (missed hit test) must not close a transaction it never opened
	Tool->OnCancelStroke();
	UTEST_EQUAL("Cancelling outside a stroke opens or closes nothing", ContextTransactions.OpenTransactionCount, 0);

	// A stroke on a triangle label layer keeps its own change record; paint triangle 0 from one label to another
	const FName LabelLayerName("TestLabels");
	const FName OriginalLabel("Original");
	const FName PaintedLabel("Painted");
	MeshComponent->EditMesh([&LabelLayerName, &OriginalLabel](UE::Geometry::FDynamicMesh3& EditMesh)
	{
		UE::Geometry::FDynamicMeshTriangleLabelAttribute* const NewLabels = new UE::Geometry::FDynamicMeshTriangleLabelAttribute(&EditMesh);
		NewLabels->SetValue(0, OriginalLabel);
		EditMesh.Attributes()->AttachTriangleLabelAttribute(LabelLayerName, NewLabels);
	});
	UE::Geometry::FDynamicMeshTriangleLabelAttribute* const Labels = MeshComponent->GetMesh()->Attributes()->FindTriangleLabelAttribute(LabelLayerName);
	UTEST_NOT_NULL("The mesh has the label layer", Labels);
	Tool->LabelAdapter = MakeShared<UE::Geometry::FTriangleLabelAdapter>(MeshComponent->GetMesh(), Labels);
	Tool->ActiveLabelEditBuilder = MakeUnique<FDynamicMeshTriangleLabelEditBuilder>(Tool->LabelAdapter.Get());
	Tool->ActiveLabelEditBuilder->SaveTriangle(0, OriginalLabel, PaintedLabel);
	Labels->SetValue(0, PaintedLabel);
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());

	Tool->OnCancelStroke();
	UTEST_NULL("A cancelled label stroke discards its change record", Tool->ActiveLabelEditBuilder.Get());
	UTEST_EQUAL("A cancelled label stroke restores the painted label",
		MeshComponent->GetMesh()->Attributes()->FindTriangleLabelAttribute(LabelLayerName)->GetValue(0), OriginalLabel);
	UTEST_EQUAL("A cancelled label stroke closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVertexPaintToolCancelStrokeTest,
	"ModelingMode.MeshVertexPaintTool.CancelStrokeRevertsAndClosesTransaction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshVertexPaintToolCancelStrokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshModelingToolsTests::StrokeToolCancelTestLocals;

	FTestToolsContextQueries ContextQueries;
	FTestToolsContextTransactions ContextTransactions;
	UInteractiveToolsContext* const ToolsContext = NewObject<UInteractiveToolsContext>();
	ToolsContext->Initialize(&ContextQueries, &ContextTransactions);

	UMeshVertexPaintTool* const Tool = NewObject<UMeshVertexPaintTool>(ToolsContext->ToolManager);
	Tool->PrimaryBrushOp = MakeUnique<FTestBrushOp>();

	const FVector4f OriginalColor(1, 0, 0, 1);
	const FVector4f PaintedColor(0, 0, 1, 1);
	UDynamicMeshComponent* const MeshComponent = NewObject<UDynamicMeshComponent>();
	MeshComponent->SetMesh(MakeTriangleMesh(OriginalColor));
	Tool->DynamicMeshComponent = MeshComponent;

	// Replicate BeginChange's stroke bookkeeping, then paint color element 0
	Tool->ActiveChangeBuilder = MakeUnique<TIndexedValuesChangeBuilder<FVector4f, FMeshVertexColorPaintChange>>();
	Tool->ActiveChangeBuilder->BeginNewChange();
	Tool->ActiveChangeBuilder->UpdateValue(0, OriginalColor, PaintedColor);
	MeshComponent->EditMesh([&PaintedColor](UE::Geometry::FDynamicMesh3& EditMesh) { EditMesh.Attributes()->PrimaryColors()->SetElement(0, PaintedColor); });
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());
	ON_SCOPE_EXIT
	{
		Tool->LongTransactions.CloseAll(Tool->GetToolManager());
		ToolsContext->Shutdown();
	};

	Tool->OnCancelStroke();
	UTEST_NULL("A cancelled stroke discards its change record", Tool->ActiveChangeBuilder.Get());
	UTEST_EQUAL("A cancelled stroke restores the painted color", MeshComponent->GetMesh()->Attributes()->PrimaryColors()->GetElement(0), OriginalColor);
	UTEST_EQUAL("A cancelled stroke closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	// A cancel without a begin (missed hit test) must not close a transaction it never opened
	Tool->OnCancelStroke();
	UTEST_EQUAL("Cancelling outside a stroke opens or closes nothing", ContextTransactions.OpenTransactionCount, 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

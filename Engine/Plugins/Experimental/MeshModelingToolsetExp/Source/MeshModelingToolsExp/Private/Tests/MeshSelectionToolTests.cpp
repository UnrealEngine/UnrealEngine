// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "MeshSelectionTool.h"
#include "Misc/AutomationTest.h"
#include "ToolContextInterfaces.h"

// Test for UE-402414: a brush stroke that is terminated instead of released (lost mouse
// capture, tool shutdown mid-stroke) must discard its in-progress selection change so the
// next stroke does not assert in BeginChange.

namespace UE::MeshModelingToolsExpTests::MeshSelectionToolTestLocals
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

} // namespace UE::MeshModelingToolsExpTests::MeshSelectionToolTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshSelectionToolCancelDragTest,
	"ModelingMode.MeshSelectionTool.CancelDragDiscardsActiveChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshSelectionToolCancelDragTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshModelingToolsExpTests::MeshSelectionToolTestLocals;

	FTestToolsContextQueries ContextQueries;
	FTestToolsContextTransactions ContextTransactions;
	UInteractiveToolsContext* const ToolsContext = NewObject<UInteractiveToolsContext>();
	ToolsContext->Initialize(&ContextQueries, &ContextTransactions);

	// The tool's manager is its outer; full tool Setup (brush, target) is not needed to
	// drive the change-record state machine
	UMeshSelectionTool* const Tool = NewObject<UMeshSelectionTool>(ToolsContext->ToolManager);

	Tool->Selection = NewObject<UMeshSelectionSet>(Tool);

	// Replicate OnBeginDrag's change bookkeeping plus a partial stroke of three faces
	Tool->BeginChange(true);
	UTEST_NOT_NULL("A stroke opens a change record", Tool->ActiveSelectionChange);
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());
	const TArray<int32> StrokeFaces = { 1, 2, 3 };
	Tool->ActiveSelectionChange->Add(StrokeFaces);
	Tool->Selection->AddIndices(EMeshSelectionElementType::Face, StrokeFaces);

	// An interrupted stroke routes to OnCancelDrag instead of OnEndDrag; it must roll back
	// the applied selection, discard the change record, and close the long transaction
	Tool->OnCancelDrag();
	UTEST_NULL("A cancelled stroke discards its change record", Tool->ActiveSelectionChange);
	UTEST_EQUAL("A cancelled stroke rolls back the faces it selected", Tool->Selection->Faces.Num(), 0);
	UTEST_EQUAL("A cancelled stroke closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	// The next stroke can open a change cleanly (this used to assert)
	Tool->BeginChange(false);
	UTEST_NOT_NULL("The next stroke opens a change record", Tool->ActiveSelectionChange);
	Tool->CancelChange();

	// Cancelling with no stroke in progress is a no-op
	Tool->OnCancelDrag();
	UTEST_NULL("Cancelling outside a stroke leaves no change record", Tool->ActiveSelectionChange);

	ToolsContext->Shutdown();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

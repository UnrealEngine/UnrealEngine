// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SeamSculptTool.h"
#include "ToolContextInterfaces.h"

// Test for a UE-402414 follow-up: a seam-draw drag that is terminated instead of released
// must discard the in-progress path and close its long undo transaction.

namespace UE::MeshModelingToolsExpTests::SeamSculptToolTestLocals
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

} // namespace UE::MeshModelingToolsExpTests::SeamSculptToolTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSeamSculptToolCancelDragTest,
	"ModelingMode.SeamSculptTool.CancelDragDiscardsActivePath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSeamSculptToolCancelDragTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshModelingToolsExpTests::SeamSculptToolTestLocals;

	FTestToolsContextQueries ContextQueries;
	FTestToolsContextTransactions ContextTransactions;
	UInteractiveToolsContext* const ToolsContext = NewObject<UInteractiveToolsContext>();
	ToolsContext->Initialize(&ContextQueries, &ContextTransactions);

	USeamSculptTool* const Tool = NewObject<USeamSculptTool>(ToolsContext->ToolManager);

	// Replicate OnBeginDrag's path bookkeeping plus a partial path
	Tool->CaptureState = USeamSculptTool::EActiveCaptureState::DrawNewPath;
	Tool->CurDrawPath.Append({ 0, 1 });
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());
	ON_SCOPE_EXIT
	{
		Tool->LongTransactions.CloseAll(Tool->GetToolManager());
		ToolsContext->Shutdown();
	};

	Tool->OnCancelDrag();
	UTEST_EQUAL("A cancelled draw discards its path", Tool->CurDrawPath.Num(), 0);
	UTEST_TRUE("A cancelled draw resets the capture state", Tool->CaptureState == USeamSculptTool::EActiveCaptureState::NoState);
	UTEST_EQUAL("A cancelled draw closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	// Cancelling with no draw in progress is a no-op
	Tool->OnCancelDrag();
	UTEST_EQUAL("Cancelling outside a draw opens or closes nothing", ContextTransactions.OpenTransactionCount, 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

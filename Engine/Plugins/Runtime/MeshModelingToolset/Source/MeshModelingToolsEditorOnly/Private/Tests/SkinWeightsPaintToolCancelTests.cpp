// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SkeletalMesh/SkinWeightsPaintTool.h"
#include "ToolContextInterfaces.h"

// Test for a UE-402414 follow-up: a brush stroke that is terminated instead of released
// must roll back its weight edits, discard its change record and close its long undo transaction.

namespace UE::MeshModelingToolsEditorOnlyTests::SkinWeightsPaintToolTestLocals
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

} // namespace UE::MeshModelingToolsEditorOnlyTests::SkinWeightsPaintToolTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinWeightsPaintToolCancelDragTest,
	"ModelingMode.SkinWeightsPaintTool.CancelDragDiscardsActiveChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkinWeightsPaintToolCancelDragTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshModelingToolsEditorOnlyTests::SkinWeightsPaintToolTestLocals;

	FTestToolsContextQueries ContextQueries;
	FTestToolsContextTransactions ContextTransactions;
	UInteractiveToolsContext* const ToolsContext = NewObject<UInteractiveToolsContext>();
	ToolsContext->Initialize(&ContextQueries, &ContextTransactions);

	USkinWeightsPaintTool* const Tool = NewObject<USkinWeightsPaintTool>(ToolsContext->ToolManager);

	// One vertex fully weighted to bone 0 of two bones
	SkinPaintTool::VertexWeights OriginalWeights;
	OriginalWeights.Emplace(0, FVector::ZeroVector, 1.0f);
	Tool->Weights.PreChangeWeights = { OriginalWeights };
	Tool->Weights.CurrentWeights = { OriginalWeights };
	Tool->Weights.IsBoneWeighted = { true, false };
	Tool->PerColorUpdateVertexChangeTracker.Init(1);

	// Replicate OnBeginDrag's stroke bookkeeping, then paint most of the vertex's weight onto bone 1
	Tool->ActiveChange = MakeUnique<SkinPaintTool::FMeshSkinWeightsChange>(Tool->GetActiveSkinWeightProfileName(), 1);
	SkinPaintTool::FMultiBoneWeightEdits WeightEdits;
	WeightEdits.PerBoneWeightEdits.FindOrAdd(1).NewWeights.Add(0, 0.75f);
	Tool->ActiveChange->StoreMultipleWeightEdits(WeightEdits);
	SkinPaintTool::VertexWeights PaintedWeights;
	PaintedWeights.Emplace(0, FVector::ZeroVector, 0.25f);
	PaintedWeights.Emplace(1, FVector::ZeroVector, 0.75f);
	Tool->Weights.CurrentWeights[0] = PaintedWeights;
	Tool->Weights.IsBoneWeighted[1] = true;
	Tool->LongTransactions.Open(FText::FromString(TEXT("TestStroke")), Tool->GetToolManager());
	ON_SCOPE_EXIT
	{
		Tool->LongTransactions.CloseAll(Tool->GetToolManager());
		ToolsContext->Shutdown();
	};

	Tool->OnCancelDrag();
	UTEST_NULL("A cancelled stroke discards its change record", Tool->ActiveChange.Get());
	const SkinPaintTool::VertexWeights& RestoredWeights = Tool->Weights.CurrentWeights[0];
	UTEST_EQUAL("A cancelled stroke restores the vertex's influence count", RestoredWeights.Num(), 1);
	UTEST_EQUAL("A cancelled stroke restores the vertex's bone", RestoredWeights[0].BoneID, 0);
	UTEST_EQUAL("A cancelled stroke restores the vertex's weight", RestoredWeights[0].Weight, 1.0f);
	UTEST_EQUAL("A cancelled stroke leaves the pre-change weights matching", Tool->Weights.PreChangeWeights[0].Num(), 1);
	UTEST_FALSE("A cancelled stroke clears the weighted flag of the painted bone", Tool->Weights.IsBoneWeighted[1]);
	UTEST_EQUAL("A cancelled stroke closes its long transaction", ContextTransactions.OpenTransactionCount, 0);

	// Cancelling with no stroke in progress is a no-op
	Tool->OnCancelDrag();
	UTEST_EQUAL("Cancelling outside a stroke opens or closes nothing", ContextTransactions.OpenTransactionCount, 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

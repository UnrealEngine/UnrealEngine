// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DetailPoseEditorModel.h"
#include "DetailPoseModel.h"
#include "DetailPoseModelEditorActor.h"
#include "IPersonaToolkit.h"
#include "MLDeformerAsset.h"
#include "MLDeformerEditorToolkit.h"
#include "MLDeformerTestHelpers.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::DetailPoseModel::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDetailPosePreviewLifecycleTest, "MLDeformer.DetailPoseModel.PreviewLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FDetailPosePreviewLifecycleTest::RunTest(const FString& Parameters)
	{
		UMLDeformerAsset* Asset = NewObject<UMLDeformerAsset>(GetTransientPackage());
		FGCObjectScopeGuard AssetGuard(Asset);
		UDetailPoseModel* Model = NewObject<UDetailPoseModel>(Asset);
		Asset->SetModel(Model);
		Model->Init(Asset);
		UE::MLDeformer::FMLDeformerScopedEditor ScopedEditor(Asset);
		UE::MLDeformer::FMLDeformerEditorToolkit* Editor = ScopedEditor.Get();
		if (!Editor)
		{
			AddError(TEXT("Failed to open the Detail Pose editor."));
			return false;
		}
		UE::MLDeformer::FMLDeformerEditorModel* EditorModel = Editor->GetActiveModel();
		if (!EditorModel)
		{
			AddError(TEXT("Missing Detail Pose editor model."));
			return false;
		}
		for (int32 Repeat = 0; Repeat < 3; ++Repeat)
		{
			TestNotNull(TEXT("Detail pose preview exists"), EditorModel->FindEditorActor(ActorID_DetailPoseActor));
			EditorModel->ClearWorld();
			TestEqual(TEXT("Preview wrappers released"), EditorModel->GetEditorActors().Num(), 0);
			EditorModel->UpdateActorVisibility();
			EditorModel->CreateActors(Editor->GetPersonaToolkit()->GetPreviewScene());
		}
		return !HasAnyErrors();
	}
}

#endif

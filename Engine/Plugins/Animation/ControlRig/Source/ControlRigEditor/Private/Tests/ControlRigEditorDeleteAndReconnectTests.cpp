// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ControlRigAssetActions.h"
#include "ControlRigRuntimeAsset.h"
#include "Editor.h"
#include "EdGraph/RigVMEdGraph.h"
#include "Editor/ControlRigNewEditor.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Children.h"
#include "Layout/Geometry.h"
#include "Misc/AutomationTest.h"
#include "ObjectTools.h"
#include "RigVMFunctions/Math/RigVMFunction_MathFloat.h"
#include "RigVMModel/Nodes/RigVMRerouteNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMLink.h"
#include "RigVMModel/RigVMPin.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/ScopedTestTransactionBuffer.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"

namespace UE::ControlRigEditor::Tests::DeleteAndReconnect
{
	/** Opens the Runtime Asset (new) editor for a fresh, never saved Control Rig and deletes it again on destruction. */
	struct FScopedRuntimeAssetEditor
	{
		/** Constructed first so the asset is created, and every transaction recorded, in a private buffer instead of the user's undo history. */
		FScopedTestTransactionBuffer TestTransactions;
		UControlRigRuntimeAsset* Asset = nullptr;
		TSharedPtr<FControlRigEditor> Editor;

		FScopedRuntimeAssetEditor()
		{
			if (!TestTransactions.IsActive())
			{
				return;
			}

			Asset = FControlRigAssetActions::CreateNewControlRigAsset(TEXT("/Game/Developers/ControlRigEditorTests/ControlRigDeleteAndReconnectTest"), false);
			if (Asset == nullptr)
			{
				return;
			}

			UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			AssetEditorSubsystem->OpenEditorForAsset(Asset);
			if (IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(Asset, false))
			{
				FWorkflowCentricApplication* App = static_cast<FWorkflowCentricApplication*>(EditorInstance);
				if (!App->IsBlueprintEditor())
				{
					Editor = StaticCastSharedPtr<FControlRigEditor>(App->AsShared().ToSharedPtr());
				}
			}
		}

		~FScopedRuntimeAssetEditor()
		{
			Editor.Reset();
			if (Asset != nullptr)
			{
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(Asset);
				Asset->GetPackage()->SetDirtyFlag(false);
				// Discard the private buffer, which holds the delete's transaction, before deleting the asset so nothing still references it.
				TestTransactions.Release();
				ObjectTools::DeleteObjectsUnchecked({ Asset });
			}
		}
	};

	/** Sends a key press to the graph panel the same way Slate routes it when the panel has keyboard focus. */
	static bool PressKeyInGraphEditor(const TSharedRef<SGraphEditor>& InGraphEditor, const FKey& InKey, const FModifierKeysState& InModifierKeys)
	{
		// SGraphEditor wraps an SBox holding SGraphEditorImpl, which owns the command list built from AdditionalCommands.
		FChildren* WrapperChildren = InGraphEditor->GetChildren();
		if (WrapperChildren == nullptr || WrapperChildren->Num() == 0)
		{
			return false;
		}
		FChildren* BoxChildren = WrapperChildren->GetChildAt(0)->GetChildren();
		if (BoxChildren == nullptr || BoxChildren->Num() == 0)
		{
			return false;
		}

		const FKeyEvent KeyEvent(InKey, InModifierKeys, 0, false, 0, 0);
		return BoxChildren->GetChildAt(0)->OnKeyDown(FGeometry(), KeyEvent).IsEventHandled();
	}

	enum class EMiddleNode : uint8
	{
		Reroute,
		UnitNode
	};

	/**
	 * Links Source.Result -> Middle -> Target.A, selects the middle node, presses InKey (with Shift if bShiftDown) in the
	 * Runtime Asset editor's graph panel and checks that the middle node is gone, and that Source.Result -> Target.A
	 * is linked exactly when Shift was held.
	 */
	static void RunDeleteSelectedNode(FAutomationTestBase& InTest, const FKey& InKey, const bool bShiftDown, const EMiddleNode InMiddleNode)
	{
		// Plain Delete reads the live Shift state rather than the key event's, so a physically held Shift would relink.
		if (!bShiftDown && FSlateApplication::Get().GetModifierKeys().IsShiftDown())
		{
			InTest.AddWarning(TEXT("Skipped: Shift is physically held, and plain Delete reads the live Shift state."));
			return;
		}

		FScopedRuntimeAssetEditor ScopedEditor;
		if (!InTest.TestTrue(TEXT("Test transaction buffer installed"), ScopedEditor.TestTransactions.IsActive())
			|| !InTest.TestNotNull(TEXT("Runtime Asset Control Rig was created"), ScopedEditor.Asset)
			|| !InTest.TestTrue(TEXT("Runtime Asset editor (FRigVMNewEditor) opened"), ScopedEditor.Editor.IsValid()))
		{
			return;
		}

		const TSharedPtr<FControlRigEditor>& Editor = ScopedEditor.Editor;
		const TSharedPtr<SGraphEditor> GraphEditor = StaticCastSharedPtr<IRigVMEditor>(Editor)->GetFocusedGraphEditor().Pin();
		URigVMController* Controller = Editor->GetFocusedController();
		if (!InTest.TestTrue(TEXT("Editor has a focused graph panel"), GraphEditor.IsValid())
			|| !InTest.TestNotNull(TEXT("Editor has a focused controller"), Controller))
		{
			return;
		}

		URigVMUnitNode* SourceNode = Controller->AddUnitNode(FRigVMFunction_MathFloatAdd::StaticStruct(), TEXT("Execute"), FVector2D(0.0, 0.0), TEXT("Source"), false);
		URigVMUnitNode* TargetNode = Controller->AddUnitNode(FRigVMFunction_MathFloatAdd::StaticStruct(), TEXT("Execute"), FVector2D(600.0, 0.0), TEXT("Target"), false);
		if (!InTest.TestNotNull(TEXT("Source node added"), SourceNode) || !InTest.TestNotNull(TEXT("Target node added"), TargetNode))
		{
			return;
		}

		const FString SourceResultPath = SourceNode->FindPin(TEXT("Result"))->GetPinPath();
		const FString TargetInputPath = TargetNode->FindPin(TEXT("A"))->GetPinPath();

		URigVMNode* MiddleNode = nullptr;
		if (InMiddleNode == EMiddleNode::Reroute)
		{
			if (!InTest.TestTrue(TEXT("Source -> Target linked"), Controller->AddLink(SourceResultPath, TargetInputPath, false)))
			{
				return;
			}
			URigVMLink* Link = Controller->GetGraph()->FindLink(URigVMLink::GetPinPathRepresentation(SourceResultPath, TargetInputPath));
			if (!InTest.TestNotNull(TEXT("Source -> Target link found"), Link))
			{
				return;
			}
			MiddleNode = Controller->AddRerouteNodeOnLink(Link, FVector2D(300.0, 0.0), TEXT("Middle"), false);
		}
		else
		{
			MiddleNode = Controller->AddUnitNode(FRigVMFunction_MathFloatAdd::StaticStruct(), TEXT("Execute"), FVector2D(300.0, 0.0), TEXT("Middle"), false);
			if (MiddleNode != nullptr)
			{
				Controller->AddLink(SourceResultPath, MiddleNode->FindPin(TEXT("A"))->GetPinPath(), false);
				Controller->AddLink(MiddleNode->FindPin(TEXT("Result"))->GetPinPath(), TargetInputPath, false);
			}
		}
		if (!InTest.TestNotNull(TEXT("Middle node added"), MiddleNode))
		{
			return;
		}

		const FName MiddleNodeName = MiddleNode->GetFName();
		InTest.TestEqual(TEXT("Middle node has a link in and a link out before the key press"), MiddleNode->GetLinks().Num(), 2);
		InTest.TestFalse(TEXT("Source is not linked straight to Target before the key press"), SourceNode->FindPin(TEXT("Result"))->IsLinkedTo(TargetNode->FindPin(TEXT("A"))));

		// Select in the graph panel, as a click would; the panel selection is what DeleteSelectedNodes reads.
		URigVMEdGraph* EdGraph = Cast<URigVMEdGraph>(GraphEditor->GetCurrentGraph());
		UEdGraphNode* MiddleEdNode = EdGraph ? EdGraph->FindNodeForModelNodeName(MiddleNodeName) : nullptr;
		if (!InTest.TestNotNull(TEXT("Middle node is shown in the graph panel"), MiddleEdNode))
		{
			return;
		}
		GraphEditor->ClearSelectionSet();
		GraphEditor->SetNodeSelection(MiddleEdNode, true);
		if (!InTest.TestEqual(TEXT("Only the middle node is selected in the graph panel"), GraphEditor->GetSelectedNodes().Num(), 1))
		{
			return;
		}

		const FModifierKeysState ModifierKeys(bShiftDown, false, false, false, false, false, false, false, false);
		const FString Chord = FString::Printf(TEXT("%s%s"), bShiftDown ? TEXT("Shift+") : TEXT(""), *InKey.ToString());
		InTest.TestTrue(FString::Printf(TEXT("%s is handled by the graph panel"), *Chord), PressKeyInGraphEditor(GraphEditor.ToSharedRef(), InKey, ModifierKeys));

		InTest.TestNull(TEXT("Middle node was deleted"), Controller->GetGraph()->FindNodeByName(MiddleNodeName));
		const URigVMPin* SourceResultPin = Controller->GetGraph()->FindPin(SourceResultPath);
		const URigVMPin* TargetInputPin = Controller->GetGraph()->FindPin(TargetInputPath);
		if (InTest.TestNotNull(TEXT("Source.Result still exists"), SourceResultPin) && InTest.TestNotNull(TEXT("Target.A still exists"), TargetInputPin))
		{
			InTest.TestEqual(FString::Printf(TEXT("Source.Result is reconnected to Target.A after %s"), *Chord), SourceResultPin->IsLinkedTo(TargetInputPin), bShiftDown);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FControlRigEditorRuntimeAssetShiftDeleteRerouteTest,
	"ControlRig.Editor.RuntimeAsset.DeleteAndReconnect.ShiftDeleteReroute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigEditorRuntimeAssetShiftDeleteRerouteTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::DeleteAndReconnect;
	RunDeleteSelectedNode(*this, EKeys::Delete, true, EMiddleNode::Reroute);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FControlRigEditorRuntimeAssetShiftDeleteUnitNodeTest,
	"ControlRig.Editor.RuntimeAsset.DeleteAndReconnect.ShiftDeleteUnitNode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigEditorRuntimeAssetShiftDeleteUnitNodeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::DeleteAndReconnect;
	RunDeleteSelectedNode(*this, EKeys::Delete, true, EMiddleNode::UnitNode);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FControlRigEditorRuntimeAssetShiftBackSpaceRerouteTest,
	"ControlRig.Editor.RuntimeAsset.DeleteAndReconnect.ShiftBackSpaceReroute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigEditorRuntimeAssetShiftBackSpaceRerouteTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::DeleteAndReconnect;
	RunDeleteSelectedNode(*this, EKeys::BackSpace, true, EMiddleNode::Reroute);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FControlRigEditorRuntimeAssetPlainDeleteDoesNotReconnectTest,
	"ControlRig.Editor.RuntimeAsset.DeleteAndReconnect.PlainDeleteDoesNotReconnect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigEditorRuntimeAssetPlainDeleteDoesNotReconnectTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests::DeleteAndReconnect;
	RunDeleteSelectedNode(*this, EKeys::Delete, false, EMiddleNode::Reroute);
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS

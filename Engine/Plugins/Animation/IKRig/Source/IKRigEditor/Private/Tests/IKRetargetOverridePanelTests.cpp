// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "StructUtils/PropertyBag.h"
#include "Types/SlateAttributeMetaData.h"
#include "UObject/Package.h"
#include "Widgets/SWidget.h"

#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetOverrides.h"
#include "Retargeter/RetargetOps/PinBoneOp.h"
#include "RigEditor/IKRigStructViewer.h"

// These tests build the rows of the IK Retargeter's override set panel the way the editor does (an override set shown through a
// UIKRigStructViewer, laid out by FRetargetOverrideCustomization), without opening a window, and check what the rows show and allow.

namespace UE::IKRigEditor::Tests::OverridePanel
{
	// the first node with the given name, searching the whole tree depth first
	TSharedPtr<IDetailTreeNode> FindNode(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, const FName Name)
	{
		for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
		{
			if (Node->GetNodeName() == Name)
			{
				return Node;
			}

			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node->GetChildren(Children);
			if (TSharedPtr<IDetailTreeNode> Found = FindNode(Children, Name))
			{
				return Found;
			}
		}
		return nullptr;
	}

	// the direct child of the node with the given name
	TSharedPtr<IDetailTreeNode> FindChild(const TSharedPtr<IDetailTreeNode>& Parent, const FName Name)
	{
		if (!Parent.IsValid())
		{
			return nullptr;
		}

		TArray<TSharedRef<IDetailTreeNode>> Children;
		Parent->GetChildren(Children);
		for (const TSharedRef<IDetailTreeNode>& Child : Children)
		{
			if (Child->GetNodeName() == Name)
			{
				return Child;
			}
		}
		return nullptr;
	}

	// whether the row's value widget can be edited (false if the row has no value widget)
	bool IsValueEnabled(const TSharedPtr<IDetailTreeNode>& Node)
	{
		if (!Node.IsValid())
		{
			return false;
		}
		const FNodeWidgets Widgets = Node->CreateNodeWidgets();
		if (!Widgets.ValueWidget.IsValid())
		{
			return false;
		}
		// bound attributes are cached and refreshed when a widget is painted; nothing is painted here, so refresh them now
		FSlateAttributeMetaData::UpdateAllAttributes(*Widgets.ValueWidget, FSlateAttributeMetaData::EInvalidationPermission::AllowInvalidation);
		return Widgets.ValueWidget->IsEnabled();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargetOverridePanelTransformTest, "Animation.IKRig.RetargetEditor.OverridePanel.TransformOverridesShowTheirValues", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargetOverridePanelTransformTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests::OverridePanel;

	// a retargeter with a Pin Bones op and an override set that overrides its Global Offset (a transform) and Copy Translation (a bool)
	UIKRetargeter* Retargeter = NewObject<UIKRetargeter>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UIKRetargeter::StaticClass(), TEXT("OverridePanelTest")), RF_Transient);
	UIKRetargeterController* Controller = UIKRetargeterController::GetController(Retargeter);
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	const int32 OpIndex = Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct());
	if (!TestTrue(TEXT("The Pin Bones op was added"), OpIndex != INDEX_NONE))
	{
		return false;
	}
	const FName OpName = Controller->GetOpName(OpIndex);
	const FName SetName = Controller->AddNewRetargetOverrideSet(TEXT("Offsets"));
	const FString TransformPath = TEXT("GlobalOffset");
	const FString BoolPath = TEXT("bCopyTranslation");
	TestTrue(TEXT("The transform override was added"), Controller->AddPropertyOverrideToOp(SetName, OpName, TransformPath));
	TestTrue(TEXT("The bool override was added"), Controller->AddPropertyOverrideToOp(SetName, OpName, BoolPath));

	// show the set the way the override set panel does
	UIKRigStructViewer* StructViewer = NewObject<UIKRigStructViewer>(GetTransientPackage(), NAME_None, RF_Transient);
	FIKRigStructToView StructToView;
	StructToView.Type = FRetargetOverrideSet::StaticStruct();
	StructToView.MemoryProvider = [Controller, SetName]() -> uint8*
	{
		return reinterpret_cast<uint8*>(Controller->FindOverrideSet(SetName));
	};
	StructToView.Owner = Retargeter;
	StructToView.UniqueName = SetName;
	StructViewer->SetStructToView(StructToView);

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	RowGenerator->SetObjects({ StructViewer });
	const TArray<TSharedRef<IDetailTreeNode>>& RootNodes = RowGenerator->GetRootTreeNodes();

	// the transform override lists its values under it
	const TSharedPtr<IDetailTreeNode> TransformNode = FindNode(RootNodes, FName(*TransformPath));
	if (!TestTrue(TEXT("The panel has a row for the transform override"), TransformNode.IsValid()))
	{
		return false;
	}
	const TSharedPtr<IDetailTreeNode> LocationNode = FindChild(TransformNode, TEXT("Translation"));
	const TSharedPtr<IDetailTreeNode> RotationNode = FindChild(TransformNode, TEXT("Rotation"));
	const TSharedPtr<IDetailTreeNode> ScaleNode = FindChild(TransformNode, TEXT("Scale3D"));
	TestTrue(TEXT("The transform override shows its Location"), LocationNode.IsValid());
	TestTrue(TEXT("The transform override shows its Rotation"), RotationNode.IsValid());
	TestTrue(TEXT("The transform override shows its Scale"), ScaleNode.IsValid());
	if (!LocationNode.IsValid() || !RotationNode.IsValid() || !ScaleNode.IsValid())
	{
		return false;
	}

	// other overrides keep their single row with the value in it
	const TSharedPtr<IDetailTreeNode> BoolNode = FindNode(RootNodes, FName(*BoolPath));
	if (TestTrue(TEXT("The panel has a row for the bool override"), BoolNode.IsValid()))
	{
		TArray<TSharedRef<IDetailTreeNode>> BoolChildren;
		BoolNode->GetChildren(BoolChildren);
		TestEqual(TEXT("The bool override is a single row"), BoolChildren.Num(), 0);
		TestTrue(TEXT("The bool override's value can be edited"), IsValueEnabled(BoolNode));
	}

	// editing the Location in the panel stores it in the override
	TestTrue(TEXT("The Location can be edited while the override is not bound"), IsValueEnabled(LocationNode));
	TestTrue(TEXT("The Rotation can be edited while the override is not bound"), IsValueEnabled(RotationNode));
	TestTrue(TEXT("The Scale can be edited while the override is not bound"), IsValueEnabled(ScaleNode));
	const TSharedPtr<IPropertyHandle> LocationHandle = LocationNode->CreatePropertyHandle();
	if (TestTrue(TEXT("The Location row has a property handle"), LocationHandle.IsValid()))
	{
		TestEqual(TEXT("The Location is set through the panel"), LocationHandle->SetValue(FVector(12.0, 34.0, 56.0)), FPropertyAccess::Success);
		FTransform Stored = FTransform::Identity;
		const FString StoredText = Controller->GetPropertyOverrideValue(SetName, OpName, TransformPath);
		TBaseStructure<FTransform>::Get()->ImportText(*StoredText, &Stored, nullptr, PPF_None, nullptr, TBaseStructure<FTransform>::Get()->GetName());
		TestEqual(TEXT("The override stores the Location edited in the panel"), Stored.GetTranslation(), FVector(12.0, 34.0, 56.0));
	}

	// bound to a variable, the values can no longer be edited, like any other bound override
	const FName VariableName = Controller->AddNewVariable(TEXT("PinOffset"));
	TestTrue(TEXT("The variable holds a transform"), Controller->SetVariableValueType(VariableName, EPropertyBagPropertyType::Struct, TBaseStructure<FTransform>::Get()));
	TestTrue(TEXT("The transform override was bound to the variable"), Controller->BindPropertyOverrideToVariable(VariableName, SetName, OpName, TransformPath));
	TestFalse(TEXT("The Location cannot be edited while the override is bound"), IsValueEnabled(LocationNode));
	TestFalse(TEXT("The Rotation cannot be edited while the override is bound"), IsValueEnabled(RotationNode));
	TestFalse(TEXT("The Scale cannot be edited while the override is bound"), IsValueEnabled(ScaleNode));

	// unbound again, they can
	TestTrue(TEXT("The binding was cleared"), Controller->ClearPropertyOverrideBinding(SetName, OpName, TransformPath));
	TestTrue(TEXT("The Location can be edited again once unbound"), IsValueEnabled(LocationNode));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

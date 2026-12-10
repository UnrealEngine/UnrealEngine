// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DetailTreeNode.h"
#include "Editor/PropertyEditorTestObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "PropertyHandle.h"
#include "PropertyNode.h"
#include "ReflectedArrayDataSource.h"
#include "SDetailsView.h"
#include "SVirtualArrayView.h"
#include "UObject/UnrealType.h"

namespace UE::PropertyEditor::Tests::VirtualArray
{
	const FName ArrayCategoryName("ArraysOfProperties");
	/** Opted in with meta=(ContainerView="Table"). */
	const FName ArrayPropertyName("IntProperty32TableArray");
	const FName StringArrayPropertyName("StringPropertyTableArray");
	const FName NameArrayPropertyName("NamePropertyTableArray");
	const FName ObjectArrayPropertyName("ObjectPropertyTableArray");

	/** Same element type without the metadata. */
	const FName UntaggedArrayPropertyName("IntProperty32Array");

	/** Matches the default threshold so the tests do not depend on local console settings. */
	constexpr int32 VirtualArrayThreshold = 512;

	/** Forces the element threshold for the duration of a test and restores the previous value afterwards. */
	class FScopedVirtualArrayThreshold
	{
	public:
		FScopedVirtualArrayThreshold()
			: ConsoleVariable(IConsoleManager::Get().FindConsoleVariable(TEXT("PropertyEditor.VirtualArrayThreshold")))
		{
			if (ConsoleVariable)
			{
				PreviousValue = ConsoleVariable->GetInt();
				ConsoleVariable->Set(VirtualArrayThreshold, ECVF_SetByCode);
			}
		}

		~FScopedVirtualArrayThreshold()
		{
			if (ConsoleVariable)
			{
				ConsoleVariable->Set(PreviousValue, ECVF_SetByCode);
			}
		}

		bool IsValid() const
		{
			return ConsoleVariable != nullptr;
		}

	private:
		IConsoleVariable* ConsoleVariable = nullptr;
		int32 PreviousValue = 0;
	};

	TSharedRef<SDetailsView> CreateDetailsView(UObject* InObject)
	{
		FDetailsViewArgs Args;
		Args.bAllowSearch = false;
		Args.bShowOptions = false;
		TSharedRef<SDetailsView> View = SNew(SDetailsView, Args);
		View->SetObject(InObject);
		return View;
	}

	void SetArrayNum(UObject* InObject, int32 InNum, FName InArrayPropertyName = ArrayPropertyName)
	{
		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(InObject->GetClass(), InArrayPropertyName);
		check(ArrayProperty);
		FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(InObject));
		ArrayHelper.Resize(InNum);
	}

	TArray<int32>& GetIntArray(UObject* InObject, FName InArrayPropertyName = ArrayPropertyName)
	{
		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(InObject->GetClass(), InArrayPropertyName);
		check(ArrayProperty && ArrayProperty->Inner->IsA<FIntProperty>());
		return *ArrayProperty->ContainerPtrToValuePtr<TArray<int32>>(InObject);
	}

	TArray<FString>& GetStringArray(UObject* InObject, FName InArrayPropertyName = StringArrayPropertyName)
	{
		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(InObject->GetClass(), InArrayPropertyName);
		check(ArrayProperty && ArrayProperty->Inner->IsA<FStrProperty>());
		return *ArrayProperty->ContainerPtrToValuePtr<TArray<FString>>(InObject);
	}

	TArray<FName>& GetNameArray(UObject* InObject, FName InArrayPropertyName = NameArrayPropertyName)
	{
		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(InObject->GetClass(), InArrayPropertyName);
		check(ArrayProperty && ArrayProperty->Inner->IsA<FNameProperty>());
		return *ArrayProperty->ContainerPtrToValuePtr<TArray<FName>>(InObject);
	}

	TArray<TObjectPtr<UObject>>& GetObjectArray(UObject* InObject, FName InArrayPropertyName = ObjectArrayPropertyName)
	{
		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(InObject->GetClass(), InArrayPropertyName);
		check(ArrayProperty && ArrayProperty->Inner->IsA<FObjectPropertyBase>());
		return *ArrayProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UObject>>>(InObject);
	}

	FString BuildFormattedArrayString(const TArray<FString>& InValues)
	{
		FString Result = TEXT("(");

		for (int32 Index = 0; Index < InValues.Num(); ++Index)
		{
			if (Index > 0)
			{
				Result += TEXT(",");
			}

			Result += FString::Printf(TEXT("\"%s\""), *InValues[Index]);
		}

		Result += TEXT(")");
		return Result;
	}

	TSharedPtr<FDetailTreeNode> FindArrayTreeNode(
		SDetailsView& InView,
		FName InArrayPropertyName = ArrayPropertyName,
		FName InCategoryName = ArrayCategoryName)
	{
		TArray<TWeakPtr<FDetailTreeNode>> HeadNodes;
		InView.GetHeadNodes(HeadNodes);

		for (const TWeakPtr<FDetailTreeNode>& WeakHeadNode : HeadNodes)
		{
			const TSharedPtr<FDetailTreeNode> HeadNode = WeakHeadNode.Pin();
			if (!HeadNode.IsValid() || HeadNode->GetNodeName() != InCategoryName)
			{
				continue;
			}

			FDetailNodeList Children;
			HeadNode->GetChildren(Children, /*bInIgnoreVisibility*/true);

			for (const TSharedRef<FDetailTreeNode>& Child : Children)
			{
				if (Child->GetNodeName() == InArrayPropertyName)
				{
					return Child;
				}
			}
		}

		return nullptr;
	}

	int32 GetNumTreeChildren(FDetailTreeNode& InNode)
	{
		FDetailNodeList Children;
		InNode.GetChildren(Children, /*bInIgnoreVisibility*/true);
		return Children.Num();
	}

	/** Validates like a details view tick, skipping the one time notice that follows any rebuild of the children. */
	EPropertyDataValidationResult ValidateArrayNode(FPropertyNode& InArrayNode)
	{
		EPropertyDataValidationResult Result = InArrayNode.EnsureDataIsValid();
		if (Result == EPropertyDataValidationResult::ChildrenRebuilt)
		{
			Result = InArrayNode.EnsureDataIsValid();
		}

		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_InstanceComponentsActivateVirtualization,
	"Editor.PropertyEditor.DetailsView.VirtualArray.InstanceComponentsActivateVirtualization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_InstanceComponentsActivateVirtualization::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	UActorComponent* Components[] =
	{
		NewObject<UInstancedSkinnedMeshComponent>(),
		NewObject<UInstancedStaticMeshComponent>(),
	};

	for (UActorComponent* Component : Components)
	{
		const FName PropertyName = Component->IsA<UInstancedSkinnedMeshComponent>()
			? FName(TEXT("InstanceData"))
			: FName(TEXT("PerInstanceSMData"));
		SetArrayNum(Component, VirtualArrayThreshold + 1, PropertyName);

		TSharedRef<SDetailsView> View = CreateDetailsView(Component);
		const FName CategoryName(TEXT("Instances"));
		TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, PropertyName, CategoryName);
		TSharedPtr<FPropertyNode> ArrayNode = ArrayTreeNode.IsValid() ? ArrayTreeNode->GetPropertyNode() : nullptr;
		if (!TestNotNull(*Component->GetClass()->GetName(), ArrayNode.Get()))
		{
			return false;
		}

		TestTrue(TEXT("Instance array activates virtualization"), ArrayNode->AreArrayElementsVirtualized());
		TestEqual(TEXT("Instance array builds no element nodes"), ArrayNode->GetNumChildNodes(), 0);
		TestEqual(TEXT("Instance count remains available"), ArrayNode->GetNumContainerElements(), VirtualArrayThreshold + 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_LargeArrayBuildsNoElementNodes,
	"Editor.PropertyEditor.DetailsView.VirtualArray.LargeArrayBuildsNoElementNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_LargeArrayBuildsNoElementNodes::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	constexpr int32 NumElements = 1000;

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	SetArrayNum(TestObject, NumElements);

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View);
	if (!TestNotNull(TEXT("Array row found"), ArrayTreeNode.Get()))
	{
		return false;
	}

	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode->GetPropertyNode();
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	TestTrue(TEXT("Array elements are virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("No element nodes are built"), ArrayPropertyNode->GetNumChildNodes(), 0);
	TestEqual(TEXT("Element count is read from the live array"), ArrayPropertyNode->GetNumContainerElements(), NumElements);
	TestEqual(TEXT("A single row stands in for the elements"), GetNumTreeChildren(*ArrayTreeNode), 1);
	TestTrue(TEXT("Validation does not report a size mismatch"), ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);

	TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode->CreatePropertyHandle();
	TSharedPtr<IPropertyHandleArray> ArrayHandleArray = ArrayHandle.IsValid() ? ArrayHandle->AsArray() : nullptr;
	if (!TestNotNull(TEXT("Array handle found"), ArrayHandleArray.Get()))
	{
		return false;
	}

	uint32 NumHandleElements = 0;
	ArrayHandleArray->GetNumElements(NumHandleElements);
	TestEqual(TEXT("Handle reports the real element count"), static_cast<int32>(NumHandleElements), NumElements);
	uint32 NumHandleChildren = 0;
	ArrayHandle->GetNumChildren(NumHandleChildren);
	TestEqual(TEXT("Handle reports no children"), static_cast<int32>(NumHandleChildren), 0);

	// Addressing elements must never build a node per element, since that is the stall the table avoids.
	TestFalse(TEXT("Element handle is invalid"), ArrayHandleArray->GetElement(10)->IsValidHandle());
	TestFalse(TEXT("Child handle is null"), ArrayHandle->GetChildHandle(10).IsValid());
	TestTrue(TEXT("Deleting an element fails"), ArrayHandleArray->DeleteItem(10) == FPropertyAccess::Fail);
	TestTrue(TEXT("Moving an element fails"), ArrayHandleArray->MoveElementTo(10, 20) == FPropertyAccess::Fail);
	TestTrue(TEXT("Element access keeps the array virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("Element access builds no element nodes"), ArrayPropertyNode->GetNumChildNodes(), 0);
	TestEqual(TEXT("Array keeps its elements"), ArrayPropertyNode->GetNumContainerElements(), NumElements);

	// Adding works on the array itself, so the header button keeps working without element nodes.
	TestTrue(TEXT("Adding an element succeeds"), ArrayHandleArray->AddItem() == FPropertyAccess::Success);
	TestEqual(TEXT("Added element is counted"), ArrayPropertyNode->GetNumContainerElements(), NumElements + 1);
	TestTrue(TEXT("Adding keeps the array virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("Adding builds no element nodes"), ArrayPropertyNode->GetNumChildNodes(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_CellsFollowReorderWithoutRebuild,
	"Editor.PropertyEditor.DetailsView.VirtualArray.CellsFollowReorderWithoutRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_CellsFollowReorderWithoutRebuild::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	constexpr int32 NumElements = VirtualArrayThreshold + 1;

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TArray<int32>& TableArray = GetIntArray(TestObject);
	TableArray.SetNum(NumElements);
	for (int32 Index = 0; Index < NumElements; ++Index)
	{
		TableArray[Index] = Index;
	}

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View);
	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode.IsValid() ? ArrayTreeNode->GetPropertyNode() : nullptr;
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	const FName ValueColumnId("Value");
	const FReflectedArrayDataSource DataSource(ArrayPropertyNode.ToSharedRef());
	TestEqual(TEXT("Row 0 shows element 0"), DataSource.GetCellCopyText(0, ValueColumnId), FString(TEXT("0")));
	TestEqual(TEXT("Row 1 shows element 1"), DataSource.GetCellCopyText(1, ValueColumnId), FString(TEXT("1")));

	// Rows are indices and cells read the live array, so a reorder shows up without any structural change.
	TableArray.Swap(0, 1);
	TestEqual(TEXT("Row 0 shows the swapped element"), DataSource.GetCellCopyText(0, ValueColumnId), FString(TEXT("1")));
	TestEqual(TEXT("Row 1 shows the swapped element"), DataSource.GetCellCopyText(1, ValueColumnId), FString(TEXT("0")));
	TestTrue(TEXT("A reorder needs no rebuild"), ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_SmallArrayBuildsElementNodes,
	"Editor.PropertyEditor.DetailsView.VirtualArray.SmallArrayBuildsElementNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_SmallArrayBuildsElementNodes::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	constexpr int32 NumElements = 3;

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	SetArrayNum(TestObject, NumElements);

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View);
	if (!TestNotNull(TEXT("Array row found"), ArrayTreeNode.Get()))
	{
		return false;
	}

	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode->GetPropertyNode();
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	TestFalse(TEXT("Array elements are not virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("A node is built per element"), ArrayPropertyNode->GetNumChildNodes(), NumElements);
	TestEqual(TEXT("A row is built per element"), GetNumTreeChildren(*ArrayTreeNode), NumElements);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_UntaggedLargeArrayBuildsElementNodes,
	"Editor.PropertyEditor.DetailsView.VirtualArray.UntaggedLargeArrayBuildsElementNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_UntaggedLargeArrayBuildsElementNodes::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	constexpr int32 NumElements = VirtualArrayThreshold + 1;

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	SetArrayNum(TestObject, NumElements, UntaggedArrayPropertyName);

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, UntaggedArrayPropertyName);
	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode.IsValid() ? ArrayTreeNode->GetPropertyNode() : nullptr;
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	// Without the metadata the array keeps editable rows however large it is.
	TestFalse(TEXT("Array elements are not virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("A node is built per element"), ArrayPropertyNode->GetNumChildNodes(), NumElements);
	TestEqual(TEXT("A row is built per element"), GetNumTreeChildren(*ArrayTreeNode), NumElements);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_FollowsThresholdCrossings,
	"Editor.PropertyEditor.DetailsView.VirtualArray.FollowsThresholdCrossings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_FollowsThresholdCrossings::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	SetArrayNum(TestObject, 3);

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View);
	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode.IsValid() ? ArrayTreeNode->GetPropertyNode() : nullptr;
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	SetArrayNum(TestObject, VirtualArrayThreshold + 1);
	TestTrue(TEXT("Growing past the threshold rebuilds"), ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::ArraySizeChanged);
	TestTrue(TEXT("Grown array is virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("Grown array has no element nodes"), ArrayPropertyNode->GetNumChildNodes(), 0);

	SetArrayNum(TestObject, VirtualArrayThreshold + 100);
	TestTrue(TEXT("Size changes above the threshold need no rebuild"), ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);

	SetArrayNum(TestObject, 3);
	TestTrue(TEXT("Shrinking below the threshold rebuilds"), ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::ArraySizeChanged);
	TestFalse(TEXT("Shrunk array is not virtualized"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("Shrunk array has a node per element"), ArrayPropertyNode->GetNumChildNodes(), 3);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_FilterClearingPreservesVirtualization,
	"Editor.PropertyEditor.DetailsView.VirtualArray.FilterClearingPreservesVirtualization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_FilterClearingPreservesVirtualization::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	SetArrayNum(TestObject, VirtualArrayThreshold + 1);

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View);
	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode.IsValid() ? ArrayTreeNode->GetPropertyNode() : nullptr;
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	const bool bMarkCollapsedWhileFiltered = true;
	ArrayPropertyNode->SetNodeFlags(EPropertyNodeFlags::CollapsedWhileFiltered, bMarkCollapsedWhileFiltered);

	TArray<FString> NoFilterStrings;
	ArrayPropertyNode->FilterNodes(NoFilterStrings);

	TestFalse(TEXT("Clearing the filter clears the collapsed state"), ArrayPropertyNode->HasNodeFlags(EPropertyNodeFlags::CollapsedWhileFiltered));
	TestTrue(TEXT("Clearing the filter preserves virtualization"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("Clearing the filter keeps element nodes absent"), ArrayPropertyNode->GetNumChildNodes(), 0);
	TestTrue(TEXT("Validation remains stable after clearing the filter"), ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);

	UPropertyEditorTestObject* SmallArrayTestObject = NewObject<UPropertyEditorTestObject>();
	SetArrayNum(SmallArrayTestObject, 3);

	TSharedRef<SDetailsView> SmallArrayView = CreateDetailsView(SmallArrayTestObject);
	TSharedPtr<FDetailTreeNode> SmallArrayTreeNode = FindArrayTreeNode(*SmallArrayView);
	TSharedPtr<FPropertyNode> SmallArrayPropertyNode = SmallArrayTreeNode.IsValid()
		? SmallArrayTreeNode->GetPropertyNode()
		: nullptr;
	if (!TestNotNull(TEXT("Small array property node found"), SmallArrayPropertyNode.Get()))
	{
		return false;
	}

	const bool bMarkSmallArrayCollapsedWhileFiltered = true;
	SmallArrayPropertyNode->SetNodeFlags(
		EPropertyNodeFlags::CollapsedWhileFiltered,
		bMarkSmallArrayCollapsedWhileFiltered);
	TestFalse(
		TEXT("Collapse state does not mark a small array virtualized"),
		SmallArrayPropertyNode->AreArrayElementsVirtualized());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_MoveAtThresholdKeepsElementNodes,
	"Editor.PropertyEditor.DetailsView.VirtualArray.MoveAtThresholdKeepsElementNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_MoveAtThresholdKeepsElementNodes::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TArray<int32>& Values = GetIntArray(TestObject);
	Values.SetNum(VirtualArrayThreshold);
	for (int32 Index = 0; Index < Values.Num(); ++Index)
	{
		Values[Index] = Index;
	}

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View);
	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode.IsValid() ? ArrayTreeNode->GetPropertyNode() : nullptr;
	if (!TestNotNull(TEXT("Array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode->CreatePropertyHandle();
	TSharedPtr<IPropertyHandleArray> ArrayHandleArray = ArrayHandle.IsValid() ? ArrayHandle->AsArray() : nullptr;
	if (!TestNotNull(TEXT("Array handle found"), ArrayHandleArray.Get()))
	{
		return false;
	}

	const FPropertyAccess::Result MoveResult = ArrayHandleArray->MoveElementTo(0, 1);
	TestTrue(TEXT("Moving an element at the threshold succeeds"), MoveResult == FPropertyAccess::Success);
	TestFalse(TEXT("The final array remains below the virtualization threshold"), ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(TEXT("All final element nodes are rebuilt"), ArrayPropertyNode->GetNumChildNodes(), VirtualArrayThreshold);
	TestTrue(
		TEXT("Validation accepts the completed move state"),
		ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);
	TestEqual(TEXT("The moved element reaches its target index"), Values[1], 0);
	TestEqual(TEXT("The displaced element shifts to the original index"), Values[0], 1);

	const FPropertyAccess::Result ReverseMoveResult = ArrayHandleArray->MoveElementTo(1, 0);
	TestTrue(TEXT("Moving an element in the opposite direction succeeds"), ReverseMoveResult == FPropertyAccess::Success);
	TestTrue(
		TEXT("Validation accepts the reversed move state"),
		ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);
	TestEqual(TEXT("The reverse move restores the first element"), Values[0], 0);
	TestEqual(TEXT("The reverse move restores the second element"), Values[1], 1);

	const FPropertyAccess::Result NoOpMoveResult = ArrayHandleArray->MoveElementTo(0, 0);
	TestTrue(TEXT("Moving an element to its current index succeeds"), NoOpMoveResult == FPropertyAccess::Success);
	TestTrue(
		TEXT("Validation accepts the no-op move state"),
		ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::DataValid);
	TestEqual(TEXT("A no-op move preserves the first element"), Values[0], 0);
	TestEqual(TEXT("A no-op move preserves element nodes"), ArrayPropertyNode->GetNumChildNodes(), VirtualArrayThreshold);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_StringImportAcrossThresholdPreservesValues,
	"Editor.PropertyEditor.DetailsView.VirtualArray.StringImportAcrossThresholdPreservesValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_StringImportAcrossThresholdPreservesValues::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	const int32 NumValues = VirtualArrayThreshold + 1;
	TArray<FString> ImportedValues;
	ImportedValues.Reserve(NumValues);
	for (int32 Index = 0; Index < NumValues; ++Index)
	{
		ImportedValues.Add(FString::Printf(TEXT("Value%d"), Index));
	}

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, StringArrayPropertyName);
	if (!TestNotNull(TEXT("String array row found"), ArrayTreeNode.Get()))
	{
		return false;
	}

	TSharedPtr<FPropertyNode> ArrayPropertyNode = ArrayTreeNode->GetPropertyNode();
	if (!TestNotNull(TEXT("String array property node found"), ArrayPropertyNode.Get()))
	{
		return false;
	}

	TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode->CreatePropertyHandle();
	TSharedPtr<IPropertyHandleArray> ArrayHandleArray = ArrayHandle.IsValid() ? ArrayHandle->AsArray() : nullptr;
	if (!TestNotNull(TEXT("String array handle found"), ArrayHandleArray.Get()))
	{
		return false;
	}

	const FString FormattedValues = BuildFormattedArrayString(ImportedValues);
	const FPropertyAccess::Result ImportResult = ArrayHandle->SetValueFromFormattedString(FormattedValues);
	TestTrue(TEXT("Large string-array import succeeds"), ImportResult == FPropertyAccess::Success);
	TestTrue(
		TEXT("Validation rebuilds the imported array state"),
		ValidateArrayNode(*ArrayPropertyNode) == EPropertyDataValidationResult::ArraySizeChanged);
	TestTrue(
		TEXT("Imported array is virtualized"),
		ArrayPropertyNode->AreArrayElementsVirtualized());
	TestEqual(
		TEXT("Imported virtualized array has no element nodes"),
		ArrayPropertyNode->GetNumChildNodes(),
		0);

	const TArray<FString>& StringArray = GetStringArray(TestObject);
	TestEqual(TEXT("Every imported string is present"), StringArray.Num(), NumValues);

	bool bAllValuesMatch = StringArray.Num() == ImportedValues.Num();
	for (int32 Index = 0; bAllValuesMatch && Index < ImportedValues.Num(); ++Index)
	{
		bAllValuesMatch = StringArray[Index] == ImportedValues[Index];
	}
	TestTrue(TEXT("No values are lost after crossing the threshold"), bAllValuesMatch);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_BulkImportHonorsItemChangeVeto,
	"Editor.PropertyEditor.DetailsView.VirtualArray.BulkImportHonorsItemChangeVeto",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_BulkImportHonorsItemChangeVeto::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	const int32 NumValues = VirtualArrayThreshold + 1;
	TArray<FString> ImportedValues;
	ImportedValues.Init(TEXT("Imported"), NumValues);

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TArray<FString>& StringArray = GetStringArray(TestObject);
	StringArray.Add(TEXT("Original"));

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, StringArrayPropertyName);
	if (!TestNotNull(TEXT("String array row found"), ArrayTreeNode.Get()))
	{
		return false;
	}

	TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode->CreatePropertyHandle();
	TSharedPtr<IPropertyHandleArray> ArrayHandleArray = ArrayHandle.IsValid() ? ArrayHandle->AsArray() : nullptr;
	if (!TestNotNull(TEXT("String array handle found"), ArrayHandleArray.Get()))
	{
		return false;
	}

	ArrayHandleArray->SetOnCanItemChange(FCanPropertyItemChange::CreateLambda(
		[](EPropertyChangeType::Type InChangeType, int32 InIndex) -> FCanPropertyItemChangeRetType
		{
			const bool bCanChange = InChangeType != EPropertyChangeType::ArrayClear;
			return MakeValue(bCanChange);
		}));

	const FString FormattedValues = BuildFormattedArrayString(ImportedValues);
	const FPropertyAccess::Result ImportResult = ArrayHandle->SetValueFromFormattedString(FormattedValues);
	TestTrue(TEXT("Bulk import fails when clearing is vetoed"), ImportResult == FPropertyAccess::Fail);
	TestEqual(TEXT("Vetoed import preserves the original array size"), StringArray.Num(), 1);
	TestEqual(TEXT("Vetoed import preserves the original value"), StringArray[0], FString(TEXT("Original")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_ObjectImportBeyondThresholdPreservesOriginal,
	"Editor.PropertyEditor.DetailsView.VirtualArray.ObjectImportBeyondThresholdPreservesOriginal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_ObjectImportBeyondThresholdPreservesOriginal::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	const int32 NumValues = VirtualArrayThreshold + 1;
	TArray<FString> ImportedValues;
	ImportedValues.Init(TEXT("None"), NumValues);

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TArray<TObjectPtr<UObject>>& ObjectArray = GetObjectArray(TestObject);
	ObjectArray.Add(TestObject);

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, ObjectArrayPropertyName);
	if (!TestNotNull(TEXT("Object array row found"), ArrayTreeNode.Get()))
	{
		return false;
	}

	TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode->CreatePropertyHandle();
	TSharedPtr<IPropertyHandleArray> ArrayHandleArray = ArrayHandle.IsValid() ? ArrayHandle->AsArray() : nullptr;
	if (!TestNotNull(TEXT("Object array handle found"), ArrayHandleArray.Get()))
	{
		return false;
	}

	const FString FormattedValues = BuildFormattedArrayString(ImportedValues);
	const FPropertyAccess::Result ImportResult = ArrayHandle->SetValueFromFormattedString(FormattedValues);
	TestTrue(TEXT("Virtualized object-array import fails explicitly"), ImportResult == FPropertyAccess::Fail);
	TestEqual(TEXT("Rejected import preserves the original array size"), ObjectArray.Num(), 1);
	TestTrue(TEXT("Rejected import preserves the original reference"), ObjectArray[0].Get() == TestObject);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_NameImportBeyondThresholdPreservesOriginal,
	"Editor.PropertyEditor.DetailsView.VirtualArray.NameImportBeyondThresholdPreservesOriginal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_NameImportBeyondThresholdPreservesOriginal::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	const int32 NumValues = VirtualArrayThreshold + 1;
	TArray<FString> ImportedValues;
	ImportedValues.Init(TEXT("ValidName"), NumValues);

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TArray<FName>& NameArray = GetNameArray(TestObject);
	NameArray.Add(FName(TEXT("OriginalName")));

	TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
	TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, NameArrayPropertyName);
	if (!TestNotNull(TEXT("Name array row found"), ArrayTreeNode.Get()))
	{
		return false;
	}

	TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode->CreatePropertyHandle();
	if (!TestNotNull(TEXT("Name array handle found"), ArrayHandle.Get()))
	{
		return false;
	}

	const FString FormattedValues = BuildFormattedArrayString(ImportedValues);
	const FPropertyAccess::Result ImportResult = ArrayHandle->SetValueFromFormattedString(FormattedValues);
	TestTrue(TEXT("Virtualized FName import is rejected before parsing"), ImportResult == FPropertyAccess::Fail);
	TestEqual(TEXT("Rejected import preserves the original array size"), NameArray.Num(), 1);
	TestTrue(TEXT("Rejected import preserves the original name"), NameArray[0] == FName(TEXT("OriginalName")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_SoftPathAndTextImportBeyondThresholdPreservesOriginal,
	"Editor.PropertyEditor.DetailsView.VirtualArray.SoftPathAndTextImportBeyondThresholdPreservesOriginal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_SoftPathAndTextImportBeyondThresholdPreservesOriginal::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	FScopedVirtualArrayThreshold ScopedThreshold;
	if (!TestTrue(TEXT("Threshold console variable exists"), ScopedThreshold.IsValid()))
	{
		return false;
	}

	const int32 NumValues = VirtualArrayThreshold + 1;
	TArray<FString> ImportedValues;
	ImportedValues.Init(TEXT("/Game/Imported.Imported"), NumValues);
	const FString FormattedValues = BuildFormattedArrayString(ImportedValues);

	const FName ArrayPropertyNames[] =
	{
		FName("SoftObjectPathTableArray"),
		FName("TextPropertyTableArray"),
	};

	for (const FName ArrayName : ArrayPropertyNames)
	{
		UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(TestObject->GetClass(), ArrayName);
		if (!TestNotNull(*FString::Printf(TEXT("%s property found"), *ArrayName.ToString()), ArrayProperty))
		{
			return false;
		}

		FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(TestObject));
		ArrayHelper.AddValue();

		TSharedRef<SDetailsView> View = CreateDetailsView(TestObject);
		TSharedPtr<FDetailTreeNode> ArrayTreeNode = FindArrayTreeNode(*View, ArrayName);
		TSharedPtr<IPropertyHandle> ArrayHandle = ArrayTreeNode.IsValid() ? ArrayTreeNode->CreatePropertyHandle() : nullptr;
		if (!TestNotNull(*FString::Printf(TEXT("%s handle found"), *ArrayName.ToString()), ArrayHandle.Get()))
		{
			return false;
		}

		const FPropertyAccess::Result ImportResult = ArrayHandle->SetValueFromFormattedString(FormattedValues);
		TestTrue(
			*FString::Printf(TEXT("%s import beyond the threshold is rejected"), *ArrayName.ToString()),
			ImportResult == FPropertyAccess::Fail);
		TestEqual(
			*FString::Printf(TEXT("%s rejected import preserves the original array size"), *ArrayName.ToString()),
			ArrayHelper.Num(),
			1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDetailsViewVirtualArray_ColumnVisibilityOwnedByDetailsView,
	"Editor.PropertyEditor.DetailsView.VirtualArray.ColumnVisibilityOwnedByDetailsView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDetailsViewVirtualArray_ColumnVisibilityOwnedByDetailsView::RunTest(const FString& Parameters)
{
	using namespace UE::PropertyEditor::Tests::VirtualArray;

	const FName ArrayPathA("/Script/Test.TestObject:ArrayA");
	const FName ArrayPathB("/Script/Test.TestObject:ArrayB");

	UPropertyEditorTestObject* TestObject = NewObject<UPropertyEditorTestObject>();
	TSharedRef<SDetailsView> FirstView = CreateDetailsView(TestObject);
	TSharedRef<SDetailsView> SecondView = CreateDetailsView(TestObject);

	TSharedRef<FVirtualArrayColumnVisibility> FirstViewStateA = FirstView->GetVirtualArrayColumnVisibility(ArrayPathA);
	FirstViewStateA->HiddenColumnIds.Add(FName("HiddenColumn"));

	TestTrue(TEXT("Same array in the same view shares its state"), FirstView->GetVirtualArrayColumnVisibility(ArrayPathA) == FirstViewStateA);
	TestTrue(TEXT("Other arrays get their own state"), FirstView->GetVirtualArrayColumnVisibility(ArrayPathB) != FirstViewStateA);
	TestTrue(TEXT("Other details views get their own state"), SecondView->GetVirtualArrayColumnVisibility(ArrayPathA) != FirstViewStateA);
	TestTrue(TEXT("Other details views start with nothing hidden"), SecondView->GetVirtualArrayColumnVisibility(ArrayPathA)->HiddenColumnIds.IsEmpty());

	// Changing the selection rebuilds every row, and the choices have to survive that.
	FirstView->SetObject(nullptr);
	FirstView->SetObject(TestObject);
	TestTrue(TEXT("State survives rebuilding the rows"), FirstView->GetVirtualArrayColumnVisibility(ArrayPathA) == FirstViewStateA);
	TestTrue(TEXT("Hidden columns survive rebuilding the rows"), FirstViewStateA->HiddenColumnIds.Contains(FName("HiddenColumn")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

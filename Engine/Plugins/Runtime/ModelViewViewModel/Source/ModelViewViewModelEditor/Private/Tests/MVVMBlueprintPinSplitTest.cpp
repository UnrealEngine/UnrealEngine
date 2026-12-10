// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MVVMBlueprintPin.h"

#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Blueprint/UserWidget.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/GCObjectScopeGuard.h"


#if WITH_AUTOMATION_WORKER

#define LOCTEXT_NAMESPACE "MVVMBlueprintPinSplitTest"

// Regression test for FORT-1084623 ("[Widget] Make Transform bindings are not applied if the Translation field is split.").
// Splitting a struct pin on a conversion function's argument (e.g. "Make Transform"'s Translation pin) hides the parent pin.
// FMVVMBlueprintPin::IsInputPin excluded every hidden pin, so the split parent was never saved and the next time the wrapper graph
// was regenerated from the saved pins (compile on load, cook), the parent was not re-split: the saved sub-pin entries (Translation_X,
// Translation_Y) could not find their pin and were flagged orphaned, which makes the whole view fail to compile.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMBlueprintPinSplitTest, "System.Plugins.MVVM.BlueprintPinSplit", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMBlueprintPinSplitTest::RunTest(const FString& Parameters)
{
	// A real (compiled) Blueprint is needed: UK2Node_CallFunction::SetFromFunction resolves the node's "self scope"
	// from the owning Blueprint's generated class, which a bare, never-compiled UBlueprint doesn't have.
	// Unique name and flags cleared on exit: CreateBlueprint asserts that the name is free and creates the Blueprint as RF_Standalone,
	// so a fixed name would assert the next time the test runs in the same process.
	const FName BlueprintName = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("MVVMBlueprintPinSplitTest_TransientWidgetBP"));
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(), GetTransientPackage(), BlueprintName, BPTYPE_Normal);
	TGCObjectScopeGuard<UBlueprint> BlueprintScope(Blueprint);
	ON_SCOPE_EXIT
	{
		Blueprint->ClearFlags(RF_Public | RF_Standalone);
	};

	UFunction* Function = UKismetMathLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UKismetMathLibrary, Add_Vector2DVector2D));
	if (Function == nullptr)
	{
		AddError(TEXT("Could not find UKismetMathLibrary::Add_Vector2DVector2D, needed as a stand-in pure function with a splittable struct argument."));
		return false;
	}

	// Build the wrapper graph (FunctionEntry -> call node -> FunctionResult) the same way the real conversion-function
	// compiler does: FMVVMBlueprintPin::CreateFromNode/CopyTo identify pins by walking back from a UK2Node_FunctionResult
	// (UE::MVVM::ConversionFunctionHelper::GetWrapperNode), so a bare, unwrapped call node can't be found by name at all.
	int32 WrapperIndex = 0;
	auto MakeCallNode = [this, Blueprint, Function, &WrapperIndex]() -> UK2Node_CallFunction*
	{
		UE::MVVM::ConversionFunctionHelper::FCreateGraphParams GraphParams;
		GraphParams.bTransient = true;
		UE::MVVM::ConversionFunctionHelper::FCreateGraphResult Result = UE::MVVM::ConversionFunctionHelper::CreateGraph(
			Blueprint, *FString::Printf(TEXT("MVVMBlueprintPinSplitTestWrapper_%d"), WrapperIndex++), Function, Function, GraphParams);
		UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Result.WrappedNode);
		if (CallNode == nullptr)
		{
			AddError(TEXT("Failed to create the wrapper graph's call node."));
		}
		return CallNode;
	};

	const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();
	const FName ParentPinName = TEXT("A");
	const FName SubPinName = TEXT("A_X");
	const double SubPinValue = 5.0;

	// Split the struct argument, the same way the "Split Struct Pin" context menu action does.
	auto SplitParentPin = [this, K2Schema, ParentPinName](UK2Node_CallFunction* Node) -> UEdGraphPin*
	{
		UEdGraphPin* ParentPin = Node->FindPin(ParentPinName);
		if (ParentPin == nullptr || !K2Schema->CanSplitStructPin(*ParentPin))
		{
			AddError(TEXT("Add_Vector2DVector2D's 'A' argument should be a splittable struct pin."));
			return nullptr;
		}
		K2Schema->SplitPin(ParentPin, false);
		return ParentPin;
	};

	// Checks that applying the saved pins to a node left it with the parent pin split and the sub-pin value restored,
	// and that no saved pin was flagged orphaned (a single orphaned pin makes the whole view fail to compile).
	auto CheckRestoredNode = [this, ParentPinName, SubPinName, SubPinValue](const TCHAR* Context, const UK2Node_CallFunction* Node, const TArray<FMVVMBlueprintPin>& SavedPins)
	{
		const UEdGraphPin* ParentPin = Node->FindPin(ParentPinName);
		if (ParentPin == nullptr || ParentPin->SubPins.Num() != 2)
		{
			AddError(FString::Printf(TEXT("%s: the node's struct pin should be split in its 2 components."), Context));
		}

		const UEdGraphPin* SubPin = Node->FindPin(SubPinName);
		if (SubPin == nullptr || !FMath::IsNearlyEqual(FCString::Atod(*SubPin->DefaultValue), SubPinValue))
		{
			AddError(FString::Printf(TEXT("%s: the sub-pin's saved value should have been restored, got '%s'. This is the value (or link, e.g. to a Verse float variable) that was silently lost."), Context, SubPin ? *SubPin->DefaultValue : TEXT("<no pin>")));
		}

		for (const FMVVMBlueprintPin& Pin : SavedPins)
		{
			if (Pin.GetStatus() != EMVVMBlueprintPinStatus::Valid)
			{
				AddError(FString::Printf(TEXT("%s: the saved pin '%s' is orphaned."), Context, *Pin.GetId().ToString()));
			}
		}
	};

	// Save the pins of a node whose struct pin is split.
	UK2Node_CallFunction* SourceNode = MakeCallNode();
	if (SourceNode == nullptr || SplitParentPin(SourceNode) == nullptr)
	{
		return false;
	}
	UEdGraphPin* SourceSubPin = SourceNode->FindPin(SubPinName);
	if (SourceSubPin == nullptr)
	{
		AddError(TEXT("Splitting the struct pin should have created the 'A_X' sub-pin."));
		return false;
	}
	K2Schema->TrySetDefaultValue(*SourceSubPin, LexToString(SubPinValue), false);

	// The split parent is saved with the other pins, but it is not an argument: code that validates or binds arguments must keep refusing it.
	const UEdGraphPin* SourceParentPin = SourceNode->FindPin(ParentPinName);
	TestTrue(TEXT("FMVVMBlueprintPin::IsInputPin accepts the split parent pin, so it is saved."), FMVVMBlueprintPin::IsInputPin(SourceParentPin));
	TestFalse(TEXT("ConversionFunctionHelper::IsInputPin rejects the split parent pin: it is not an argument."), UE::MVVM::ConversionFunctionHelper::IsInputPin(SourceParentPin));
	TestTrue(TEXT("ConversionFunctionHelper::IsSplitInputPin accepts the split parent pin."), UE::MVVM::ConversionFunctionHelper::IsSplitInputPin(SourceParentPin));
	TestFalse(TEXT("ConversionFunctionHelper::IsSplitInputPin rejects a sub-pin: it is an argument."), UE::MVVM::ConversionFunctionHelper::IsSplitInputPin(SourceSubPin));

	const TArray<FMVVMBlueprintPin> SavedPins = FMVVMBlueprintPin::CreateFromNode(Blueprint, SourceNode);
	const FMVVMBlueprintPin* SavedParentPin = SavedPins.FindByPredicate([](const FMVVMBlueprintPin& Pin) { return Pin.IsSplit(); });
	if (SavedParentPin == nullptr || SavedParentPin->GetId().GetNames().Last() != ParentPinName)
	{
		AddError(TEXT("CreateFromNode must keep an entry for the split parent pin (even though it's hidden), or the split can never be restored once the wrapper graph is regenerated."));
	}

	// Regenerate the wrapper graph from scratch and re-apply the saved pins: what happens when the asset is loaded and compiled.
	{
		UK2Node_CallFunction* FreshNode = MakeCallNode();
		if (FreshNode == nullptr)
		{
			return false;
		}
		TArray<FMVVMBlueprintPin> Pins = SavedPins;
		FMVVMBlueprintPin::CopyAndReturnMissingPins(Blueprint, FreshNode, Pins);
		CheckRestoredNode(TEXT("Regenerated node"), FreshNode, Pins);
	}

	// Re-apply the saved pins to a node that is already split: what happens in the editor session that did the split.
	{
		UK2Node_CallFunction* SplitNode = MakeCallNode();
		if (SplitNode == nullptr || SplitParentPin(SplitNode) == nullptr)
		{
			return false;
		}
		TArray<FMVVMBlueprintPin> Pins = SavedPins;
		FMVVMBlueprintPin::CopyAndReturnMissingPins(Blueprint, SplitNode, Pins);
		CheckRestoredNode(TEXT("Already split node"), SplitNode, Pins);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
#endif //WITH_AUTOMATION_WORKER

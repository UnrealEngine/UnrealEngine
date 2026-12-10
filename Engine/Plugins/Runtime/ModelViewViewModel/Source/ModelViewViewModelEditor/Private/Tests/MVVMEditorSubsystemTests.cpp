// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Editor.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMEditorSubsystem.h"
#include "Tests/MVVMEditorTestHelpers.h"
#include "Types/MVVMBindingMode.h"

#if WITH_AUTOMATION_WORKER

/**
 * RequestView, AddEvent and AddCondition return null for a null widget blueprint.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMEditorSubsystemRequestViewNullBlueprintTest, "System.Plugins.MVVM.EditorSubsystem.RequestViewNullBlueprint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMEditorSubsystemRequestViewNullBlueprintTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	FScopedAllowEventsAndConditions AllowEventsAndConditions;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem))
	{
		return false;
	}

	TestNull(TEXT("RequestView(nullptr)"), Subsystem->RequestView(nullptr));
	TestNull(TEXT("AddEvent(nullptr)"), Subsystem->AddEvent(nullptr));
	TestNull(TEXT("AddCondition(nullptr)"), Subsystem->AddCondition(nullptr));
	return true;
}

/**
 * For a backward binding, GenerateBindToDestinationPathsForBinding binds the MVVMBindToDestination argument of the DestinationToSource conversion
 * to the source path, and works without a SourceToDestination conversion.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMEditorSubsystemBackwardBindToDestinationTest, "System.Plugins.MVVM.EditorSubsystem.BackwardBindToDestination", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMEditorSubsystemBackwardBindToDestinationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	const UFunction* Function = GetBindToDestinationFunction();
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem) || !TestNotNull(TEXT("Conv_SetScalarParameter"), Function))
	{
		return false;
	}
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_EditorSubsystemBackward"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };

	UMVVMBlueprintView* View = Subsystem->RequestView(WidgetBlueprint);
	FMVVMBlueprintViewBinding& Binding = View->AddDefaultBinding();
	Binding.BindingType = EMVVMBindingMode::OneWayToSource;
	// A backward binding writes to its source path, so that is the path the BindToDestination argument receives.
	Binding.SourcePath = MakeImageBrushPath(WidgetBlueprint);
	UMVVMBlueprintViewConversionFunction* Conversion = NewObject<UMVVMBlueprintViewConversionFunction>(WidgetBlueprint, NAME_None, RF_Transient);
	Binding.Conversion.DestinationToSourceConversion = Conversion;
	Conversion->InitializeFromFunction(WidgetBlueprint, UE::MVVM::ConversionFunctionHelper::CreateWrapperName(Binding, false), Function);
	Conversion->SavePinValues(WidgetBlueprint);
	TestNull(TEXT("No SourceToDestination conversion"), Binding.Conversion.SourceToDestinationConversion.Get());
	TestNotNull(TEXT("The DestinationToSource conversion has a Brush pin"), FindBrushPin(Conversion));

	Subsystem->GenerateBindToDestinationPathsForBinding(WidgetBlueprint, Binding);

	TestTrue(TEXT("The DestinationToSource conversion is kept"), Binding.Conversion.DestinationToSourceConversion.Get() == Conversion);
	const FMVVMBlueprintPin* BrushPinAfter = FindBrushPin(Conversion);
	if (TestNotNull(TEXT("The Brush pin is kept"), BrushPinAfter))
	{
		TestTrue(TEXT("The Brush pin is bound to the source path"), BrushPinAfter->UsedPathAsValue() && BrushPinAfter->GetPath() == Binding.SourcePath);
	}
	return true;
}

/**
 * Converting a binding to an event removes that binding only; the binding that takes its index in the view is not modified.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMEditorSubsystemBindingToEventTest, "System.Plugins.MVVM.EditorSubsystem.BindingToEventKeepsOtherBindings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMEditorSubsystemBindingToEventTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	FScopedAllowEventsAndConditions AllowEventsAndConditions;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	const UFunction* Function = GetBindToDestinationFunction();
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem) || !TestNotNull(TEXT("Conv_SetScalarParameter"), Function))
	{
		return false;
	}
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_EditorSubsystemBindingToEvent"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };

	UMVVMBlueprintView* View = Subsystem->RequestView(WidgetBlueprint);
	View->AddDefaultBinding();
	View->AddDefaultBinding();

	// The second binding: Conv_SetScalarParameter(Brush) -> Img.Brush, with its Brush argument left unbound.
	FMVVMBlueprintViewBinding& OtherBinding = *View->GetBindingAt(1);
	const FGuid OtherBindingId = OtherBinding.BindingId;
	OtherBinding.BindingType = EMVVMBindingMode::OneWayToDestination;
	OtherBinding.DestinationPath = MakeImageBrushPath(WidgetBlueprint);
	UMVVMBlueprintViewConversionFunction* Conversion = NewObject<UMVVMBlueprintViewConversionFunction>(WidgetBlueprint, NAME_None, RF_Transient);
	OtherBinding.Conversion.SourceToDestinationConversion = Conversion;
	Conversion->InitializeFromFunction(WidgetBlueprint, UE::MVVM::ConversionFunctionHelper::CreateWrapperName(OtherBinding, true), Function);
	Conversion->SavePinValues(WidgetBlueprint);
	const FMVVMBlueprintPin* BrushPin = FindBrushPin(Conversion);
	if (!TestNotNull(TEXT("Brush pin"), BrushPin) || !TestFalse(TEXT("Brush pin is not bound before"), BrushPin->UsedPathAsValue()))
	{
		return false;
	}

	FString PathError;
	const FMVVMBlueprintPropertyPath EventPath = Subsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, TEXT("OnVisibilityChanged"), PathError);
	if (!TestTrue(TEXT("Event path: ") + PathError, UMVVMBlueprintViewEvent::Supports(WidgetBlueprint, EventPath)))
	{
		return false;
	}

	Subsystem->SetDestinationPathForBinding(WidgetBlueprint, *View->GetBindingAt(0), EventPath, true);

	TestEqual(TEXT("The converted binding is removed"), View->GetNumBindings(), 1);
	TestEqual(TEXT("An event is created"), View->GetEvents().Num(), 1);
	const FMVVMBlueprintViewBinding* RemainingBinding = View->GetNumBindings() > 0 ? View->GetBindingAt(0) : nullptr;
	if (TestNotNull(TEXT("Remaining binding"), RemainingBinding))
	{
		TestTrue(TEXT("The remaining binding is the other binding"), RemainingBinding->BindingId == OtherBindingId);
		const FMVVMBlueprintPin* BrushPinAfter = FindBrushPin(RemainingBinding->Conversion.SourceToDestinationConversion);
		if (TestNotNull(TEXT("The Brush pin of the other binding is kept"), BrushPinAfter))
		{
			TestFalse(TEXT("The Brush pin of the other binding is not modified"), BrushPinAfter->UsedPathAsValue());
		}
	}
	return true;
}

#endif // WITH_AUTOMATION_WORKER

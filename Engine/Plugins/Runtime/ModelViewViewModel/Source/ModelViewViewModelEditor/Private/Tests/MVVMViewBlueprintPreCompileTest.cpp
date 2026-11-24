// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/MVVMViewBlueprintPreCompileTest.h"

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "Types/MVVMFieldVariant.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "View/MVVMView.h"
#include "View/MVVMViewClass.h"
#include "WidgetBlueprint.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MVVMViewBlueprintPreCompileTest)


#if WITH_AUTOMATION_WORKER

namespace UE::MVVM::Private
{

struct FScopedConstructedView
{
	~FScopedConstructedView()
	{
		if (View && View->IsConstructed())
		{
			View->Destruct();
		}

		if (bViewClassConstructed)
		{
			ViewClass->Destruct(Widget);
		}
	}

	UMVVMViewClass* ViewClass = nullptr;
	UMVVMView* View = nullptr;
	UUserWidget* Widget = nullptr;
	bool bViewClassConstructed = false;
};

struct FTransientMVVMBlueprintFixture
{
	bool TryInitialize(FAutomationTestBase& Test, const TCHAR* FixtureName)
	{
		const FName ViewModelBlueprintName = MakeUniqueObjectName(
			GetTransientPackage(),
			UBlueprint::StaticClass(),
			FName(*FString::Printf(TEXT("%sViewModel"), FixtureName)));
		ViewModelBlueprint = FKismetEditorUtilities::CreateBlueprint(
			UMVVMViewBlueprintPreCompileTestViewModel::StaticClass(),
			GetTransientPackage(),
			ViewModelBlueprintName,
			BPTYPE_Normal,
			UBlueprint::StaticClass(),
			UBlueprintGeneratedClass::StaticClass(),
			NAME_None);
		if (!Test.TestNotNull(TEXT("A transient ViewModel Blueprint was created"), ViewModelBlueprint))
		{
			return false;
		}

		FKismetEditorUtilities::CompileBlueprint(ViewModelBlueprint);
		ViewModelClass = ViewModelBlueprint->GeneratedClass;
		if (!Test.TestNotNull(TEXT("The ViewModel Blueprint generated a class"), ViewModelClass))
		{
			return false;
		}

		const FName WidgetBlueprintName = MakeUniqueObjectName(
			GetTransientPackage(),
			UWidgetBlueprint::StaticClass(),
			FName(*FString::Printf(TEXT("%sWidget"), FixtureName)));
		WidgetBlueprint = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
			UMVVMViewBlueprintPreCompileTestWidget::StaticClass(),
			GetTransientPackage(),
			WidgetBlueprintName,
			BPTYPE_Normal,
			UWidgetBlueprint::StaticClass(),
			UWidgetBlueprintGeneratedClass::StaticClass(),
			NAME_None));
		if (!Test.TestNotNull(TEXT("A transient Widget Blueprint was created"), WidgetBlueprint))
		{
			return false;
		}
		WidgetBlueprint->bCanCallInitializedWithoutPlayerContext = true;

		EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
		if (EditorSubsystem == nullptr)
		{
			Test.AddError(TEXT("The MVVM editor subsystem is not available"));
			return false;
		}

		BlueprintView = EditorSubsystem->RequestView(WidgetBlueprint);
		if (!Test.TestNotNull(TEXT("The Widget Blueprint has an MVVM view"), BlueprintView))
		{
			return false;
		}

		ViewModelId = EditorSubsystem->AddViewModel(WidgetBlueprint, ViewModelClass);
		if (!Test.TestTrue(TEXT("The Blueprint ViewModel was added to the widget"), ViewModelId.IsValid()))
		{
			return false;
		}

		ViewModelContext = BlueprintView->FindViewModel(ViewModelId);
		if (!Test.TestNotNull(TEXT("The Blueprint ViewModel context exists"), ViewModelContext))
		{
			return false;
		}
		ViewModelContext->CreationType = EMVVMBlueprintViewModelContextCreationType::CreateInstance;
		return true;
	}

	bool TryAddValueBinding(FAutomationTestBase& Test)
	{
		FProperty* ViewModelValueProperty = ViewModelClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMViewBlueprintPreCompileTestViewModel, Value));
		FProperty* WidgetValueProperty = UMVVMViewBlueprintPreCompileTestWidget::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMViewBlueprintPreCompileTestWidget, Value));
		if (!Test.TestNotNull(TEXT("The ViewModel value property exists"), ViewModelValueProperty)
			|| !Test.TestNotNull(TEXT("The widget value property exists"), WidgetValueProperty))
		{
			return false;
		}

		FMVVMBlueprintPropertyPath SourcePath;
		SourcePath.SetViewModelId(ViewModelId);
		SourcePath.SetPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(ViewModelValueProperty));

		FMVVMBlueprintPropertyPath DestinationPath;
		DestinationPath.SetSelfContext();
		DestinationPath.SetPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(WidgetValueProperty));

		FMVVMBlueprintViewBinding& Binding = EditorSubsystem->AddBinding(WidgetBlueprint);
		EditorSubsystem->SetSourcePathForBinding(WidgetBlueprint, Binding, SourcePath);
		EditorSubsystem->SetDestinationPathForBinding(WidgetBlueprint, Binding, DestinationPath, false);
		return true;
	}

	UWidgetBlueprintGeneratedClass* CompileWidget(FAutomationTestBase& Test)
	{
		FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint);
		WidgetClass = Cast<UWidgetBlueprintGeneratedClass>(WidgetBlueprint->GeneratedClass);
		Test.TestNotNull(TEXT("The Widget Blueprint generated a widget class"), WidgetClass);
		return WidgetClass;
	}

	UBlueprint* ViewModelBlueprint = nullptr;
	UClass* ViewModelClass = nullptr;
	UWidgetBlueprint* WidgetBlueprint = nullptr;
	UMVVMEditorSubsystem* EditorSubsystem = nullptr;
	UMVVMBlueprintView* BlueprintView = nullptr;
	FMVVMBlueprintViewModelContext* ViewModelContext = nullptr;
	UWidgetBlueprintGeneratedClass* WidgetClass = nullptr;
	FGuid ViewModelId;
};

} // namespace UE::MVVM::Private


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMViewBlueprintPreCompileTest, "System.Plugins.MVVM.View.BlueprintPreCompile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMViewBlueprintPreCompileTest::RunTest(const FString& Parameters)
{
	UE::MVVM::Private::FTransientMVVMBlueprintFixture Fixture;
	if (!Fixture.TryInitialize(*this, TEXT("MVVMViewBlueprintPreCompileTest")))
	{
		return false;
	}
	if (!Fixture.TryAddValueBinding(*this))
	{
		return false;
	}

	UWidgetBlueprintGeneratedClass* WidgetClass = Fixture.CompileWidget(*this);
	if (!WidgetClass)
	{
		return false;
	}

	UMVVMViewClass* ViewClass = WidgetClass->GetExtension<UMVVMViewClass>(false);
	if (!TestNotNull(TEXT("The generated widget class has an MVVM view class"), ViewClass))
	{
		return false;
	}

	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!TestNotNull(TEXT("The editor world is available"), World))
	{
		return false;
	}

	UUserWidget* Widget = CreateWidget<UUserWidget>(
		World,
		WidgetClass,
		MakeUniqueObjectName(World, WidgetClass, TEXT("MVVMViewBlueprintPreCompileTestWidgetInstance")));
	if (!TestNotNull(TEXT("The preview widget was created"), Widget))
	{
		return false;
	}
	Widget->SetDesignerFlags(EWidgetDesignFlags::Previewing);

	UMVVMView* View = Widget->GetExtension<UMVVMView>();
	if (!TestNotNull(TEXT("The preview widget has an MVVM view"), View))
	{
		return false;
	}

	UE::MVVM::Private::FScopedConstructedView ScopedView;
	ScopedView.ViewClass = ViewClass;
	ScopedView.View = View;
	ScopedView.Widget = Widget;

	ViewClass->Construct(Widget);
	ScopedView.bViewClassConstructed = true;
	View->Construct();

	TestTrue(TEXT("The preview MVVM view is constructed"), View->IsConstructed());
	TestTrue(TEXT("The preview MVVM view initialized its bindings"), View->AreBindingsInitialized());

	int32 ViewModelSourceIndex = INDEX_NONE;
	const TArrayView<const FMVVMViewClass_Source> ClassSources = ViewClass->GetSources();
	for (int32 SourceIndex = 0; SourceIndex < ClassSources.Num(); ++SourceIndex)
	{
		if (ClassSources[SourceIndex].GetSourceClass() == Fixture.ViewModelClass)
		{
			ViewModelSourceIndex = SourceIndex;
			break;
		}
	}
	if (!TestTrue(TEXT("The compiled view contains the Blueprint ViewModel source"), ViewModelSourceIndex != INDEX_NONE))
	{
		return false;
	}

	const FMVVMView_Source& ViewModelSource = View->GetSources()[ViewModelSourceIndex];
	TestNotNull(TEXT("The preview created the Blueprint ViewModel instance"), ViewModelSource.Source.Get());
	TestTrue(TEXT("The preview registered a FieldNotify delegate"), ViewModelSource.RegisteredCount > 0);

	// Editing FieldNotify settings compiles the ViewModel Blueprint. The active preview must release
	// its source and delegates before that Blueprint's generated class is reinstanced.
	GEditor->BroadcastBlueprintPreCompile(Fixture.ViewModelBlueprint);

	TestFalse(TEXT("The preview MVVM view is destructed before its ViewModel Blueprint compiles"), View->IsConstructed());
	TestFalse(TEXT("The preview MVVM view releases its sources before ViewModel reinstancing"), View->AreSourcesInitialized());
	TestEqual(TEXT("The preview removed all FieldNotify delegates"), ViewModelSource.RegisteredCount, 0);
	TestNull(TEXT("The preview released the old Blueprint ViewModel instance"), ViewModelSource.Source.Get());

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMExposedViewModelRecompilePreviewTest,
	"System.Plugins.MVVM.View.ExposedViewModelRecompilePreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)


bool FMVVMExposedViewModelRecompilePreviewTest::RunTest(const FString& Parameters)
{
	UE::MVVM::Private::FTransientMVVMBlueprintFixture Fixture;
	if (!Fixture.TryInitialize(*this, TEXT("MVVMExposedViewModelRecompileTest")))
	{
		return false;
	}
	Fixture.ViewModelContext->bExposeInstanceInEditor = true;
	if (!Fixture.TryAddValueBinding(*this))
	{
		return false;
	}
	const FName ViewModelPropertyName = Fixture.ViewModelContext->GetViewModelName();

	UWidgetBlueprintGeneratedClass* WidgetClass = Fixture.CompileWidget(*this);
	if (!WidgetClass)
	{
		return false;
	}

	FObjectPropertyBase* InitialViewModelProperty = FindFProperty<FObjectPropertyBase>(WidgetClass, ViewModelPropertyName);
	if (!TestNotNull(TEXT("The exposed ViewModel property was generated"), InitialViewModelProperty))
	{
		return false;
	}
	UObject* InitialCDOViewModel = InitialViewModelProperty->GetObjectPropertyValue_InContainer(WidgetClass->GetDefaultObject());
	if (!TestNotNull(TEXT("The widget CDO owns an exposed ViewModel instance"), InitialCDOViewModel))
	{
		return false;
	}
	constexpr int32 ExposedValue = 42;
	CastChecked<UMVVMViewBlueprintPreCompileTestViewModel>(InitialCDOViewModel)->Value = ExposedValue;

	// Changing FieldNotify settings structurally recompiles the ViewModel Blueprint. The widget CDO's
	// persistent instance must follow the replacement class so a later preview cannot duplicate a REINST_ object.
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.ViewModelBlueprint);
	FKismetEditorUtilities::CompileBlueprint(Fixture.ViewModelBlueprint);
	UClass* RecompiledViewModelClass = Fixture.ViewModelBlueprint->GeneratedClass;
	if (!TestNotNull(TEXT("The ViewModel Blueprint generated a replacement class"), RecompiledViewModelClass))
	{
		return false;
	}
	FObjectPropertyBase* RecompiledViewModelProperty = FindFProperty<FObjectPropertyBase>(WidgetClass, ViewModelPropertyName);
	if (!TestNotNull(TEXT("The exposed ViewModel property remains available"), RecompiledViewModelProperty))
	{
		return false;
	}
	if (!TestEqual(TEXT("The exposed property references the replacement ViewModel class"), RecompiledViewModelProperty->PropertyClass.Get(), RecompiledViewModelClass))
	{
		return false;
	}

	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!TestNotNull(TEXT("The editor world is available"), World))
	{
		return false;
	}

	UUserWidget* ReenteredPreview = CreateWidget<UUserWidget>(
		World,
		WidgetClass,
		MakeUniqueObjectName(World, WidgetClass, TEXT("MVVMExposedViewModelRecompilePreview")));
	if (!TestNotNull(TEXT("The preview widget was recreated"), ReenteredPreview))
	{
		return false;
	}
	UObject* StalePreviewViewModel = RecompiledViewModelProperty->GetObjectPropertyValue_InContainer(ReenteredPreview);
	if (!TestNotNull(TEXT("The recreated preview initially owns the stale ViewModel instance"), StalePreviewViewModel))
	{
		return false;
	}
	TestFalse(
		TEXT("The recreated preview initially owns a ViewModel of the stale class"),
		StalePreviewViewModel->IsA(RecompiledViewModelProperty->PropertyClass));

	ReenteredPreview->SetDesignerFlags(EWidgetDesignFlags::Previewing);
	ReenteredPreview->TakeWidget();

	UObject* PreviewViewModel = RecompiledViewModelProperty->GetObjectPropertyValue_InContainer(ReenteredPreview);
	if (!TestNotNull(TEXT("The recreated preview owns an exposed ViewModel instance"), PreviewViewModel))
	{
		return false;
	}

	TestTrue(
		TEXT("The recreated preview ViewModel uses the class expected by its exposed property"),
		PreviewViewModel->GetClass()->IsChildOf(RecompiledViewModelProperty->PropertyClass));
	TestTrue(
		TEXT("The stale ViewModel instance is moved out of the recreated preview"),
		!StalePreviewViewModel->IsIn(ReenteredPreview));
	if (UMVVMViewBlueprintPreCompileTestViewModel* TypedPreviewViewModel = Cast<UMVVMViewBlueprintPreCompileTestViewModel>(PreviewViewModel))
	{
		TestEqual(TEXT("The replacement ViewModel retains its exposed values"), TypedPreviewViewModel->Value, ExposedValue);
	}

	return true;
}

#endif // WITH_AUTOMATION_WORKER

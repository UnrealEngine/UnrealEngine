// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/MVVMViewBlueprintPreCompileTest.h"

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "BlueprintCompilationManager.h"
#include "Components/VerticalBox.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "Slate/SObjectWidget.h"
#include "Types/MVVMFieldVariant.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "View/MVVMView.h"
#include "View/MVVMViewClass.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditorSubsystem.h"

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


BEGIN_DEFINE_SPEC(FMVVMViewLiveEditInPIESpec, "System.Plugins.MVVM.View.LiveEditInPIE",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::MVVM::Private::FTransientMVVMBlueprintFixture Fixture;
	IConsoleVariable* LiveEditVariable = nullptr;
	bool bSavedLiveEdit = false;
	UWorld* World = nullptr;
	UUserWidget* Instance = nullptr;
	TSharedPtr<SObjectWidget> Host;
	TArray<TPair<TWeakObjectPtr<UUserWidget>, TWeakObjectPtr<UUserWidget>>> PendingRebuilds;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle ObjectsReinstancedHandle;

	/** The widget the host draws, which a compile replaces. */
	UUserWidget* GetLive() const
	{
		return Host ? Host->GetWidgetObject() : nullptr;
	}

	UMVVMViewBlueprintPreCompileTestViewModel* GetViewModel(const UUserWidget* Widget) const
	{
		const UMVVMView* View = Widget ? Widget->GetExtension<UMVVMView>() : nullptr;
		const FName ViewModelName = Fixture.ViewModelContext->GetViewModelName();
		return View ? Cast<UMVVMViewBlueprintPreCompileTestViewModel>(View->GetViewModel(ViewModelName).GetObject()) : nullptr;
	}

	int32 GetBoundValue() const
	{
		const UMVVMViewBlueprintPreCompileTestWidget* Widget = Cast<UMVVMViewBlueprintPreCompileTestWidget>(GetLive());
		return Widget ? Widget->Value : INDEX_NONE;
	}

	/** Clears the bound value, which a compile copies into the replacing widget, so only a binding of the new view sets it again. */
	void ClearBoundValue()
	{
		if (UMVVMViewBlueprintPreCompileTestWidget* Widget = Cast<UMVVMViewBlueprintPreCompileTestWidget>(GetLive()))
		{
			Widget->Value = INDEX_NONE;
		}
	}

	void CompileWidget()
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.WidgetBlueprint);
		Fixture.CompileWidget(*this);
	}

	/** Creates and compiles a widget blueprint whose root holds a widget of the fixture's class named Nested; null on failure. */
	UWidgetBlueprint* CreateOuterBlueprint()
	{
		const FName OuterName = MakeUniqueObjectName(GetTransientPackage(), UWidgetBlueprint::StaticClass(), TEXT("MVVMLiveEditInPIEOuter"));
		UPackage* OuterPackage = CreatePackage(*(TEXT("/Temp/MVVMLiveEditInPIE/") + OuterName.ToString()));
		UWidgetBlueprint* OuterBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(OuterPackage, OuterName, BPTYPE_Normal,
			UUserWidget::StaticClass(), UVerticalBox::StaticClass());
		// Not initialized: the fixture's class runs Initialize without a player context, which would give the template a view.
		UWidget* NestedTemplate = NewObject<UUserWidget>(OuterBlueprint->WidgetTree, Fixture.WidgetClass, TEXT("Nested"), RF_Transactional);
		FText Error;
		if (!TestTrue(TEXT("the nested widget is added"),
			UWidgetBlueprintEditorSubsystem::AddWidget(OuterBlueprint, NestedTemplate, OuterBlueprint->WidgetTree->RootWidget, INDEX_NONE, Error)))
		{
			return nullptr;
		}
		FKismetEditorUtilities::CompileBlueprint(OuterBlueprint);
		return OuterBlueprint;
	}

	void SetBindingSource(FName PropertyName)
	{
		FMVVMBlueprintPropertyPath SourcePath;
		SourcePath.SetViewModelId(Fixture.ViewModelId);
		const FProperty* SourceProperty = Fixture.ViewModelClass->FindPropertyByName(PropertyName);
		SourcePath.SetPropertyPath(Fixture.WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(SourceProperty));
		Fixture.EditorSubsystem->SetSourcePathForBinding(Fixture.WidgetBlueprint, *Fixture.BlueprintView->GetBindingAt(0), SourcePath);
	}

END_DEFINE_SPEC(FMVVMViewLiveEditInPIESpec)

void FMVVMViewLiveEditInPIESpec::Define()
{
	BeforeEach([this]()
	{
		LiveEditVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("UMG.Editor.LiveEditInPIE"));
		if (!TestNotNull(TEXT("UMG.Editor.LiveEditInPIE exists (UMGLiveEdit plugin)"), LiveEditVariable))
		{
			return;
		}
		bSavedLiveEdit = LiveEditVariable->GetBool();
		LiveEditVariable->Set(true, ECVF_SetByConsole);

		const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("MVVMLiveEditTestWorld"));
		World = UWorld::CreateWorld(EWorldType::PIE, false, WorldName);
		World->SetShouldTick(false);
		GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);

		// The UMGLiveEdit reinstancer's rebuild, without a dependency on that plugin: a replaced PIE widget rebuilds once references are replaced.
		ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddLambda([this](const TMap<UObject*, UObject*>& ReplacedObjects)
		{
			for (const TPair<UObject*, UObject*>& Pair : ReplacedObjects)
			{
				UUserWidget* OldWidget = Cast<UUserWidget>(Pair.Key);
				UUserWidget* NewWidget = Cast<UUserWidget>(Pair.Value);
				const UWorld* OldWorld = OldWidget ? OldWidget->GetWorld() : nullptr;
				if (NewWidget && OldWorld && OldWorld->WorldType == EWorldType::PIE && !OldWidget->IsTemplate())
				{
					PendingRebuilds.Emplace(OldWidget, NewWidget);
				}
			}
		});
		ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddLambda([this](const TMap<UObject*, UObject*>&)
		{
			for (const TPair<TWeakObjectPtr<UUserWidget>, TWeakObjectPtr<UUserWidget>>& Pending : TArray(MoveTemp(PendingRebuilds)))
			{
				UUserWidget* OldWidget = Pending.Key.Get(/*bEvenIfGarbage*/ true);
				if (UUserWidget* NewWidget = OldWidget ? Pending.Value.Get() : nullptr)
				{
					NewWidget->ReinitializeFromReplacedWidget(*OldWidget);
				}
			}
		});

		if (Fixture.TryInitialize(*this, TEXT("MVVMLiveEditInPIE")) && Fixture.TryAddValueBinding(*this) && Fixture.CompileWidget(*this))
		{
			Instance = CreateWidget<UUserWidget>(World, Fixture.WidgetClass);
			Host = StaticCastSharedRef<SObjectWidget>(Instance->TakeWidget());
		}
	});

	AfterEach([this]()
	{
		FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
		FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ObjectsReinstancedHandle);
		PendingRebuilds.Reset();
		if (UUserWidget* Live = GetLive())
		{
			Live->ReleaseSlateResources(true);
		}
		Host.Reset();
		Instance = nullptr;
		if (World)
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
			World = nullptr;
		}
		if (LiveEditVariable)
		{
			LiveEditVariable->Set(bSavedLiveEdit, ECVF_SetByConsole);
		}
		Fixture = UE::MVVM::Private::FTransientMVVMBlueprintFixture();
	});

	It("keeps a created viewmodel across a compile and drives the new view with it", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel))
		{
			return;
		}
		ViewModel->SetValue(7);
		TestEqual(TEXT("the binding runs before the compile"), GetBoundValue(), 7);
		ClearBoundValue();

		CompileWidget();

		UUserWidget* Live = GetLive();
		TestTrue(TEXT("the compile replaced the widget"), Live && Live != Instance);
		TestTrue(TEXT("the new view uses the same viewmodel"), GetViewModel(Live) == ViewModel);
		TestTrue(TEXT("the viewmodel moved into the new widget"), ViewModel->GetOuter() == Live);
		TestEqual(TEXT("the binding ran once with the kept value"), GetBoundValue(), 7);
		ViewModel->SetValue(9);
		TestEqual(TEXT("the kept viewmodel drives the new view"), GetBoundValue(), 9);
	});

	It("applies a binding edited to a new source, removed and added by a compile", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel))
		{
			return;
		}
		// A view without bindings is still created, so the context lives through the removal.
		Fixture.BlueprintView->GetSettings()->bCreateViewWithoutBindings = true;
		ViewModel->SetValue(3);
		ViewModel->SetOtherValue(5);

		SetBindingSource(GET_MEMBER_NAME_CHECKED(UMVVMViewBlueprintPreCompileTestViewModel, OtherValue));
		CompileWidget();
		TestEqual(TEXT("edited: the new source runs once"), GetBoundValue(), 5);
		ViewModel->SetValue(4);
		TestEqual(TEXT("edited: the old source no longer drives the widget"), GetBoundValue(), 5);
		ViewModel->SetOtherValue(6);
		TestEqual(TEXT("edited: the new source drives the widget"), GetBoundValue(), 6);

		Fixture.EditorSubsystem->RemoveBinding(Fixture.WidgetBlueprint, *Fixture.BlueprintView->GetBindingAt(0));
		CompileWidget();
		ViewModel->SetOtherValue(8);
		TestEqual(TEXT("removed: the source no longer drives the widget"), GetBoundValue(), 6);

		Fixture.TryAddValueBinding(*this);
		CompileWidget();
		TestEqual(TEXT("added: the new binding runs once with the kept value"), GetBoundValue(), 4);
		TestTrue(TEXT("the viewmodel was kept by every compile"), GetViewModel(GetLive()) == ViewModel);
	});

	It("creates a new instance for a context whose class changed", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		UBlueprint* OtherBlueprint = FKismetEditorUtilities::CreateBlueprint(
			UMVVMViewBlueprintPreCompileTestViewModel::StaticClass(), GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("MVVMLiveEditInPIEOtherViewModel")), BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass(), NAME_None);
		FKismetEditorUtilities::CompileBlueprint(OtherBlueprint);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel)
			|| !TestNotNull(TEXT("another viewmodel class"), OtherBlueprint->GeneratedClass.Get()))
		{
			return;
		}

		Fixture.ViewModelContext->NotifyFieldValueClass = OtherBlueprint->GeneratedClass;
		CompileWidget();
		FTSTicker::GetCoreTicker().Tick(0.f);

		UMVVMViewBlueprintPreCompileTestViewModel* NewViewModel = GetViewModel(GetLive());
		TestTrue(TEXT("a new instance"), NewViewModel && NewViewModel != ViewModel);
		TestTrue(TEXT("of the new class"), NewViewModel && NewViewModel->IsA(OtherBlueprint->GeneratedClass));
		TestTrue(TEXT("the viewmodel no view took goes back into the widget"), ViewModel->GetOuter() == GetLive());
	});

	It("keeps a viewmodel that game code cleared null through a compile", [this]()
	{
		Fixture.ViewModelContext->bCreateSetterFunction = true;
		// A created source is never optional, so the bindings report the cleared source as invalid
		AddExpectedError(TEXT("could not initialize the bindings"), EAutomationExpectedErrorFlags::Contains, 0);
		CompileWidget();
		UUserWidget* Live = GetLive();
		UMVVMView* View = Live ? Live->GetExtension<UMVVMView>() : nullptr;
		if (!TestNotNull(TEXT("the widget has a view"), View) || !TestNotNull(TEXT("fixture: the widget created its viewmodel"), GetViewModel(Live))
			|| !TestTrue(TEXT("cleared by game code"), View->SetViewModel(Fixture.ViewModelContext->GetViewModelName(), nullptr)))
		{
			return;
		}

		CompileWidget();
		TestTrue(TEXT("a new widget"), GetLive() && GetLive() != Live);
		TestNull(TEXT("the cleared viewmodel stays cleared"), GetViewModel(GetLive()));
	});

	It("moves a viewmodel into the new widget when the widget and viewmodel blueprints compile together", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel))
		{
			return;
		}
		ViewModel->SetValue(51);

		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.WidgetBlueprint);
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.ViewModelBlueprint);
		FBlueprintCompilationManager::QueueForCompilation(Fixture.WidgetBlueprint);
		FBlueprintCompilationManager::QueueForCompilation(Fixture.ViewModelBlueprint);
		FBlueprintCompilationManager::FlushCompilationQueueAndReinstance();
		FTSTicker::GetCoreTicker().Tick(0.f);

		UUserWidget* Live = GetLive();
		const UMVVMViewBlueprintPreCompileTestViewModel* NewViewModel = GetViewModel(Live);
		TestTrue(TEXT("a new widget"), Live && Live != Instance);
		TestEqual(TEXT("the kept viewmodel's value"), NewViewModel ? NewViewModel->Value : INDEX_NONE, 51);
		TestTrue(TEXT("the new widget owns the viewmodel"), NewViewModel && NewViewModel->GetOuter() == Live);
	});

	It("leaves a Manual context null and keeps a viewmodel set manually", [this]()
	{
		Fixture.ViewModelContext->CreationType = EMVVMBlueprintViewModelContextCreationType::Manual;
		Fixture.ViewModelContext->bOptional = true;
		CompileWidget();
		UUserWidget* Live = GetLive();
		TestNull(TEXT("a Manual context stays null"), GetViewModel(Live));

		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel =
			NewObject<UMVVMViewBlueprintPreCompileTestViewModel>(GetTransientPackage(), Fixture.ViewModelClass);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		ViewModel->SetValue(11);
		UMVVMView* View = Live ? Live->GetExtension<UMVVMView>() : nullptr;
		if (!TestNotNull(TEXT("the widget has a view"), View)
			|| !TestTrue(TEXT("set manually"), View->SetViewModel(Fixture.ViewModelContext->GetViewModelName(), ViewModel)))
		{
			return;
		}
		ClearBoundValue();

		CompileWidget();
		TestTrue(TEXT("the manually set viewmodel is kept"), GetViewModel(GetLive()) == ViewModel);
		TestEqual(TEXT("and drives the new view"), GetBoundValue(), 11);
	});

	It("drops a removed context and creates an added one", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		const FName RemovedName = Fixture.ViewModelContext->GetViewModelName();
		Fixture.BlueprintView->GetSettings()->bCreateViewWithoutBindings = true;
		const FGuid AddedId = Fixture.EditorSubsystem->AddViewModel(Fixture.WidgetBlueprint, Fixture.ViewModelClass);
		Fixture.EditorSubsystem->RemoveBinding(Fixture.WidgetBlueprint, *Fixture.BlueprintView->GetBindingAt(0));
		Fixture.EditorSubsystem->RemoveViewModel(Fixture.WidgetBlueprint, RemovedName);
		FMVVMBlueprintViewModelContext* AddedContext = Fixture.BlueprintView->FindViewModel(AddedId);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel) || !TestNotNull(TEXT("a context was added"), AddedContext))
		{
			return;
		}
		AddedContext->CreationType = EMVVMBlueprintViewModelContextCreationType::CreateInstance;
		const FName AddedName = AddedContext->GetViewModelName();
		CompileWidget();

		const UMVVMView* View = GetLive() ? GetLive()->GetExtension<UMVVMView>() : nullptr;
		if (!TestNotNull(TEXT("the new widget has a view"), View))
		{
			return;
		}
		TestNotEqual(TEXT("the contexts have different names"), RemovedName, AddedName);
		TestNull(TEXT("the removed context is dropped"), View->GetViewModel(RemovedName).GetObject());
		const UObject* AddedViewModel = View->GetViewModel(AddedName).GetObject();
		TestTrue(TEXT("the added context gets a new instance"), AddedViewModel && AddedViewModel != ViewModel);
	});

	It("drops the view of a replaced widget, drawn or not, when the new class creates no view", [this]()
	{
		UUserWidget* Undrawn = CreateWidget<UUserWidget>(World, Fixture.WidgetClass);
		// A world reference is replaced by the compile, so the replacement of the undrawn widget outlives the compile's garbage collection.
		World->ExtraReferencedObjects.Add(Undrawn);
		const FString UndrawnPath = Undrawn->GetPathName();
		if (!TestNotNull(TEXT("the drawn widget has a view"), Instance->GetExtension<UMVVMView>())
			|| !TestNotNull(TEXT("the undrawn widget has a view"), Undrawn->GetExtension<UMVVMView>()))
		{
			return;
		}

		Fixture.EditorSubsystem->RemoveBinding(Fixture.WidgetBlueprint, *Fixture.BlueprintView->GetBindingAt(0));
		CompileWidget();

		UUserWidget* Live = GetLive();
		UUserWidget* NewUndrawn = FindObject<UUserWidget>(nullptr, *UndrawnPath);
		if (!TestNotNull(TEXT("the host draws a widget"), Live) || !TestNotNull(TEXT("a widget at the undrawn widget's path"), NewUndrawn)
			|| !TestTrue(TEXT("the compile replaced the drawn widget"), Live != Instance)
			|| !TestTrue(TEXT("the compile replaced the undrawn widget"), NewUndrawn != Undrawn))
		{
			return;
		}
		TestNull(TEXT("the drawn replacement has no view"), Live->GetExtension<UMVVMView>());
		TestNull(TEXT("the undrawn replacement has no view"), NewUndrawn->GetExtension<UMVVMView>());
	});

	It("keeps the viewmodel of a nested user widget when its class or its parent compiles", [this]()
	{
		UWidgetBlueprint* OuterBlueprint = CreateOuterBlueprint();
		if (!OuterBlueprint)
		{
			return;
		}

		UUserWidget* OuterInstance = CreateWidget<UUserWidget>(World, OuterBlueprint->GeneratedClass.Get());
		const TSharedRef<SWidget> OuterHost = OuterInstance->TakeWidget();
		UUserWidget* Nested = Cast<UUserWidget>(OuterInstance->WidgetTree->FindWidget(TEXT("Nested")));
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Nested);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the nested widget created its viewmodel"), ViewModel))
		{
			return;
		}
		const FString NestedPath = Nested->GetPathName();
		const FString OuterPath = OuterInstance->GetPathName();
		ViewModel->SetValue(41);

		CompileWidget();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		UUserWidget* NewNested = FindObject<UUserWidget>(nullptr, *NestedPath);
		TestTrue(TEXT("the nested widget was replaced in its parent"), NewNested && NewNested != Nested);
		TestTrue(TEXT("the nested widget keeps its viewmodel"), GetViewModel(NewNested) == ViewModel);
		TestTrue(TEXT("the viewmodel moved into the new nested widget"), ViewModel->GetOuter() == NewNested);
		ViewModel->SetValue(42);
		const UMVVMViewBlueprintPreCompileTestWidget* TypedNested = Cast<UMVVMViewBlueprintPreCompileTestWidget>(NewNested);
		TestEqual(TEXT("and drives the nested widget"), TypedNested ? TypedNested->Value : INDEX_NONE, 42);

		// A compile of the parent rebuilds the nested widget from the parent's new class.
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(OuterBlueprint);
		FKismetEditorUtilities::CompileBlueprint(OuterBlueprint);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		UUserWidget* RebuiltNested = FindObject<UUserWidget>(nullptr, *NestedPath);
		TestTrue(TEXT("the parent compile rebuilt the nested widget"), RebuiltNested && RebuiltNested != NewNested);
		TestTrue(TEXT("the rebuilt nested widget keeps the viewmodel"), GetViewModel(RebuiltNested) == ViewModel);
		ViewModel->SetValue(43);
		TypedNested = Cast<UMVVMViewBlueprintPreCompileTestWidget>(RebuiltNested);
		TestEqual(TEXT("and the viewmodel drives it"), TypedNested ? TypedNested->Value : INDEX_NONE, 43);
		if (UUserWidget* LiveOuter = FindObject<UUserWidget>(nullptr, *OuterPath))
		{
			LiveOuter->ReleaseSlateResources(true);
		}
	});

	It("keeps the viewmodels and bindings through a widget tree rebuild", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		const UMVVMView* View = Instance->GetExtension<UMVVMView>();
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel))
		{
			return;
		}
		ViewModel->SetValue(12);

		Instance->ReinitializeFromWidgetTree(Fixture.WidgetBlueprint->WidgetTree, {});

		TestTrue(TEXT("the same view"), Instance->GetExtension<UMVVMView>() == View);
		TestTrue(TEXT("the view is constructed"), View && View->IsConstructed());
		TestTrue(TEXT("the same viewmodel"), GetViewModel(Instance) == ViewModel);
		ViewModel->SetValue(13);
		TestEqual(TEXT("the binding drives the rebuilt widget"), GetBoundValue(), 13);
	});

	It("keeps the viewmodel of a nested user widget through a widget tree rebuild of its parent", [this]()
	{
		UWidgetBlueprint* OuterBlueprint = CreateOuterBlueprint();
		if (!OuterBlueprint)
		{
			return;
		}

		UUserWidget* OuterInstance = CreateWidget<UUserWidget>(World, OuterBlueprint->GeneratedClass.Get());
		const TSharedRef<SWidget> OuterHost = OuterInstance->TakeWidget();
		const UUserWidget* Nested = Cast<UUserWidget>(OuterInstance->WidgetTree->FindWidget(TEXT("Nested")));
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Nested);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the nested widget created its viewmodel"), ViewModel))
		{
			return;
		}

		OuterInstance->ReinitializeFromWidgetTree(OuterBlueprint->WidgetTree, {});

		UUserWidget* NewNested = Cast<UUserWidget>(OuterInstance->WidgetTree->FindWidget(TEXT("Nested")));
		TestTrue(TEXT("the rebuild created the nested widget anew"), NewNested && NewNested != Nested);
		TestTrue(TEXT("the new nested widget keeps the viewmodel"), GetViewModel(NewNested) == ViewModel);
		TestTrue(TEXT("and owns it"), ViewModel->GetOuter() == NewNested);
		ViewModel->SetValue(61);
		const UMVVMViewBlueprintPreCompileTestWidget* TypedNested = Cast<UMVVMViewBlueprintPreCompileTestWidget>(NewNested);
		TestEqual(TEXT("and the viewmodel drives it"), TypedNested ? TypedNested->Value : INDEX_NONE, 61);
		OuterInstance->ReleaseSlateResources(true);
	});

	It("keeps a viewmodel whose viewmodel blueprint compiles and rebinds it", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel))
		{
			return;
		}
		ViewModel->SetValue(21);

		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.ViewModelBlueprint);
		FKismetEditorUtilities::CompileBlueprint(Fixture.ViewModelBlueprint);
		FTSTicker::GetCoreTicker().Tick(0.f);

		UUserWidget* Live = GetLive();
		const UMVVMView* View = Live ? Live->GetExtension<UMVVMView>() : nullptr;
		UMVVMViewBlueprintPreCompileTestViewModel* NewViewModel = GetViewModel(Live);
		TestTrue(TEXT("the view is constructed again"), View && View->IsConstructed());
		const UClass* NewViewModelClass = Fixture.ViewModelBlueprint->GeneratedClass;
		TestTrue(TEXT("the replacing viewmodel of the new class is kept"), NewViewModel && NewViewModel->GetClass() == NewViewModelClass);
		TestEqual(TEXT("with its value"), NewViewModel ? NewViewModel->Value : INDEX_NONE, 21);
		if (NewViewModel)
		{
			NewViewModel->SetValue(22);
		}
		TestEqual(TEXT("and drives the widget"), GetBoundValue(), 22);
	});

	It("leaves the view destructed when its widget leaves the screen before the tick after a viewmodel compile, then constructs it", [this]()
	{
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), GetViewModel(Instance)))
		{
			return;
		}
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.ViewModelBlueprint);
		FKismetEditorUtilities::CompileBlueprint(Fixture.ViewModelBlueprint);

		// The host's last reference goes, so the widget destructs before the core ticker pass that constructs waiting views
		UUserWidget* Live = GetLive();
		const UMVVMView* View = Live ? Live->GetExtension<UMVVMView>() : nullptr;
		Host.Reset();
		FTSTicker::GetCoreTicker().Tick(0.f);
		if (!TestNotNull(TEXT("the replacing widget has a view"), View)
			|| !TestTrue(TEXT("the view of the widget off screen stays destructed"), !View->IsConstructed()))
		{
			return;
		}

		Host = StaticCastSharedRef<SObjectWidget>(Live->TakeWidget());
		TestTrue(TEXT("shown again, the widget constructs its view"), View->IsConstructed());
	});

	It("keeps an exposed created viewmodel through a widget tree rebuild and sets it in the widget property", [this]()
	{
		Fixture.ViewModelContext->bExposeInstanceInEditor = true;
		CompileWidget();
		UUserWidget* Live = GetLive();
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Live);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		const FObjectPropertyBase* ViewModelProperty =
			Live ? FindFProperty<FObjectPropertyBase>(Live->GetClass(), Fixture.ViewModelContext->GetViewModelName()) : nullptr;
		if (!TestNotNull(TEXT("the widget has its exposed viewmodel"), ViewModel)
			|| !TestNotNull(TEXT("the widget has the viewmodel property"), ViewModelProperty))
		{
			return;
		}
		ViewModel->SetValue(16);

		// The rebuild uninitializes the source, which clears the widget property the exposed instance is read from.
		Live->ReinitializeFromWidgetTree(Fixture.WidgetBlueprint->WidgetTree, {});

		TestTrue(TEXT("the same viewmodel"), GetViewModel(Live) == ViewModel);
		TestTrue(TEXT("in the widget property"), ViewModelProperty->GetObjectPropertyValue_InContainer(Live) == ViewModel);
		ViewModel->SetValue(17);
		TestEqual(TEXT("and it drives the widget"), GetBoundValue(), 17);
	});

	It("constructs again a view without viewmodels whose source is a nested widget of the compiled class", [this]()
	{
		// A Manual context that game code never set is not kept, so no view of the compile keeps a viewmodel.
		Fixture.ViewModelContext->CreationType = EMVVMBlueprintViewModelContextCreationType::Manual;
		Fixture.ViewModelContext->bOptional = true;
		CompileWidget();
		FTSTicker::GetCoreTicker().Tick(0.f);
		UWidgetBlueprint* OuterBlueprint = CreateOuterBlueprint();
		if (!OuterBlueprint || !TestNotNull(TEXT("the outer blueprint has an MVVM view"), Fixture.EditorSubsystem->RequestView(OuterBlueprint)))
		{
			return;
		}

		// The outer widget shows the nested widget's tooltip as its own, so the nested widget is the only source of its view.
		const FProperty* ToolTipProperty = UWidget::StaticClass()->FindPropertyByName(TEXT("ToolTipText"));
		FMVVMBlueprintPropertyPath SourcePath;
		SourcePath.SetWidgetName(TEXT("Nested"));
		SourcePath.SetPropertyPath(OuterBlueprint, UE::MVVM::FMVVMConstFieldVariant(ToolTipProperty));
		FMVVMBlueprintPropertyPath DestinationPath;
		DestinationPath.SetSelfContext();
		DestinationPath.SetPropertyPath(OuterBlueprint, UE::MVVM::FMVVMConstFieldVariant(ToolTipProperty));
		FMVVMBlueprintViewBinding& Binding = Fixture.EditorSubsystem->AddBinding(OuterBlueprint);
		Fixture.EditorSubsystem->SetSourcePathForBinding(OuterBlueprint, Binding, SourcePath);
		Fixture.EditorSubsystem->SetDestinationPathForBinding(OuterBlueprint, Binding, DestinationPath, false);
		FKismetEditorUtilities::CompileBlueprint(OuterBlueprint);

		UUserWidget* OuterInstance = CreateWidget<UUserWidget>(World, OuterBlueprint->GeneratedClass.Get());
		const TSharedRef<SWidget> OuterHost = OuterInstance->TakeWidget();
		const UMVVMView* OuterView = OuterInstance->GetExtension<UMVVMView>();
		if (TestNotNull(TEXT("the outer widget has a view"), OuterView) && TestTrue(TEXT("the outer widget's view is constructed"), OuterView->IsConstructed()))
		{
			CompileWidget();
			TestFalse(TEXT("the compile destructs the view, whose source it reinstances"), OuterView->IsConstructed());
			FTSTicker::GetCoreTicker().Tick(0.f);
			TestTrue(TEXT("the view is constructed again on the next tick"), OuterView->IsConstructed());
		}
		OuterInstance->ReleaseSlateResources(true);
	});

	It("initializes again the bindings game code initialized when a viewmodel compile constructs the view again", [this]()
	{
		Fixture.BlueprintView->GetSettings()->bInitializeSourcesOnConstruct = false;
		Fixture.BlueprintView->GetSettings()->bInitializeBindingsOnConstruct = false;
		CompileWidget();
		FTSTicker::GetCoreTicker().Tick(0.f);
		UUserWidget* Live = GetLive();
		UMVVMView* View = Live ? Live->GetExtension<UMVVMView>() : nullptr;
		if (!TestNotNull(TEXT("the widget has a view"), View)
			|| !TestFalse(TEXT("the view does not initialize its bindings on construct"), View->AreBindingsInitialized()))
		{
			return;
		}
		View->InitializeBindings();
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Live);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("game code initialized the view with a created viewmodel"), ViewModel))
		{
			return;
		}
		ViewModel->SetValue(25);

		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Fixture.ViewModelBlueprint);
		FKismetEditorUtilities::CompileBlueprint(Fixture.ViewModelBlueprint);
		FTSTicker::GetCoreTicker().Tick(0.f);

		const UMVVMView* NewView = GetLive() ? GetLive()->GetExtension<UMVVMView>() : nullptr;
		UMVVMViewBlueprintPreCompileTestViewModel* NewViewModel = GetViewModel(GetLive());
		TestTrue(TEXT("the view is constructed again"), NewView && NewView->IsConstructed());
		TestTrue(TEXT("with its bindings initialized again"), NewView && NewView->AreBindingsInitialized());
		TestEqual(TEXT("and the kept viewmodel's value"), NewViewModel ? NewViewModel->Value : INDEX_NONE, 25);
		if (NewViewModel)
		{
			NewViewModel->SetValue(26);
		}
		TestEqual(TEXT("which drives the widget"), GetBoundValue(), 26);
	});

	It("creates fresh viewmodels as before while the switch is off", [this]()
	{
		UMVVMViewBlueprintPreCompileTestViewModel* ViewModel = GetViewModel(Instance);
		const TStrongObjectPtr<UObject> KeepAlive(ViewModel);
		if (!TestNotNull(TEXT("the PIE widget created its viewmodel"), ViewModel))
		{
			return;
		}
		ViewModel->SetValue(31);
		LiveEditVariable->Set(false, ECVF_SetByConsole);

		Instance->ReinitializeFromWidgetTree(Fixture.WidgetBlueprint->WidgetTree, {});
		UMVVMViewBlueprintPreCompileTestViewModel* RebuiltViewModel = GetViewModel(Instance);
		TestTrue(TEXT("a tree rebuild creates a new viewmodel"), RebuiltViewModel && RebuiltViewModel != ViewModel);
		ClearBoundValue();

		CompileWidget();
		UMVVMViewBlueprintPreCompileTestViewModel* CompiledViewModel = GetViewModel(GetLive());
		TestTrue(TEXT("a compile rebuild creates a new viewmodel"), CompiledViewModel && CompiledViewModel != RebuiltViewModel);
		TestEqual(TEXT("which shows its default value"), GetBoundValue(), 0);
	});
}

#endif // WITH_AUTOMATION_WORKER

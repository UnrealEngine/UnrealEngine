// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/ActorPickerTestActor.h"
#include "Components/SceneComponent.h"

AActorPickerTestActor::AActorPickerTestActor()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

UE_DEFINE_TYPED_ELEMENT_DATA_RTTI(FActorPickerTestElementData);

UObject* UActorPickerTestObjectInterface::GetObject(const FTypedElementHandle& InElementHandle)
{
	const FActorPickerTestElementData* ElementData = InElementHandle.GetData<FActorPickerTestElementData>();
	return ElementData ? ElementData->Object.Get() : nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS

#include "ActorPickerElementUtils.h"
#include "ActorPickerMode.h"
#include "Components/ChildActorComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CoreGlobals.h"
#include "EditorModeActorPicker.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Engine/StaticMesh.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PreviewScene.h"
#include "Templates/RefCounting.h"

namespace
{
	/**
	 * @return Whether nothing is selected in the level editor and selection is unlocked, which the picks below rely on.
	 * The tests do not clear the selection themselves: that cannot be undone for a locked selection, nor for elements the
	 * selection state snapshot leaves out.
	 */
	bool RequireEmptyEditorSelection(FAutomationTestBase& Test)
	{
		const UTypedElementSelectionSet* Selection = GLevelEditorModeTools().GetEditorSelectionSet();
		if (Selection == nullptr || Selection->HasSelectedElements() || GEdSelectionLock)
		{
			Test.AddError(TEXT("This test requires an editor with nothing selected and selection unlocked."));
			return false;
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorPickerCancellationTest, "Editor.ActorPicker.SynchronousCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FActorPickerCancellationTest::RunTest(const FString& Parameters)
{
	IActorPickerMode& Picker = FModuleManager::LoadModuleChecked<FActorPickerModeModule>("ActorPickerMode");
	if (Picker.IsInActorPickingMode())
	{
		AddError(TEXT("A picking session is already active."));
		return false;
	}

	int32 Cancelled = 0;
	auto Begin = [this, &Picker, &Cancelled]()
	{
		Picker.BeginElementPickingMode(FOnShouldFilterElement(), FOnElementSelected::CreateLambda([this, &Cancelled](const FTypedElementHandle& Element)
		{
			TestFalse(TEXT("Cancellation supplies an unset handle"), Element.IsSet());
			++Cancelled;
		}));
		TestTrue(TEXT("The picking session started"), Picker.IsInActorPickingMode());
	};

	Begin();
	Picker.EndActorPickingMode();
	TestEqual(TEXT("End reports cancellation before returning"), Cancelled, 1);
	GLevelEditorModeTools().DestroyMode(FBuiltinEditorModes::EM_ActorPicker);
	TestEqual(TEXT("Deferred Exit does not call the released session again"), Cancelled, 1);

	Begin();
	// Focus loss and Escape deactivate through the mode manager instead of the module API.
	GLevelEditorModeTools().DeactivateMode(FBuiltinEditorModes::EM_ActorPicker);
	TestEqual(TEXT("Mode deactivation also reports cancellation immediately"), Cancelled, 2);
	Begin();
	TestEqual(TEXT("Reactivating before Exit does not repeat cancellation"), Cancelled, 2);
	Begin();
	TestEqual(TEXT("Replacing an active session cancels it once"), Cancelled, 3);

	// Ending the picker from the cancelled callback leaves the mode pending a deferred Exit.
	Picker.BeginElementPickingMode(FOnShouldFilterElement(), FOnElementSelected::CreateLambda([&Picker](const FTypedElementHandle&)
	{
		Picker.EndActorPickingMode();
	}));
	TestEqual(TEXT("The session that ends the picker on cancellation replaces the previous one"), Cancelled, 4);
	Begin();
	TestTrue(TEXT("A session started after its predecessor ended the picker is active"), Picker.IsInActorPickingMode());
	Picker.EndActorPickingMode();
	GLevelEditorModeTools().DestroyMode(FBuiltinEditorModes::EM_ActorPicker);
	TestEqual(TEXT("Each session is reported exactly once"), Cancelled, 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorPickerUnselectableElementTest, "Editor.ActorPicker.RejectUnselectableElement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FActorPickerUnselectableElementTest::RunTest(const FString& Parameters)
{
	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	const FName TypeName = FActorPickerTestElementData::StaticTypeName();
	if (Registry->GetRegisteredElementTypeId(TypeName) == 0)
	{
		Registry->RegisterElementType<FActorPickerTestElementData, /*bSupportScriptHandles=*/false>(TypeName);
		Registry->RegisterElementInterface<ITypedElementObjectInterface>(TypeName, NewObject<UActorPickerTestObjectInterface>());
	}

	const UTypedElementSelectionSet* Selection = GLevelEditorModeTools().GetEditorSelectionSet();
	if (!TestNotNull(TEXT("The level editor selection set exists"), Selection))
	{
		return false;
	}

	FPreviewScene Scene{FPreviewScene::ConstructionValues()};
	AActorPickerTestActor* Actor = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	TTypedElementOwner<FActorPickerTestElementData> Element = Registry->CreateElement<FActorPickerTestElementData>(TypeName);
	Element.GetDataChecked().Object = Actor;
	{
		const FTypedElementHandle Handle = Element.AcquireHandle();
		const TTypedElement<ITypedElementObjectInterface> ObjectElement = Registry->GetElement<ITypedElementObjectInterface>(Handle);
		TestTrue(TEXT("The element stands for the actor"), ObjectElement && ObjectElement.GetObject() == Actor);
		TestFalse(TEXT("A viewport click on the element would select nothing"),
			Selection->GetSelectionElement(Handle, ETypedElementSelectionMethod::Primary).IsSet());
		TestNull(TEXT("An element a viewport click cannot select is not a pick, whatever object it stands for"), UE::ActorPicker::GetPickedObject(Handle));
	}
	Registry->DestroyElement(Element);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorPickerSelectionParentTest, "Editor.ActorPicker.RootSelectionParent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FActorPickerSelectionParentTest::RunTest(const FString& Parameters)
{
	FPreviewScene Scene{FPreviewScene::ConstructionValues()};
	AActorPickerTestActor* Root = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	AActorPickerTestActor* Parent = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	AActorPickerTestActor* Child = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	Root->bSelectionParent = true;
	Parent->bSelectionParent = true;
	Parent->AttachToActor(Root, FAttachmentTransformRules::KeepWorldTransform);
	Child->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);

	TestFalse(TEXT("The attached actor is not a ChildActorComponent child"), Child->IsChildActor());
	TestTrue(TEXT("The attachment hierarchy redirects selection to its root"), Child->GetRootSelectionParent() == Root);
	TestTrue(TEXT("Actor hits resolve to the outermost selection parent"),
		UE::ActorPicker::GetPickedObject(UEngineElementsLibrary::AcquireEditorActorElementHandle(Child)) == Root);
	TestTrue(TEXT("Component hits resolve to the outermost selection parent"),
		UE::ActorPicker::GetPickedObject(UEngineElementsLibrary::AcquireEditorComponentElementHandle(Child->GetRootComponent())) == Root);

	Child->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	TestTrue(TEXT("An ordinary actor remains the picked object"),
		UE::ActorPicker::GetPickedObject(UEngineElementsLibrary::AcquireEditorActorElementHandle(Child)) == Child);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorPickerSMInstanceTest, "Editor.ActorPicker.RejectSMInstance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FActorPickerSMInstanceTest::RunTest(const FString& Parameters)
{
	FPreviewScene Scene{FPreviewScene::ConstructionValues()};
	AActorPickerTestActor* Owner = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	UInstancedStaticMeshComponent* Instances = NewObject<UInstancedStaticMeshComponent>(Owner);
	Owner->AddInstanceComponent(Instances);
	Instances->SetupAttachment(Owner->GetRootComponent());
	Instances->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Instances->RegisterComponent();
	const int32 InstanceIndex = Instances->AddInstance(FTransform::Identity);
	const FTypedElementHandle Instance = UEngineElementsLibrary::AcquireEditorSMInstanceElementHandle(Instances, InstanceIndex);
	// Instance elements are an opt-in; without them an instance hit arrives as its component and there is nothing to reject.
	const IConsoleVariable* InstanceElementsEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("TypedElements.EnableSMInstanceElements"));
	if (InstanceElementsEnabled != nullptr && !InstanceElementsEnabled->GetBool())
	{
		AddInfo(TEXT("Instance elements are disabled, so there is no instance element to reject."));
		return true;
	}
	if (!TestTrue(TEXT("A real SMInstance element is available"), Instance.IsSet()))
	{
		return false;
	}

	if (!RequireEmptyEditorSelection(*this))
	{
		return false;
	}
	UTypedElementSelectionSet* Selection = GLevelEditorModeTools().GetEditorSelectionSet();
	// Empty on entry, so clearing the instance selected below restores it.
	ON_SCOPE_EXIT { Selection->ClearSelection(FTypedElementSelectionOptions()); };
	TestTrue(TEXT("Without selection, the viewport would promote the instance to its owner"),
		Selection->GetSelectionElement(Instance, ETypedElementSelectionMethod::Primary)
			== UEngineElementsLibrary::AcquireEditorActorElementHandle(Owner));
	TestNull(TEXT("Object picking rejects the instance before owner remapping"), UE::ActorPicker::GetPickedObject(Instance));

	Selection->SelectElement(Instance, FTypedElementSelectionOptions());
	TestTrue(TEXT("With an instance selected, viewport remapping keeps the instance"),
		Selection->GetSelectionElement(Instance, ETypedElementSelectionMethod::Primary) == Instance);
	TestNull(TEXT("Object picking also rejects a selected instance"), UE::ActorPicker::GetPickedObject(Instance));
	TestTrue(TEXT("A direct component hit can still pick its owning actor"),
		UE::ActorPicker::GetPickedObject(UEngineElementsLibrary::AcquireEditorComponentElementHandle(Instances)) == Owner);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorPickerActorHitElementTest, "Editor.ActorPicker.ActorHitElement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FActorPickerActorHitElementTest::RunTest(const FString& Parameters)
{
	IActorPickerMode& Picker = FModuleManager::LoadModuleChecked<FActorPickerModeModule>("ActorPickerMode");
	if (Picker.IsInActorPickingMode())
	{
		AddError(TEXT("A picking session is already active."));
		return false;
	}

	FPreviewScene Scene{FPreviewScene::ConstructionValues()};
	AActorPickerTestActor* Actor = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>(FVector(100.0, 200.0, 300.0), FRotator::ZeroRotator);
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetupAttachment(Actor->GetRootComponent());
	Mesh->SetRelativeLocation(FVector(0.0, 0.0, 50.0));
	Mesh->RegisterComponent();

	if (!RequireEmptyEditorSelection(*this))
	{
		return false;
	}

	FTypedElementHandle Picked;
	ON_SCOPE_EXIT
	{
		Picker.EndActorPickingMode();
		GLevelEditorModeTools().DestroyMode(FBuiltinEditorModes::EM_ActorPicker);
	};

	// Clicks the mesh through the hit proxy the viewport's hit proxy pass reports for it.
	auto PickMesh = [&Picker, &Picked, Actor, Mesh]() -> bool
	{
		Picked = FTypedElementHandle();
		Picker.BeginElementPickingMode(FOnShouldFilterElement(), FOnElementSelected::CreateLambda([&Picked](const FTypedElementHandle& Element)
		{
			Picked = Element;
		}));
		FEdModeActorPicker* Mode = GLevelEditorModeTools().GetActiveModeTyped<FEdModeActorPicker>(FBuiltinEditorModes::EM_ActorPicker);
		if (Mode == nullptr)
		{
			return false;
		}
		const TRefCountPtr<HActor> Hit(new HActor(Actor, Mesh));
		Mode->OnTrySelectActor(Hit);
		return true;
	};

	if (!TestTrue(TEXT("The picking session started"), PickMesh()))
	{
		return false;
	}
	TestTrue(TEXT("An actor hit is handed out as the actor element, not as the component that was hit"),
		Picked == UEngineElementsLibrary::AcquireEditorActorElementHandle(Actor));

	FTransform PickedTransform;
	const TTypedElement<ITypedElementWorldInterface> WorldElement = UTypedElementRegistry::GetInstance()->GetElement<ITypedElementWorldInterface>(Picked);
	if (TestTrue(TEXT("The picked element has a world transform"), WorldElement && WorldElement.GetWorldTransform(PickedTransform)))
	{
		TestTrue(TEXT("Align Grid To Actor reads the actor transform, not the offset component transform"),
			PickedTransform.GetTranslation().Equals(Actor->GetActorLocation()));
	}

	AActorPickerTestActor* Parent = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	Parent->bSelectionParent = true;
	Actor->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
	if (!TestTrue(TEXT("The second picking session started"), PickMesh()))
	{
		return false;
	}
	TestTrue(TEXT("An actor hit climbs to the root selection parent, as actor picking does"),
		Picked == UEngineElementsLibrary::AcquireEditorActorElementHandle(Parent));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActorPickerChildActorWithoutSelectionParentTest, "Editor.ActorPicker.ChildActorWithoutSelectionParent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FActorPickerChildActorWithoutSelectionParentTest::RunTest(const FString& Parameters)
{
	IActorPickerMode& Picker = FModuleManager::LoadModuleChecked<FActorPickerModeModule>("ActorPickerMode");
	if (Picker.IsInActorPickingMode())
	{
		AddError(TEXT("A picking session is already active."));
		return false;
	}

	// With per-instance child actor properties, a child actor is a selection child whose parent actor is not its selection parent.
	IConsoleVariable* PerInstanceChildActorProperties = IConsoleManager::Get().FindConsoleVariable(TEXT("cac.ExperimentalAllowPerInstanceChildActorProperties"));
	if (!TestNotNull(TEXT("The per-instance child actor properties setting exists"), PerInstanceChildActorProperties))
	{
		return false;
	}
	// Set at its current priority, which is always accepted and leaves the setting with the priority it had once restored.
	const int32 PreviousSetting = PerInstanceChildActorProperties->GetInt();
	const EConsoleVariableFlags SettingPriority = static_cast<EConsoleVariableFlags>(PerInstanceChildActorProperties->GetFlags() & ECVF_SetByMask);
	PerInstanceChildActorProperties->Set(1, SettingPriority);
	ON_SCOPE_EXIT { PerInstanceChildActorProperties->Set(PreviousSetting, SettingPriority); };

	FPreviewScene Scene{FPreviewScene::ConstructionValues()};
	AActorPickerTestActor* Host = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	UChildActorComponent* ChildActorComponent = NewObject<UChildActorComponent>(Host);
	// A class other than the host's, which the child actor cycle guard would refuse to spawn.
	ChildActorComponent->SetChildActorClass(ATargetPoint::StaticClass());
	Host->AddInstanceComponent(ChildActorComponent);
	ChildActorComponent->SetupAttachment(Host->GetRootComponent());
	ChildActorComponent->RegisterComponent();
	AActor* ChildActor = ChildActorComponent->GetChildActor();
	if (!TestNotNull(TEXT("The child actor was created"), ChildActor))
	{
		return false;
	}
	TestTrue(TEXT("The child actor is a selection child with no selection parent"),
		ChildActor->IsSelectionChild() && ChildActor->GetRootSelectionParent() == nullptr);

	if (!RequireEmptyEditorSelection(*this))
	{
		return false;
	}

	FTypedElementHandle Picked;
	ON_SCOPE_EXIT
	{
		Picker.EndActorPickingMode();
		GLevelEditorModeTools().DestroyMode(FBuiltinEditorModes::EM_ActorPicker);
	};
	// Clicks through the hit proxy the viewport reports for a primitive of the child actor, or for the child actor itself.
	auto Pick = [this, &Picker, &Picked](AActor* InActor, const UPrimitiveComponent* InComponent) -> bool
	{
		Picked = FTypedElementHandle();
		Picker.BeginElementPickingMode(FOnShouldFilterElement(), FOnElementSelected::CreateLambda([&Picked](const FTypedElementHandle& Element)
		{
			Picked = Element;
		}));
		FEdModeActorPicker* Mode = GLevelEditorModeTools().GetActiveModeTyped<FEdModeActorPicker>(FBuiltinEditorModes::EM_ActorPicker);
		if (!TestNotNull(TEXT("The picking session started"), Mode))
		{
			return false;
		}
		const TRefCountPtr<HActor> Hit(new HActor(InActor, InComponent));
		Mode->OnTrySelectActor(Hit);
		return true;
	};

	if (!Pick(ChildActor, nullptr))
	{
		return false;
	}
	TestTrue(TEXT("A child actor hit with no selection parent is picked as itself, as a viewport click selects it"),
		Picked == UEngineElementsLibrary::AcquireEditorActorElementHandle(ChildActor));

	UStaticMeshComponent* ChildMesh = NewObject<UStaticMeshComponent>(ChildActor);
	ChildActor->AddInstanceComponent(ChildMesh);
	ChildMesh->SetupAttachment(ChildActor->GetRootComponent());
	ChildMesh->RegisterComponent();
	if (!Pick(ChildActor, ChildMesh))
	{
		return false;
	}
	TestTrue(TEXT("A component hit on the child actor is picked as its parent actor, as a viewport click selects it"),
		Picked == UEngineElementsLibrary::AcquireEditorActorElementHandle(Host));

	AActorPickerTestActor* Root = Scene.GetWorld()->SpawnActor<AActorPickerTestActor>();
	Root->bSelectionParent = true;
	Host->AttachToActor(Root, FAttachmentTransformRules::KeepWorldTransform);
	if (!Pick(ChildActor, ChildMesh))
	{
		return false;
	}
	TestTrue(TEXT("A component hit on the child actor climbs to the root selection parent of its parent actor"),
		Picked == UEngineElementsLibrary::AcquireEditorActorElementHandle(Root));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

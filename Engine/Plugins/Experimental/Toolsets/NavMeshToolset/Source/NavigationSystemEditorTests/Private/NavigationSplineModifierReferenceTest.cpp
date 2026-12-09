// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "NavigationEditorTestEnvironment.h"
#include "NavigationScriptingTestUtils.h"
#include "NavigationSplineModifierTestActor.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "SplineNavModifierComponent.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;
using UE::Navigation::ScriptingTestUtils::CaptureScriptError;
using UE::Navigation::ScriptingTestUtils::FScopedBlankWorld;
using UE::Navigation::ScriptingTestUtils::RunPython;

namespace UE::NavigationEditor::SplineModifierReferenceTest
{

// What the editor's Add Component produces on a placed actor.
template <typename ComponentType>
ComponentType* AddInstanceComponent(AActor& Actor, const FName Name)
{
	ComponentType* Component = NewObject<ComponentType>(&Actor, Name, RF_Transactional);
	Component->CreationMethod = EComponentCreationMethod::Instance;
	Actor.AddInstanceComponent(Component);
	return Component;
}

USplineComponent* AddInstanceSpline(AActor& Actor, const FName Name)
{
	USplineComponent* Spline = AddInstanceComponent<USplineComponent>(Actor, Name);
	if (Actor.GetRootComponent() != nullptr)
	{
		Spline->SetupAttachment(Actor.GetRootComponent());
	}
	Spline->AddSplinePoint(FVector(800.0, 0.0, 0.0), ESplineCoordinateSpace::World);
	Spline->RegisterComponent();
	return Spline;
}

struct FInstanceFixture
{
	AActor* Actor = nullptr;
	USplineComponent* Spline = nullptr;
	USplineNavModifierComponent* Modifier = nullptr;
};

// A plain actor whose root is a scene component, with an instance-added spline and modifier; the modifier's reference is empty.
FInstanceFixture SpawnInstanceFixture(UWorld& World)
{
	FInstanceFixture Fixture;
	Fixture.Actor = World.SpawnActor<AActor>();
	if (Fixture.Actor == nullptr)
	{
		return Fixture;
	}
	USceneComponent* Root = AddInstanceComponent<USceneComponent>(*Fixture.Actor, TEXT("Root"));
	Fixture.Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	Fixture.Spline = AddInstanceSpline(*Fixture.Actor, TEXT("Spline"));
	Fixture.Modifier = AddInstanceComponent<USplineNavModifierComponent>(*Fixture.Actor, TEXT("SplineNavModifier"));
	Fixture.Modifier->RegisterComponent();
	return Fixture;
}

const FComponentReference& ReadAttachedSpline(const USplineNavModifierComponent& Modifier)
{
	const FStructProperty* Property = CastFieldChecked<FStructProperty>(
		USplineNavModifierComponent::StaticClass()->FindPropertyByName(TEXT("AttachedSpline")));
	return *Property->ContainerPtrToValuePtr<FComponentReference>(&Modifier);
}

FString SetSpline(USplineNavModifierComponent* Modifier, USplineComponent* Spline)
{
	return CaptureScriptError([Modifier, Spline]()
	{
		UNavigationEditorSubsystem::SetSplineNavModifierSpline(Modifier, Spline);
	});
}

} // namespace UE::NavigationEditor::SplineModifierReferenceTest

using UE::NavigationEditor::SplineModifierReferenceTest::AddInstanceComponent;
using UE::NavigationEditor::SplineModifierReferenceTest::AddInstanceSpline;
using UE::NavigationEditor::SplineModifierReferenceTest::FInstanceFixture;
using UE::NavigationEditor::SplineModifierReferenceTest::ReadAttachedSpline;
using UE::NavigationEditor::SplineModifierReferenceTest::SetSpline;
using UE::NavigationEditor::SplineModifierReferenceTest::SpawnInstanceFixture;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSplineModifierReference_SetNamesInstanceSpline,
	"System.Navigation.Scripting.SplineModifier.SetNamesInstanceSpline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSplineModifierReference_SetNamesInstanceSpline::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	const FInstanceFixture Fixture = SpawnInstanceFixture(*Environment.World);
	if (!TestNotNull(TEXT("Actor spawned"), Fixture.Actor))
	{
		return false;
	}

	TestTrue(TEXT("No script error"), SetSpline(Fixture.Modifier, Fixture.Spline).IsEmpty());
	const FComponentReference& Reference = ReadAttachedSpline(*Fixture.Modifier);
	TestEqual(TEXT("The reference names the instance spline by its path"), Reference.PathToComponent, Fixture.Spline->GetName());
	TestTrue(TEXT("The reference names no variable"), Reference.ComponentProperty.IsNone());
	TestFalse(TEXT("The reference names no other actor"), Reference.OtherActor.IsValid());
	TestEqual(TEXT("The getter returns the spline"), UNavigationEditorSubsystem::GetSplineNavModifierSpline(Fixture.Modifier), Fixture.Spline);

	TestTrue(TEXT("The update raises nothing"), CaptureScriptError([&Fixture]()
	{
		UNavigationEditorSubsystem::UpdateSplineNavModifier(Fixture.Modifier);
	}).IsEmpty());
	const FBox Bounds = Fixture.Modifier->GetNavigationBounds();
	TestTrue(TEXT("The modifier's bounds follow the spline"), Bounds.IsValid && Bounds.IsInside(FVector(700.0, 0.0, 0.0)));

	// the Python surface, on a second fixture so the call above does not make it a no-op
	const FInstanceFixture PythonFixture = SpawnInstanceFixture(*Environment.World);
	if (!TestNotNull(TEXT("Second actor spawned"), PythonFixture.Actor))
	{
		return false;
	}
	RunPython(*this, FString::Printf(TEXT(
		"modifier = unreal.find_object(None, '%s')\n"
		"spline = unreal.find_object(None, '%s')\n"
		"unreal.NavigationEditorSubsystem.set_spline_nav_modifier_spline(modifier, spline)\n"
		"assert unreal.NavigationEditorSubsystem.get_spline_nav_modifier_spline(modifier) == spline\n"
		"assert modifier.get_editor_property('attached_spline').get_editor_property('path_to_component') == spline.get_name()\n")
		, *PythonFixture.Modifier->GetPathName(), *PythonFixture.Spline->GetPathName()));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSplineModifierReference_SetNamesNativeSplineByVariable,
	"System.Navigation.Scripting.SplineModifier.SetNamesNativeSplineByVariable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSplineModifierReference_SetNamesNativeSplineByVariable::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ANavigationSplineModifierTestActor* Actor = Environment.World->SpawnActor<ANavigationSplineModifierTestActor>();
	if (!TestNotNull(TEXT("Actor spawned"), Actor))
	{
		return false;
	}

	TestTrue(TEXT("No script error"), SetSpline(Actor->Modifier, Actor->Spline).IsEmpty());
	const FComponentReference& Reference = ReadAttachedSpline(*Actor->Modifier);
	TestEqual(TEXT("The reference names the spline's variable"), Reference.ComponentProperty, FName(TEXT("Spline")));
	TestTrue(TEXT("The reference has no path"), Reference.PathToComponent.IsEmpty());
	TestEqual(TEXT("The getter returns the spline"), UNavigationEditorSubsystem::GetSplineNavModifierSpline(Actor->Modifier), Actor->Spline.Get());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSplineModifierReference_ClearAndRootFallback,
	"System.Navigation.Scripting.SplineModifier.ClearAndRootFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSplineModifierReference_ClearAndRootFallback::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	const FInstanceFixture Fixture = SpawnInstanceFixture(*Environment.World);
	if (!TestNotNull(TEXT("Actor spawned"), Fixture.Actor))
	{
		return false;
	}

	TestTrue(TEXT("Set raises nothing"), SetSpline(Fixture.Modifier, Fixture.Spline).IsEmpty());
	TestTrue(TEXT("Clear raises nothing"), SetSpline(Fixture.Modifier, nullptr).IsEmpty());
	TestTrue(TEXT("The cleared reference is empty"), ReadAttachedSpline(*Fixture.Modifier) == FComponentReference());
	TestNull(TEXT("An empty reference on an actor whose root is not a spline resolves to none")
		, UNavigationEditorSubsystem::GetSplineNavModifierSpline(Fixture.Modifier));

	AActor* RootSplineActor = Environment.World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Root spline actor spawned"), RootSplineActor))
	{
		return false;
	}
	USplineComponent* RootSpline = AddInstanceSpline(*RootSplineActor, TEXT("RootSpline"));
	RootSplineActor->SetRootComponent(RootSpline);
	USplineNavModifierComponent* RootModifier = AddInstanceComponent<USplineNavModifierComponent>(*RootSplineActor, TEXT("SplineNavModifier"));
	RootModifier->RegisterComponent();
	TestEqual(TEXT("An empty reference resolves to a root spline"), UNavigationEditorSubsystem::GetSplineNavModifierSpline(RootModifier), RootSpline);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSplineModifierReference_Undo,
	"System.Navigation.Scripting.SplineModifier.Undo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSplineModifierReference_Undo::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	if (!TestNotNull(TEXT("The editor is running"), GEditor))
	{
		return false;
	}
	const FInstanceFixture Fixture = SpawnInstanceFixture(*Environment.World);
	if (!TestNotNull(TEXT("Actor spawned"), Fixture.Actor))
	{
		return false;
	}

	TestTrue(TEXT("Set raises nothing"), SetSpline(Fixture.Modifier, Fixture.Spline).IsEmpty());
	TestEqual(TEXT("The set took effect"), UNavigationEditorSubsystem::GetSplineNavModifierSpline(Fixture.Modifier), Fixture.Spline);
	TestTrue(TEXT("The set can be undone"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores the empty reference"), ReadAttachedSpline(*Fixture.Modifier) == FComponentReference());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSplineModifierReference_SameSplineIsNoOp,
	"System.Navigation.Scripting.SplineModifier.SameSplineIsNoOp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSplineModifierReference_SameSplineIsNoOp::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	const UTransactor* Transactor = GEditor != nullptr ? GEditor->Trans.Get() : nullptr;
	if (!TestNotNull(TEXT("The editor has a transaction buffer"), Transactor))
	{
		return false;
	}
	const FInstanceFixture Fixture = SpawnInstanceFixture(*Environment.World);
	if (!TestNotNull(TEXT("Actor spawned"), Fixture.Actor))
	{
		return false;
	}
	USplineComponent* SplineB = AddInstanceSpline(*Fixture.Actor, TEXT("SplineB"));

	TestTrue(TEXT("Set raises nothing"), SetSpline(Fixture.Modifier, Fixture.Spline).IsEmpty());

	int32 NumModifierChanges = 0;
	const FDelegateHandle Handle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
		[Modifier = Fixture.Modifier, &NumModifierChanges] AUTORTFM_ENABLE (UObject* Object, FPropertyChangedEvent&)
		{
			NumModifierChanges += Object == Modifier ? 1 : 0;
		});
	const int32 UndoCountBefore = Transactor->GetQueueLength();
	TestTrue(TEXT("Setting the same spline raises nothing"), SetSpline(Fixture.Modifier, Fixture.Spline).IsEmpty());
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(Handle);
	TestEqual(TEXT("Setting the same spline notifies nothing"), NumModifierChanges, 0);
	TestEqual(TEXT("Setting the same spline records no undo step"), Transactor->GetQueueLength(), UndoCountBefore);

	TestTrue(TEXT("Setting another spline raises nothing"), SetSpline(Fixture.Modifier, SplineB).IsEmpty());
	TestEqual(TEXT("The getter returns the other spline"), UNavigationEditorSubsystem::GetSplineNavModifierSpline(Fixture.Modifier), SplineB);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSplineModifierReference_Raises,
	"System.Navigation.Scripting.SplineModifier.Raises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSplineModifierReference_Raises::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Set with a null component raises"), SetSpline(nullptr, nullptr).Contains(TEXT("Component must not be null or destroyed")));
	TestTrue(TEXT("Get with a null component raises"), CaptureScriptError([]()
	{
		UNavigationEditorSubsystem::GetSplineNavModifierSpline(nullptr);
	}).Contains(TEXT("Component must not be null or destroyed")));

	USplineNavModifierComponent* Ownerless = NewObject<USplineNavModifierComponent>(GetTransientPackage());
	TestTrue(TEXT("Set on a component without an owner raises"), SetSpline(Ownerless, nullptr).Contains(TEXT("has no valid owning actor")));
	TestTrue(TEXT("Get on a component without an owner raises"), CaptureScriptError([Ownerless]()
	{
		UNavigationEditorSubsystem::GetSplineNavModifierSpline(Ownerless);
	}).Contains(TEXT("has no valid owning actor")));

	ANavigationSplineModifierTestActor* Defaults = GetMutableDefault<ANavigationSplineModifierTestActor>();
	TestTrue(TEXT("Set on a class default's component raises"), SetSpline(Defaults->Modifier, Defaults->Spline).Contains(TEXT("is a template")));
	TestTrue(TEXT("The class default's reference is untouched"), ReadAttachedSpline(*Defaults->Modifier) == FComponentReference());

	{
		const FScopedBlankWorld Blank(TEXT("NavigationSplineModifierReferenceBlankWorld"));
		const FInstanceFixture GameFixture = SpawnInstanceFixture(*Blank.World);
		if (TestNotNull(TEXT("The game world spawned an actor"), GameFixture.Actor))
		{
			TestTrue(TEXT("Set in a game world raises")
				, SetSpline(GameFixture.Modifier, GameFixture.Spline).Contains(TEXT("is not in an editor world")));
		}
	}
	{
		UWorld* InactiveWorld = UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld*/ false
			, TEXT("NavigationSplineModifierReferenceInactiveWorld"));
		InactiveWorld->SetNavigationSystem(nullptr);
		const FInstanceFixture InactiveFixture = SpawnInstanceFixture(*InactiveWorld);
		if (TestNotNull(TEXT("The inactive world spawned an actor"), InactiveFixture.Actor))
		{
			TestTrue(TEXT("Set in an inactive world raises")
				, SetSpline(InactiveFixture.Modifier, InactiveFixture.Spline).Contains(TEXT("is not in an editor world")));
		}
		InactiveWorld->DestroyWorld(/*bInformEngineOfWorld*/ false);
		InactiveWorld->RemoveFromRoot();
	}

	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return Environment.bSkipped;
	}
	ANavigationSplineModifierTestActor* NativeActor = Environment.World->SpawnActor<ANavigationSplineModifierTestActor>();
	const FInstanceFixture Fixture = SpawnInstanceFixture(*Environment.World);
	const FInstanceFixture OtherFixture = SpawnInstanceFixture(*Environment.World);
	if (!TestNotNull(TEXT("Native actor spawned"), NativeActor) || !TestNotNull(TEXT("Actor spawned"), Fixture.Actor)
		|| !TestNotNull(TEXT("Other actor spawned"), OtherFixture.Actor))
	{
		return false;
	}

	TestTrue(TEXT("Set on a modifier whose archetype is not editable when inherited raises")
		, SetSpline(NativeActor->LockedModifier, NativeActor->Spline).Contains(TEXT("is not editable")));

	USplineComponent* Destroyed = NewObject<USplineComponent>(Fixture.Actor, TEXT("DestroyedSpline"));
	Destroyed->MarkAsGarbage();
	TestTrue(TEXT("Set with a destroyed spline raises"), SetSpline(Fixture.Modifier, Destroyed).Contains(TEXT("Spline must not be destroyed")));

	TestTrue(TEXT("Set with another actor's spline raises")
		, SetSpline(Fixture.Modifier, OtherFixture.Spline).Contains(TEXT("the modifier's spline must be on its own actor")));

	// NewObject leaves CreationMethod at Native, and no property of the plain actor points at it
	USplineComponent* Unlisted = NewObject<USplineComponent>(Fixture.Actor, TEXT("UnlistedSpline"));
	TestTrue(TEXT("Set with a native spline no property points at raises")
		, SetSpline(Fixture.Modifier, Unlisted).Contains(TEXT("cannot be picked as a Nav Modifier Spline")));
	USplineComponent* ConstructionScriptSpline = NewObject<USplineComponent>(Fixture.Actor, TEXT("ConstructionScriptSpline"));
	ConstructionScriptSpline->CreationMethod = EComponentCreationMethod::UserConstructionScript;
	TestTrue(TEXT("Set with a user construction script spline raises")
		, SetSpline(Fixture.Modifier, ConstructionScriptSpline).Contains(TEXT("cannot be picked as a Nav Modifier Spline")));

	TestTrue(TEXT("Set with a spline held only in an array raises")
		, SetSpline(NativeActor->Modifier, NativeActor->ArraySplines[0]).Contains(TEXT("cannot be named by a component reference")));
	TestTrue(TEXT("A refused set writes nothing"), ReadAttachedSpline(*NativeActor->Modifier) == FComponentReference());
	TestTrue(TEXT("Refused sets write nothing on the instance fixture"), ReadAttachedSpline(*Fixture.Modifier) == FComponentReference());

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

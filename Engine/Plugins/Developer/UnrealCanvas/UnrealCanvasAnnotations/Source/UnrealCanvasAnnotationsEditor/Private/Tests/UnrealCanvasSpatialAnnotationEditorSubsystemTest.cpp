// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/ScriptExceptionCapture.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Math/Transform.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "UObject/Package.h"

#include "UnrealCanvasSpatialAnnotationActor.h"
#include "UnrealCanvasSpatialAnnotationComponent.h"
#include "UnrealCanvasSpatialAnnotationEditorSubsystem.h"
#include "UnrealCanvasSpatialAnnotationLabels.h"
#include "UnrealCanvasSpatialAnnotationOps.h"
#include "UnrealCanvasSpatialAnnotationsSettings.h"
#include "SceneCaptureService.h"

namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UUnrealCanvasSpatialAnnotationEditorSubsystem* GetSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UUnrealCanvasSpatialAnnotationEditorSubsystem>() : nullptr;
	}

	/** Runs Call in a script frame, where RaiseScriptError reports as it does from Python or MCP, and returns what it raised. */
	FString CaptureErrors(TFunctionRef<void()> Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Call]() { Call(); });
		return Capture.GetCapturedMessage();
	}

	/**
	 * Makes new annotations scratch work, and puts back every setting and display state a test may change.
	 * Removes what the test created, then restores the level's dirty flag: persisting and removing a persisted
	 * annotation both dirty it.
	 */
	class FScratchScope
	{
	public:
		FScratchScope()
			: Settings(*GetMutableDefault<UUnrealCanvasSpatialAnnotationsSettings>())
			, SavedSettings{ Settings.bPersistNewAnnotationsToLevel, Settings.bAnnotatedAlwaysOnTop, Settings.CaptureStage }
			, SavedGroups(UnrealCanvasSpatialAnnotation::GroupState())
			, bSavedLabels(UnrealCanvasSpatialAnnotation::AreLabelsVisible())
			, bSavedOverlay(FSceneCaptureService::Get().IsShowAnnotationsInViewport())
		{
			Settings.bPersistNewAnnotationsToLevel = false;
			UnrealCanvasSpatialAnnotation::SetAllAnnotationGroupsVisible(true);
			if (const UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld(); World && World->PersistentLevel)
			{
				LevelPackage = World->PersistentLevel->GetPackage();
				bLevelWasDirty = LevelPackage->IsDirty();
			}
		}

		~FScratchScope()
		{
			for (const TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>& Annotation : Annotations)
			{
				if (Annotation.IsValid())
				{
					UnrealCanvasSpatialAnnotation::RemoveAnnotation(Annotation.Get());
				}
			}
			for (const TWeakObjectPtr<AActor>& Actor : Actors)
			{
				if (Actor.IsValid())
				{
					Actor->Destroy();
				}
			}
			Settings.bPersistNewAnnotationsToLevel = SavedSettings.bPersist;
			Settings.bAnnotatedAlwaysOnTop = SavedSettings.bAlwaysOnTop;
			Settings.CaptureStage = SavedSettings.CaptureStage;
			UnrealCanvasSpatialAnnotation::GroupState() = SavedGroups;
			UnrealCanvasSpatialAnnotation::SetLabelsVisible(bSavedLabels);
			FSceneCaptureService::Get().SetShowAnnotationsInViewport(bSavedOverlay);
			if (UPackage* Package = LevelPackage.Get())
			{
				Package->SetDirtyFlag(bLevelWasDirty);
			}
		}

		void Track(const FUnrealCanvasSpatialAnnotationInfo& Info)
		{
			Annotations.Add(Info.Annotation.Get());
		}

		/** A transient cube actor, so the level stays clean. */
		AStaticMeshActor* SpawnCube(UWorld* World)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			AStaticMeshActor* Cube = World->SpawnActor<AStaticMeshActor>(FVector(400.0, 0.0, 100.0), FRotator::ZeroRotator, Params);
			Cube->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
			Actors.Add(Cube);
			return Cube;
		}

		AActor* SpawnEmptyActor(UWorld* World)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
			Actors.Add(Actor);
			return Actor;
		}

	private:
		struct FSavedSettings
		{
			bool bPersist;
			bool bAlwaysOnTop;
			EUnrealCanvasAnnotationCaptureStage CaptureStage;
		};

		UUnrealCanvasSpatialAnnotationsSettings& Settings;
		FSavedSettings SavedSettings;
		UnrealCanvasSpatialAnnotation::FGroupState SavedGroups;
		bool bSavedLabels;
		bool bSavedOverlay;
		TWeakObjectPtr<UPackage> LevelPackage;
		bool bLevelWasDirty = false;
		TArray<TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent>> Annotations;
		TArray<TWeakObjectPtr<AActor>> Actors;
	};

	bool ContainsAnnotation(const TArray<FUnrealCanvasSpatialAnnotationInfo>& Infos, const UUnrealCanvasSpatialAnnotationComponent* Annotation)
	{
		return Infos.ContainsByPredicate([Annotation](const FUnrealCanvasSpatialAnnotationInfo& Info) { return Info.Annotation == Annotation; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUnrealCanvasSpatialAnnotationSubsystemProxyTest,
	"System.Editor.UnrealCanvasAnnotations.EditorSubsystem.ProxyLifecycle",
	UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests::TestFlags)

bool FUnrealCanvasSpatialAnnotationSubsystemProxyTest::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests;

	UUnrealCanvasSpatialAnnotationEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	FScratchScope Scratch;

	FUnrealCanvasSpatialAnnotationInfo Placed;
	const FTransform Transform(FRotator(0.0, 45.0, 0.0), FVector(100.0, 200.0, 50.0), FVector(2.0));
	TestEqual(TEXT("Place raises nothing"), CaptureErrors([Subsystem, &Placed, &Transform]()
	{
		Placed = Subsystem->PlaceAnnotation(TEXT("make it bronze"), Transform, 3, EUnrealCanvasAnnotationShape::Cube);
	}), FString());
	if (!TestNotNull(TEXT("Placed annotation"), Placed.Annotation.Get()))
	{
		return false;
	}
	Scratch.Track(Placed);

	TestTrue(TEXT("A placed annotation is a proxy"), Placed.bIsProxy);
	TestFalse(TEXT("Scratch work is not persisted"), Placed.bPersisted);
	TestEqual(TEXT("Group"), Placed.Group, 3);
	TestEqual(TEXT("Prompt"), Placed.Prompt, FString(TEXT("make it bronze")));
	TestTrue(TEXT("Scale applied"), Placed.Owner->GetActorScale3D().Equals(FVector(2.0)));
	TestTrue(TEXT("Listed"), ContainsAnnotation(Subsystem->GetAnnotations(), Placed.Annotation));

	FUnrealCanvasSpatialAnnotationInfo Found;
	CaptureErrors([Subsystem, &Found, &Placed]() { Found = Subsystem->FindAnnotation(Placed.Id); });
	TestTrue(TEXT("Found by id"), Found.Annotation == Placed.Annotation);

	TestEqual(TEXT("Edits raise nothing"), CaptureErrors([Subsystem, &Placed]()
	{
		Subsystem->SetAnnotationPrompt(Placed.Annotation, TEXT("make it gold"));
		Subsystem->SetAnnotationGroup(Placed.Annotation, 5);
		Subsystem->SetAnnotationShape(Placed.Annotation, EUnrealCanvasAnnotationShape::Sphere);
	}), FString());
	TestEqual(TEXT("Prompt updated"), Placed.Annotation->Prompt, FString(TEXT("make it gold")));
	TestTrue(TEXT("Group updated"), Placed.Annotation->Group == EUnrealCanvasAnnotationGroup::Group5);
	TestTrue(TEXT("Recoloured"), Placed.Annotation->Color.Equals(UnrealCanvasAnnotationGroups::GroupColorLinear(EUnrealCanvasAnnotationGroup::Group5)));
	const AUnrealCanvasSpatialAnnotationActor* Proxy = Cast<AUnrealCanvasSpatialAnnotationActor>(Placed.Owner.Get());
	TestTrue(TEXT("Shape changed"), Proxy && Proxy->ProxyMesh->GetStaticMesh() && Proxy->ProxyMesh->GetStaticMesh()->GetName() == TEXT("Sphere"));

	AActor* Owner = Placed.Owner.Get();
	TestEqual(TEXT("Remove raises nothing"), CaptureErrors([Subsystem, &Placed]() { Subsystem->RemoveAnnotation(Placed.Annotation); }), FString());
	TestFalse(TEXT("The proxy actor is gone"), IsValid(Owner));
	TestFalse(TEXT("No longer listed"), ContainsAnnotation(Subsystem->GetAnnotations(), Placed.Annotation));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUnrealCanvasSpatialAnnotationSubsystemActorTest,
	"System.Editor.UnrealCanvasAnnotations.EditorSubsystem.AnnotateActor",
	UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests::TestFlags)

bool FUnrealCanvasSpatialAnnotationSubsystemActorTest::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests;

	UUnrealCanvasSpatialAnnotationEditorSubsystem* Subsystem = GetSubsystem();
	UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem) || !TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	FScratchScope Scratch;
	AStaticMeshActor* Cube = Scratch.SpawnCube(World);

	FUnrealCanvasSpatialAnnotationInfo Annotated;
	TestEqual(TEXT("Annotate raises nothing"), CaptureErrors([Subsystem, &Annotated, Cube]()
	{
		Annotated = Subsystem->AnnotateActor(Cube, TEXT("make it marble"), 2, /*bShowLabel*/ false);
	}), FString());
	if (!TestNotNull(TEXT("Annotation"), Annotated.Annotation.Get()))
	{
		return false;
	}
	Scratch.Track(Annotated);

	TestFalse(TEXT("Not a proxy"), Annotated.bIsProxy);
	TestTrue(TEXT("Owned by the cube"), Annotated.Owner == Cube);
	const UStaticMeshComponent* Mesh = Cube->GetStaticMeshComponent();
	TestTrue(TEXT("Marked in custom depth"), Mesh->bRenderCustomDepth);
	TestEqual(TEXT("Stencil is group + 1"), Mesh->CustomDepthStencilValue, UnrealCanvasAnnotationGroups::StencilValue(EUnrealCanvasAnnotationGroup::Group2));

	int32 Removed = 0;
	const TArray<AActor*> Targets = { Cube };
	TestEqual(TEXT("Remove raises nothing"), CaptureErrors([Subsystem, &Removed, &Targets]()
	{
		Removed = Subsystem->RemoveAnnotationsFromActors(Targets);
	}), FString());
	TestEqual(TEXT("One removed"), Removed, 1);
	TestFalse(TEXT("Custom depth cleared"), Mesh->bRenderCustomDepth);
	TestEqual(TEXT("Stencil cleared"), Mesh->CustomDepthStencilValue, 0);
	TestTrue(TEXT("The cube stays"), IsValid(Cube));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUnrealCanvasSpatialAnnotationSubsystemGroupsTest,
	"System.Editor.UnrealCanvasAnnotations.EditorSubsystem.Groups",
	UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests::TestFlags)

bool FUnrealCanvasSpatialAnnotationSubsystemGroupsTest::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests;

	UUnrealCanvasSpatialAnnotationEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	FScratchScope Scratch;

	TestEqual(TEXT("Group calls raise nothing"), CaptureErrors([Subsystem]()
	{
		Subsystem->SetActiveGroup(1);
		Subsystem->SetVisibleGroups({ 4, 2 });
	}), FString());
	TestTrue(TEXT("Visible groups, ascending"), Subsystem->GetVisibleGroups() == TArray<int32>({ 2, 4 }));
	TestEqual(TEXT("A hidden active group moves to the lowest visible one"), Subsystem->GetActiveGroup(), 2);

	CaptureErrors([Subsystem]() { Subsystem->IsolateGroup(6); });
	TestTrue(TEXT("Isolated"), Subsystem->GetVisibleGroups() == TArray<int32>({ 6 }));
	TestEqual(TEXT("Isolating activates"), Subsystem->GetActiveGroup(), 6);

	TestTrue(TEXT("A hidden group cannot be active"),
		CaptureErrors([Subsystem]() { Subsystem->SetActiveGroup(1); }).Contains(TEXT("Group 1 is hidden")));
	TestEqual(TEXT("Active unchanged"), Subsystem->GetActiveGroup(), 6);

	CaptureErrors([Subsystem]() { Subsystem->ShowAllGroups(); Subsystem->SetActiveGroup(1); });
	TestTrue(TEXT("All shown"), Subsystem->GetVisibleGroups() == TArray<int32>({ 1, 2, 3, 4, 5, 6, 7, 8 }));
	TestEqual(TEXT("Active set"), Subsystem->GetActiveGroup(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUnrealCanvasSpatialAnnotationSubsystemErrorsTest,
	"System.Editor.UnrealCanvasAnnotations.EditorSubsystem.Errors",
	UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests::TestFlags)

bool FUnrealCanvasSpatialAnnotationSubsystemErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests;

	UUnrealCanvasSpatialAnnotationEditorSubsystem* Subsystem = GetSubsystem();
	UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem) || !TestNotNull(TEXT("World"), World))
	{
		return false;
	}
	FScratchScope Scratch;
	AStaticMeshActor* Cube = Scratch.SpawnCube(World);
	AActor* Empty = Scratch.SpawnEmptyActor(World);
	const int32 AnnotationsBefore = Subsystem->GetAnnotations().Num();

	const auto ExpectRaise = [this](const TCHAR* What, const FString& Raised, const TCHAR* Expected)
	{
		TestTrue(*FString::Printf(TEXT("%s raises '%s' (got '%s')"), What, Expected, *Raised), Raised.Contains(Expected));
	};

	ExpectRaise(TEXT("Group 9"), CaptureErrors([Subsystem]() { Subsystem->PlaceAnnotation(TEXT("x"), FTransform::Identity, 9); }), TEXT("out of range"));
	ExpectRaise(TEXT("Negative group"), CaptureErrors([Subsystem, Cube]() { Subsystem->AnnotateActor(Cube, TEXT("x"), -1); }), TEXT("out of range"));
	ExpectRaise(TEXT("Empty visible groups"), CaptureErrors([Subsystem]() { Subsystem->SetVisibleGroups({}); }), TEXT("Groups is empty"));
	ExpectRaise(TEXT("Visible group 0"), CaptureErrors([Subsystem]() { Subsystem->SetVisibleGroups({ 0 }); }), TEXT("out of range"));
	ExpectRaise(TEXT("Unknown id"), CaptureErrors([Subsystem]() { Subsystem->FindAnnotation(FGuid::NewGuid()); }), TEXT("No annotation has id"));
	ExpectRaise(TEXT("Null annotation"), CaptureErrors([Subsystem]() { Subsystem->SetAnnotationPrompt(nullptr, TEXT("x")); }), TEXT("null or has been removed"));
	ExpectRaise(TEXT("Null actor"), CaptureErrors([Subsystem]() { Subsystem->AnnotateActor(nullptr, TEXT("x")); }), TEXT("Actor is null"));
	ExpectRaise(TEXT("Actor without primitives"), CaptureErrors([Subsystem, Empty]() { Subsystem->AnnotateActor(Empty, TEXT("x")); }), TEXT("no primitive component"));
	ExpectRaise(TEXT("Null in actor list"), CaptureErrors([Subsystem]() { Subsystem->RemoveAnnotationsFromActors({ nullptr }); }), TEXT("null actor"));
	TestEqual(TEXT("Refused calls create nothing"), Subsystem->GetAnnotations().Num(), AnnotationsBefore);

	FUnrealCanvasSpatialAnnotationInfo Placed;
	FUnrealCanvasSpatialAnnotationInfo Annotated;
	CaptureErrors([Subsystem, &Placed, &Annotated, Cube]()
	{
		Placed = Subsystem->PlaceAnnotation(TEXT("region"), FTransform::Identity);
		Annotated = Subsystem->AnnotateActor(Cube, TEXT("object"));
	});
	Scratch.Track(Placed);
	Scratch.Track(Annotated);
	ExpectRaise(TEXT("Annotating a proxy"), CaptureErrors([Subsystem, &Placed]() { Subsystem->AnnotateActor(Placed.Owner, TEXT("x")); }), TEXT("is a proxy region"));
	ExpectRaise(TEXT("Shape on a scene annotation"),
		CaptureErrors([Subsystem, &Annotated]() { Subsystem->SetAnnotationShape(Annotated.Annotation, EUnrealCanvasAnnotationShape::Cone); }), TEXT("Only a proxy region has a shape"));
	ExpectRaise(TEXT("Group 0 on an existing annotation"),
		CaptureErrors([Subsystem, &Placed]() { Subsystem->SetAnnotationGroup(Placed.Annotation, 0); }), TEXT("out of range"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUnrealCanvasSpatialAnnotationSubsystemDisplayTest,
	"System.Editor.UnrealCanvasAnnotations.EditorSubsystem.DisplayAndSettings",
	UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests::TestFlags)

bool FUnrealCanvasSpatialAnnotationSubsystemDisplayTest::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Tests;

	UUnrealCanvasSpatialAnnotationEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	FScratchScope Scratch;

	for (const bool bValue : { false, true })
	{
		Subsystem->SetLabelsVisible(bValue);
		TestEqual(TEXT("Labels"), Subsystem->AreLabelsVisible(), bValue);
		Subsystem->SetOverlayVisible(bValue);
		TestEqual(TEXT("Overlay"), Subsystem->IsOverlayVisible(), bValue);
		Subsystem->SetPersistNewAnnotations(bValue);
		TestEqual(TEXT("Persist new annotations"), Subsystem->ShouldPersistNewAnnotations(), bValue);
		Subsystem->SetAnnotatedActorsAlwaysOnTop(bValue);
		TestEqual(TEXT("Annotated actors always on top"), Subsystem->AreAnnotatedActorsAlwaysOnTop(), bValue);
	}
	Subsystem->SetCaptureStage(EUnrealCanvasAnnotationCaptureStage::PrePostProcess);
	TestTrue(TEXT("Capture stage"), Subsystem->GetCaptureStage() == EUnrealCanvasAnnotationCaptureStage::PrePostProcess);

	// PersistAnnotations commits every scratch annotation in the level, and any the test did not
	// create are the user's work.
	const bool bLevelHasScratch = Subsystem->GetAnnotations().ContainsByPredicate(
		[](const FUnrealCanvasSpatialAnnotationInfo& Info) { return !Info.bPersisted; });
	if (bLevelHasScratch)
	{
		AddInfo(TEXT("PersistAnnotations not run: the level holds scratch annotations this test did not create."));
		return true;
	}

	// Back to scratch work before anything is created, so the level stays clean.
	Subsystem->SetPersistNewAnnotations(false);
	FUnrealCanvasSpatialAnnotationInfo Placed;
	CaptureErrors([Subsystem, &Placed]() { Placed = Subsystem->PlaceAnnotation(TEXT("region"), FTransform::Identity); });
	Scratch.Track(Placed);
	TestFalse(TEXT("Scratch until persisted"), Placed.bPersisted);
	int32 Persisted = 0;
	CaptureErrors([Subsystem, &Persisted]() { Persisted = Subsystem->PersistAnnotations(); });
	TestEqual(TEXT("Only the test's annotation was scratch work"), Persisted, 1);
	FUnrealCanvasSpatialAnnotationInfo After;
	CaptureErrors([Subsystem, &After, &Placed]() { After = Subsystem->FindAnnotation(Placed.Id); });
	TestTrue(TEXT("Persisted now"), After.bPersisted);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SplineToolset.h"

#include "Components/SplineComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FSplineToolsetSpec, "AIAssistant.Toolsets.EditorToolset.SplineToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	// Captures the error raised by a tool call, or empty if none was raised.
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	// Actors are spawned here rather than into the open level, so the user's level isn't dirtied.
	UWorld* TestWorld = nullptr;

	// A world of the kind an asset editor's preview scene, such as the Blueprint editor's, uses.
	UWorld* PreviewWorld = nullptr;

	TArray<TStrongObjectPtr<AActor>> SpawnedActors;

	// Undoable transactions on the editor's undo stack before the test ran.
	int32 UndoableCountBefore = 0;

	// Undoable transactions on the editor's undo stack, or 0 without one.
	static int32 UndoableCount()
	{
		const UTransactor* Transactor = GEditor ? GEditor->Trans.Get() : nullptr;
		return Transactor ? Transactor->GetQueueLength() - Transactor->GetUndoCount() : 0;
	}

	// Removes the transactions a test recorded, so the user's undo stack is left as it was.
	void UndoTestTransactions()
	{
		while (GEditor && UndoableCount() > UndoableCountBefore)
		{
			if (!GEditor->UndoTransaction(/*bCanRedo=*/ false, TEXT("SplineToolsetSpec")))
			{
				break;
			}
		}
	}

	// Where SpawnSplineActor places the spline, so local and world locations differ.
	const FVector SplineOrigin = FVector(1000, 0, 0);

	// Spawns an actor whose registered root is a spline with points at local X = 0, 100 and 200.
	USplineComponent* SpawnSplineActor()
	{
		return SpawnSplineActorIn(TestWorld);
	}

	// Spawns into World an actor whose registered root is a spline with points at local X = 0, 100
	// and 200.
	USplineComponent* SpawnSplineActorIn(UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}
		AActor* Actor = World->SpawnActor<AActor>();
		if (!Actor)
		{
			return nullptr;
		}
		SpawnedActors.Add(TStrongObjectPtr<AActor>(Actor));
		USplineComponent* Spline =
			NewObject<USplineComponent>(Actor, TEXT("Spline"), RF_Transactional);
		Actor->SetRootComponent(Spline);
		Spline->RegisterComponent();
		Spline->SetRelativeLocation(SplineOrigin);
		Spline->SetSplinePoints(
			{FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 0)},
			ESplineCoordinateSpace::Local);
		return Spline;
	}

	// Spawns an actor with a registered root at SplineOrigin and an unregistered spline attached to
	// it, the state of a component the engine has not computed a world transform for. The spline
	// has points at local X = 0, 100 and 200.
	USplineComponent* SpawnUnregisteredSpline()
	{
		if (!TestWorld)
		{
			return nullptr;
		}
		AActor* Actor = TestWorld->SpawnActor<AActor>();
		if (!Actor)
		{
			return nullptr;
		}
		SpawnedActors.Add(TStrongObjectPtr<AActor>(Actor));
		USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetRelativeLocation(SplineOrigin);
		USplineComponent* Spline =
			NewObject<USplineComponent>(Actor, TEXT("UnregisteredSpline"), RF_Transactional);
		Spline->SetupAttachment(Root);
		Actor->AddInstanceComponent(Spline);
		Spline->SetSplinePoints(
			{FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 0)},
			ESplineCoordinateSpace::Local);
		return Spline;
	}

	static FVector LocalLocation(const USplineComponent* Spline, int32 PointIndex)
	{
		return Spline->GetLocationAtSplinePoint(PointIndex, ESplineCoordinateSpace::Local);
	}

	// The newest transaction on the editor's undo stack, or null when the stack is empty.
	const FTransaction* NewestUndoTransaction() const
	{
		const UTransactor* Transactor = GEditor ? GEditor->Trans.Get() : nullptr;
		if (!Transactor)
		{
			return nullptr;
		}
		const int32 Index = Transactor->GetQueueLength() - Transactor->GetUndoCount() - 1;
		return Index >= 0 ? Transactor->GetTransaction(Index) : nullptr;
	}

	// Runs Edit, checks that it recorded an undo transaction titled ExpectedTitle, undoes that
	// transaction and runs ExpectUndone. Only a transaction that Edit recorded is undone.
	void ExpectUndoable(
		const TCHAR* ExpectedTitle, TFunctionRef<void()> Edit, TFunctionRef<void()> ExpectUndone)
	{
		if (!TestNotNull(TEXT("Editor undo stack"), GEditor ? GEditor->Trans.Get() : nullptr))
		{
			return;
		}
		const FTransaction* Before = NewestUndoTransaction();
		const FGuid BeforeId = Before ? Before->GetId() : FGuid();
		Edit();
		const FTransaction* After = NewestUndoTransaction();
		if (!After)
		{
			AddError(TEXT("Edit recorded no undo transaction"));
			return;
		}
		if (!TestTrue(TEXT("Records a new undo transaction"), After->GetId() != BeforeId))
		{
			return;
		}
		TestEqual(TEXT("Transaction title"), After->GetTitle().ToString(), FString(ExpectedTitle));
		const bool bUndone =
			GEditor->UndoTransaction(/*bCanRedo=*/ false, TEXT("SplineToolsetSpec"));
		if (TestTrue(TEXT("Can be undone"), bUndone))
		{
			ExpectUndone();
		}
	}

	void TestVectorEqual(const TCHAR* What, const FVector& Actual, const FVector& Expected)
	{
		TestTrue(
			FString::Printf(
				TEXT("%s is %s (got %s)"), What, *Expected.ToString(), *Actual.ToString()),
			Actual.Equals(Expected, 0.01));
	}

	// Runs a spline tool through the registry, as the assistant does, and returns its JSON result,
	// or an empty string after reporting the failure.
	FString ExecuteSplineTool(const TCHAR* ToolName, const FString& JsonInput)
	{
		UAsyncFunctionResultString* Result =
			UToolsetRegistry::ExecuteTool(TEXT("EditorToolset.SplineToolset"), ToolName, JsonInput);
		if (!TestNotNull(TEXT("Tool call result"), Result) || !Result)
		{
			return FString();
		}
		if (!TestTrue(TEXT("Tool call completed"), Result->bIsComplete))
		{
			return FString();
		}
		if (!TestEqual(TEXT("Tool call error"), Result->Error, FString()))
		{
			return FString();
		}
		return Result->Value;
	}

END_DEFINE_SPEC(FSplineToolsetSpec)

void FSplineToolsetSpec::Define()
{
	BeforeAll([this]()
	{
		TestWorld = UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld=*/ false);
		PreviewWorld =
			UWorld::CreateWorld(EWorldType::EditorPreview, /*bInformEngineOfWorld=*/ false);
	});

	AfterAll([this]()
	{
		if (TestWorld)
		{
			TestWorld->DestroyWorld(/*bInformEngineOfWorld=*/ false);
			TestWorld = nullptr;
		}
		if (PreviewWorld)
		{
			PreviewWorld->DestroyWorld(/*bInformEngineOfWorld=*/ false);
			PreviewWorld = nullptr;
		}
	});

	BeforeEach([this]()
	{
		UndoableCountBefore = UndoableCount();
	});

	AfterEach([this]()
	{
		// Before the actors go, since undoing restores state onto them.
		UndoTestTransactions();
		TestEqual(TEXT("UndoStackRestored"), UndoableCount(), UndoableCountBefore);
		for (const TStrongObjectPtr<AActor>& Actor : SpawnedActors)
		{
			if (Actor.IsValid())
			{
				Actor->Destroy();
			}
		}
		SpawnedActors.Reset();
	});

	Describe(TEXT("GetSplinePoints"), [this]()
	{
		It(TEXT("returns every point with its locations, tangents and type"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			Spline->SetSplinePointType(1, ESplinePointType::Linear);
			Spline->SetTangentsAtSplinePoint(
				2, FVector(10, 0, 0), FVector(0, 20, 0), ESplineCoordinateSpace::Local);

			const TArray<FSplinePointInfo> Points = USplineToolset::GetSplinePoints(Spline);
			if (!TestEqual(TEXT("Point count"), Points.Num(), 3))
			{
				return;
			}
			for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
			{
				const FSplinePointInfo& Point = Points[PointIndex];
				const FVector Expected(100.0 * PointIndex, 0, 0);
				TestEqual(TEXT("Index"), Point.Index, PointIndex);
				TestVectorEqual(TEXT("Local location"), Point.LocalLocation, Expected);
				TestVectorEqual(
					TEXT("World location"), Point.WorldLocation, SplineOrigin + Expected);
			}
			TestEqual(TEXT("Point 1 type"), Points[1].Type.GetValue(), ESplinePointType::Linear);
			TestEqual(TEXT("Point 2 type"), Points[2].Type.GetValue(),
				ESplinePointType::CurveCustomTangent);
			TestVectorEqual(
				TEXT("Point 2 arrive tangent"), Points[2].ArriveTangent, FVector(10, 0, 0));
			TestVectorEqual(
				TEXT("Point 2 leave tangent"), Points[2].LeaveTangent, FVector(0, 20, 0));
		});

		It(TEXT("reports the true world locations of an unregistered spline"), [this]()
		{
			USplineComponent* Spline = SpawnUnregisteredSpline();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline
				|| !TestFalse(TEXT("Spline is unregistered"), Spline->IsRegistered()))
			{
				return;
			}
			const TArray<FSplinePointInfo> Points = USplineToolset::GetSplinePoints(Spline);
			if (!TestEqual(TEXT("Point count"), Points.Num(), 3))
			{
				return;
			}
			TestVectorEqual(
				TEXT("World location"), Points[1].WorldLocation, SplineOrigin + FVector(100, 0, 0));
		});

		It(TEXT("raises when the spline is null"), [this]()
		{
			const FString Error = CaptureError([]()
			{
				USplineToolset::GetSplinePoints(nullptr);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});
	});

	Describe(TEXT("SetSplinePointLocation"), [this]()
	{
		It(TEXT("moves a point in local space and marks the spline as edited"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::SetSplinePointLocation(Spline, 1, FVector(100, 0, 500), false);
			TestVectorEqual(TEXT("Local location"), LocalLocation(Spline, 1), FVector(100, 0, 500));
			TestTrue(
				TEXT("Spline overrides the construction script"), Spline->bSplineHasBeenEdited);
		});

		It(TEXT("moves a point in world space"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::SetSplinePointLocation(Spline, 2, FVector(1200, 0, 300), true);
			TestVectorEqual(TEXT("Local location"), LocalLocation(Spline, 2), FVector(200, 0, 300));
		});

		It(TEXT("moves a point in world space on an unregistered spline"), [this]()
		{
			USplineComponent* Spline = SpawnUnregisteredSpline();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline
				|| !TestFalse(TEXT("Spline is unregistered"), Spline->IsRegistered()))
			{
				return;
			}
			USplineToolset::SetSplinePointLocation(Spline, 2, FVector(1200, 0, 300), true);
			TestVectorEqual(TEXT("Local location"), LocalLocation(Spline, 2), FVector(200, 0, 300));
		});

		It(TEXT("measures an unregistered spline at its world scale after a local edit"), [this]()
		{
			USplineComponent* Spline = SpawnUnregisteredSpline();
			USceneComponent* Parent = Spline ? Spline->GetAttachParent() : nullptr;
			if (!TestNotNull(TEXT("Spline parent"), Parent) || !Parent
				|| !TestFalse(TEXT("Spline is unregistered"), Spline->IsRegistered()))
			{
				return;
			}
			Parent->SetRelativeScale3D(FVector(2, 2, 2));
			USplineToolset::SetSplinePointLocation(Spline, 2, FVector(300, 0, 0), false);
			TestEqual(TEXT("Length at twice the scale"), Spline->GetSplineLength(), 600.0f, 1.0f);
		});

		It(TEXT("records an undoable transaction for a spline that was not transactional"),
			[this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			Spline->ClearFlags(RF_Transactional);
			ExpectUndoable(TEXT("Set Spline Point Location"),
				[Spline]()
				{
					USplineToolset::SetSplinePointLocation(Spline, 1, FVector(100, 0, 500), false);
				},
				[this, Spline]()
				{
					TestVectorEqual(
						TEXT("Restored location"), LocalLocation(Spline, 1), FVector(100, 0, 0));
				});
		});

		It(TEXT("raises when the index is out of range"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			for (const int32 BadIndex : {-1, 3})
			{
				const FString Error = CaptureError([Spline, BadIndex]()
				{
					USplineToolset::SetSplinePointLocation(
						Spline, BadIndex, FVector::ZeroVector, false);
				});
				TestFalse(FString::Printf(TEXT("Raises for index %d"), BadIndex), Error.IsEmpty());
			}
		});

		It(TEXT("raises when the spline is a class default"), [this]()
		{
			USplineComponent* DefaultSpline = GetMutableDefault<USplineComponent>();
			const FVector Before = LocalLocation(DefaultSpline, 0);
			const FString Error = CaptureError([DefaultSpline]()
			{
				USplineToolset::SetSplinePointLocation(
					DefaultSpline, 0, FVector(0, 0, 999), false);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestVectorEqual(TEXT("Default point"), LocalLocation(DefaultSpline, 0), Before);
		});

		It(TEXT("raises when the construction script generated the points"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			Spline->bModifiedByConstructionScript = true;
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::SetSplinePointLocation(Spline, 1, FVector(100, 0, 500), false);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestVectorEqual(
				TEXT("Unchanged location"), LocalLocation(Spline, 1), FVector(100, 0, 0));
		});

		It(TEXT("raises when the spline belongs to an actor in an editor preview scene"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActorIn(PreviewWorld);
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::SetSplinePointLocation(Spline, 1, FVector(100, 0, 500), false);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestVectorEqual(
				TEXT("Unchanged location"), LocalLocation(Spline, 1), FVector(100, 0, 0));
		});

		It(TEXT("records the owning actor of a construction script spline in the transaction"),
			[this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			AActor* Owner = Spline ? Spline->GetOwner() : nullptr;
			if (!TestNotNull(TEXT("Spline owner"), Owner) || !Owner)
			{
				return;
			}
			Owner->ClearFlags(RF_Transactional);
			Spline->CreationMethod = EComponentCreationMethod::UserConstructionScript;
			USplineToolset::SetSplinePointLocation(Spline, 1, FVector(100, 0, 500), false);
			const FTransaction* Transaction = NewestUndoTransaction();
			if (!TestNotNull(TEXT("Transaction"), Transaction) || !Transaction)
			{
				return;
			}
			TestEqual(TEXT("Transaction title"), Transaction->GetTitle().ToString(),
				FString(TEXT("Set Spline Point Location")));
			TestTrue(TEXT("Transaction records the owner"), Transaction->ContainsObject(Owner));
		});

		It(TEXT("records an undoable transaction"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			ExpectUndoable(TEXT("Set Spline Point Location"),
				[Spline]()
				{
					USplineToolset::SetSplinePointLocation(Spline, 1, FVector(100, 0, 500), false);
				},
				[this, Spline]()
				{
					TestVectorEqual(
						TEXT("Restored location"), LocalLocation(Spline, 1), FVector(100, 0, 0));
				});
		});
	});

	Describe(TEXT("SetSplinePointTangents"), [this]()
	{
		It(TEXT("sets both tangents and switches the point to custom tangents"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::SetSplinePointTangents(
				Spline, 1, FVector(50, 0, 0), FVector(0, 50, 0), /*bWorldSpace=*/ false);
			const ESplineCoordinateSpace::Type Local = ESplineCoordinateSpace::Local;
			TestVectorEqual(TEXT("Arrive tangent"),
				Spline->GetArriveTangentAtSplinePoint(1, Local), FVector(50, 0, 0));
			TestVectorEqual(TEXT("Leave tangent"),
				Spline->GetLeaveTangentAtSplinePoint(1, Local), FVector(0, 50, 0));
			TestEqual(TEXT("Type"), Spline->GetSplinePointType(1),
				ESplinePointType::CurveCustomTangent);
		});

		It(TEXT("raises when the index is out of range"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::SetSplinePointTangents(
					Spline, 3, FVector::ZeroVector, FVector::ZeroVector, false);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});
	});

	Describe(TEXT("SetSplinePointType"), [this]()
	{
		It(TEXT("changes the point type"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::SetSplinePointType(Spline, 0, ESplinePointType::Constant);
			TestEqual(TEXT("Type"), Spline->GetSplinePointType(0), ESplinePointType::Constant);
		});

		It(TEXT("raises when the index is out of range"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::SetSplinePointType(Spline, -1, ESplinePointType::Linear);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
		});
	});

	Describe(TEXT("AddSplinePoint"), [this]()
	{
		It(TEXT("inserts a point before the given index"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::AddSplinePoint(Spline, 1, FVector(50, 50, 0), /*bWorldSpace=*/ false);
			if (!TestEqual(TEXT("Point count"), Spline->GetNumberOfSplinePoints(), 4))
			{
				return;
			}
			TestVectorEqual(TEXT("New point"), LocalLocation(Spline, 1), FVector(50, 50, 0));
			TestVectorEqual(TEXT("Shifted point"), LocalLocation(Spline, 2), FVector(100, 0, 0));
		});

		It(TEXT("appends a point when the index equals the point count"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::AddSplinePoint(Spline, 3, FVector(1300, 0, 0), /*bWorldSpace=*/ true);
			if (!TestEqual(TEXT("Point count"), Spline->GetNumberOfSplinePoints(), 4))
			{
				return;
			}
			TestVectorEqual(TEXT("New point"), LocalLocation(Spline, 3), FVector(300, 0, 0));
		});

		It(TEXT("raises when the index is past the end"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::AddSplinePoint(Spline, 4, FVector::ZeroVector, false);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestEqual(TEXT("Point count"), Spline->GetNumberOfSplinePoints(), 3);
		});
	});

	Describe(TEXT("RemoveSplinePoint"), [this]()
	{
		It(TEXT("removes the point at the given index"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			USplineToolset::RemoveSplinePoint(Spline, 0);
			if (!TestEqual(TEXT("Point count"), Spline->GetNumberOfSplinePoints(), 2))
			{
				return;
			}
			TestVectorEqual(TEXT("First point"), LocalLocation(Spline, 0), FVector(100, 0, 0));
		});

		It(TEXT("raises when the index is out of range"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::RemoveSplinePoint(Spline, 3);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestEqual(TEXT("Point count"), Spline->GetNumberOfSplinePoints(), 3);
		});

		It(TEXT("raises instead of removing the only point of a spline"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			Spline->SetSplinePoints({FVector(0, 0, 0)}, ESplineCoordinateSpace::Local);
			const FString Error = CaptureError([Spline]()
			{
				USplineToolset::RemoveSplinePoint(Spline, 0);
			});
			TestFalse(TEXT("Raises"), Error.IsEmpty());
			TestEqual(TEXT("Point count"), Spline->GetNumberOfSplinePoints(), 1);
		});
	});

	Describe(TEXT("SplineToolset"), [this]()
	{
		It(TEXT("is registered with the toolset registry at module startup"), [this]()
		{
			TestTrue(TEXT("Registered"),
				UToolsetRegistry::IsToolsetClassRegistered(USplineToolset::StaticClass()));
		});

		It(TEXT("takes and reports point types by name in registry tool calls"), [this]()
		{
			USplineComponent* Spline = SpawnSplineActor();
			if (!TestNotNull(TEXT("Spline spawned"), Spline) || !Spline)
			{
				return;
			}
			const FString SplineRef =
				FString::Printf(TEXT(R"json({"refPath": "%s"})json"), *Spline->GetPathName());
			ExecuteSplineTool(TEXT("SetSplinePointType"), FString::Printf(
				TEXT(R"json({"spline": %s, "index": 1, "type": "Constant"})json"), *SplineRef));
			TestEqual(TEXT("Type"), Spline->GetSplinePointType(1), ESplinePointType::Constant);

			const FString Points = ExecuteSplineTool(TEXT("GetSplinePoints"),
				FString::Printf(TEXT(R"json({"spline": %s})json"), *SplineRef));
			TestTrue(FString::Printf(TEXT("Points name the type: %s"), *Points),
				Points.Contains(TEXT("\"Constant\"")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS

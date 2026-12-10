// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintCore.h"
#include "MeshPaintSession.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	struct FStateCounters
	{
		int32 NumTicks = 0;
		int32 NumInvalidations = 0;
		int32 NumDestroyed = 0;
	};

	class FCountingState final : public IMeshPaintSessionState
	{
	public:
		explicit FCountingState(FStateCounters& InOutCounters)
			: Counters(InOutCounters)
		{
		}

		virtual ~FCountingState() override
		{
			++Counters.NumDestroyed;
		}

		virtual void Tick() override
		{
			++Counters.NumTicks;
		}

		virtual void OnGeometryInvalidated() override
		{
			++Counters.NumInvalidations;
		}

	private:
		FStateCounters& Counters;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintSessionTest, "Editor.MeshPainting.Core.Session", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	Tests::FStateCounters Counters;
	{
		FMeshPaintSession Session;
		const FName StateName(TEXT("TestState"));
		TestNull(TEXT("No state before one is added"), Session.FindState(StateName));
		IMeshPaintSessionState& State = Session.AddState(StateName, MakeUnique<Tests::FCountingState>(Counters));
		TestTrue(TEXT("The added state is found"), Session.FindState(StateName) == &State);

		Session.Tick();
		Session.Tick();
		TestEqual(TEXT("The state is ticked with the session"), Counters.NumTicks, 2);
		Session.InvalidateGeometry();
		TestEqual(TEXT("The state hears about invalidated geometry"), Counters.NumInvalidations, 1);
		TestEqual(TEXT("The state lives as long as the session"), Counters.NumDestroyed, 0);
	}
	TestEqual(TEXT("The state is destroyed with the session"), Counters.NumDestroyed, 1);

	{
		FMeshPaintSession Session;
		TestEqual(TEXT("The seam gutter is 1 texel by default"), Session.GetSeamGutterTexels(), 1);
		TestEqual(TEXT("The default is the named one"), Session.GetSeamGutterTexels(), GDefaultSeamGutterTexels);
		Session.SetSeamGutterTexels(0);
		TestEqual(TEXT("A seam gutter of 0 is kept"), Session.GetSeamGutterTexels(), 0);
		Session.SetSeamGutterTexels(2);
		TestEqual(TEXT("A seam gutter of 2 is kept"), Session.GetSeamGutterTexels(), 2);
		Session.SetSeamGutterTexels(-1);
		TestEqual(TEXT("A negative seam gutter is clamped to 0"), Session.GetSeamGutterTexels(), 0);
		Session.SetSeamGutterTexels(5);
		TestEqual(TEXT("A seam gutter above the maximum is clamped to it"), Session.GetSeamGutterTexels(), GMaxSeamGutterTexels);
	}

	UWorld* World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr;
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (World == nullptr || CubeMesh == nullptr)
	{
		AddInfo(TEXT("The component checks were skipped, there is no editor world or no cube mesh."));
		return true;
	}

	const bool bLevelWasDirty = World->GetOutermost()->IsDirty();
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, SpawnParameters);
	AStaticMeshActor* OtherActor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FVector(1000.0, 0.0, 0.0)), SpawnParameters);
	if (!TestNotNull(TEXT("Test actors spawned"), Actor) || !TestNotNull(TEXT("Second test actor spawned"), OtherActor))
	{
		return false;
	}
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(CubeMesh);
	UStaticMeshComponent* OtherComponent = OtherActor->GetStaticMeshComponent();
	OtherComponent->SetMobility(EComponentMobility::Movable);
	OtherComponent->SetStaticMesh(CubeMesh);

	{
		FMeshPaintSession Session;
		UMeshComponent* Components[] = { Component, OtherComponent, Component, nullptr };
		Session.SetComponents(Components);
		TestEqual(TEXT("Duplicates and null components are dropped"), Session.GetComponents().Num(), 2);

		const TSharedPtr<IMeshPaintComponentAdapter> Adapter = Session.GetAdapterCache().FindOrCreate(Component, 0);
		TestTrue(TEXT("The session builds a paint adapter"), Adapter.IsValid());
		TestTrue(TEXT("The adapter is reused"), Session.GetAdapterCache().FindOrCreate(Component, 0) == Adapter);

		// A trace through the session finds the cube and keeps using the same adapter.
		const FVector Start(0.0, 0.0, 500.0);
		const FVector End(0.0, 0.0, -500.0);
		const TArray<FMeshPaintTraceHit> Hits = TraceComponents(Session, MakeArrayView(Components, 2), MakeArrayView(&Start, 1), MakeArrayView(&End, 1));
		TestTrue(TEXT("A session trace hits the cube"), Hits.Num() == 1 && Hits[0].bHit && Hits[0].Component == Component);
		TestTrue(TEXT("The trace used the session's adapter"), Session.GetAdapterCache().FindOrCreate(Component, 0) == Adapter);

		Session.InvalidateGeometry();
		TestTrue(TEXT("A new adapter is built after the geometry was invalidated"), Session.GetAdapterCache().FindOrCreate(Component, 0) != Adapter);

		World->DestroyActor(OtherActor);
		TestEqual(TEXT("A destroyed component leaves the list"), Session.GetComponents().Num(), 1);
	}

	{
		// Reset drops everything a caller left in the session, as destroying it would, and the session stays usable.
		Tests::FStateCounters ResetCounters;
		FMeshPaintSession Session;
		UMeshComponent* Components[] = { Component };
		Session.SetComponents(Components);
		Session.SetSeamGutterTexels(2);
		Session.AddState(TEXT("ResetState"), MakeUnique<Tests::FCountingState>(ResetCounters));
		const TSharedPtr<IMeshPaintComponentAdapter> Adapter = Session.GetAdapterCache().FindOrCreate(Component, 0);

		Session.Reset();
		TestEqual(TEXT("Reset destroys the states"), ResetCounters.NumDestroyed, 1);
		TestNull(TEXT("Reset forgets the states"), Session.FindState(TEXT("ResetState")));
		TestEqual(TEXT("Reset forgets the components"), Session.GetComponents().Num(), 0);
		TestEqual(TEXT("Reset gives back the default seam gutter"), Session.GetSeamGutterTexels(), GDefaultSeamGutterTexels);
		TestTrue(TEXT("Reset forgets the adapters"), Session.GetAdapterCache().FindOrCreate(Component, 0) != Adapter);
	}

	World->DestroyActor(Actor);
	World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

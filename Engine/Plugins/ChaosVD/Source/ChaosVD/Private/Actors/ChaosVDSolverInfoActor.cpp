// Copyright Epic Games, Inc. All Rights Reserved.

#include "Actors/ChaosVDSolverInfoActor.h"

#include "ChaosVDModule.h"
#include "ChaosVDSceneParticle.h"
#include "ChaosVDScene.h"

#include "EditorActorFolders.h"
#include "Components/ChaosVDAdditionalGTDataRouterComponent.h"
#include "Components/ChaosVDParticleDataComponent.h"
#include "Components/ChaosVDSceneQueryDataComponent.h"
#include "Components/ChaosVDSolverCharacterGroundConstraintDataComponent.h"
#include "Components/ChaosVDSolverCollisionDataComponent.h"
#include "Components/ChaosVDSolverJointConstraintDataComponent.h"
#include "Elements/Framework/TypedElementSelectionSet.h"

#define LOCTEXT_NAMESPACE "ChaosVisualDebugger"

AChaosVDSolverInfoActor::AChaosVDSolverInfoActor()
{
	CollisionDataComponent = CreateDefaultSubobject<UChaosVDSolverCollisionDataComponent>(TEXT("SolverCollisionDataComponent"));
	ParticleDataComponent = CreateDefaultSubobject<UChaosVDParticleDataComponent>(TEXT("ParticleDataComponent"));
	JointsDataComponent = CreateDefaultSubobject<UChaosVDSolverJointConstraintDataComponent>(TEXT("JointDataComponent"));
	CharacterGroundConstraintDataComponent = CreateDefaultSubobject<UChaosVDSolverCharacterGroundConstraintDataComponent>(TEXT("CharacterGroundConstraintDataComponent"));
	SceneQueryDataComponent = CreateDefaultSubobject<UChaosVDSceneQueryDataComponent>(TEXT("ChaosVDSceneQueryDataComponent"));
	GTDataReRouteComponent = CreateDefaultSubobject<UChaosVDAdditionalGTDataRouterComponent>(TEXT("ChaosVDAdditionalGTDataRouterComponent"));

	bIsServer = false;
}

void AChaosVDSolverInfoActor::SetSolverName(const FName& InSolverName)
{
	SolverName = InSolverName;
	SetActorLabel(TEXT("Solver Data Container | ") + InSolverName.ToString());
}

void AChaosVDSolverInfoActor::UpdateFromNewSolverFrameData(const FChaosVDSolverFrameData& InSolverFrameData)
{
	SetSimulationTransform(InSolverFrameData.SimulationTransform);
	Super::UpdateFromNewSolverFrameData(InSolverFrameData);
}

void AChaosVDSolverInfoActor::SetScene(TWeakPtr<FChaosVDScene> InScene)
{
	Super::SetScene(InScene);

	if (TSharedPtr<FChaosVDScene> ScenePtr = InScene.Pin())
	{
		RegisterSelectionSetObject(ScenePtr->GetElementSelectionSet());

		ScenePtr->OnSolverVisibilityUpdated().Broadcast(SolverDataID, IsVisible());
	}

	TInlineComponentArray<UChaosVDSolverDataComponent*> SolverDataComponents(this);
	GetComponents(SolverDataComponents);

	for (UChaosVDSolverDataComponent* Component : SolverDataComponents)
	{
		if(!Component)
		{
			continue;
		}

		Component->SetScene(InScene);
	}
}

FName AChaosVDSolverInfoActor::GetCustomIconName() const
{
	static FName SolverIconName = FName("SolverIcon");
	return SolverIconName;
}

TSharedPtr<FChaosVDSceneParticle> AChaosVDSolverInfoActor::GetParticleInstance(int32 ParticleID) const
{
	if (ensure(ParticleDataComponent))
	{
		return ParticleDataComponent->GetParticleInstanceByID(ParticleID);
	}

	return nullptr;
}

bool AChaosVDSolverInfoActor::IsVisible() const
{
	return !IsTemporarilyHiddenInEditor();
}

#if WITH_EDITOR
void AChaosVDSolverInfoActor::SetIsTemporarilyHiddenInEditor(bool bIsHidden)
{
	if (IsTemporarilyHiddenInEditor() != bIsHidden)
	{
		if (const TSharedPtr<FChaosVDScene> CVDScene = SceneWeakPtr.Pin())
		{
			CVDScene->OnSolverVisibilityUpdated().Broadcast(SolverDataID, !bIsHidden);
		}
	}

	Super::SetIsTemporarilyHiddenInEditor(bIsHidden);
}
#endif

#undef LOCTEXT_NAMESPACE

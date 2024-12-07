// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"
#include "ChaosVDDataContainerBaseActor.generated.h"

struct FChaosVDFrameStageData;
class FChaosVDExtension;
class FChaosVDScene;

struct FChaosVDSolverFrameData;
struct FChaosVDGameFrameData;

/** Base class for any CVD actor that will contain frame related data (either solver frame or game frame) */
UCLASS(Abstract, NotBlueprintable, NotPlaceable)
class CHAOSVD_API AChaosVDDataContainerBaseActor : public AActor
{
	GENERATED_BODY()

public:
	AChaosVDDataContainerBaseActor();
	virtual ~AChaosVDDataContainerBaseActor() override;

	virtual void UpdateFromNewGameFrameData(const FChaosVDGameFrameData& InGameFrameData);

	virtual void UpdateFromNewSolverFrameData(const FChaosVDSolverFrameData& InSolverFrameData);

	virtual void UpdateFromNewSolverStageData(const FChaosVDSolverFrameData& InSolverFrameData, const FChaosVDFrameStageData& InSolverFrameStageData);

	virtual void Destroyed() override;

	virtual void SetScene(TWeakPtr<FChaosVDScene> InScene)
	{
		SceneWeakPtr = InScene;
	}

	virtual void HandleWorldStreamingLocationUpdated(const FVector& InLocation);
	
	void SetSolverID(int32 InSolverID);

	int32 GetSolverID() const
	{
		return SolverDataID;
	}

	virtual const FTransform& GetSimulationTransform() const
	{
		return FTransform::Identity;
	}

	virtual void UpdateVisibility(bool bIsVisible);

	virtual bool IsVisible() const
	{
		return true;
	}

	virtual void PostActorCreated() override;
	
	TWeakPtr<FChaosVDScene> GetScene() const
	{
		return SceneWeakPtr;
	}
	
#if WITH_EDITOR
	void SetIsTemporarilyHiddenInEditor(bool bIsHidden) override;
#endif
	
protected:

	void HandlePostInitializationExtensionRegistered(const TSharedRef<FChaosVDExtension>& NewExtension);
	
	TWeakPtr<FChaosVDScene> SceneWeakPtr;

	int32 SolverDataID = INDEX_NONE;
};

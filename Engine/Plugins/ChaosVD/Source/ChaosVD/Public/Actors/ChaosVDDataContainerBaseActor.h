// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"
#include "ChaosVDDataContainerBaseActor.generated.h"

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

	virtual void Destroyed() override;

	virtual void SetScene(TWeakPtr<FChaosVDScene> InScene)
	{
		SceneWeakPtr = InScene;
	}
	
	void SetSolverID(int32 InSolverID);

	virtual const FTransform& GetSimulationTransform() const
	{
		return FTransform::Identity;
	}

	virtual bool IsVisible() const
	{
		return true;
	}

	virtual void PostActorCreated() override;
	
	TWeakPtr<FChaosVDScene> GetScene() const
	{
		return SceneWeakPtr;
	}
	
protected:

	void HandlePostInitializationExtensionRegistered(const TSharedRef<FChaosVDExtension>& NewExtension);
	
	TWeakPtr<FChaosVDScene> SceneWeakPtr;

	int32 SolverDataID = INDEX_NONE;
};

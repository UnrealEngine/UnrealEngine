// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakInterfacePtr.h"
#include "AvaSceneSubsystem.generated.h"

class IAvaSceneInterface;
class ULevel;

UCLASS(MinimalAPI, DisplayName = "Motion Design Scene Subsystem")
class UAvaSceneSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void RegisterSceneInterface(ULevel* InLevel, IAvaSceneInterface* InSceneInterface);

	AVALANCHE_API FTSTicker& GetTicker();

	/** Gets the Scene Interface for the World's Persistent Level */
	AVALANCHE_API IAvaSceneInterface* GetSceneInterface() const;

	/** Gets the Scene Interface for the provided Level */
	AVALANCHE_API IAvaSceneInterface* GetSceneInterface(ULevel* InLevel) const;

	/** Returns the first interface found in the given Level, if any */
	AVALANCHE_API static IAvaSceneInterface* FindSceneInterface(ULevel* InLevel);

protected:
	//~ Begin UWorldSubsystem
	AVALANCHE_API virtual void PostInitialize() override;
	AVALANCHE_API virtual bool DoesSupportWorldType(const EWorldType::Type InWorldType) const override;
	//~ End UWorldSubsystem

	//~ Begin FTickableObjectBase
	AVALANCHE_API virtual bool IsTickableInEditor() const override;
	AVALANCHE_API virtual void Tick(float InDeltaTime) override;
	AVALANCHE_API virtual TStatId GetStatId() const override;
	//~ End FTickableObjectBase

private:
	/** Ticker for motion design elements */
	FTSTicker Ticker;

	TMap<TWeakObjectPtr<ULevel>, TWeakInterfacePtr<IAvaSceneInterface>> SceneInterfaces;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakInterfacePtr.h"
#include "AvaSceneSubsystem.generated.h"

#define UE_API AVALANCHE_API

class IAvaSceneInterface;
class ULevel;

UCLASS(MinimalAPI, BlueprintType, DisplayName = "Motion Design Scene Subsystem")
class UAvaSceneSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void RegisterSceneInterface(ULevel* InLevel, IAvaSceneInterface* InSceneInterface);

	UE_API FTSTicker& GetTicker();

	/** Gets the Scene Interface for the World's Persistent Level */
	UE_API IAvaSceneInterface* GetSceneInterface() const;

	/** Gets the Scene Interface for the provided Level */
	UE_API IAvaSceneInterface* GetSceneInterface(const ULevel* InLevel) const;

	/** Returns the first interface found in the given Level, if any */
	UE_API static IAvaSceneInterface* FindSceneInterface(const ULevel* InLevel);

	/** Determines whether the motion design is ready for play */
	UFUNCTION(BlueprintPure, Category="Motion Design", meta=(DefaultToSelf="InContextObject"))
	UE_API bool IsReadyToPlay(const UObject* InContextObject) const;

protected:
	//~ Begin UWorldSubsystem
	UE_API virtual void PostInitialize() override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type InWorldType) const override;
	//~ End UWorldSubsystem

	//~ Begin FTickableObjectBase
	UE_API virtual bool IsTickableInEditor() const override;
	UE_API virtual void Tick(float InDeltaTime) override;
	UE_API virtual TStatId GetStatId() const override;
	//~ End FTickableObjectBase

private:
	/** Ticker for motion design elements */
	FTSTicker Ticker;

	TMap<TWeakObjectPtr<ULevel>, TWeakInterfacePtr<IAvaSceneInterface>> SceneInterfaces;
};

#undef UE_API

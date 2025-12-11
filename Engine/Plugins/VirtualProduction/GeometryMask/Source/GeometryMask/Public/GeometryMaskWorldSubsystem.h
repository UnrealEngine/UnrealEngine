// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GeometryMaskSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "UnrealClient.h"

#include "GeometryMaskWorldSubsystem.generated.h"

class FGeometryMaskSceneViewExtension;
class ULevel;

using FOnGeometryMaskCanvasCreated = TMulticastDelegate<void(const UGeometryMaskCanvas*)>;
using FOnGeometryMaskCanvasDestroyed = TMulticastDelegate<void(const FGeometryMaskCanvasId&)>;

USTRUCT()
struct FGeometryMaskLevelState
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FName, TObjectPtr<UGeometryMaskCanvas>> NamedCanvases;
};

/** Updates the canvases. */
UCLASS()
class GEOMETRYMASK_API UGeometryMaskWorldSubsystem
	: public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Retrieves a Canvas, uniquely identified by this world and the canvas name. */
	UGeometryMaskCanvas* GetNamedCanvas(const ULevel* InLevel, FName InName);

	struct FCanvasContext
	{
		FName CanvasName;
		TWeakObjectPtr<const ULevel> LevelWeak;
	};
	/** Invokes the given function ref for each existing canvas */
	void ForEachCanvas(TFunctionRef<void(UGeometryMaskCanvas*, const FCanvasContext&)> InFunc) const;

	/** Returns all registered canvas names for this world. */
	TArray<FName> GetCanvasNames(const ULevel* InLevel);
	
	/** Remove all canvases without any Readers or Writers. Return the number of canvases removed. */
	int32 RemoveWithoutWriters();
	
	/** Called when a new canvas is created due to a unique name being requested. */
	FOnGeometryMaskCanvasCreated& OnGeometryMaskCanvasCreated() { return OnGeometryMaskCanvasCreatedDelegate; }

	/** Called when a canvas is destroyed due to having no registered writers. */
	FOnGeometryMaskCanvasDestroyed& OnGeometryMaskCanvasDestroyed() { return OnGeometryMaskCanvasDestroyedDelegate; }

protected:
	// ~Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// ~End USubsystem

private:
	const FGeometryMaskLevelState* FindLevelState(const ULevel* InLevel) const;

	FGeometryMaskLevelState& FindOrAddLevelState(const ULevel* InLevel);

	friend class UGeometryMaskSubsystem;

	TSharedPtr<FGeometryMaskSceneViewExtension> GeometryMaskSceneViewExtension;

	FOnGeometryMaskCanvasCreated OnGeometryMaskCanvasCreatedDelegate;
	FOnGeometryMaskCanvasDestroyed OnGeometryMaskCanvasDestroyedDelegate;

	UPROPERTY()
	TMap<TWeakObjectPtr<const ULevel>, FGeometryMaskLevelState> LevelStates;
};

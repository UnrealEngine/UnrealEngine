// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GeometryMaskSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "UnrealClient.h"

#include "GeometryMaskWorldSubsystem.generated.h"

#define UE_API GEOMETRYMASK_API

class FGeometryMaskSceneViewExtension;
class ULevel;
struct FGeometryMaskCanvasSharedData;

using FOnGeometryMaskCanvasCreated = TMulticastDelegate<void(const UGeometryMaskCanvas*)>;
using FOnGeometryMaskCanvasDestroyed = TMulticastDelegate<void(const FGeometryMaskCanvasId&)>;

USTRUCT()
struct FGeometryMaskLevelState
{
	GENERATED_BODY()

	UE_API FGeometryMaskLevelState();

	/** All the canvases in the level */
	UPROPERTY()
	TMap<FName, TObjectPtr<UGeometryMaskCanvas>> NamedCanvases;

	/** The render target where the canvases in the levels draw to */
	UPROPERTY()
	TObjectPtr<UTextureRenderTarget2DArray> RenderTarget;

	const TSharedRef<FGeometryMaskCanvasSharedData>& GetSharedData() const
	{
		return SharedData;
	}

	/** Returns the index to the next available slice in the render target */
	int32 AcquireNextSliceIndex();

private:
	/** tracker for what the next available slice index is */
	UPROPERTY()
	int32 NextSliceIndex = 0;

	/** Shared data for canvases that use the render target */
	TSharedRef<FGeometryMaskCanvasSharedData> SharedData;
};

/** Updates the canvases. */
UCLASS(MinimalAPI)
class UGeometryMaskWorldSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Retrieves a Canvas, uniquely identified by this world and the canvas name. */
	UE_API UGeometryMaskCanvas* GetNamedCanvas(const ULevel* InLevel, FName InName);

	/** Returns all registered canvas names for this world. */
	UE_API TArray<FName> GetCanvasNames(const ULevel* InLevel);
	
	/** Remove all canvases without any Readers or Writers. Return the number of canvases removed. */
	UE_API int32 RemoveWithoutWriters();
	
	/** Called when a new canvas is created due to a unique name being requested. */
	FOnGeometryMaskCanvasCreated& OnGeometryMaskCanvasCreated()
	{
		return OnGeometryMaskCanvasCreatedDelegate;
	}

	/** Called when a canvas is destroyed due to having no registered writers. */
	FOnGeometryMaskCanvasDestroyed& OnGeometryMaskCanvasDestroyed()
	{
		return OnGeometryMaskCanvasDestroyedDelegate;
	}

protected:
	// ~Begin USubsystem
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	// ~End USubsystem

private:
	UE_API const FGeometryMaskLevelState* FindLevelState(const ULevel* InLevel) const;

	UE_API FGeometryMaskLevelState& FindOrAddLevelState(const ULevel* InLevel);

	friend class UGeometryMaskSubsystem;

	TSharedPtr<FGeometryMaskSceneViewExtension> GeometryMaskSceneViewExtension;

	FOnGeometryMaskCanvasCreated OnGeometryMaskCanvasCreatedDelegate;
	FOnGeometryMaskCanvasDestroyed OnGeometryMaskCanvasDestroyedDelegate;

	UPROPERTY()
	TMap<TWeakObjectPtr<const ULevel>, FGeometryMaskLevelState> LevelStates;
};

#undef UE_API

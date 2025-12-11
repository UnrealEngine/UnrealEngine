// Copyright Epic Games, Inc. All Rights Reserved.

#include "GeometryMaskWorldSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GeometryMaskSVE.h"
#include "SceneViewExtension.h"

void UGeometryMaskWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	UWorld* World = GetWorld();

	GeometryMaskSceneViewExtension = FSceneViewExtensions::NewExtension<FGeometryMaskSceneViewExtension>(World);
}

void UGeometryMaskWorldSubsystem::Deinitialize()
{
	Super::Deinitialize();

	for (const TPair<TWeakObjectPtr<const ULevel>, FGeometryMaskLevelState>& LevelState : LevelStates)
	{
		for (const TPair<FName, TObjectPtr<UGeometryMaskCanvas>>& NamedCanvas : LevelState.Value.NamedCanvases)
		{
			if (NamedCanvas.Value)
			{
				NamedCanvas.Value->Free();
				OnGeometryMaskCanvasDestroyedDelegate.Broadcast(NamedCanvas.Value->GetCanvasId());
			}
		}
	}

	LevelStates.Empty();
}

const FGeometryMaskLevelState* UGeometryMaskWorldSubsystem::FindLevelState(const ULevel* InLevel) const
{
	if (IsValid(InLevel))
	{
		return LevelStates.Find(InLevel);
	}
	return nullptr;
}

FGeometryMaskLevelState& UGeometryMaskWorldSubsystem::FindOrAddLevelState(const ULevel* InLevel)
{
	check(IsValid(InLevel));
	return LevelStates.FindOrAdd(InLevel);
}

UGeometryMaskCanvas* UGeometryMaskWorldSubsystem::GetNamedCanvas(const ULevel* InLevel, FName InName)
{
	if (!IsValid(InLevel))
	{
		return nullptr;
	}

	UGeometryMaskSubsystem* EngineSubsystem = GEngine->GetEngineSubsystem<UGeometryMaskSubsystem>();
	if (!ensureAlwaysMsgf(EngineSubsystem, TEXT("UGeometryMaskSubsystem not resolved.")))
	{
		return nullptr;
	}

	if (InName.IsNone())
	{
		return EngineSubsystem->GetDefaultCanvas();
	}

	if (const FGeometryMaskLevelState* LevelState = FindLevelState(InLevel))
	{
		if (const TObjectPtr<UGeometryMaskCanvas>* FoundCanvas = LevelState->NamedCanvases.Find(InName))
		{
			return *FoundCanvas;
		}
	}

	const FName ObjectName = MakeUniqueObjectName(this, UGeometryMaskCanvas::StaticClass(), FName(FString::Printf(TEXT("GeometryMaskCanvas_%s_"), *InName.ToString())));

	FGeometryMaskLevelState& LevelState = FindOrAddLevelState(InLevel);
	const TObjectPtr<UGeometryMaskCanvas>& NewCanvas = LevelState.NamedCanvases.Emplace(InName, NewObject<UGeometryMaskCanvas>(this, ObjectName));

	NewCanvas->Initialize(InLevel, InName);
	OnGeometryMaskCanvasCreatedDelegate.Broadcast(NewCanvas);

	return NewCanvas;
}

void UGeometryMaskWorldSubsystem::ForEachCanvas(TFunctionRef<void(UGeometryMaskCanvas*, const FCanvasContext&)> InFunc) const
{
	FCanvasContext Context;
	for (const TPair<TWeakObjectPtr<const ULevel>, FGeometryMaskLevelState>& LevelStatePair : LevelStates)
	{
		Context.LevelWeak = LevelStatePair.Key;
		for (const TPair<FName, TObjectPtr<UGeometryMaskCanvas>>& CanvasPair : LevelStatePair.Value.NamedCanvases)
		{
			Context.CanvasName = CanvasPair.Key;
			InFunc(CanvasPair.Value, Context);
		}
	}
}

TArray<FName> UGeometryMaskWorldSubsystem::GetCanvasNames(const ULevel* InLevel)
{
	TArray<FName> CanvasNames;
	if (const FGeometryMaskLevelState* LevelState = FindLevelState(InLevel))
	{
		LevelState->NamedCanvases.GenerateKeyArray(CanvasNames);
	}
	return CanvasNames;
}

int32 UGeometryMaskWorldSubsystem::RemoveWithoutWriters()
{
	int32 NumRemoved = 0;
	
	TMap<FName, TObjectPtr<UGeometryMaskCanvas>> UsedCanvases;
	UsedCanvases.Reserve(LevelStates.Num());

	for (decltype(LevelStates)::TIterator LevelStateIter(LevelStates); LevelStateIter; ++LevelStateIter)
	{
		FGeometryMaskLevelState& LevelState = LevelStateIter.Value();

		for (decltype(LevelState.NamedCanvases)::TIterator CanvasIter(LevelState.NamedCanvases); CanvasIter; ++CanvasIter)
		{
			TObjectPtr<UGeometryMaskCanvas> NamedCanvas = CanvasIter.Value();
			if (IsValid(NamedCanvas))
			{
				if (NamedCanvas->GetWriters().IsEmpty())
				{
					OnGeometryMaskCanvasDestroyedDelegate.Broadcast(NamedCanvas->GetCanvasId());
				}

				CanvasIter.RemoveCurrent();
				++NumRemoved;
			}
		}

		if (LevelState.NamedCanvases.IsEmpty())
		{
			LevelStateIter.RemoveCurrent();
		}
	}

	return NumRemoved;
}

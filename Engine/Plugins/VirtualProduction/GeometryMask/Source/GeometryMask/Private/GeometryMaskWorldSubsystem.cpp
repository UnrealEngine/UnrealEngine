// Copyright Epic Games, Inc. All Rights Reserved.

#include "GeometryMaskWorldSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Engine/World.h"
#include "GeometryMaskCanvasSharedData.h"
#include "GeometryMaskCanvasUtils.h"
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
	return InLevel ? LevelStates.Find(InLevel) : nullptr;
}

FGeometryMaskLevelState& UGeometryMaskWorldSubsystem::FindOrAddLevelState(const ULevel* InLevel)
{
	check(IsValid(InLevel));

	FGeometryMaskLevelState* LevelState = LevelStates.Find(InLevel);
	if (!LevelState)
	{
		LevelState = &LevelStates.Add(InLevel);

		const FName ObjectName = MakeUniqueObjectName(this, UTextureRenderTarget2DArray::StaticClass(), FName(FString::Printf(TEXT("GeometryMaskRenderTarget"))));
		LevelState->RenderTarget = NewObject<UTextureRenderTarget2DArray>(this, ObjectName);

		LevelState->RenderTarget->ClearColor = FLinearColor::Black;
		LevelState->RenderTarget->bForceLinearGamma = false;
		LevelState->RenderTarget->bCanCreateUAV = true;
		LevelState->RenderTarget->bTargetArraySlicesIndependently = true;

		constexpr int32 Width = 1920;
		constexpr int32 Height = 1080;
		constexpr int32 Slices = 1;
		LevelState->RenderTarget->Init(Width, Height, Slices, PF_R16F);
	}
	return *LevelState;
}

FGeometryMaskLevelState::FGeometryMaskLevelState()
	: SharedData(MakeShared<FGeometryMaskCanvasSharedData>())
{
}

int32 FGeometryMaskLevelState::AcquireNextSliceIndex()
{
	if (RenderTarget)
	{
		const int32 SliceIndex = NextSliceIndex++;
		if (SliceIndex >= RenderTarget->Slices)
		{
			// Update RT size to viewport size
			RenderTarget->Slices = SliceIndex + 1;
			UE::GeometryMask::UpdateRenderTarget(RenderTarget);
		}
		return SliceIndex;
	}
	return -1;
}

UGeometryMaskCanvas* UGeometryMaskWorldSubsystem::GetNamedCanvas(const ULevel* InLevel, FName InName)
{
	if (InName.IsNone() || !InLevel)
	{
		return nullptr;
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

	UGeometryMaskCanvas::FInitParams InitParams;
	InitParams.Level = InLevel;
	InitParams.CanvasName = InName;
	InitParams.RenderTarget = LevelState.RenderTarget;
	InitParams.SliceIndex = LevelState.AcquireNextSliceIndex();
	InitParams.SharedData = LevelState.GetSharedData();

	NewCanvas->Initialize(InitParams);
	OnGeometryMaskCanvasCreatedDelegate.Broadcast(NewCanvas);

	return NewCanvas;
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

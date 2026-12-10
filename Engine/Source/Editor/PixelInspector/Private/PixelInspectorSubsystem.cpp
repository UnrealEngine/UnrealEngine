// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PixelInspectorSubsystem.h"
#include "PixelInspectorSampler.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "SLevelViewport.h"
#include "UnrealClient.h"
#include "Kismet/KismetSystemLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PixelInspectorSubsystem)

static const TCHAR* const GPixelInspectorCanceledError = TEXT("Pixel Inspector sampling canceled.");

void UPixelInspectorSubsystem::Deinitialize()
{
	bDeinitializing = true;
	CancelSampling();
	Sampler.Reset();
	Super::Deinitialize();
}

TArray<FPixelInspectorViewport> UPixelInspectorSubsystem::GetViewports() const
{
	TArray<FPixelInspectorViewport> Result;
	if (!GEditor)
	{
		return Result;
	}
	TMap<const FEditorViewportClient*, FName> ConfigKeys;
	FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
	TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule ? LevelEditorModule->GetFirstLevelEditor() : nullptr;
	if (LevelEditor)
	{
		for (const TSharedPtr<SLevelViewport>& LevelViewport : LevelEditor->GetViewports())
		{
			if (LevelViewport)
			{
				ConfigKeys.Add(&LevelViewport->GetLevelViewportClient(), LevelViewport->GetConfigKey());
			}
		}
	}
	for (FEditorViewportClient* Client : GEditor->GetAllViewportClients())
	{
		FSceneViewStateInterface* ViewState = Client->Viewport ? Client->ViewState.GetForWorld(Client->GetWorld()) : nullptr;
		if (ViewState)
		{
			FPixelInspectorViewport& Viewport = Result.AddDefaulted_GetRef();
			Viewport.ViewportId = static_cast<int32>(ViewState->GetViewKey());
			Viewport.Size = Client->Viewport->GetSizeXY();
			Viewport.bIsLevelViewport = Client->IsLevelEditorClient();
			Viewport.ConfigKey = ConfigKeys.FindRef(Client);
			Viewport.bIsRealtime = Client->IsRealtime();
		}
	}
	return Result;
}

bool UPixelInspectorSubsystem::StartBatch(int32 ViewportId, const TArray<FIntPoint>& Coordinates, bool bRenderIfNeeded, TObjectPtr<UAsyncFunctionResult>& OutReleased)
{
	if (bDeinitializing)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pixel Inspector is shutting down."));
		return false;
	}
	// A result canceled or completed by its owner is otherwise only released on the next tick. Its listeners are
	// notified by the caller after the new request owns the sampler, so a listener that starts another sample
	// receives the normal pending error instead of displacing this request.
	if (PendingResult && (PendingResult->bIsComplete || PendingResult->IsCanceled()))
	{
		if (Sampler)
		{
			Sampler->Cancel();
		}
		OutReleased = PendingResult;
		PendingResult = nullptr;
	}
	if (!Sampler)
	{
		Sampler = MakeShared<PixelInspector::FPixelSampler>();
	}
	const FString Error = Sampler->Start(ViewportId, Coordinates, bRenderIfNeeded);
	if (!Error.IsEmpty())
	{
		SettleResult(OutReleased, GPixelInspectorCanceledError, {});
		OutReleased = nullptr;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return false;
	}
	return true;
}

UAsyncFunctionResultPixelInspector* UPixelInspectorSubsystem::SamplePixel(int32 ViewportId, FIntPoint Coordinate, bool bRenderIfNeeded)
{
	TObjectPtr<UAsyncFunctionResult> Released;
	if (!StartBatch(ViewportId, { Coordinate }, bRenderIfNeeded, Released))
	{
		return nullptr;
	}
	UAsyncFunctionResultPixelInspector* Result = NewObject<UAsyncFunctionResultPixelInspector>(this);
	PendingResult = Result;
	SettleResult(Released, GPixelInspectorCanceledError, {});
	return Result;
}

UAsyncFunctionResultPixelInspectorBatch* UPixelInspectorSubsystem::SamplePixels(int32 ViewportId, const TArray<FIntPoint>& Coordinates, bool bRenderIfNeeded)
{
	TObjectPtr<UAsyncFunctionResult> Released;
	if (!StartBatch(ViewportId, Coordinates, bRenderIfNeeded, Released))
	{
		return nullptr;
	}
	UAsyncFunctionResultPixelInspectorBatch* Result = NewObject<UAsyncFunctionResultPixelInspectorBatch>(this);
	PendingResult = Result;
	SettleResult(Released, GPixelInspectorCanceledError, {});
	return Result;
}

bool UPixelInspectorSubsystem::IsSampling() const
{
	return PendingResult != nullptr;
}

void UPixelInspectorSubsystem::FinishBatch(const FString& Error, TArray<FPixelInspectorSample> Samples)
{
	// Clear ownership before invoking listeners, which may immediately request another batch.
	TObjectPtr<UAsyncFunctionResult> Result = PendingResult;
	PendingResult = nullptr;
	SettleResult(Result, Error, MoveTemp(Samples));
}

void UPixelInspectorSubsystem::SettleResult(UAsyncFunctionResult* Result, const FString& Error, TArray<FPixelInspectorSample> Samples)
{
	if (!Result || Result->bIsComplete)
	{
		return;
	}
	if (!Error.IsEmpty())
	{
		Result->SetError(Error);
	}
	else if (!ensureMsgf(!Samples.IsEmpty(), TEXT("Pixel Inspector completed a request without samples.")))
	{
		Result->SetError(TEXT("Pixel Inspector completed a request without samples."));
	}
	else if (UAsyncFunctionResultPixelInspector* Single = Cast<UAsyncFunctionResultPixelInspector>(Result))
	{
		Single->SetValue(MoveTemp(Samples[0]));
	}
	else if (UAsyncFunctionResultPixelInspectorBatch* Multiple = Cast<UAsyncFunctionResultPixelInspectorBatch>(Result))
	{
		Multiple->SetValue(MoveTemp(Samples));
	}
}

void UPixelInspectorSubsystem::CancelSampling()
{
	if (Sampler)
	{
		Sampler->Cancel();
	}
	FinishBatch(GPixelInspectorCanceledError);
}

ETickableTickType UPixelInspectorSubsystem::GetTickableTickType() const
{
	return IsTemplate() ? ETickableTickType::Never : ETickableTickType::Conditional;
}

bool UPixelInspectorSubsystem::IsTickable() const
{
	// Canceled readbacks still need polling so their staging resources retire.
	return PendingResult || (Sampler && Sampler->NeedsPolling());
}

TStatId UPixelInspectorSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPixelInspectorSubsystem, STATGROUP_Tickables);
}

void UPixelInspectorSubsystem::Tick(float DeltaTime)
{
	if (PendingResult && (PendingResult->bIsComplete || PendingResult->IsCanceled()))
	{
		CancelSampling();
	}
	TArray<FPixelInspectorSample> Samples;
	FString Error;
	if (Sampler && Sampler->Poll(Samples, Error) != PixelInspector::EPixelSampleOutcome::Pending)
	{
		FinishBatch(Error, MoveTemp(Samples));
	}
}

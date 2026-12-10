// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneViewState.h"
#include "Algo/RemoveIf.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "PostProcess/PostProcessEyeAdaptation.h"
#include "UObject/Package.h"

/**
 * The game thread half of the persistent view state.
 *
 * This is what everything outside the renderer holds, through FSceneViewStateInterface.
 * It owns the state the game thread produces, and it owns the lifetime of the render half.
 *
 * The render half is FSceneViewState. Renderer code reaches it with GetSceneViewState rather than
 * through this type, so that render state is not reachable from a game thread pointer by accident.
 * The methods below that forward to the render half are the ones whose callers have not been moved
 * off the interface yet; each is a reach across the thread boundary and is meant to go away.
 */
class FSceneViewGameState final : public FSceneViewStateInterface
{
public:
	FSceneViewGameState(uint32 InViewKey, EShaderPlatform InShaderPlatform, FSceneViewGameState* ShareOriginTarget);

	FSceneViewState* GetRenderState()
	{
		return RenderState;
	}

	const FSceneViewState* GetRenderState() const
	{
		return RenderState;
	}

	//~ Begin FSceneViewStateInterface
	virtual void Destroy() override;
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual void OnStartPostProcessing(FSceneView& CurrentView) override;
	virtual UMaterialInstanceDynamic* GetReusableMID(UMaterialInterface* InSource) override;
	virtual void ClearMIDPool(FStringView MidParentRootPath = {}) override;
	virtual void ResetViewState() override;
	virtual const FTemporalLODState& GetTemporalLODState() const override;
	virtual float GetTemporalLODTransition() const override;
	virtual uint32 GetViewKey() const override;
	virtual void SetExposureCompensationCurve(UCurveFloat* NewCurve) override;
	virtual void AddLumenSceneData(FSceneInterface* InScene, float SurfaceCacheResolution = 1.0f) override;
	virtual void RemoveLumenSceneData(FSceneInterface* InScene) override;
	virtual void SystemMemoryMirrorBackup(FSceneViewStateSystemMemoryMirror* SystemMemoryMirror) override;
	virtual void SystemMemoryMirrorRestore(FSceneViewStateSystemMemoryMirror* SystemMemoryMirror) override;
	//~ End FSceneViewStateInterface

private:
	// Destroyed through Destroy(), which tears down both halves.
	virtual ~FSceneViewGameState();

	// The render half. Created with this object and deleted on the render thread by Destroy().
	FSceneViewState* RenderState = nullptr;

	// Identifies this view state. The render half holds the same key, so either half can answer for it.
	const uint32 ViewKey;

	// Pool used by the post process material blending system so MIDs are not recreated and collected every frame.
	// Kept alive by AddReferencedObjects.
	TArray<TObjectPtr<UMaterialInstanceDynamic>> MIDPool;
	uint32 MIDUsedCount = 0;

	// Decides whether the exposure compensation curve has to be resampled for the render half.
	FExposureCompensationCurveState ExposureCompensationCurve;
};

FSceneViewGameState::FSceneViewGameState(uint32 InViewKey, EShaderPlatform InShaderPlatform, FSceneViewGameState* ShareOriginTarget)
	: RenderState(new FSceneViewState(InViewKey, InShaderPlatform, ShareOriginTarget ? ShareOriginTarget->GetRenderState() : nullptr))
	, ViewKey(InViewKey)
{
}

FSceneViewGameState::~FSceneViewGameState() = default;

void FSceneViewGameState::Destroy()
{
	check(IsInGameThread());

	ClearMIDPool();

	ExposureCompensationCurve.Release();

	if (RenderState)
	{
		// Enqueues its own deletion, so it lands before ours.
		RenderState->Destroy();
	}

	// Views the render thread is still working with hold this through FSceneView::State, so deletion has to
	// wait for the render thread to drain even though nothing here is render state.
	FSceneViewGameState* GameState = this;
	ENQUEUE_RENDER_COMMAND(FSceneViewGameState_Destroy)([GameState](FRHICommandListImmediate&)
	{
		delete GameState;
	});
}

void FSceneViewGameState::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(MIDPool);
}

void FSceneViewGameState::OnStartPostProcessing(FSceneView& CurrentView)
{
	check(IsInGameThread());

	// Needs to be done once for all viewstates.  If multiple FSceneViews are sharing the same ViewState, this will cause problems.
	// Sharing should be illegal right now though.
	MIDUsedCount = 0;
}

UMaterialInstanceDynamic* FSceneViewGameState::GetReusableMID(UMaterialInterface* InSource)
{
	check(IsInGameThread());
	check(InSource);

	// Null unless the source is itself a MID
	UMaterialInstanceDynamic* InputAsMID = Cast<UMaterialInstanceDynamic>(InSource);

	// fixup MID parents as this is not allowed, take the next MIC or Material.
	UMaterialInterface* ParentOfTheNewMID = InputAsMID ? ToRawPtr(InputAsMID->Parent) : InSource;

	// this is not allowed and would cause an error later in the code
	check(!ParentOfTheNewMID->IsA(UMaterialInstanceDynamic::StaticClass()));

	UMaterialInstanceDynamic* NewMID = nullptr;

	if (MIDUsedCount < static_cast<uint32>(MIDPool.Num()))
	{
		NewMID = MIDPool[MIDUsedCount];

		if (NewMID->Parent != ParentOfTheNewMID)
		{
			// create a new one
			// garbage collector will remove the old one
			// this should not happen too often
			NewMID = UMaterialInstanceDynamic::Create(ParentOfTheNewMID, 0);
			MIDPool[MIDUsedCount] = NewMID;
		}

		// reusing an existing object means we need to clear out the Vector and Scalar parameters
		NewMID->ClearParameterValues();
	}
	else
	{
		NewMID = UMaterialInstanceDynamic::Create(ParentOfTheNewMID, 0);
		check(NewMID);

		MIDPool.Add(NewMID);
	}

	if (InputAsMID)
	{
		// parent is an MID so we need to copy the MID Vector and Scalar parameters over
		NewMID->CopyInterpParameters(InputAsMID);
	}

	check(!FApp::CanEverRender() || NewMID->GetRenderProxy());
	MIDUsedCount++;
	return NewMID;
}

void FSceneViewGameState::ClearMIDPool(FStringView MidParentRootPath)
{
	check(IsInGameThread());

	if (MidParentRootPath.IsEmpty())
	{
		MIDPool.Empty();
		return;
	}

	FNameBuilder PackagePath;
	const int32 RemoveNum = Algo::RemoveIf(MIDPool, [&PackagePath, MidParentRootPath](UMaterialInstanceDynamic* MID) -> bool
	{
		if (MID->Parent)
		{
			MID->Parent->GetPackage()->GetFName().ToString(PackagePath);
			return FStringView(PackagePath).StartsWith(MidParentRootPath);
		}
		return false;
	});

	MIDPool.SetNum(RemoveNum);
}

void FSceneViewGameState::ResetViewState()
{
	ExposureCompensationCurve.Release();
	RenderState->ResetViewState();
}

const FTemporalLODState& FSceneViewGameState::GetTemporalLODState() const
{
	return RenderState->GetTemporalLODState();
}

float FSceneViewGameState::GetTemporalLODTransition() const
{
	return RenderState->GetTemporalLODTransition();
}

uint32 FSceneViewGameState::GetViewKey() const
{
	return ViewKey;
}

void FSceneViewGameState::SetExposureCompensationCurve(UCurveFloat* NewCurve)
{
	ExposureCompensationCurve.Update(NewCurve, *RenderState);
}

void FSceneViewGameState::AddLumenSceneData(FSceneInterface* InScene, float SurfaceCacheResolution)
{
	RenderState->AddLumenSceneData(InScene, SurfaceCacheResolution);
}

void FSceneViewGameState::RemoveLumenSceneData(FSceneInterface* InScene)
{
	RenderState->RemoveLumenSceneData(InScene);
}

void FSceneViewGameState::SystemMemoryMirrorBackup(FSceneViewStateSystemMemoryMirror* SystemMemoryMirror)
{
	check(IsInGameThread());

	// The flush below is what makes it safe for the render half to reference the caller's mirror.
	FSceneViewState* TargetRenderState = RenderState;
	ENQUEUE_RENDER_COMMAND(ViewStateSystemMemoryBackup)([TargetRenderState, SystemMemoryMirror](FRHICommandListImmediate& RHICmdList)
	{
		TargetRenderState->SystemMemoryBackup_RenderThread(RHICmdList, *SystemMemoryMirror);
	});

	FlushRenderingCommands();
}

void FSceneViewGameState::SystemMemoryMirrorRestore(FSceneViewStateSystemMemoryMirror* SystemMemoryMirror)
{
	check(IsInGameThread());

	FSceneViewState* TargetRenderState = RenderState;
	ENQUEUE_RENDER_COMMAND(ViewStateSystemMemoryRestore)([TargetRenderState, SystemMemoryMirror](FRHICommandListImmediate& RHICmdList)
	{
		TargetRenderState->SystemMemoryRestore_RenderThread(RHICmdList, *SystemMemoryMirror);
	});

	FlushRenderingCommands();
}

static FThreadSafeCounter FSceneViewState_ViewKey;

FSceneViewStateInterface* AllocateSceneViewState(EShaderPlatform ShaderPlatform, FSceneViewStateInterface* ShareOriginTarget)
{
	const uint32 ViewKey = FSceneViewState_ViewKey.Increment();
	return new FSceneViewGameState(ViewKey, ShaderPlatform, static_cast<FSceneViewGameState*>(ShareOriginTarget));
}

FSceneViewState* GetSceneViewState(FSceneViewStateInterface* InState)
{
	return InState ? static_cast<FSceneViewGameState*>(InState)->GetRenderState() : nullptr;
}

const FSceneViewState* GetSceneViewState(const FSceneViewStateInterface* InState)
{
	return InState ? static_cast<const FSceneViewGameState*>(InState)->GetRenderState() : nullptr;
}

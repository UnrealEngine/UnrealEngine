// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieSceneTracksEditorBridgeImpl.h"

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorViewportClient.h"
#include "Evaluation/MovieSceneTracksEditorBridge.h"
#include "LevelEditorViewport.h"
#include "UnrealEdGlobals.h"

namespace UE::MovieScene
{

namespace
{

/** Casts an opaque bridge handle back to the real level editor viewport client. */
FLevelEditorViewportClient* ToLevelVC(FMovieSceneEditorViewportHandle Handle)
{
	return static_cast<FLevelEditorViewportClient*>(Handle.Ptr);
}

FMovieSceneEditorViewportHandle ToHandle(FLevelEditorViewportClient* ViewportClient)
{
	return FMovieSceneEditorViewportHandle(ViewportClient);
}

/**
 * Concrete UnrealEd-side implementation of the MovieSceneTracks editor bridge.
 *
 * Performs the real GEditor / FLevelEditorViewportClient work that MovieSceneTracks (a runtime
 * module) cannot do directly. Registered with MovieSceneTracks at editor engine init.
 */
class FMovieSceneTracksEditorBridgeImpl : public IMovieSceneTracksEditorBridge
{
public:
	// --- Global editor state ---

	virtual bool IsSimulatingInEditor() const override
	{
		return GEditor && GEditor->bIsSimulatingInEditor;
	}

	virtual bool HasSelectedActors() const override
	{
		return GEditor && GEditor->GetSelectedActorCount() > 0;
	}

	virtual void GetLevelViewportClients(TArray<FMovieSceneEditorViewportHandle>& OutViewports) const override
	{
		OutViewports.Reset();
		if (GEditor)
		{
			for (FLevelEditorViewportClient* LevelVC : GEditor->GetLevelViewportClients())
			{
				OutViewports.Add(ToHandle(LevelVC));
			}
		}
	}

	// --- Level-viewport-list change notifications ---

	virtual FDelegateHandle AddLevelViewportClientListChanged(TFunction<void()> Callback) override
	{
		if (!GEditor)
		{
			return FDelegateHandle();
		}
		return GEditor->OnLevelViewportClientListChanged().AddLambda(MoveTemp(Callback));
	}

	virtual void RemoveLevelViewportClientListChanged(FDelegateHandle Handle) override
	{
		if (GEditor && Handle.IsValid())
		{
			GEditor->OnLevelViewportClientListChanged().Remove(Handle);
		}
	}

	// --- Object-movement notifications ---

	virtual FDelegateHandle AddBeginObjectMovement(TFunction<void()> Callback) override
	{
		if (!GEditor)
		{
			return FDelegateHandle();
		}
		return GEditor->OnBeginObjectMovement().Add(
				UEditorEngine::FOnBeginTransformObject::FDelegate::CreateLambda([Callback = MoveTemp(Callback)](UObject&) { Callback(); }));
	}

	virtual void RemoveBeginObjectMovement(FDelegateHandle Handle) override
	{
		if (GEditor && Handle.IsValid())
		{
			GEditor->OnBeginObjectMovement().Remove(Handle);
		}
	}

	virtual FDelegateHandle AddEndObjectMovement(TFunction<void()> Callback) override
	{
		if (!GEditor)
		{
			return FDelegateHandle();
		}
		return GEditor->OnEndObjectMovement().Add(
				UEditorEngine::FOnEndTransformObject::FDelegate::CreateLambda([Callback = MoveTemp(Callback)](UObject&) { Callback(); }));
	}

	virtual void RemoveEndObjectMovement(FDelegateHandle Handle) override
	{
		if (GEditor && Handle.IsValid())
		{
			GEditor->OnEndObjectMovement().Remove(Handle);
		}
	}

	// --- View-modifier registration ---

	virtual void RegisterViewModifier(FMovieSceneEditorViewportHandle Viewport, const void* Owner, FMovieSceneEditorViewModifierCallback Callback) override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		if (!LevelVC)
		{
			return;
		}
		const FDelegateHandle Handle = LevelVC->ViewModifiers.AddLambda(
				[Callback = MoveTemp(Callback)](FEditorViewportViewModifierParams& Params)
				{
					// Translate the UnrealEd view-modifier params to/from the MovieScene-side struct.
					FMovieSceneEditorViewModifierParams BridgeParams;
					BridgeParams.Viewport = FMovieSceneEditorViewportHandle(static_cast<FLevelEditorViewportClient*>(Params.ViewportClient));
					BridgeParams.ViewInfo = Params.ViewInfo;

					Callback(BridgeParams);

					Params.ViewInfo = BridgeParams.ViewInfo;

					const TArray<FPostProcessSettings>& PPSettings = BridgeParams.GetPostProcessSettings();
					const TArray<float>& PPWeights = BridgeParams.GetPostProcessBlendWeights();
					for (int32 Index = 0; Index < PPSettings.Num(); ++Index)
					{
						Params.AddPostProcessBlend(PPSettings[Index], PPWeights[Index]);
					}
				});

		// Track which delegate handles belong to which (viewport, owner) so we can remove them later.
		RegisteredModifiers.FindOrAdd(LevelVC).Add(FOwnerHandle{ Owner, Handle });
	}

	virtual void UnregisterViewModifier(FMovieSceneEditorViewportHandle Viewport, const void* Owner) override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		if (!LevelVC)
		{
			return;
		}
		if (TArray<FOwnerHandle>* Handles = RegisteredModifiers.Find(LevelVC))
		{
			for (int32 Index = Handles->Num() - 1; Index >= 0; --Index)
			{
				if ((*Handles)[Index].Owner == Owner)
				{
					LevelVC->ViewModifiers.Remove((*Handles)[Index].Handle);
					Handles->RemoveAt(Index);
				}
			}
			if (Handles->IsEmpty())
			{
				RegisteredModifiers.Remove(LevelVC);
			}
		}
	}

	// --- Per-viewport queries ---

	virtual UWorld* GetViewportWorld(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC ? LevelVC->GetWorld() : nullptr;
	}

	virtual bool HasValidViewMode(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC && LevelVC->GetViewMode() != VMI_Unknown;
	}

	virtual bool AllowsCinematicControl(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC && LevelVC->AllowsCinematicControl();
	}

	virtual bool IsLockedToCinematic(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC && LevelVC->IsLockedToCinematic();
	}

	virtual bool IsLockedToActor(FMovieSceneEditorViewportHandle Viewport, const AActor* Actor) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC && LevelVC->IsLockedToActor(const_cast<AActor*>(Actor));
	}

	virtual bool IsCinematicActorLockExplicitlyNull(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC && LevelVC->GetCinematicActorLock().IsExplicitlyNull();
	}

	virtual FVector GetViewLocation(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC ? LevelVC->GetViewLocation() : FVector::ZeroVector;
	}

	virtual FRotator GetViewRotation(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC ? LevelVC->GetViewRotation() : FRotator::ZeroRotator;
	}

	virtual float GetViewFOV(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC ? LevelVC->ViewFOV : 0.f;
	}

	virtual float GetFOVAngle(FMovieSceneEditorViewportHandle Viewport) const override
	{
		FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport);
		return LevelVC ? LevelVC->FOVAngle : 0.f;
	}

	// --- Per-viewport mutations ---

	virtual void SetViewLocation(FMovieSceneEditorViewportHandle Viewport, const FVector& Location) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->SetViewLocation(Location);
		}
	}

	virtual void SetViewRotation(FMovieSceneEditorViewportHandle Viewport, const FRotator& Rotation) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->SetViewRotation(Rotation);
		}
	}

	virtual void SetViewFOV(FMovieSceneEditorViewportHandle Viewport, float FOV) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->ViewFOV = FOV;
		}
	}

	virtual void SetCinematicActorLock(FMovieSceneEditorViewportHandle Viewport, AActor* Actor) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->SetCinematicActorLock(Actor);
		}
	}

	virtual void SetActorLock(FMovieSceneEditorViewportHandle Viewport, AActor* Actor) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->SetActorLock(Actor);
		}
	}

	virtual void SetLockedCameraView(FMovieSceneEditorViewportHandle Viewport, bool bLocked) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->bLockedCameraView = bLocked;
		}
	}

	virtual void SetAspectRatio(FMovieSceneEditorViewportHandle Viewport, float AspectRatio) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->AspectRatio = AspectRatio;
		}
	}

	virtual void EnsurePerspectiveViewportType(FMovieSceneEditorViewportHandle Viewport) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			if (LevelVC->GetViewportType() != LVT_Perspective)
			{
				LevelVC->SetViewportType(LVT_Perspective);
			}
		}
	}

	virtual void RemoveCameraRoll(FMovieSceneEditorViewportHandle Viewport) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->RemoveCameraRoll();
		}
	}

	virtual void SetIsCameraCut(FMovieSceneEditorViewportHandle Viewport) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->SetIsCameraCut();
		}
	}

	virtual void UpdateViewForLockedActor(FMovieSceneEditorViewportHandle Viewport) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->UpdateViewForLockedActor();
		}
	}

	virtual void Invalidate(FMovieSceneEditorViewportHandle Viewport) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			LevelVC->Invalidate();
		}
	}

	virtual void InvalidateHitProxy(FMovieSceneEditorViewportHandle Viewport) override
	{
		if (FLevelEditorViewportClient* LevelVC = ToLevelVC(Viewport))
		{
			if (LevelVC->Viewport)
			{
				LevelVC->Viewport->InvalidateHitProxy();
			}
		}
	}

private:
	/** A view-modifier delegate handle paired with the MovieSceneTracks owner that registered it. */
	struct FOwnerHandle
	{
		const void* Owner;
		FDelegateHandle Handle;
	};

	TMap<FLevelEditorViewportClient*, TArray<FOwnerHandle>> RegisteredModifiers;
};

static FMovieSceneTracksEditorBridgeImpl GMovieSceneTracksEditorBridgeImpl;

}  // anonymous namespace

void RegisterMovieSceneTracksEditorBridge()
{
	SetMovieSceneTracksEditorBridge(&GMovieSceneTracksEditorBridgeImpl);
}

void UnregisterMovieSceneTracksEditorBridge()
{
	SetMovieSceneTracksEditorBridge(nullptr);
}

}  // namespace UE::MovieScene

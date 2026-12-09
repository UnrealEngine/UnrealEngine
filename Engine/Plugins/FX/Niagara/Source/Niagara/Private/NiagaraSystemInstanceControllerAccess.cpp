// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraSystemInstanceControllerAccess.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraSceneComponentUtils.h"
#include "NiagaraSceneProxy.h"
#include "NiagaraSystemInstanceController.h"

FNiagaraSystemInstanceControllerPtr FNiagaraSystemInstanceControllerAccess::Create()
{
	return MakeShared<FNiagaraSystemInstanceController, ESPMode::ThreadSafe>();
}

bool FNiagaraSystemInstanceControllerAccess::Initialize(
	FNiagaraSystemInstanceController& Controller,
	UWorld& World,
	UNiagaraSystem& System,
	FNiagaraUserRedirectionParameterStore& OverrideParameters,
	const FTransform& InitialOwnerWorldTransform,
	const FVector& InitialOwnerWorldVelocity,
	ENiagaraTickBehavior TickBehavior,
	TFunction<INiagaraSceneComponentUtils*()> CreateSceneComponentUtils)
{
	// Initialize overwrites the controller's instance without releasing it, which would leave the old one's simulation
	// and scalability manager holding a dangling pointer. Release it first; Release needs it complete.
	if (!ensureMsgf(Controller.GetSystemInstance_Unsafe() == nullptr,
		TEXT("Initialize called on a controller that still holds an instance of %s; Release it first."), *GetNameSafe(&System)))
	{
		return false;
	}

	Controller.InitializeWithoutComponent(World, System, OverrideParameters, InitialOwnerWorldTransform, InitialOwnerWorldVelocity, TickBehavior, MoveTemp(CreateSceneComponentUtils));
	return true;
}

void FNiagaraSystemInstanceControllerAccess::Release(FNiagaraSystemInstanceController& Controller)
{
	Controller.Release();
}

bool FNiagaraSystemInstanceControllerAccess::IsBuiltAgainstStaleSystem(const FNiagaraSystemInstanceController& Controller)
{
	return Controller.IsBuiltAgainstStaleSystem();
}

void FNiagaraSystemInstanceControllerAccess::SendRenderDynamicData(FNiagaraSystemInstanceController& Controller, FNiagaraSceneProxy& SceneProxy)
{
	Controller.SendRenderDynamicData(SceneProxy);
}

void FNiagaraSystemInstanceControllerAccess::PostTickRenderers(FNiagaraSystemInstanceController& Controller, FNiagaraSystemRenderData& RenderData)
{
	Controller.PostTickRenderers(RenderData);
}

void FNiagaraSystemInstanceControllerAccess::NotifyRenderersComplete(FNiagaraSystemInstanceController& Controller, FNiagaraSystemRenderData& RenderData)
{
	Controller.NotifyRenderersComplete(RenderData);
}

void FNiagaraSystemInstanceControllerAccess::GetUsedMaterials(const FNiagaraSystemInstanceController& Controller, TArray<UMaterialInterface*>& OutMaterials)
{
	Controller.GetUsedMaterials(OutMaterials);
}

SIZE_T FNiagaraSystemInstanceControllerAccess::GetTotalBytesUsed(const FNiagaraSystemInstanceController& Controller)
{
	return Controller.GetTotalBytesUsed();
}

void FNiagaraSystemInstanceControllerAccess::GetMaterialStreamingInfo(const FNiagaraSystemInstanceController& Controller, FNiagaraMaterialAndScaleArray& OutMaterialAndScales)
{
	Controller.GetMaterialStreamingInfo(OutMaterialAndScales);
}

void FNiagaraSystemInstanceControllerAccess::GetStreamingMeshInfo(
	const FNiagaraSystemInstanceController& Controller,
	const FBoxSphereBounds& OwnerBounds,
	FStreamingTextureLevelContext& LevelContext,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets)
{
	Controller.GetStreamingMeshInfo(OwnerBounds, LevelContext, OutStreamingRenderAssets);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, bool InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, int32 InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, float InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FVector2f InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FVector3f InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FVector InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FLinearColor InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UObject> InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UMaterialInterface> InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UTexture> InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UStaticMesh> InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UTextureRenderTarget> InValue)
{
	Controller.SetVariable_Deferred(InName, InValue);
}

void FNiagaraSystemInstanceControllerAccess::SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, double InValue)
{
	SetVariableDeferred(Controller, InName, float(InValue));
}

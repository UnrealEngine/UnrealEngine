// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "NiagaraSystemInstanceController.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UStaticMesh;
class UTextureRenderTarget;

/**
 * Engine internal access for hosts that drive an FNiagaraSystemInstanceController without a UNiagaraComponent. The
 * controller's own API is not exported, so what such a host needs goes through here or the controller's inline shims,
 * which include binding SetOnUpdateContextReset, SetOnDestroyInstanceRequest and SetOnRenderStateDirty.
 */
struct FNiagaraSystemInstanceControllerAccess
{
	NIAGARA_API static FNiagaraSystemInstanceControllerPtr Create();

	/**
	 * Builds the controller's instance. Returns false, and leaves the controller untouched, if it still holds one; Release
	 * it first. The instance takes ownership of what CreateSceneComponentUtils returns and deletes it, so return a new
	 * object from each call.
	 */
	NIAGARA_API static bool Initialize(
		FNiagaraSystemInstanceController& Controller,
		UWorld& World,
		UNiagaraSystem& System,
		FNiagaraUserRedirectionParameterStore& OverrideParameters,
		const FTransform& InitialOwnerWorldTransform,
		const FVector& InitialOwnerWorldVelocity,
		ENiagaraTickBehavior TickBehavior,
		TFunction<INiagaraSceneComponentUtils*()> CreateSceneComponentUtils);

	NIAGARA_API static void Release(FNiagaraSystemInstanceController& Controller);

	NIAGARA_API static bool IsBuiltAgainstStaleSystem(const FNiagaraSystemInstanceController& Controller);

	//~ Begin render data
	NIAGARA_API static void SendRenderDynamicData(FNiagaraSystemInstanceController& Controller, FNiagaraSceneProxy& SceneProxy);
	NIAGARA_API static void PostTickRenderers(FNiagaraSystemInstanceController& Controller, FNiagaraSystemRenderData& RenderData);
	NIAGARA_API static void NotifyRenderersComplete(FNiagaraSystemInstanceController& Controller, FNiagaraSystemRenderData& RenderData);
	//~ End render data

	//~ Begin materials, streaming and memory
	NIAGARA_API static void GetUsedMaterials(const FNiagaraSystemInstanceController& Controller, TArray<UMaterialInterface*>& OutMaterials);
	NIAGARA_API static SIZE_T GetTotalBytesUsed(const FNiagaraSystemInstanceController& Controller);
	NIAGARA_API static void GetMaterialStreamingInfo(const FNiagaraSystemInstanceController& Controller, FNiagaraMaterialAndScaleArray& OutMaterialAndScales);
	NIAGARA_API static void GetStreamingMeshInfo(
		const FNiagaraSystemInstanceController& Controller,
		const FBoxSphereBounds& OwnerBounds,
		FStreamingTextureLevelContext& LevelContext,
		TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets);
	//~ End materials, streaming and memory

	//~ Begin parameters
	// SetVariable_Deferred is a template over the controller's private setters, so it only links inside this module.
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, bool InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, int32 InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, float InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FVector2f InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FVector3f InValue);
	/** Position parameters only, written with their LWC handling. A Vec3 user parameter is not found and the write is lost,
		so check GetPositionParameterValue first and fall back to FVector3f, as UNiagaraComponent::SetVariablePosition does. */
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FVector InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, FLinearColor InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UObject> InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UMaterialInterface> InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UTexture> InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UStaticMesh> InValue);
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, TWeakObjectPtr<UTextureRenderTarget> InValue);

	// No raw pointer overloads: the Niagara type written would follow the pointer's static C++ type, so a subclass pointer
	// would land on whichever base is nearest rather than the user parameter's type, and the write would be lost silently.
	// Without this, a raw pointer would pick the bool overload instead, as pointer to bool is a standard conversion. Name
	// the parameter's type through the TWeakObjectPtr overloads above.
	template<typename T>
	static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, T* InValue) = delete;

	/** Written as a float, the only floating point scalar a parameter holds. Saves a cast for double precision values. */
	NIAGARA_API static void SetVariableDeferred(FNiagaraSystemInstanceController& Controller, FName InName, double InValue);
	//~ End parameters
};

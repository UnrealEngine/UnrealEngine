// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"

class FRHIUniformBuffer;
class FVertexFactory;
class FWindSourceSceneProxy;
class UStaticMesh;
class UWindDirectionalSourceComponent;
struct FSpeedTreeWindComputation;

/** The wind sources and the SpeedTree wind state of a scene. */
class FWindSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FWindSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	/** Game thread. */
	void AddWindSource(UWindDirectionalSourceComponent* WindComponent);
	void RemoveWindSource(UWindDirectionalSourceComponent* WindComponent);
	void GetWindParameters_GameThread(const FVector& Position, FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const;
	void UpdateSpeedTreeWind(double CurrentTime);

	/** Callable concurrently from render state creation and updates; they only enqueue render commands. */
	void UpdateWindSource(UWindDirectionalSourceComponent* WindComponent);
	void AddSpeedTreeWind(FVertexFactory* VertexFactory, const UStaticMesh* StaticMesh);

	/** Render thread. */
	const TArray<FWindSourceSceneProxy*>& GetWindSources_RenderThread() const;
	void GetWindParameters(const FVector& Position, FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const;
	void GetDirectionalWindParameters(FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const;
	void RemoveSpeedTreeWind_RenderThread(FVertexFactory* VertexFactory, const UStaticMesh* StaticMesh);
	FRHIUniformBuffer* GetSpeedTreeUniformBuffer(const FVertexFactory* VertexFactory) const;
	void ApplyWorldOffset(const FVector& InOffset);

	SIZE_T GetAllocatedSize() const;

private:
	/** The wind sources in the scene. */
	TArray<FWindSourceSceneProxy*> WindSources;

	/** Wind source components, tracked so the game thread can also access wind parameters */
	TArray<UWindDirectionalSourceComponent*> WindComponents_GameThread;

	/** SpeedTree wind objects in the scene. FLocalVertexFactoryShaderParametersBase needs to lookup by FVertexFactory, but wind objects are per tree (i.e. per UStaticMesh)*/
	TMap<const UStaticMesh*, FSpeedTreeWindComputation*> SpeedTreeWindComputationMap;
	TMap<FVertexFactory*, const UStaticMesh*> SpeedTreeVertexFactoryMap;
};

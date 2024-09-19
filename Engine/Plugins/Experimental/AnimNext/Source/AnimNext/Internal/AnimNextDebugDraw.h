// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "RigVMCore/RigVMDrawInterface.h"

class UObject;
struct FRigVMDrawInterface;
struct FAnimNextModuleInstance;

namespace UE::AnimNext
{
	struct FModuleEventTickFunction;
}

namespace UE::AnimNext::Debug
{

#if UE_ENABLE_DEBUG_DRAWING

// Simple scene proxy to perform debug drawing with
class FAnimNextDebugSceneProxy : public FPrimitiveSceneProxy
{
	explicit FAnimNextDebugSceneProxy(const FPrimitiveSceneProxyDesc& InProxyDesc);

	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	virtual uint32 GetMemoryFootprint() const override;
	virtual SIZE_T GetTypeHash() const override;

	FRigVMDrawInterface DrawInterface;
	bool bIsEnabled = false;

	friend struct FAnimNextModuleInstance;
	friend struct FDebugDraw;
};

// Render data for debug drawing
struct FDebugDraw
{
public:
	explicit FDebugDraw(UObject* InOwner);
	~FDebugDraw();

	// Draw any debug items in DrawInterface
	void Draw();

	// Enable/disable debug drawing
	// Enqueues a render command to update the enabled state
	void SetEnabled(bool bInIsEnabled);

private:
	struct FCustomSceneProxyDesc : FPrimitiveSceneProxyDesc
	{
		explicit FCustomSceneProxyDesc(UObject* InOwner);

		// FPrimitiveSceneProxyDesc interface
		virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override {}

		FCustomPrimitiveData DummyCustomPrimitiveData;
	};

	void CalcBounds();

	FCustomSceneProxyDesc SceneProxyDesc;
	FPrimitiveSceneDesc SceneDesc;
	FPrimitiveSceneInfoData SceneInfoData;
	FAnimNextDebugSceneProxy* SceneProxy;
	FCustomPrimitiveData CustomPrimitiveData;

	FSceneInterface* Scene = nullptr;

	// Anim thread accessible draw interface
	FRigVMDrawInterface DrawInterface;

	// Anim thread accessible enabled flag
	bool bIsEnabled = false;

	friend struct ::FAnimNextModuleInstance;
	friend struct UE::AnimNext::FModuleEventTickFunction;
};

#endif

}
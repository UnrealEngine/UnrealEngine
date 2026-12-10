// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"

class FRDGBuilder;
class IComputeTaskWorker;

/** Owns the scene's compute task workers and submits their work per execution group. */
class FComputeTaskSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FComputeTaskSceneExtension);

public:
	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	explicit FComputeTaskSceneExtension(FScene& InScene);
	virtual ~FComputeTaskSceneExtension();

	void GetComputeTaskWorkers(TArray<IComputeTaskWorker*>& OutWorkers) const;

	bool HasComputeWork(FName ExecutionGroupName) const;

	void SubmitComputeWork(FRDGBuilder& GraphBuilder, FName ExecutionGroupName) const;

private:
	TArray<IComputeTaskWorker*> ComputeTaskWorkers;
};

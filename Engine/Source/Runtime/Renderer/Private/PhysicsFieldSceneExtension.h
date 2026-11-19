// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"

class FPhysicsFieldSceneProxy;
class FRDGBuilder;
class FViewInfo;

/** The global physics field of a scene. */
class FPhysicsFieldSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FPhysicsFieldSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	/** Game thread: the field is set / reset on the render thread. */
	void SetPhysicsField(FPhysicsFieldSceneProxy* PhysicsFieldSceneProxy);
	void ResetPhysicsField();

	/** Render thread. */
	const FPhysicsFieldSceneProxy* GetPhysicsField() const { return PhysicsField; }
	void ShowPhysicsField();
	void UpdatePhysicsField(FRDGBuilder& GraphBuilder, FViewInfo& View);

private:
	FPhysicsFieldSceneProxy* PhysicsField = nullptr;
};

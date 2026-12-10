// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EngineShowFlags.h"
#include "SceneExtensions.h"
#include "SceneUniformBuffer.h"
#include "SceneView.h"
#include "ShaderParameterMacros.h"

class FPhysicsFieldSceneProxy;
class FRDGBuilder;
class FScene;
class FViewInfo;

#define PHYSICS_FIELD_SHOW_FLAGS(Flag, FixedFlag) \
	FixedFlag(0, Enabled, NSLOCTEXT("UnrealEd", "PhysicsField", "Physics Field"), .DefaultOn = EShowFlagInitModes::None)

UE_DECLARE_MODULAR_SHOW_FLAGS(FPhysicsFieldShowFlags, PHYSICS_FIELD_SHOW_FLAGS)
#undef PHYSICS_FIELD_SHOW_FLAGS

/** Scene UB block of the global physics field (Scene.PhysicsField.*). */
BEGIN_SHADER_PARAMETER_STRUCT(FPhysicsFieldSceneParameters, RENDERER_API)
	SHADER_PARAMETER(FVector3f, ClipmapCenter)
	SHADER_PARAMETER(float, ClipmapDistance)
	SHADER_PARAMETER(int32, ClipmapResolution)
	SHADER_PARAMETER(int32, ClipmapExponent)
	SHADER_PARAMETER(int32, ClipmapCount)
	SHADER_PARAMETER(int32, TargetCount)
	SHADER_PARAMETER_SRV(Buffer<float>, ClipmapBuffer)
	SHADER_PARAMETER_SRV(Buffer<float>, NodesParams)
	SHADER_PARAMETER_SRV(Buffer<int>, NodesOffsets)
	SHADER_PARAMETER_SRV(Buffer<int>, TargetsOffsets)
	SHADER_PARAMETER_ARRAY(FIntVector4, Targets, [MAX_PHYSICS_FIELD_TARGETS])
	SHADER_PARAMETER_ARRAY(FIntVector4, TargetMappings, [MAX_PHYSICS_FIELD_TARGETS])
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FPhysicsFieldSceneParameters, PhysicsField, RENDERER_API)

/** The global physics field of a scene, and its Scene UB block. */
class FPhysicsFieldSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FPhysicsFieldSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	//~ Begin ISceneExtension Interface.
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	//~ End ISceneExtension Interface.

	/** Game thread: the field is set / reset on the render thread. */
	void SetPhysicsField(FPhysicsFieldSceneProxy* PhysicsFieldSceneProxy);
	void ResetPhysicsField();

	/** Render thread. */
	const FPhysicsFieldSceneProxy* GetPhysicsField() const { return PhysicsField; }
	void ShowPhysicsField();
	void UpdatePhysicsField(FRDGBuilder& GraphBuilder, FViewInfo& View);

	/** Render thread. The PhysicsField block for the scene's field, or the no-field values when there is no scene or field. */
	static FPhysicsFieldSceneParameters GetSceneParameters(const FScene* InScene);

private:
	class FRenderer final : public ISceneExtensionRenderer
	{
		DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FPhysicsFieldSceneExtension);

	public:
		using ISceneExtensionRenderer::ISceneExtensionRenderer;

		//~ Begin ISceneExtensionRenderer Interface.
		virtual void UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms) override;
		//~ End ISceneExtensionRenderer Interface.
	};

	FPhysicsFieldSceneProxy* PhysicsField = nullptr;
};

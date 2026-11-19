// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"
#include "SceneUniformBuffer.h"
#include "SceneView.h"
#include "ShaderParameterMacros.h"

class FPhysicsFieldSceneProxy;
class FRDGBuilder;
class FViewInfo;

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

	/** Render thread. Writes the PhysicsField block for the field, or the no-field values when it is null. */
	static void SetSceneUniforms(const FPhysicsFieldSceneProxy* FieldProxy, FSceneUniformBuffer& SceneUniforms);

private:
	class FRenderer final : public ISceneExtensionRenderer
	{
		DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FPhysicsFieldSceneExtension);

	public:
		FRenderer(FSceneRendererBase& InSceneRenderer, const FPhysicsFieldSceneExtension& InExtension)
			: ISceneExtensionRenderer(InSceneRenderer)
			, Extension(InExtension)
		{
		}

		//~ Begin ISceneExtensionRenderer Interface.
		virtual void UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms) override;
		//~ End ISceneExtensionRenderer Interface.

	private:
		const FPhysicsFieldSceneExtension& Extension;
	};

	FPhysicsFieldSceneProxy* PhysicsField = nullptr;
};

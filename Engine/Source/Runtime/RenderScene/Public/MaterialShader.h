// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MaterialShader.h: Shader base classes
=============================================================================*/

#pragma once

#include "MaterialShaderType.h"
#include "MaterialShared.h"
#include "Shader.h"
#include "ShaderParameterUtils.h"
#include "RHIFwd.h"
#include "Serialization/MemoryLayout.h"

#define UE_API RENDERSCENE_API

class FMaterialUniformView;
class FRenderSceneInterface;
class FViewShaderParameters;
class FViewUniformShaderParameters;

#if WITH_EDITORONLY_DATA
/**
 * Debug information related to uniform expression sets, which the editor checks shaders against. Editor-only, like the
 * FMaterialShader fields that hold it.
 */
class FDebugUniformExpressionSet
{
	DECLARE_TYPE_LAYOUT(FDebugUniformExpressionSet, NonVirtual);
public:
	FDebugUniformExpressionSet();

	explicit FDebugUniformExpressionSet(const FMaterialUniformView& InUniforms);

	/** Initialize from the uniforms of a material. */
	void InitFromExpressionSet(const FMaterialUniformView& InUniforms);

	/** Returns true if the number of uniform expressions matches those with which the debug set was initialized. */
	bool Matches(const FMaterialUniformView& InUniforms) const;
	
	/** The number of each type of expression contained in the set. */
	LAYOUT_FIELD(int32, NumPreshaders);
	LAYOUT_ARRAY(int32, NumTextureExpressions, NumMaterialTextureParameterTypes);
};
#endif // WITH_EDITORONLY_DATA

/** Base class of all shaders that need material parameters. */
class FMaterialShader : public FShader
{
	DECLARE_EXPORTED_TYPE_LAYOUT(FMaterialShader, RENDERSCENE_API, NonVirtual);
public:
	using FPermutationParameters = FMaterialShaderPermutationParameters;
	using ShaderMetaType = FMaterialShaderType;

	UE_API FMaterialShader();

	UE_API FMaterialShader(const FMaterialShaderType::CompiledShaderInitializerType& Initializer);

	/** Binds the view uniform buffer, and the instanced view uniform buffer when bBindInstancedView (the view's bShouldBindInstancedViewUB). */
	UE_API void SetViewParameters(FRHIBatchedShaderParameters& BatchedParameters, const FViewShaderParameters& View, bool bBindInstancedView);

	template<typename ShaderRHIParamRef, typename TRHICommandList>
	inline void SetViewParameters(TRHICommandList& RHICmdList, const ShaderRHIParamRef ShaderRHI, const FViewShaderParameters& View, bool bBindInstancedView)
	{
		FRHIBatchedShaderParameters& BatchedParameters = RHICmdList.GetScratchShaderParameters();
		SetViewParameters(BatchedParameters, View, bBindInstancedView);
		RHICmdList.SetBatchedShaderParameters(ShaderRHI, BatchedParameters);
	}

	// The deprecated FSceneView overloads are templates constrained on the view's members, so this module doesn't name Engine's FSceneView.
	template<typename TSceneView> requires requires(const TSceneView& View) { View.GetShaderParameters(); View.GetInstancedViewUniformBuffer(); View.bShouldBindInstancedViewUB; }
	UE_DEPRECATED(6.0, "Pass View.GetShaderParameters() and View.bShouldBindInstancedViewUB instead.")
	void SetViewParameters(FRHIBatchedShaderParameters& BatchedParameters, const TSceneView& View, const TUniformBufferRef<FViewUniformShaderParameters>& ViewUniformBuffer)
	{
		// Built from the buffers, not GetShaderParameters(), which also checks the instanced buffer the old overload didn't need.
		decltype(View.GetShaderParameters()) Parameters;
		Parameters.View = ViewUniformBuffer;
		Parameters.InstancedView = View.GetInstancedViewUniformBuffer();
		SetViewParameters(BatchedParameters, Parameters, View.bShouldBindInstancedViewUB);
	}

	template<typename ShaderRHIParamRef, typename TRHICommandList, typename TSceneView> requires requires(const TSceneView& View) { View.GetShaderParameters(); View.GetInstancedViewUniformBuffer(); View.bShouldBindInstancedViewUB; }
	UE_DEPRECATED(6.0, "Pass View.GetShaderParameters() and View.bShouldBindInstancedViewUB instead.")
	void SetViewParameters(TRHICommandList& RHICmdList, const ShaderRHIParamRef ShaderRHI, const TSceneView& View, const TUniformBufferRef<FViewUniformShaderParameters>& ViewUniformBuffer)
	{
		// Built from the buffers, not GetShaderParameters(), which also checks the instanced buffer the old overload didn't need.
		decltype(View.GetShaderParameters()) Parameters;
		Parameters.View = ViewUniformBuffer;
		Parameters.InstancedView = View.GetInstancedViewUniformBuffer();
		SetViewParameters(RHICmdList, ShaderRHI, Parameters, View.bShouldBindInstancedViewUB);
	}

	/** Sets pixel parameters that are material specific but not FMeshBatch specific. Scene may be null; the feature level is then GMaxRHIFeatureLevel. */
	UE_API void SetParameters(
		FRHIBatchedShaderParameters& BatchedParameters,
		const FMaterialRenderProxy* MaterialRenderProxy, 
		const FMaterial& Material,
		const FRenderSceneInterface* Scene);

	/** Sets pixel parameters that are material specific but not FMeshBatch specific. */
	template<typename TRHIShader, typename TRHICommandList>
	inline void SetParameters(
		TRHICommandList& RHICmdList,
		TRHIShader* ShaderRHI,
		const FMaterialRenderProxy* MaterialRenderProxy,
		const FMaterial& Material,
		const FRenderSceneInterface* Scene)
	{
		FRHIBatchedShaderParameters& BatchedParameters = RHICmdList.GetScratchShaderParameters();
		SetParameters(BatchedParameters, MaterialRenderProxy, Material, Scene);
		RHICmdList.SetBatchedShaderParameters(ShaderRHI, BatchedParameters);
	}

	template<typename TSceneView> requires requires(const TSceneView& View) { View.Family->Scene; }
	UE_DEPRECATED(6.0, "Pass View.Family->Scene instead of the view.")
	void SetParameters(FRHIBatchedShaderParameters& BatchedParameters, const FMaterialRenderProxy* MaterialRenderProxy, const FMaterial& Material, const TSceneView& View)
	{
		SetParameters(BatchedParameters, MaterialRenderProxy, Material, View.Family->Scene);
	}

	template<typename TRHIShader, typename TRHICommandList, typename TSceneView> requires requires(const TSceneView& View) { View.Family->Scene; }
	UE_DEPRECATED(6.0, "Pass View.Family->Scene instead of the view.")
	void SetParameters(TRHICommandList& RHICmdList, TRHIShader* ShaderRHI, const FMaterialRenderProxy* MaterialRenderProxy, const FMaterial& Material, const TSceneView& View)
	{
		SetParameters(RHICmdList, ShaderRHI, MaterialRenderProxy, Material, View.Family->Scene);
	}

	UE_API void GetShaderBindings(
		const FRenderSceneInterface* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		FMeshDrawSingleShaderBindings& ShaderBindings) const;

	static FRHIUniformBuffer* GetParameterCollectionBuffer(const FGuid& Id, const FRenderSceneInterface* Scene);

private:
#if !(UE_BUILD_TEST || UE_BUILD_SHIPPING || !WITH_EDITOR)
	void VerifyExpressionAndShaderMaps(const FMaterialRenderProxy* MaterialRenderProxy, const FMaterial& Material, const FUniformExpressionCache* UniformExpressionCache) const;
#endif

	LAYOUT_FIELD(TMemoryImageArray<FShaderUniformBufferParameter>, ParameterCollectionUniformBuffers);

	LAYOUT_FIELD(FShaderUniformBufferParameter, MaterialUniformBuffer);
	LAYOUT_FIELD(FShaderUniformBufferParameter, MaterialUniformBufferVS);

	// Only needed to avoid unbound parameter error
	// This texture is bound as an UAV (RWTexture) and so it must be bound together with any RT. So it actually bound but not as part of the material
	LAYOUT_FIELD(FShaderResourceParameter, VTFeedbackBuffer);

protected:
	LAYOUT_FIELD_EDITORONLY(FDebugUniformExpressionSet, DebugUniformExpressionSet);
	LAYOUT_FIELD_EDITORONLY(FRHIUniformBufferLayoutInitializer, DebugUniformExpressionUBLayout);
	LAYOUT_FIELD_EDITORONLY(FMemoryImageString, DebugDescription);
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PhysicsFieldSceneExtension.h"

#include "GlobalRenderResources.h"
#include "PhysicsField/PhysicsFieldComponent.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "ShaderPrint.h"

IMPLEMENT_SCENE_EXTENSION(FPhysicsFieldSceneExtension);
UE_IMPLEMENT_MODULAR_SHOW_FLAGS(FPhysicsFieldShowFlags, PhysicsField, SFG_Visualize)

static void GetDefaultPhysicsFieldSceneParameters(FPhysicsFieldSceneParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	OutParameters = FPhysicsFieldSceneExtension::GetSceneParameters(nullptr);
}

IMPLEMENT_SCENE_UB_STRUCT(FPhysicsFieldSceneParameters, PhysicsField, GetDefaultPhysicsFieldSceneParameters);

ISceneExtensionRenderer* FPhysicsFieldSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer);
}

void FPhysicsFieldSceneExtension::SetPhysicsField(FPhysicsFieldSceneProxy* PhysicsFieldSceneProxy)
{
	check(PhysicsFieldSceneProxy);

	ENQUEUE_RENDER_COMMAND(FSetPhysicsFieldCommand)(
		[this, PhysicsFieldSceneProxy] (FRHICommandListBase&)
		{
			PhysicsField = PhysicsFieldSceneProxy;
		});
}

void FPhysicsFieldSceneExtension::ShowPhysicsField()
{
	// Set the shader print/debug values if
	// physics field visualisation has been enabled
	if (PhysicsField && PhysicsField->FieldResource && PhysicsField->FieldResource->FieldInfos.bShowFields)
	{
		// Force ShaderPrint on.
		ShaderPrint::SetEnabled(true);
		ShaderPrint::RequestSpaceForLines(128000);
	}
}

void FPhysicsFieldSceneExtension::ResetPhysicsField()
{
	ENQUEUE_RENDER_COMMAND(FResetPhysicsFieldCommand)(
		[this] (FRHICommandListBase&)
		{
			PhysicsField = nullptr;
		});
}

void FPhysicsFieldSceneExtension::UpdatePhysicsField(FRDGBuilder& GraphBuilder, FViewInfo& View)
{
	if (PhysicsField && PhysicsField->FieldResource)
	{
		PhysicsField->FieldResource->FieldInfos.ViewOrigin = View.ViewMatrices.GetViewOrigin();
		if (View.Family )
		{
			PhysicsField->FieldResource->FieldInfos.bShowFields = View.Family->EngineShowFlags.As<FPhysicsFieldShowFlags>().Enabled;
			ShowPhysicsField();
		}
	}
}

FPhysicsFieldSceneParameters FPhysicsFieldSceneExtension::GetSceneParameters(const FScene* InScene)
{
	FPhysicsFieldSceneParameters Parameters;
	Parameters.ClipmapBuffer = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	Parameters.NodesParams = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	Parameters.NodesOffsets = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	Parameters.TargetsOffsets = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	Parameters.ClipmapCenter = FVector3f::ZeroVector;
	Parameters.ClipmapDistance = 0.0f;
	Parameters.ClipmapResolution = 2;
	Parameters.ClipmapExponent = 1;
	Parameters.ClipmapCount = 1;
	Parameters.TargetCount = 0;

	for (int32 Index = 0; Index < MAX_PHYSICS_FIELD_TARGETS; ++Index)
	{
		Parameters.Targets[Index] = FIntVector4(0, 0, 0, 0);
		Parameters.TargetMappings[Index] = FIntVector4(0, 0, 0, 0);
	}

	const FPhysicsFieldSceneProxy* FieldProxy = InScene ? InScene->GetExtension<FPhysicsFieldSceneExtension>().PhysicsField : nullptr;
	const FPhysicsFieldResource* FieldResource = FieldProxy ? FieldProxy->FieldResource : nullptr;
	if (FieldResource)
	{
		const FPhysicsFieldInfos& FieldInfos = FieldResource->FieldInfos;
		if (FieldInfos.bBuildClipmap)
		{
			Parameters.ClipmapBuffer = FieldResource->ClipmapBuffer.SRV.GetReference();
			Parameters.NodesParams = FieldResource->NodesParams.SRV.GetReference();
			Parameters.NodesOffsets = FieldResource->NodesOffsets.SRV.GetReference();
			Parameters.TargetsOffsets = FieldResource->TargetsOffsets.SRV.GetReference();
		}

		Parameters.ClipmapCenter = (FVector3f)FieldInfos.ClipmapCenter;
		Parameters.ClipmapDistance = FieldInfos.ClipmapDistance;
		Parameters.ClipmapResolution = FieldInfos.ClipmapResolution;
		Parameters.ClipmapExponent = FieldInfos.ClipmapExponent;
		Parameters.ClipmapCount = FieldInfos.ClipmapCount;
		Parameters.TargetCount = FieldInfos.TargetCount;

		const TArray<EFieldPhysicsType> VectorTypes = GetFieldTargetTypes(EFieldOutputType::Field_Output_Vector);
		const TArray<EFieldPhysicsType> ScalarTypes = GetFieldTargetTypes(EFieldOutputType::Field_Output_Scalar);
		const TArray<EFieldPhysicsType> IntegerTypes = GetFieldTargetTypes(EFieldOutputType::Field_Output_Integer);

		for (int32 Index = 0; Index < MAX_PHYSICS_FIELD_TARGETS; ++Index)
		{
			Parameters.Targets[Index] = FIntVector4(FieldInfos.VectorTargets[Index], FieldInfos.ScalarTargets[Index], FieldInfos.IntegerTargets[Index], 0);

			const int32 VectorType = Index < VectorTypes.Num() ? VectorTypes[Index] : 0;
			const int32 ScalarType = Index < ScalarTypes.Num() ? ScalarTypes[Index] : 0;
			const int32 IntegerType = Index < IntegerTypes.Num() ? IntegerTypes[Index] : 0;
			Parameters.TargetMappings[Index] = FIntVector4(VectorType, ScalarType, IntegerType, 0);
		}
	}

	return Parameters;
}

void FPhysicsFieldSceneExtension::FRenderer::UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms)
{
	SceneUniforms.Set(SceneUB::PhysicsField, GetSceneParameters(&Scene));
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsFieldSceneExtension.h"

#include "GlobalRenderResources.h"
#include "PhysicsField/PhysicsFieldComponent.h"
#include "RenderingThread.h"
#include "SceneRendering.h"
#include "ShaderPrint.h"

IMPLEMENT_SCENE_EXTENSION(FPhysicsFieldSceneExtension);

static void GetNoFieldParameters(FPhysicsFieldSceneParameters& OutParameters)
{
	OutParameters.ClipmapBuffer = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	OutParameters.NodesParams = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	OutParameters.NodesOffsets = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	OutParameters.TargetsOffsets = GWhiteVertexBufferWithSRV->ShaderResourceViewRHI;
	OutParameters.ClipmapCenter = FVector3f::ZeroVector;
	OutParameters.ClipmapDistance = 1.0f;
	OutParameters.ClipmapResolution = 2;
	OutParameters.ClipmapExponent = 1;
	OutParameters.ClipmapCount = 1;
	OutParameters.TargetCount = 0;

	for (int32 Index = 0; Index < MAX_PHYSICS_FIELD_TARGETS; ++Index)
	{
		OutParameters.Targets[Index] = FIntVector4(0, 0, 0, 0);
		OutParameters.TargetMappings[Index] = FIntVector4(0, 0, 0, 0);
	}
}

static void GetDefaultPhysicsFieldSceneParameters(FPhysicsFieldSceneParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	GetNoFieldParameters(OutParameters);
}

IMPLEMENT_SCENE_UB_STRUCT(FPhysicsFieldSceneParameters, PhysicsField, GetDefaultPhysicsFieldSceneParameters);

ISceneExtensionRenderer* FPhysicsFieldSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer, *this);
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
			PhysicsField->FieldResource->FieldInfos.bShowFields = View.Family->EngineShowFlags.PhysicsField;
			ShowPhysicsField();
		}
	}
}

void FPhysicsFieldSceneExtension::SetSceneUniforms(const FPhysicsFieldSceneProxy* FieldProxy, FSceneUniformBuffer& SceneUniforms)
{
	FPhysicsFieldSceneParameters Parameters;
	GetNoFieldParameters(Parameters);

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

	SceneUniforms.Set(SceneUB::PhysicsField, Parameters);
}

void FPhysicsFieldSceneExtension::FRenderer::UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms)
{
	SetSceneUniforms(Extension.GetPhysicsField(), SceneUniforms);
}

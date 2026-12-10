// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderPickPasses.h"

#include "CharacterEditToolsShaderPaths.h"

// RenderCore
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

// RHI
#include "DataDrivenShaderPlatformInfo.h"
#include "RHI.h"

#include "TattooBuilder/CharacterTattooBuilderPasses.h"

namespace UE::CharacterEditTools::Shaders
{
	namespace TattooPickPasses
	{
		static constexpr int32 ThreadGroupSize = 64;

		static bool ShouldCompile(const FGlobalShaderPermutationParameters& InParameters)
		{
			return IsFeatureLevelSupported(InParameters.Platform, ERHIFeatureLevel::SM5);
		}
	}

	/** Ray cast stages (PickCS.usf, MainRaycastCS). */
	class FCharacterTattooPickRaycastCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooPickRaycastCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooPickRaycastCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, Positions)
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Indices)
			SHADER_PARAMETER(uint32, NumTriangles)
			SHADER_PARAMETER(uint32, Stage)
			SHADER_PARAMETER(FVector3f, RayOrigin)
			SHADER_PARAMETER(FVector3f, RayDirection)
			SHADER_PARAMETER(float, MaxDistance)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Result)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPickPasses::ShouldCompile(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), TattooPickPasses::ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_PICK_RAYCAST"), 1);
		}
	};

	/** The ray cast over positions RDG does not own (GPU skin cache RHI SRV): same stages, Positions bound as a plain SRV. */
	class FCharacterTattooPickRaycastExternalCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooPickRaycastExternalCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooPickRaycastExternalCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_SRV(Buffer<float>, Positions)
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Indices)
			SHADER_PARAMETER(uint32, NumTriangles)
			SHADER_PARAMETER(uint32, Stage)
			SHADER_PARAMETER(FVector3f, RayOrigin)
			SHADER_PARAMETER(FVector3f, RayDirection)
			SHADER_PARAMETER(float, MaxDistance)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Result)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPickPasses::ShouldCompile(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), TattooPickPasses::ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_PICK_RAYCAST"), 1);
		}
	};

	/** Linear blend skinning (PickCS.usf, MainSkinCS). */
	class FCharacterTattooPickSkinCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooPickSkinCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooPickSkinCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, BindPositions)
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, BoneIndices)
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, BoneWeights)
			SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, BoneMatrices)
			SHADER_PARAMETER(uint32, NumInfluences)
			SHADER_PARAMETER(uint32, NumVertices)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, OutPositions)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPickPasses::ShouldCompile(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), TattooPickPasses::ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_PICK_SKIN"), 1);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooPickRaycastCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "PickCS.usf", "MainRaycastCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooPickRaycastExternalCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "PickCS.usf", "MainRaycastCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooPickSkinCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "PickCS.usf", "MainSkinCS", SF_Compute);

	namespace TattooPickPasses
	{
		static FGlobalShaderMap* GetShaderMap()
		{
			return GetGlobalShaderMap(GMaxRHIShaderPlatform);
		}
	}

	bool IsTattooPickShadersAvailable()
	{
		if (!IsTattooBuilderShadersAvailable())
		{
			return false;
		}
		// HasShader, not TShaderMapRef: the latter asserts when a shader is missing.
		const FGlobalShaderMap* ShaderMap = TattooPickPasses::GetShaderMap();
		return ShaderMap
			&& ShaderMap->HasShader(&FCharacterTattooPickRaycastCS::GetStaticType(), /*PermutationId*/ 0)
			&& ShaderMap->HasShader(&FCharacterTattooPickRaycastExternalCS::GetStaticType(), /*PermutationId*/ 0)
			&& ShaderMap->HasShader(&FCharacterTattooPickSkinCS::GetStaticType(), /*PermutationId*/ 0);
	}

	void AddTattooSkinRaycastPass(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef InPositions, FRDGBufferSRVRef InIndices, int32 InNumTriangles,
		const FTattooSkinRay& InRay, FRDGBufferUAVRef InResult)
	{
		check(InResult);
		// Miss: every word 0xFFFFFFFF (distance bits above any positive float, triangle = none).
		AddClearUAVPass(GraphBuilder, InResult, 0xFFFFFFFFu);
		if (!InPositions || !InIndices || InNumTriangles <= 0)
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooPickRaycastCS> ComputeShader(TattooPickPasses::GetShaderMap());
		const FVector3f Direction = InRay.Direction.GetSafeNormal();
		for (uint32 Stage = 0; Stage < 3; ++Stage)
		{
			FCharacterTattooPickRaycastCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooPickRaycastCS::FParameters>();
			PassParameters->Positions = InPositions;
			PassParameters->Indices = InIndices;
			PassParameters->NumTriangles = static_cast<uint32>(InNumTriangles);
			PassParameters->Stage = Stage;
			PassParameters->RayOrigin = InRay.Origin;
			PassParameters->RayDirection = Direction;
			PassParameters->MaxDistance = InRay.MaxDistance;
			PassParameters->Result = InResult;
			const FIntVector GroupCount = Stage == 2 ? FIntVector(1, 1, 1) : FComputeShaderUtils::GetGroupCount(InNumTriangles, TattooPickPasses::ThreadGroupSize);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooSkinRaycast stage %u, %d tris", Stage, InNumTriangles), ComputeShader, PassParameters, GroupCount);
		}
	}

	void AddTattooSkinRaycastPassExternal(FRDGBuilder& GraphBuilder, FRHIShaderResourceView* InExternalPositions, FRDGBufferSRVRef InIndices,
		int32 InNumTriangles, const FTattooSkinRay& InRay, FRDGBufferUAVRef InResult)
	{
		check(InResult);
		AddClearUAVPass(GraphBuilder, InResult, 0xFFFFFFFFu);
		if (!InExternalPositions || !InIndices || InNumTriangles <= 0)
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooPickRaycastExternalCS> ComputeShader(TattooPickPasses::GetShaderMap());
		const FVector3f Direction = InRay.Direction.GetSafeNormal();
		for (uint32 Stage = 0; Stage < 3; ++Stage)
		{
			FCharacterTattooPickRaycastExternalCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooPickRaycastExternalCS::FParameters>();
			PassParameters->Positions = InExternalPositions;
			PassParameters->Indices = InIndices;
			PassParameters->NumTriangles = static_cast<uint32>(InNumTriangles);
			PassParameters->Stage = Stage;
			PassParameters->RayOrigin = InRay.Origin;
			PassParameters->RayDirection = Direction;
			PassParameters->MaxDistance = InRay.MaxDistance;
			PassParameters->Result = InResult;
			const FIntVector GroupCount = Stage == 2 ? FIntVector(1, 1, 1) : FComputeShaderUtils::GetGroupCount(InNumTriangles, TattooPickPasses::ThreadGroupSize);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooSkinRaycast (skin cache) stage %u, %d tris", Stage, InNumTriangles), ComputeShader, PassParameters, GroupCount);
		}
	}

	void AddTattooComputeSkinningPass(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef InBindPositions, FRDGBufferSRVRef InBoneIndices,
		FRDGBufferSRVRef InBoneWeights, int32 InNumInfluences, FRDGBufferSRVRef InBoneMatrices, int32 InNumVertices, FRDGBufferUAVRef OutPositions)
	{
		check(InBindPositions && InBoneIndices && InBoneWeights && InBoneMatrices && OutPositions);
		if (InNumVertices <= 0)
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooPickSkinCS> ComputeShader(TattooPickPasses::GetShaderMap());
		FCharacterTattooPickSkinCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooPickSkinCS::FParameters>();
		PassParameters->BindPositions = InBindPositions;
		PassParameters->BoneIndices = InBoneIndices;
		PassParameters->BoneWeights = InBoneWeights;
		PassParameters->BoneMatrices = InBoneMatrices;
		PassParameters->NumInfluences = static_cast<uint32>(FMath::Max(0, InNumInfluences));
		PassParameters->NumVertices = static_cast<uint32>(InNumVertices);
		PassParameters->OutPositions = OutPositions;
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooComputeSkinning %d verts", InNumVertices), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(InNumVertices, TattooPickPasses::ThreadGroupSize));
	}
}

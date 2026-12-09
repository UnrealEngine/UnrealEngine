// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGUnwrapMesh.h"

#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "ShaderParameterStruct.h"
#include "StaticMeshResources.h"
#include "Rendering/StaticMeshVertexBuffer.h"

DEFINE_LOG_CATEGORY_STATIC(LogPCGUnwrapMesh, Log, All);

namespace PCGUnwrapMesh
{
	/** Shared by the VS and PS so both stages agree on which vertex inputs and interpolants the selected attribute needs. */
	class FPCGUnwrapMeshShader : public FGlobalShader
	{
	public:
		class FAttribute : SHADER_PERMUTATION_INT("PCG_MESH_ATTRIBUTE", static_cast<int32>(EMeshAttribute::Num));
		using FPermutationDomain = TShaderPermutationDomain<FAttribute>;

		FPCGUnwrapMeshShader() = default;
		FPCGUnwrapMeshShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
			: FGlobalShader(Initializer)
		{
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("PCG_MESH_ATTRIBUTE_LOCALPOSITION"), static_cast<int32>(EMeshAttribute::LocalPosition));
			OutEnvironment.SetDefine(TEXT("PCG_MESH_ATTRIBUTE_MASK"), static_cast<int32>(EMeshAttribute::Mask));
			OutEnvironment.SetDefine(TEXT("PCG_MESH_ATTRIBUTE_VERTEXNORMAL"), static_cast<int32>(EMeshAttribute::VertexNormal));
			OutEnvironment.SetDefine(TEXT("PCG_MESH_ATTRIBUTE_GEOMETRICNORMAL"), static_cast<int32>(EMeshAttribute::GeometricNormal));
		}
	};

	class FPCGUnwrapMeshVS : public FPCGUnwrapMeshShader
	{
		DECLARE_GLOBAL_SHADER(FPCGUnwrapMeshVS);
		SHADER_USE_PARAMETER_STRUCT(FPCGUnwrapMeshVS, FPCGUnwrapMeshShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FVector3f, PositionOffset)
		END_SHADER_PARAMETER_STRUCT()
	};

	class FPCGUnwrapMeshPS : public FPCGUnwrapMeshShader
	{
		DECLARE_GLOBAL_SHADER(FPCGUnwrapMeshPS);
		SHADER_USE_PARAMETER_STRUCT(FPCGUnwrapMeshPS, FPCGUnwrapMeshShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			RENDER_TARGET_BINDING_SLOTS()
		END_SHADER_PARAMETER_STRUCT()
	};
}

IMPLEMENT_GLOBAL_SHADER(PCGUnwrapMesh::FPCGUnwrapMeshVS, "/PCGComputeShaders/PCGUnwrapMesh.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(PCGUnwrapMesh::FPCGUnwrapMeshPS, "/PCGComputeShaders/PCGUnwrapMesh.usf", "MainPS", SF_Pixel);

namespace PCGUnwrapMesh
{
	static FVertexDeclarationRHIRef BuildVertexDeclaration(const FUnwrapMeshBuffers& Mesh, uint32 UVChannelIndex, EMeshAttribute Attribute)
	{
		// Layout is invariant:
		// * PositionVertexBuffer is packed FVector3f
		// * TexCoordVertexBuffer is packed Half2/Float2 UVs with stride = NumTexCoords * ElementSize.
		// * TangentsVertexBuffer is interleaved {TangentX, TangentZ} per vertex, PackedNormal or Short4N depending on precision.
		//   Only bound for direction attributes, matching PCG_UNWRAP_NEEDS_NORMAL in the shader.

		const uint32 UVElementSize = Mesh.bFullPrecisionUVs ? sizeof(FVector2f) : sizeof(FVector2DHalf);
		const uint32 UVStride = Mesh.NumTexCoords * UVElementSize;
		const uint32 UVOffset = UVChannelIndex * UVElementSize;

		FVertexDeclarationElementList Elements;
		Elements.Add(FVertexElement(/*StreamIndex=*/0, /*Offset=*/0, VET_Float3, /*AttributeIndex=*/0, /*Stride=*/sizeof(FVector3f)));
		Elements.Add(FVertexElement(/*StreamIndex=*/1, UVOffset, Mesh.bFullPrecisionUVs ? VET_Float2 : VET_Half2, /*AttributeIndex=*/1, UVStride));

		if (IsDirectionAttribute(Attribute))
		{
			uint32 TangentStride = 0;
			uint32 TangentZOffset = 0;
			EVertexElementType TangentElementType = VET_None;
			if (Mesh.bHighPrecisionTangents)
			{
				using FTangentSelector = TStaticMeshVertexTangentTypeSelector<EStaticMeshVertexTangentBasisType::HighPrecision>;
				using FTangentDatum = TStaticMeshVertexTangentDatum<FTangentSelector::TangentTypeT>;
				TangentStride = sizeof(FTangentDatum);
				TangentZOffset = STRUCT_OFFSET(FTangentDatum, TangentZ);
				TangentElementType = FTangentSelector::VertexElementType;
			}
			else
			{
				using FTangentSelector = TStaticMeshVertexTangentTypeSelector<EStaticMeshVertexTangentBasisType::Default>;
				using FTangentDatum = TStaticMeshVertexTangentDatum<FTangentSelector::TangentTypeT>;
				TangentStride = sizeof(FTangentDatum);
				TangentZOffset = STRUCT_OFFSET(FTangentDatum, TangentZ);
				TangentElementType = FTangentSelector::VertexElementType;
			}

			Elements.Add(FVertexElement(/*StreamIndex=*/2, TangentZOffset, TangentElementType, /*AttributeIndex=*/2, TangentStride));
		}

		return PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
	}

	FUnwrapMeshBuffers::FUnwrapMeshBuffers(const FStaticMeshLODResources& LOD)
		: PositionBufferRHI(LOD.VertexBuffers.PositionVertexBuffer.VertexBufferRHI)
		, TexCoordBufferRHI(LOD.VertexBuffers.StaticMeshVertexBuffer.TexCoordVertexBuffer.VertexBufferRHI)
		, TangentBufferRHI(LOD.VertexBuffers.StaticMeshVertexBuffer.TangentsVertexBuffer.VertexBufferRHI)
		, IndexBufferRHI(LOD.IndexBuffer.IndexBufferRHI)
		, NumVerts(LOD.GetNumVertices())
		, NumTris(LOD.GetNumTriangles())
		, NumTexCoords(LOD.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords())
		, bFullPrecisionUVs(LOD.VertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs())
		, bHighPrecisionTangents(LOD.VertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis())
	{
	}

	bool ValidateParams(const FUnwrapParams& Params)
	{
		if (Params.Meshes.IsEmpty())
		{
			UE_LOGF(LogPCGUnwrapMesh, Error, "ValidateParams: no meshes.");
			return false;
		}

		const bool bNeedsTangents = IsDirectionAttribute(Params.Attribute);

		for (int32 MeshIndex = 0; MeshIndex < Params.Meshes.Num(); ++MeshIndex)
		{
			const FUnwrapMeshBuffers& Mesh = Params.Meshes[MeshIndex];

			if (!Mesh.PositionBufferRHI || !Mesh.TexCoordBufferRHI || (bNeedsTangents && !Mesh.TangentBufferRHI) || !Mesh.IndexBufferRHI)
			{
				UE_LOGF(LogPCGUnwrapMesh, Error, "ValidateParams: mesh %d RHI buffer ref null.", MeshIndex);
				return false;
			}

			// FRHIBuffer can exist with zero-size GPU storage (streamed-out LOD or CPU-data-discarded mesh).
			if (Mesh.PositionBufferRHI->GetSize() == 0 || Mesh.TexCoordBufferRHI->GetSize() == 0 || (bNeedsTangents && Mesh.TangentBufferRHI->GetSize() == 0) || Mesh.IndexBufferRHI->GetSize() == 0)
			{
				UE_LOGF(LogPCGUnwrapMesh, Error, "ValidateParams: mesh %d GPU storage zero-sized.", MeshIndex);
				return false;
			}
		}

		return true;
	}

	bool IsDirectionAttribute(EMeshAttribute Attribute)
	{
		return Attribute == EMeshAttribute::VertexNormal || Attribute == EMeshAttribute::GeometricNormal;
	}

	bool AddUnwrapMeshPass(FRDGBuilder& GraphBuilder, FRDGTextureRef OutputTexture, const FUnwrapParams& Params)
	{
		const bool bNeedsTangents = IsDirectionAttribute(Params.Attribute);

		if (Params.Meshes.IsEmpty())
		{
			UE_LOGF(LogPCGUnwrapMesh, Error, "PCGUnwrapMesh::AddUnwrapMeshPass: no meshes.");
			return false;
		}

		uint32 TotalNumTris = 0;
		for (int32 MeshIndex = 0; MeshIndex < Params.Meshes.Num(); ++MeshIndex)
		{
			const FUnwrapMeshBuffers& Mesh = Params.Meshes[MeshIndex];
			if (!Mesh.PositionBufferRHI || !Mesh.TexCoordBufferRHI || (bNeedsTangents && !Mesh.TangentBufferRHI) || !Mesh.IndexBufferRHI || Mesh.NumTris == 0)
			{
				UE_LOGF(LogPCGUnwrapMesh, Error,
					"PCGUnwrapMesh::AddUnwrapMeshPass: invalid mesh %d (Position=%p, TexCoord=%p, Tangent=%p, Index=%p, NumTris=%u)",
					MeshIndex, Mesh.PositionBufferRHI.GetReference(), Mesh.TexCoordBufferRHI.GetReference(), Mesh.TangentBufferRHI.GetReference(), Mesh.IndexBufferRHI.GetReference(), Mesh.NumTris);
				return false;
			}

			TotalNumTris += Mesh.NumTris;
		}

		if (Params.Resolution.X <= 0 || Params.Resolution.Y <= 0)
		{
			UE_LOGF(LogPCGUnwrapMesh, Error, "PCGUnwrapMesh::AddUnwrapMeshPass: invalid Resolution=%dx%d", Params.Resolution.X, Params.Resolution.Y);
			return false;
		}

		if (static_cast<uint8>(Params.Attribute) >= static_cast<uint8>(EMeshAttribute::Num))
		{
			UE_LOGF(LogPCGUnwrapMesh, Error, "PCGUnwrapMesh::AddUnwrapMeshPass: invalid Attribute=%u (Num=%u)", static_cast<uint8>(Params.Attribute), static_cast<uint8>(EMeshAttribute::Num));
			return false;
		}

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

		FPCGUnwrapMeshShader::FPermutationDomain PermutationVector;
		PermutationVector.Set<FPCGUnwrapMeshShader::FAttribute>(static_cast<int32>(Params.Attribute));

		TShaderMapRef<FPCGUnwrapMeshVS> VertexShader(ShaderMap, PermutationVector);
		TShaderMapRef<FPCGUnwrapMeshPS> PixelShader(ShaderMap, PermutationVector);

		FPCGUnwrapMeshPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPCGUnwrapMeshPS::FParameters>();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(OutputTexture, Params.bClearOutput ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad, /*InMipIndex=*/0, Params.OutputArraySlice);

		// Meshes can differ in UV precision, UV channel count and tangent precision, so each needs its own declaration.
		TArray<FVertexDeclarationRHIRef> VertexDecls;
		VertexDecls.Reserve(Params.Meshes.Num());
		for (const FUnwrapMeshBuffers& Mesh : Params.Meshes)
		{
			VertexDecls.Add(BuildVertexDeclaration(Mesh, Params.UVChannelIndex, Params.Attribute));
		}

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("PCGBakeMeshAttr(%dx%d, %d meshes, %u tris)", Params.Resolution.X, Params.Resolution.Y, Params.Meshes.Num(), TotalNumTris),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, VertexShader, PixelShader, Params, VertexDecls = MoveTemp(VertexDecls), bNeedsTangents](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FPCGUnwrapMeshVS::FParameters VSParams;
				VSParams.PositionOffset = Params.PositionOffset;
				FPCGUnwrapMeshPS::FParameters PSParams = *PassParameters;

				FGraphicsPipelineStateInitializer PSOInit;
				RHICmdList.ApplyCachedRenderTargets(PSOInit);
				PSOInit.BlendState = TStaticBlendState<>::GetRHI();
				PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				PSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				PSOInit.PrimitiveType = PT_TriangleList;

				RHICmdList.SetViewport(/*MinX=*/0, /*MinY=*/0, /*MinZ=*/0.0f, Params.Resolution.X, Params.Resolution.Y, /*MaxZ=*/1.0f);

				FRHIVertexDeclaration* BoundVertexDecl = nullptr;
				for (int32 MeshIndex = 0; MeshIndex < Params.Meshes.Num(); ++MeshIndex)
				{
					const FUnwrapMeshBuffers& Mesh = Params.Meshes[MeshIndex];

					// Setting a pipeline state can drop bound shader parameters, so they are rebound with it.
					if (VertexDecls[MeshIndex].GetReference() != BoundVertexDecl)
					{
						BoundVertexDecl = VertexDecls[MeshIndex].GetReference();
						PSOInit.BoundShaderState.VertexDeclarationRHI = BoundVertexDecl;
						SetGraphicsPipelineState(RHICmdList, PSOInit, /*StencilRef=*/0);

						SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), VSParams);
						SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PSParams);
					}

					RHICmdList.SetStreamSource(/*StreamIndex=*/0, Mesh.PositionBufferRHI, /*Offset=*/0);
					RHICmdList.SetStreamSource(/*StreamIndex=*/1, Mesh.TexCoordBufferRHI, /*Offset=*/0);
					if (bNeedsTangents)
					{
						RHICmdList.SetStreamSource(/*StreamIndex=*/2, Mesh.TangentBufferRHI, /*Offset=*/0);
					}
					RHICmdList.DrawIndexedPrimitive(Mesh.IndexBufferRHI, /*BaseVertexIndex=*/0, /*FirstInstance=*/0, Mesh.NumVerts, /*StartIndex=*/0, Mesh.NumTris, /*NumInstances=*/1);
				}
			});

		return true;
	}
}

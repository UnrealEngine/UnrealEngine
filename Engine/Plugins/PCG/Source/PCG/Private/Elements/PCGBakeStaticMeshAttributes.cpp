// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGBakeStaticMeshAttributes.h"

#include "PCGCommon.h"
#include "PCGDilate.h"
#include "PCGModule.h"
#include "PCGUnwrapMesh.h"
#include "Data/PCGRenderTargetData.h"
#include "Utils/PCGLogErrors.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "StaticMeshResources.h"
#include "TextureResource.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGBakeStaticMeshAttributes)

#define LOCTEXT_NAMESPACE "PCGBakeStaticMeshAttributes"

static_assert(static_cast<uint8>(EPCGMeshAttribute::LocalPosition) == static_cast<uint8>(PCGUnwrapMesh::EMeshAttribute::LocalPosition));
static_assert(static_cast<uint8>(EPCGMeshAttribute::Mask)          == static_cast<uint8>(PCGUnwrapMesh::EMeshAttribute::Mask));

#if WITH_EDITOR
FText UPCGBakeStaticMeshAttributesSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Bake Static Mesh Attributes");
}

FText UPCGBakeStaticMeshAttributesSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Renders a static mesh into a texture by UV unwrap. Each output texel receives the selected mesh attribute at the surface point its UV addresses,"
		" producing a Render Target data downstream PCG nodes can sample. Nanite-only meshes use their LOD0 coarse fallback.");
}
#endif // WITH_EDITOR

FString UPCGBakeStaticMeshAttributesSettings::GetAdditionalTitleInformation() const
{
	if (const UEnum* EnumPtr = StaticEnum<EPCGMeshAttribute>())
	{
		return EnumPtr->GetDisplayNameTextByValue(static_cast<int64>(BakeParams.Attribute)).ToString();
	}

	return FString();
}

TArray<FPCGPinProperties> UPCGBakeStaticMeshAttributesSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	FPCGPinProperties& Pin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::RenderTarget);
	Pin.bAllowMultipleData = false;
	return PinProperties;
}

FPCGElementPtr UPCGBakeStaticMeshAttributesSettings::CreateElement() const
{
	return MakeShared<FPCGBakeStaticMeshAttributesElement>();
}

void FPCGBakeStaticMeshAttributesContext::AddExtraStructReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(LoadedMesh);
	Collector.AddReferencedObject(RenderTarget);
	Collector.AddReferencedObject(OutputRenderTargetData);
}

bool FPCGBakeStaticMeshAttributesElement::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGBakeStaticMeshAttributesElement::PrepareDataInternal);
	check(InContext);

	FPCGBakeStaticMeshAttributesContext* Context = static_cast<FPCGBakeStaticMeshAttributesContext*>(InContext);
	const UPCGBakeStaticMeshAttributesSettings* Settings = Context->GetInputSettings<UPCGBakeStaticMeshAttributesSettings>();
	check(Settings);

	if (Context->WasLoadRequested())
	{
		return true;
	}

	if (Settings->StaticMesh.IsNull())
	{
		return true;
	}

	TArray<FSoftObjectPath> ToLoad;
	ToLoad.Add(Settings->StaticMesh.ToSoftObjectPath());
	return Context->RequestResourceLoad(Context, MoveTemp(ToLoad), !Settings->bSynchronousLoad);
}

bool FPCGBakeStaticMeshAttributesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGBakeStaticMeshAttributesElement::Execute);
	check(InContext);

	FPCGBakeStaticMeshAttributesContext* Context = static_cast<FPCGBakeStaticMeshAttributesContext*>(InContext);
	const UPCGBakeStaticMeshAttributesSettings* Settings = Context->GetInputSettings<UPCGBakeStaticMeshAttributesSettings>();
	check(Settings);

	if (Settings->StaticMesh.IsNull())
	{
		return true;
	}

	// Resolve the mesh and build the render target.
	if (!Context->LoadedMesh)
	{
		UStaticMesh* Mesh = Settings->StaticMesh.Get();
		if (!Mesh)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("FailedLoad", "Failed to load static mesh '{0}'."), FText::FromString(Settings->StaticMesh.ToString())), Context);
			return true;
		}

		if (Mesh->HasPendingInitOrStreaming())
		{
			// GPU resources still initializing or streaming; try again next tick.
			return false;
		}

		Context->LoadedMesh = Mesh;

		const FStaticMeshRenderData* RenderData = Context->LoadedMesh->GetRenderData();
		if (!RenderData || RenderData->LODResources.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoRenderData", "Static mesh '{0}' has no render data."), FText::FromName(Context->LoadedMesh->GetFName())), Context);
			return true;
		}

		const FStaticMeshLODResources& LOD = RenderData->LODResources[0];
		if (LOD.GetNumTriangles() == 0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ZeroTris", "Static mesh '{0}' LOD0 has zero triangles (Nanite coarse fallback may be missing)."), FText::FromName(Context->LoadedMesh->GetFName())), Context);
			return true;
		}

		const uint32 NumTexCoords = LOD.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords();
		if (NumTexCoords == 0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoUVs", "Static mesh '{0}' has no UV channels."), FText::FromName(Context->LoadedMesh->GetFName())), Context);
			return true;
		}

		if (static_cast<uint32>(Settings->BakeParams.UVChannelIndex) >= NumTexCoords)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UVChannelOutOfRange", "Static mesh '{0}' has {1} UV channel(s); requested UVChannelIndex {2} is out of range."), FText::FromName(Context->LoadedMesh->GetFName()), NumTexCoords, Settings->BakeParams.UVChannelIndex), Context);
			return true;
		}
	}

	if (!Context->RenderTarget)
	{
		UTextureRenderTarget2D* RenderTarget = FPCGContext::NewObject_AnyThread<UTextureRenderTarget2D>(Context);
		RenderTarget->RenderTargetFormat = Settings->BakeParams.Format.GetValue();
		RenderTarget->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
		RenderTarget->bAutoGenerateMips = false;
		RenderTarget->bCanCreateUAV = false;
		// We write raw numeric attribute data (e.g. local positions), never a color. Force linear to avoid surprise if the user picks an 8-bit format.
		RenderTarget->TargetGamma = 1.0f;
		RenderTarget->InitAutoFormat(Settings->BakeParams.Resolution.X, Settings->BakeParams.Resolution.Y);
		// The raster pass clears on bind via ERenderTargetLoadAction::EClear, so no init-time clear needed.
		RenderTarget->UpdateResourceImmediate(false);

		Context->RenderTarget = RenderTarget;

		Context->OutputRenderTargetData = FPCGContext::NewObject_AnyThread<UPCGRenderTargetData>(Context);
		Context->OutputRenderTargetData->Initialize(RenderTarget, FTransform::Identity, /*bInTakeOwnershipOfRenderTarget=*/true);
	}

	if (!Context->LoadedMesh || !Context->RenderTarget || !Context->OutputRenderTargetData)
	{
		return true;
	}

	if (!Context->bEnqueuedRenderCommand)
	{
		// Snapshot everything we need from the game thread so the render lambda doesn't touch UObjects.
		const FStaticMeshLODResources& LOD = Context->LoadedMesh->GetRenderData()->LODResources[0];

		PCGUnwrapMesh::FUnwrapParams UnwrapParams;
		UnwrapParams.PositionBufferRHI = LOD.VertexBuffers.PositionVertexBuffer.VertexBufferRHI;
		UnwrapParams.TexCoordBufferRHI = LOD.VertexBuffers.StaticMeshVertexBuffer.TexCoordVertexBuffer.VertexBufferRHI;
		UnwrapParams.IndexBufferRHI = LOD.IndexBuffer.IndexBufferRHI;
		UnwrapParams.NumVerts = LOD.GetNumVertices();
		UnwrapParams.NumTris = LOD.GetNumTriangles();
		UnwrapParams.NumTexCoords = LOD.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords();
		UnwrapParams.UVChannelIndex = Settings->BakeParams.UVChannelIndex;
		UnwrapParams.bFullPrecisionUVs = LOD.VertexBuffers.StaticMeshVertexBuffer.GetUseFullPrecisionUVs();
		UnwrapParams.Attribute = static_cast<PCGUnwrapMesh::EMeshAttribute>(Settings->BakeParams.Attribute);
		UnwrapParams.Resolution = Settings->BakeParams.Resolution;

		// The coverage mask must remain crisp so it can be used as a sample-acceptance signal, other attributes can apply padding.
		const int32 PaddingIterations = (Settings->BakeParams.Attribute == EPCGMeshAttribute::Mask) ? 0 : Settings->BakeParams.Padding;

		if (!UnwrapParams.PositionBufferRHI || !UnwrapParams.TexCoordBufferRHI || !UnwrapParams.IndexBufferRHI)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoBuffers", "Static mesh '{0}' buffers are not resident on the GPU."), FText::FromName(Context->LoadedMesh->GetFName())), Context);
			return true;
		}

		Context->bIsPaused = true;

		ENQUEUE_RENDER_COMMAND(PCGBakeStaticMeshAttributes)(
			[ContextHandle = Context->GetOrCreateHandle(), UnwrapParams, PaddingIterations](FRHICommandListImmediate& RHICmdList)
			{
				FPCGContext::FSharedContext<FPCGBakeStaticMeshAttributesContext> SharedContext(ContextHandle);
				FPCGBakeStaticMeshAttributesContext* LocalContext = SharedContext.Get();
				if (!LocalContext)
				{
					return;
				}

				ON_SCOPE_EXIT
				{
					LocalContext->bIsPaused = false;
				};

				UTextureRenderTarget2D* RenderTarget = LocalContext->RenderTarget;
				FTextureRenderTargetResource* RTResource = RenderTarget ? RenderTarget->GetRenderTargetResource() : nullptr;
				FTextureRHIRef TargetRHI = RTResource ? RTResource->GetRenderTargetTexture() : FTextureRHIRef();
				if (!TargetRHI)
				{
					return;
				}

				FRDGBuilder GraphBuilder(RHICmdList);
				FRDGTextureRef RDGOutput = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TargetRHI, TEXT("PCGBakeMeshAttr.Output")));
				if (PCGUnwrapMesh::AddUnwrapMeshPass(GraphBuilder, RDGOutput, UnwrapParams))
				{
					PCGDilate::AddDilatePass(GraphBuilder, RDGOutput, PaddingIterations);
				}
				else
				{
					PCGLog::LogErrorOnGraph(LOCTEXT("UnwrapPassFailed", "Failed to add unwrap mesh pass."), LocalContext);
				}
				GraphBuilder.Execute();
			});

		Context->bEnqueuedRenderCommand = true;
		return false;
	}

	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
	Output.Data = Context->OutputRenderTargetData;
	Output.Pin = PCGPinConstants::DefaultOutputLabel;

	return true;
}

#undef LOCTEXT_NAMESPACE

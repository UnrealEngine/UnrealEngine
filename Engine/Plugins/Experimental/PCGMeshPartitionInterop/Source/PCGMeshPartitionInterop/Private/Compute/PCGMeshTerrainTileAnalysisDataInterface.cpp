// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGMeshTerrainTileAnalysisDataInterface.h"

#include "PCGContext.h"
#include "PCGMeshPartitionInteropModule.h"
#include "PCGPin.h"
#include "PCGUnwrapMesh.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Data/PCGTextureData.h"

#include "MeshPartitionCompiledSection.h"

#if WITH_EDITOR
#include "MeshPartitionPreviewComponents.h"
#include "MeshPartitionPreviewSceneProxy.h"
#include "MeshPartitionPreviewSection.h"
#endif

#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "StaticMeshResources.h"
#include "SystemTextures.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Containers/Ticker.h"
#include "Misc/App.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshTerrainTileAnalysisDataInterface)

#define LOCTEXT_NAMESPACE "PCGMeshTerrainTileAnalysisDataInterface"

namespace UE::MeshPartition
{

UComputeDataProvider* UPCGMeshTerrainTileAnalysisDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGMeshTerrainTileAnalysisDataProvider>();
}

const TCHAR* UPCGMeshTerrainTileAnalysisDataInterface::GetClassName() const
{
	return TEXT("PCGMeshTerrainTileAnalysis");
}

void UPCGMeshTerrainTileAnalysisDataInterface::GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("GetLocalToWorld"))
		.AddReturnType(EShaderFundamentalType::Float, 4, 4);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("GetMaskTolerance"))
		.AddReturnType(EShaderFundamentalType::Float);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("GetResolution"))
		.AddReturnType(EShaderFundamentalType::Int, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("LoadPosition"))
		.AddReturnType(EShaderFundamentalType::Float, 4)
		.AddParam(EShaderFundamentalType::Int, 2);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGMeshTerrainTileAnalysisDataInterfaceParameters,)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Positions)
	SHADER_PARAMETER(FMatrix44f, LocalToWorld)
	SHADER_PARAMETER(float, MaskTolerance)
	SHADER_PARAMETER(FIntPoint, Resolution)
END_SHADER_PARAMETER_STRUCT()

void UPCGMeshTerrainTileAnalysisDataInterface::GetShaderParameters(const TCHAR* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGMeshTerrainTileAnalysisDataInterfaceParameters>(UID);
}

void UPCGMeshTerrainTileAnalysisDataInterface::GetHLSL(FString& OutHLSL, const FString& InDataInterfaceName) const
{
	const FString Source = TEXT(
		"Texture2D<float4> {DataInterfaceName}_Positions;\n"
		"float4x4 {DataInterfaceName}_LocalToWorld;\n"
		"float {DataInterfaceName}_MaskTolerance;\n"
		"int2 {DataInterfaceName}_Resolution;\n"
		"\n"
		"float4x4 GetLocalToWorld_{DataInterfaceName}() { return {DataInterfaceName}_LocalToWorld; }\n"
		"float GetMaskTolerance_{DataInterfaceName}() { return {DataInterfaceName}_MaskTolerance; }\n"
		"int2 GetResolution_{DataInterfaceName}() { return {DataInterfaceName}_Resolution; }\n"
		"float4 LoadPosition_{DataInterfaceName}(int2 Texel) { return {DataInterfaceName}_Positions.Load(int3(Texel, 0)); }\n");
	OutHLSL += Source.Replace(TEXT("{DataInterfaceName}"), *InDataInterfaceName);
}

void UPCGMeshTerrainTileAnalysisDataProvider::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UPCGMeshTerrainTileAnalysisDataProvider* This = CastChecked<UPCGMeshTerrainTileAnalysisDataProvider>(InThis);
	for (PCGMeshTerrainHelpers::FPinnedMesh& PinnedMesh : This->StaticMeshes)
	{
		Collector.AddReferencedObject(PinnedMesh.Mesh);
	}
#if WITH_EDITOR
	Collector.AddReferencedObject(This->PreviewComponent);
#endif
	Super::AddReferencedObjects(InThis, Collector);
}

bool UPCGMeshTerrainTileAnalysisDataProvider::PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding)
{
	if (bComplete)
	{
		return true;
	}

	const UPCGComputeKernel* Kernel = GetProducerKernel();
	const UPCGSettings* Settings = Kernel->GetSettings();
	FPCGContext::FSharedContext<FPCGContext> SharedContext(InBinding->GetContextHandle());
	const FPCGContext* Context = SharedContext.Get();

	const TArray<int32> InputIndices = InBinding->GetPinInputDataIndices(Kernel, PCGPinConstants::DefaultInputLabel);
	const UPCGMeshTerrainSectionData* Section = InputIndices.Num() == 1 ? Cast<UPCGMeshTerrainSectionData>(InBinding->GetInputDataCollection().TaggedData[InputIndices[0]].Data) : nullptr;
	AActor* Actor = Section ? Section->GetSectionActor() : nullptr;

	if (!FApp::CanEverRender() || !Actor)
	{
		bComplete = true;
		return true;
	}

#if WITH_EDITOR
	// Placeholder sections have no mesh or channel metrics yet. Wait for them here, since the output data descriptions are sized from the section layout right after this phase.
	if (const ACompiledSection* Compiled = Cast<ACompiledSection>(Actor); Compiled && Compiled->IsPlaceholder())
	{
		return false;
	}
#endif

	if (!bHasLayout)
	{
		const TOptional<PCGMeshTerrainSampler::FSectionLayout> SectionLayout = PCGMeshTerrainSampler::ComputeSectionLayout(InBinding, Kernel, /*bLogErrors=*/true);
		if (!SectionLayout)
		{
			bComplete = true;
			return true;
		}

		Layout = *SectionLayout;
		bHasLayout = true;
	}

	// Resolve the source meshes. Either the section's static meshes or, for preview sections without any, the preview mesh component.
	if (!bSourceMeshSelected)
	{
		auto CollectNonNullMeshes = [this](TConstArrayView<TObjectPtr<UStaticMesh>> Meshes)
		{
			for (const TObjectPtr<UStaticMesh>& Mesh : Meshes)
			{
				if (Mesh)
				{
					StaticMeshes.Add({ .Mesh = Mesh });
				}
			}
		};

		if (ACompiledSection* Compiled = Cast<ACompiledSection>(Actor))
		{
			CollectNonNullMeshes(Compiled->GetStaticMeshes());
		}
#if WITH_EDITOR
		else if (APreviewSection* Preview = Cast<APreviewSection>(Actor))
		{
			CollectNonNullMeshes(Preview->GetMeshes());

			if (StaticMeshes.IsEmpty())
			{
				UPreviewMeshComponent* Component = Preview->GetPreviewMeshComponent();
				TSharedPtr<const FMeshData> PreviewMeshData = Component ? Component->GetMeshData() : nullptr;

				if (PreviewMeshData.IsValid() && PreviewMeshData->VertexCount() > 0)
				{
					PreviewComponent = Component;
				}
			}
		}
#endif

		bool bHasAnySource = !StaticMeshes.IsEmpty();
#if WITH_EDITOR
		bHasAnySource |= PreviewComponent != nullptr;
#endif

		if (!bHasAnySource)
		{
			UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Section '%ls' has no mesh source available; nothing to sample.", *Actor->GetName());
			bComplete = true;
			return true;
		}

		bSourceMeshSelected = true;
	}

#if WITH_EDITOR
	if (PreviewComponent)
	{
		TSharedPtr<const FMeshData> PreviewMeshData = PreviewComponent->GetMeshData();
		if (!PreviewMeshData.IsValid())
		{
			bComplete = true;
			return true;
		}

		const uint32 NumTris = static_cast<uint32>(PreviewMeshData->TriangleCount());
		const uint32 NumTexCoords = static_cast<uint32>(PreviewMeshData->GetNumUVChannels());

		if (NumTris == 0)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("PreviewZeroTris", "Section '{0}' preview mesh has zero triangles."), FText::FromString(Actor->GetName())));
			bComplete = true;
			return true;
		}
		else if (NumTexCoords == 0)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("PreviewNoUVs", "Section '{0}' preview mesh has no UV channels."), FText::FromString(Actor->GetName())));
			bComplete = true;
			return true;
		}

		FMegaMeshCustomPreviewSceneProxy* PreviewSceneProxy = PreviewComponent->GetCustomSceneProxy();
		if (!PreviewSceneProxy)
		{
			UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Section '%ls' preview mesh component has no scene proxy yet; deferring.", *Actor->GetName());
			return false;
		}

		// Scene proxies are deleted by render commands queued from the game thread, so the proxy is still alive when this command runs but may be gone by the time the compute graph draws the unwrap. Take references to its buffers here.
		PreviewMeshBuffers = MakeShared<PCGUnwrapMesh::FUnwrapMeshBuffers, ESPMode::ThreadSafe>();
		ENQUEUE_RENDER_COMMAND(PCGMeshTerrainCapturePreviewBuffers)([PreviewSceneProxy, MeshBuffers = PreviewMeshBuffers](FRHICommandListImmediate& RHICmdList)
		{
			MeshBuffers->PositionBufferRHI = PreviewSceneProxy->GetPositionVertexBufferRHI();
			MeshBuffers->TexCoordBufferRHI = PreviewSceneProxy->GetTexCoordVertexBufferRHI();
			MeshBuffers->IndexBufferRHI = PreviewSceneProxy->GetIndexBufferRHI();
			MeshBuffers->bFullPrecisionUVs = PreviewSceneProxy->GetUseFullPrecisionUVs();
			MeshBuffers->NumVerts = PreviewSceneProxy->GetNumVertices();
			MeshBuffers->NumTris = PreviewSceneProxy->GetNumTriangles();
			MeshBuffers->NumTexCoords = PreviewSceneProxy->GetNumTexCoords();
		});

		bComplete = true;
		return true;
	}
#endif

	for (const PCGMeshTerrainHelpers::FPinnedMesh& PinnedMesh : StaticMeshes)
	{
		UStaticMesh* Mesh = PinnedMesh.Mesh.Get();
		if (!Mesh)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("MeshDestroyed", "A static mesh of section '{0}' was destroyed before it could be sampled."), FText::FromString(Actor->GetName())));
			bComplete = true;
			return true;
		}

#if WITH_EDITOR
		if (Mesh->IsCompiling())
		{
			UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Section '%ls' static mesh '%ls' is still compiling; deferring.", *Actor->GetName(), *Mesh->GetName());
			return false;
		}
#endif
	}

	// Pin LOD0 resident on the streamer until the compute graph has drawn the unwrap. The saved values are restored when transient resources are released.
	if (!bPinnedLOD0)
	{
		for (PCGMeshTerrainHelpers::FPinnedMesh& PinnedMesh : StaticMeshes)
		{
			PinnedMesh.bPrevForceMipsResident = PinnedMesh.Mesh->bForceMiplevelsToBeResident;
			PinnedMesh.Mesh->bForceMiplevelsToBeResident = true;
		}
		bPinnedLOD0 = true;
	}

	for (const PCGMeshTerrainHelpers::FPinnedMesh& PinnedMesh : StaticMeshes)
	{
		UStaticMesh* Mesh = PinnedMesh.Mesh.Get();

		if (Mesh->HasPendingInitOrStreaming())
		{
			UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Section '%ls' static mesh '%ls' has GPU resources still initializing or streaming; deferring.", *Actor->GetName(), *Mesh->GetName());
			return false;
		}

		// Meshes without render data are reported by the validation below.
		if (const FStaticMeshRenderData* RenderData = Mesh->GetRenderData(); RenderData && !RenderData->LODResources.IsEmpty())
		{
			const int32 CurrentFirstLOD = RenderData->GetCurrentFirstLODIdx(/*MinLODIdx=*/0);
			if (CurrentFirstLOD != 0)
			{
				UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Section '%ls' static mesh '%ls': LOD0 not resident yet (current first LOD=%d); deferring.", *Actor->GetName(), *Mesh->GetName(), CurrentFirstLOD);
				return false;
			}
		}
	}

	// Every mesh must be valid. Unwrapping the rest would leave a hole in the surface that reads as uncovered.
	TArray<TRefCountPtr<const FStaticMeshLODResources>> ValidLODs;
	ValidLODs.Reserve(StaticMeshes.Num());
	for (const PCGMeshTerrainHelpers::FPinnedMesh& PinnedMesh : StaticMeshes)
	{
		UStaticMesh* Mesh = PinnedMesh.Mesh.Get();

		const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
		if (!RenderData || RenderData->LODResources.IsEmpty())
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("NoRenderData", "Static mesh '{0}' has no render data."), FText::FromName(Mesh->GetFName())));
			break;
		}

		const FStaticMeshLODResources& LOD = RenderData->LODResources[0];
		if (LOD.GetNumTriangles() == 0)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("ZeroTris", "Static mesh '{0}' LOD0 has zero triangles (Nanite coarse fallback may be missing)."), FText::FromName(Mesh->GetFName())));
			break;
		}
		else if (LOD.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords() == 0)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("NoUVs", "Static mesh '{0}' has no UV channels."), FText::FromName(Mesh->GetFName())));
			break;
		}
		// A non-resident or stripped LOD can report triangles in its metadata while its vertex buffer GPU storage is empty.
		else if (LOD.GetNumVertices() == 0 || LOD.BuffersSize == 0)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(LOCTEXT("LODNotResident", "Static mesh '{0}' LOD0 buffers are not resident (NumVerts={1}, BuffersSize={2}). Likely streamed-out or stripped."), FText::FromName(Mesh->GetFName()), LOD.GetNumVertices(), LOD.BuffersSize));
			break;
		}

		ValidLODs.Emplace(&LOD);
	}

	if (ValidLODs.Num() == StaticMeshes.Num())
	{
		LODResources = MoveTemp(ValidLODs);
	}

	bComplete = true;
	return true;
}

void UPCGMeshTerrainTileAnalysisDataProvider::ReleaseTransientResources(const TCHAR* InReason)
{
	if (bPinnedLOD0)
	{
		for (const PCGMeshTerrainHelpers::FPinnedMesh& PinnedMesh : StaticMeshes)
		{
			// Only restore if the flag is still set. If something else explicitly unpinned the mesh while we were using it, preserve that intent rather than re-pinning.
			UStaticMesh* Mesh = PinnedMesh.Mesh.Get();
			if (Mesh && Mesh->bForceMiplevelsToBeResident)
			{
				Mesh->bForceMiplevelsToBeResident = PinnedMesh.bPrevForceMipsResident;
			}
		}
	}

	Layout = {};
	StaticMeshes.Reset();
	LODResources.Reset();
#if WITH_EDITOR
	PreviewComponent = nullptr;
	PreviewMeshBuffers.Reset();
#endif
	bHasLayout = false;
	bSourceMeshSelected = false;
	bPinnedLOD0 = false;
	bComplete = false;
}

void UPCGMeshTerrainTileAnalysisDataProvider::Reset()
{
	ReleaseTransientResources();
	Super::Reset();
}

void UPCGMeshTerrainTileAnalysisDataProvider::BeginDestroy()
{
	ReleaseTransientResources();
	Super::BeginDestroy();
}

FComputeDataProviderRenderProxy* UPCGMeshTerrainTileAnalysisDataProvider::GetRenderProxy()
{
	return new FPCGMeshTerrainTileAnalysisDataProviderProxy(*this);
}

FPCGMeshTerrainTileAnalysisDataProviderProxy::FPCGMeshTerrainTileAnalysisDataProviderProxy(UPCGMeshTerrainTileAnalysisDataProvider& Provider)
	: Layout(Provider.Layout)
	, LODResources(Provider.LODResources)
#if WITH_EDITOR
	, PreviewMeshBuffers(Provider.PreviewMeshBuffers)
#endif
	, ExportMode(Provider.GetExportMode())
	, PinDesc(Provider.GetPinDescription())
	, OutputPinLabel(Provider.GetOutputPinLabel())
	, OutputPinLabelAlias(Provider.GetOutputPinLabelAlias())
	, OriginatingGenerationCount(Provider.GetGenerationCounter())
	, DataProviderWeakPtr_GT(&Provider)
{
}

bool FPCGMeshTerrainTileAnalysisDataProviderProxy::IsValid(const FValidationData& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void FPCGMeshTerrainTileAnalysisDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, const FAllocationData& InAllocationData)
{
	// No description means the section cannot be sampled. Nothing is exported and every tile reads as uncovered, so the sampler produces no points.
	const FPCGDataDesc* PositionsDesc = PinDesc && !PinDesc->GetDataDescriptions().IsEmpty() ? &PinDesc->GetDataDescriptions()[0] : nullptr;
	if (!PositionsDesc)
	{
		PositionsRDG = GSystemTextures.GetBlackDummy(GraphBuilder);

		if (ExportMode != EPCGExportMode::NoExport)
		{
			ExportPositions(nullptr);
		}

		return;
	}

	// The unwrap draws straight into the exported texture and the analysis kernel only reads it, so it never needs a UAV.
	// The transparent clear keeps texels outside the UV charts at (0,0,0,0), which reads as uncovered.
	const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
		FIntPoint(PositionsDesc->GetElementCount().X, PositionsDesc->GetElementCount().Y),
		PCGComputeHelpers::GetPixelFormatFromPCGRenderTargetFormat(PositionsDesc->GetRenderTargetFormat()),
		FClearValueBinding(FLinearColor::Transparent),
		TexCreate_ShaderResource | TexCreate_RenderTargetable);
	PositionsRDG = GraphBuilder.CreateTexture(Desc, TEXT("PCGMeshTerrainTileAnalysis.Positions"));

	PCGUnwrapMesh::FUnwrapParams UnwrapParams;

#if WITH_EDITOR
	if (PreviewMeshBuffers)
	{
		UnwrapParams.Meshes.Add(*PreviewMeshBuffers);
	}
	else
#endif
	{
		UnwrapParams.Meshes.Reserve(LODResources.Num());
		for (const TRefCountPtr<const FStaticMeshLODResources>& LOD : LODResources)
		{
			UnwrapParams.Meshes.Emplace(*LOD);
		}
	}

	UnwrapParams.Attribute = PCGUnwrapMesh::EMeshAttribute::LocalPosition;
	UnwrapParams.Resolution = Layout.Resolution;
	UnwrapParams.PositionOffset = Layout.PositionOffset;

	bool bUnwrapAdded = false;
	if (!UnwrapParams.Meshes.IsEmpty() && Layout.Resolution == Desc.Extent && PCGUnwrapMesh::ValidateParams(UnwrapParams))
	{
		RDG_EVENT_SCOPE(GraphBuilder, "PCGMeshTerrainUnwrap");
		bUnwrapAdded = PCGUnwrapMesh::AddUnwrapMeshPass(GraphBuilder, PositionsRDG, UnwrapParams);
	}

	// Without an unwrap every tile is uncovered, so the sampler produces no points.
	if (!bUnwrapAdded)
	{
		AddClearRenderTargetPass(GraphBuilder, PositionsRDG, FLinearColor::Transparent);
	}

	if (ExportMode != EPCGExportMode::NoExport)
	{
		ExportPositions(GraphBuilder.ConvertToExternalTexture(PositionsRDG));
	}
}

void FPCGMeshTerrainTileAnalysisDataProviderProxy::ExportPositions(TRefCountPtr<IPooledRenderTarget> ExportedPositions) const
{
	ExecuteOnGameThread(UE_SOURCE_LOCATION, [ExportedPositions = MoveTemp(ExportedPositions), DataProviderWeakPtr = DataProviderWeakPtr_GT, PinDesc = PinDesc, ExportMode = ExportMode, OutputPinLabel = OutputPinLabel, OutputPinLabelAlias = OutputPinLabelAlias, GenerationCount = OriginatingGenerationCount]()
	{
		// A graph cancellation can destroy the provider before this runs.
		UPCGMeshTerrainTileAnalysisDataProvider* DataProvider = DataProviderWeakPtr.Get();
		if (!DataProvider || DataProvider->GetGenerationCounter() != GenerationCount)
		{
			return;
		}

		UPCGDataBinding* Binding = DataProvider->GetDataBinding();
		if (ExportedPositions && Binding && PinDesc && !PinDesc->GetDataDescriptions().IsEmpty())
		{
			const FPCGDataDesc& PositionsDesc = PinDesc->GetDataDescriptions()[0];
			const FTransform& TextureTransform = PositionsDesc.GetTextureTransform();
			const FVector2D TexelSize = FVector2D(2.0 * TextureTransform.GetScale3D().X, 2.0 * TextureTransform.GetScale3D().Y) / FVector2D(PositionsDesc.GetElementCount().X, PositionsDesc.GetElementCount().Y);

			UPCGTextureData* ExportedData = NewObject<UPCGTextureData>();
			ExportedData->TexelSize = TexelSize.GetMin();
			ExportedData->Initialize(ExportedPositions, /*InTextureIndex=*/0, TextureTransform);

			Binding->ReceiveDataFromGPU_GameThread(ExportedData, DataProvider->GetProducerSettings(), ExportMode, OutputPinLabel, OutputPinLabelAlias, PositionsDesc);
		}

		DataProvider->OnDataExported_GameThread().Broadcast();
	});
}

void FPCGMeshTerrainTileAnalysisDataProviderProxy::GatherDispatchData(const FDispatchData& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (FParameters& Parameters : ParameterArray)
	{
		Parameters.Positions = PositionsRDG;
		Parameters.LocalToWorld = Layout.LocalToWorld;
		Parameters.MaskTolerance = Layout.MaskTolerance;
		Parameters.Resolution = Layout.Resolution;
	}
}
}

#undef LOCTEXT_NAMESPACE

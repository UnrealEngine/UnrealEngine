// Copyright Epic Games, Inc. All Rights Reserved.

#include "OptimusDataInterfaceSkinnedMeshWrite.h"

#include "Components/SkinnedMeshComponent.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "OptimusDataDomain.h"
#include "RenderGraphBuilder.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkeletalRenderPublic.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Animation/MeshDeformerInstance.h"

#if WITH_EDITORONLY_DATA
#include "OptimusDeformerInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Rendering/SkeletalMeshModel.h"
#include "MeshAttributes.h"
#include "StaticMeshAttributes.h"
#include "Async/ParallelFor.h"
#endif // WITH_EDITORONLY_DATA

#include UE_INLINE_GENERATED_CPP_BY_NAME(OptimusDataInterfaceSkinnedMeshWrite)


FString UOptimusSkinnedMeshWriteDataInterface::GetDisplayName() const
{
	return TEXT("Write Skinned Mesh");
}

FName UOptimusSkinnedMeshWriteDataInterface::GetCategory() const
{
	return CategoryName::OutputDataInterfaces;
}

TArray<FOptimusCDIPinDefinition> UOptimusSkinnedMeshWriteDataInterface::GetPinDefinitions() const
{
	TArray<FOptimusCDIPinDefinition> Defs;
	Defs.Add({ "Position", "WritePosition", Optimus::DomainName::Vertex, "ReadNumVertices" });
	Defs.Add({ "TangentX", "WriteTangentX", Optimus::DomainName::Vertex, "ReadNumVertices" });
	Defs.Add({ "TangentZ", "WriteTangentZ", Optimus::DomainName::Vertex, "ReadNumVertices" });
	Defs.Add({ "Color", "WriteColor", Optimus::DomainName::Vertex, "ReadNumVertices" });
	return Defs;
}


TSubclassOf<UActorComponent> UOptimusSkinnedMeshWriteDataInterface::GetRequiredComponentClass() const
{
	return USkinnedMeshComponent::StaticClass();
}


void UOptimusSkinnedMeshWriteDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("ReadNumVertices"))
		.AddReturnType(EShaderFundamentalType::Uint);
}

// Should be kept in sync with GetSupportedOutputs
enum class ESkinnedMeshWriteDataInterfaceOutputSelectorMask : uint64
{
	Position = 1 << 0,
	TangentX = 1 << 1,
	TangentZ = 1 << 2,
	Color = 1 << 3,
};
ENUM_CLASS_FLAGS(ESkinnedMeshWriteDataInterfaceOutputSelectorMask);


void UOptimusSkinnedMeshWriteDataInterface::GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("WritePosition"))
		.AddParam(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("WriteTangentX"))
		.AddParam(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Float, 4);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("WriteTangentZ"))
		.AddParam(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Float, 4);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("WriteColor"))
		.AddParam(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Float, 4);
}

BEGIN_SHADER_PARAMETER_STRUCT(FSkinedMeshWriteDataInterfaceParameters, )
	SHADER_PARAMETER(uint32, NumVertices)
	SHADER_PARAMETER(uint32, OutputStreamStart)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, PositionBufferUAV)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<SNORM float4>, TangentBufferUAV)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<UNORM float4>, ColorBufferUAV)
END_SHADER_PARAMETER_STRUCT()

void UOptimusSkinnedMeshWriteDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FSkinedMeshWriteDataInterfaceParameters>(UID);
}

TCHAR const* UOptimusSkinnedMeshWriteDataInterface::TemplateFilePath = TEXT("/Plugin/Optimus/Private/DataInterfaceSkinnedMeshWrite.ush");

TCHAR const* UOptimusSkinnedMeshWriteDataInterface::GetShaderVirtualPath() const
{
	return TemplateFilePath;
}

void UOptimusSkinnedMeshWriteDataInterface::GetShaderHash(FString& InOutKey) const
{
	GetShaderFileHash(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5).AppendString(InOutKey);
}

void UOptimusSkinnedMeshWriteDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	FString TemplateFile;
	LoadShaderSourceFile(TemplateFilePath, EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr);
	OutHLSL += FString::Format(*TemplateFile, TemplateArgs);
}

UComputeDataProvider* UOptimusSkinnedMeshWriteDataInterface::CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const
{
	UOptimusSkinnedMeshWriteDataProvider* Provider = NewObject<UOptimusSkinnedMeshWriteDataProvider>();
	Provider->SkinnedMesh = Cast<USkinnedMeshComponent>(InBinding);
	Provider->OutputMask = InOutputMask;
	return Provider;
}

EMeshDeformerOutputBuffer UOptimusSkinnedMeshWriteDataInterface::GetOutputBuffer(int32 InBoundOutputFunctionIndex) const
{
	// Maps to the index of functions in GetSupportedOutputs
	if (InBoundOutputFunctionIndex == 0)
	{
		return EMeshDeformerOutputBuffer::SkinnedMeshPosition;
	}
	if (InBoundOutputFunctionIndex == 1 || InBoundOutputFunctionIndex == 2)
	{
		return EMeshDeformerOutputBuffer::SkinnedMeshTangents;
	}
	if (InBoundOutputFunctionIndex == 3)
	{
		return EMeshDeformerOutputBuffer::SkinnedMeshVertexColor;
	}

	return EMeshDeformerOutputBuffer::None;
}


FComputeDataProviderRenderProxy* UOptimusSkinnedMeshWriteDataProvider::GetRenderProxy()
{
	FOptimusSkinnedMeshWriteDataProviderProxy* Proxy = new FOptimusSkinnedMeshWriteDataProviderProxy();
	
	Proxy->SkeletalMeshObject = SkinnedMesh? SkinnedMesh->MeshObject : nullptr;
	Proxy->OutputMask = OutputMask;
	Proxy->LastLodIndexPtr = &LastLodIndexCachedByRenderProxy;

#if WITH_EDITORONLY_DATA
	SetupGeometryReadbackIfNeeded(Proxy);
#endif
	
	return Proxy;
}

bool UOptimusSkinnedMeshWriteDataProvider::RequestReadbackDeformerGeometry(TFunction<void(const FMeshDescription&)> InOnReadbackCompleted_AnyThread)
{
#if WITH_EDITORONLY_DATA
	OnGeometryReadbackCompletedCallbacks.Add(InOnReadbackCompleted_AnyThread);
#endif // WITH_EDITORONLY_DATA

	return true;
}

void UOptimusSkinnedMeshWriteDataProvider::Abort_RenderThread()
{
#if WITH_EDITORONLY_DATA
	// When deformer is aborting, we also want to clear our pending readbacks because they will no longer be fulfilled
	GeometryReadbacks_RenderThread.Empty();
#endif // WITH_EDITORONLY_DATA
}
#if WITH_EDITORONLY_DATA
void UOptimusSkinnedMeshWriteDataProvider::SetupGeometryReadbackIfNeeded(FOptimusSkinnedMeshWriteDataProviderProxy* Proxy)
{
	// Process geometry readback requests if there is one
	if (OnGeometryReadbackCompletedCallbacks.Num() > 0)
	{
		Proxy->RequestGeometryReadback_RenderThread = [
			WeakThis = TWeakObjectPtr(this),
			FrameNumber = GFrameNumber,
			GeometryReadbackCallbacks = OnGeometryReadbackCompletedCallbacks
		](
			TArray<FComputeDataProviderRenderProxy::FReadbackData>& OutBufferReadbacks,
			FSkeletalMeshObject* MeshObject,
			FRDGBuffer* PositionBuffer,
			FRDGBuffer* TangentBuffer,
			FRDGBuffer* ColorBuffer
		)
		{
			if (UOptimusSkinnedMeshWriteDataProvider* DataProvider = WeakThis.Get())
			{
				// Each proxy allocates a FGeometryReadback which stores the result of its readback and is processed async at a later time
				TSharedRef<FGeometryReadback> GeometryReadback = MakeShared<FGeometryReadback>();
				DataProvider->GeometryReadbacks_RenderThread.Enqueue(GeometryReadback);

				GeometryReadback->FrameNumber = FrameNumber;
				GeometryReadback->GeometryReadbackCallbacks = GeometryReadbackCallbacks;
				GeometryReadback->LodIndex = MeshObject->GetLOD();

				auto SetupBufferReadback = [WeakThis, &OutBufferReadbacks, FrameNumber](FRDGBuffer* GPUBuffer, FBufferReadback& BufferReadback)
				{
					if (GPUBuffer)
					{
						BufferReadback.bShouldReadback = true;
						BufferReadback.OnReadbackCompleted_RenderThread = [WeakThis, &ReadbackData = BufferReadback.ReadbackData, FrameNumber](const void* InData, int InNumBytes)
						{
							if (ensure(InNumBytes > 0))
							{
								check(ReadbackData.Num() == 0);
								ReadbackData.SetNumUninitialized(InNumBytes);
								FPlatformMemory::Memcpy(ReadbackData.GetData(), InData, InNumBytes);
							}
							
							if (UOptimusSkinnedMeshWriteDataProvider* DataProvider = WeakThis.Get())
							{
								// Each time a new buffer readback completes, we want to check if the geometry readback it
								// belongs to is ready for processing. (All its buffer readbacks are ready)
								DataProvider->ProcessCompletedGeometryReadback_RenderThread();	
							}
						};

						// Raw buffer readback request to the compute worker
						FComputeDataProviderRenderProxy::FReadbackData& BufferReadbackRequestRef = OutBufferReadbacks.AddDefaulted_GetRef();
						BufferReadbackRequestRef.Buffer = GPUBuffer;
						BufferReadbackRequestRef.NumBytes = GPUBuffer->Desc.GetSize();
						BufferReadbackRequestRef.ReadbackCallback_RenderThread = &BufferReadback.OnReadbackCompleted_RenderThread;
					}
				};

				SetupBufferReadback(PositionBuffer, GeometryReadback->Position);
				SetupBufferReadback(TangentBuffer, GeometryReadback->Tangent);
				SetupBufferReadback(ColorBuffer, GeometryReadback->Color);
			}
		};

		OnGeometryReadbackCompletedCallbacks.Reset();
	}	
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITORONLY_DATA
void UOptimusSkinnedMeshWriteDataProvider::ProcessCompletedGeometryReadback_RenderThread()
{
	// Try to process readbacks in the order they are added,
	// later readbacks won't be processed until earlier readbacks have been popped and processed
	while (!GeometryReadbacks_RenderThread.IsEmpty())
	{
		TSharedPtr<FGeometryReadback> Readback = *GeometryReadbacks_RenderThread.Peek();

		// Stop processing if a buffer is not ready
		if ((Readback->Position.bShouldReadback && Readback->Position.ReadbackData.Num() == 0) ||
			(Readback->Tangent.bShouldReadback && Readback->Tangent.ReadbackData.Num() == 0) ||
			(Readback->Color.bShouldReadback && Readback->Color.ReadbackData.Num() == 0))
		{
			break;
		}

		// Ready for processing
		GeometryReadbacks_RenderThread.Pop();
		
		auto ReadbackGeometryToMeshDescription = [WeakMesh = TWeakObjectPtr(SkinnedMesh), Readback]()
		{
			if (const USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(WeakMesh.Get()))
			{
				const int32 LODIndex = Readback->LodIndex;
				const TArray<uint8>& Positions = Readback->Position.ReadbackData; 
				const TArray<uint8>& NormalsTangents = Readback->Tangent.ReadbackData; 
				const TArray<uint8>& Colors = Readback->Color.ReadbackData; 
				
				const USkeletalMesh* SkeletalMesh = SkeletalMeshComponent->GetSkeletalMeshAsset();
				FMeshDescription MeshDescription;
				SkeletalMesh->CloneMeshDescription(LODIndex, MeshDescription);

				const TArray<int32>& RenderToImportedMap = SkeletalMesh->GetImportedModel()->LODModels[LODIndex].MeshToImportVertexMap;
				// Avoid conditional build during parallel for loop below
				MeshDescription.BuildVertexIndexers();

				constexpr int32 SizeOfVertPosition = FSkeletalMeshDeformerHelpers::PosBufferElementMultiplier * FSkeletalMeshDeformerHelpers::PosBufferBytesPerElement; // float3, 3 * float, 12 Bytes per vert
				constexpr int32 SizeOfVertTangents = FSkeletalMeshDeformerHelpers::TangentBufferElementMultiplier * FSkeletalMeshDeformerHelpers::TangentBufferBytesPerElement; // 2 * half4, which is 4 * 2 bytes, 16 bytes per vert
				constexpr int32 SizeOfVertColor = FSkeletalMeshDeformerHelpers::ColorBufferBytesPerElement; // 1 * 4 * 8bit, 4 bytes per vert

				const int32 NumVertPositions = Positions.Num() / SizeOfVertPosition;
				const int32 NumVertNormalsTangents= NormalsTangents.Num() / SizeOfVertTangents;
				const int32 NumVertColors = Colors.Num() / SizeOfVertColor;

				// Make sure sizes of all buffers make sense
				if (ensure(NumVertPositions == NumVertNormalsTangents || NumVertPositions == 0 || NumVertNormalsTangents == 0) && 
					ensure(NumVertNormalsTangents == NumVertColors || NumVertNormalsTangents == 0 || NumVertColors == 0) &&
					ensure(NumVertPositions == NumVertColors || NumVertPositions == 0 || NumVertColors == 0))
				{
					const int32 NumVertices =
						NumVertPositions != 0 ? NumVertPositions :
						NumVertNormalsTangents != 0 ? NumVertNormalsTangents :
						NumVertColors != 0 ? NumVertColors : 0;
				
					// Parallel for each render vert
					ParallelFor(NumVertices,[&MeshDescription, NumVertices, &RenderToImportedMap, &Positions, &NormalsTangents, &Colors](int32 RenderVertIndex)
					{
						const FVertexID ImportedVertexID(RenderToImportedMap[RenderVertIndex]);

						// Positions
						if (Positions.Num() > 0)
						{
							const float* Ptr = reinterpret_cast<const float*>(Positions.GetData());
						
							const float PositionX = Ptr[RenderVertIndex*3 + 0];
							const float PositionY = Ptr[RenderVertIndex*3 + 1];
							const float PositionZ = Ptr[RenderVertIndex*3 + 2];

							MeshDescription.VertexAttributes().SetAttribute(ImportedVertexID, MeshAttribute::Vertex::Position, 0, FVector3f(PositionX,PositionY,PositionZ));
						}

						// Normals Tangents
						const TArrayView<const FVertexInstanceID> VertexInstances = MeshDescription.GetVertexVertexInstanceIDs(ImportedVertexID);
						if (NormalsTangents.Num() > 0)
						{
							const FPackedRGBA16N* Ptr = reinterpret_cast<const FPackedRGBA16N*>(NormalsTangents.GetData());
							const FVector3f Tangent = Ptr[RenderVertIndex*2 + 0].ToFVector3f();
							const FVector4f Normal = Ptr[RenderVertIndex*2 + 1].ToFVector4f();
						
							for (const FVertexInstanceID VertexInstanceID : VertexInstances)
							{
								MeshDescription.VertexInstanceAttributes().SetAttribute<FVector3f>(
									VertexInstanceID,
									MeshAttribute::VertexInstance::Normal,
									0,
									FVector3f(Normal));
							
								MeshDescription.VertexInstanceAttributes().SetAttribute<FVector3f>(
									VertexInstanceID,
									MeshAttribute::VertexInstance::Tangent,
									0,
									Tangent);

								MeshDescription.VertexInstanceAttributes().SetAttribute<float>(
									VertexInstanceID,
									MeshAttribute::VertexInstance::BinormalSign,
									0,
									Normal.W);
							}
						}

						// Colors
						if (Colors.Num() > 0)
						{
							check(sizeof(FColor) == 4);
						
							const FColor* Ptr = reinterpret_cast<const FColor*>(Colors.GetData());

							for (const FVertexInstanceID VertexInstanceID : VertexInstances)
							{
								MeshDescription.VertexInstanceAttributes().SetAttribute<FVector4f>(
									VertexInstanceID,
									MeshAttribute::VertexInstance::Color,
									0,
									FVector4f(Ptr[RenderVertIndex]));
							}
						}
					});

					for (TFunction<void(const FMeshDescription&)> Callback : Readback->GeometryReadbackCallbacks)
					{
						Callback(MeshDescription);	
					}
				}
			}	
		};

		// Readback data should be processed sequentially on a background thread, so using last task as prerequisite
		if (LastReadbackProcessingTask_RenderThread)
		{
			LastReadbackProcessingTask_RenderThread = FFunctionGraphTask::CreateAndDispatchWhenReady(ReadbackGeometryToMeshDescription, TStatId(), LastReadbackProcessingTask_RenderThread, ENamedThreads::AnyBackgroundThreadNormalTask);	
		}
		else
		{
			LastReadbackProcessingTask_RenderThread = FFunctionGraphTask::CreateAndDispatchWhenReady(ReadbackGeometryToMeshDescription, TStatId(), NULL, ENamedThreads::AnyBackgroundThreadNormalTask);	
		}
	}
}
#endif // WITH_EDITORONLY_DATA

bool FOptimusSkinnedMeshWriteDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	if (InValidationData.ParameterStructSize != sizeof(FParameters))
	{
		return false;
	}
	if (SkeletalMeshObject == nullptr)
	{
		return false;
	}
	if (SkeletalMeshObject->IsCPUSkinned())
	{
		return false;
	}
	if (SkeletalMeshObject->GetSkeletalMeshRenderData().LODRenderData[SkeletalMeshObject->GetLOD()].RenderSections.Num() != InValidationData.NumInvocations)
	{
		return false;
	}

	return true;
}

void FOptimusSkinnedMeshWriteDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	// Allocate required buffers
	const int32 LodIndex = SkeletalMeshObject->GetLOD();

	// Avoid using previous position buffer from when this LOD was last active to compute motion vectors.
	// The position delta between that previous position (could be from any time ago) and the current position can be any crazy value that is not meaningful.
	bool bInvalidatePreviousPosition = false;
	if (LodIndex != *LastLodIndexPtr)
	{
		bInvalidatePreviousPosition = true;
		*LastLodIndexPtr = LodIndex;
	}

	if (OutputMask & static_cast<uint64>(ESkinnedMeshWriteDataInterfaceOutputSelectorMask::Position))
	{
		PositionBuffer = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryPositionBuffer(GraphBuilder, InAllocationData.ExternalAccessQueue, SkeletalMeshObject, LodIndex, TEXT("OptimusSkinnedMeshPosition"));
		PositionBufferUAV = GraphBuilder.CreateUAV(PositionBuffer, PF_R32_FLOAT, ERDGUnorderedAccessViewFlags::SkipBarrier);
	}
	else
	{
#if WITH_EDITORONLY_DATA
		if (RequestGeometryReadback_RenderThread)
		{
			PositionBuffer = FSkeletalMeshDeformerHelpers::GetAllocatedPositionBuffer(GraphBuilder, SkeletalMeshObject, LodIndex);
		}
#endif // WITH_EDITORONLY_DATA
		
		// Unused UAV
		PositionBufferUAV = GraphBuilder.CreateUAV(GraphBuilder.RegisterExternalBuffer(GWhiteVertexBufferWithRDG->Buffer), PF_R32_FLOAT);
	}

	// OpenGL ES does not support writing to RGBA16_SNORM images, instead pack data into SINT in the shader
	const EPixelFormat TangentsFormat = IsOpenGLPlatform(GMaxRHIShaderPlatform) ? PF_R16G16B16A16_SINT : PF_R16G16B16A16_SNORM;

	if ((OutputMask & static_cast<uint64>(ESkinnedMeshWriteDataInterfaceOutputSelectorMask::TangentX)) ||
		(OutputMask & static_cast<uint64>(ESkinnedMeshWriteDataInterfaceOutputSelectorMask::TangentZ)))
	{
		TangentBuffer = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryTangentBuffer(GraphBuilder, InAllocationData.ExternalAccessQueue, SkeletalMeshObject, LodIndex, TEXT("OptimusSkinnedMeshTangent"));
		TangentBufferUAV = GraphBuilder.CreateUAV(TangentBuffer, TangentsFormat, ERDGUnorderedAccessViewFlags::SkipBarrier);
	}
	else
	{
#if WITH_EDITORONLY_DATA
		if (RequestGeometryReadback_RenderThread)
		{
			TangentBuffer = FSkeletalMeshDeformerHelpers::GetAllocatedTangentBuffer(GraphBuilder, SkeletalMeshObject, LodIndex);
		}
#endif // WITH_EDITORONLY_DATA

		// Unused UAV
		TangentBufferUAV = GraphBuilder.CreateUAV(GraphBuilder.RegisterExternalBuffer(GWhiteVertexBufferWithRDG->Buffer), TangentsFormat);
	}

	if (OutputMask & static_cast<uint64>(ESkinnedMeshWriteDataInterfaceOutputSelectorMask::Color))
	{
		ColorBuffer = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryColorBuffer(GraphBuilder, InAllocationData.ExternalAccessQueue, SkeletalMeshObject, LodIndex, TEXT("OptimusSkinnedMeshColor"));
		// using RGBA here and do a manual fetch swizzle in shader instead of BGRA directly because some Mac does not support it. See GMetalBufferFormats[PF_B8G8R8A8] 
		ColorBufferUAV = GraphBuilder.CreateUAV(ColorBuffer, PF_R8G8B8A8, ERDGUnorderedAccessViewFlags::SkipBarrier);
	}
	else
	{
#if WITH_EDITORONLY_DATA
		if (RequestGeometryReadback_RenderThread)
		{
			ColorBuffer = FSkeletalMeshDeformerHelpers::GetAllocatedColorBuffer(GraphBuilder, SkeletalMeshObject, LodIndex);	
		}
#endif // WITH_EDITORONLY_DATA
	
		// Unused UAV
		ColorBufferUAV = GraphBuilder.CreateUAV(GraphBuilder.RegisterExternalBuffer(GWhiteVertexBufferWithRDG->Buffer), PF_A32B32G32R32F);
	}

	FSkeletalMeshDeformerHelpers::UpdateVertexFactoryBufferOverrides(GraphBuilder.RHICmdList, SkeletalMeshObject, LodIndex, bInvalidatePreviousPosition);
}

void FOptimusSkinnedMeshWriteDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const int32 LodIndex = SkeletalMeshObject->GetLOD();
	FSkeletalMeshRenderData const& SkeletalMeshRenderData = SkeletalMeshObject->GetSkeletalMeshRenderData();
	FSkeletalMeshLODRenderData const* LodRenderData = &SkeletalMeshRenderData.LODRenderData[LodIndex];

	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FSkelMeshRenderSection const& RenderSection = LodRenderData->RenderSections[InvocationIndex];

		FParameters& Parameters = ParameterArray[InvocationIndex];
		Parameters.NumVertices = InDispatchData.bUnifiedDispatch ? LodRenderData->GetNumVertices() : RenderSection.GetNumVertices();
		Parameters.OutputStreamStart = InDispatchData.bUnifiedDispatch ? 0 : RenderSection.GetVertexBufferIndex();
		Parameters.PositionBufferUAV = PositionBufferUAV;
		Parameters.TangentBufferUAV = TangentBufferUAV;
		Parameters.ColorBufferUAV = ColorBufferUAV;
	}
}

void FOptimusSkinnedMeshWriteDataProviderProxy::GetReadbackData(TArray<FReadbackData>& OutReadbackData) const
{
#if WITH_EDITORONLY_DATA
	if (RequestGeometryReadback_RenderThread)
	{
		RequestGeometryReadback_RenderThread(OutReadbackData, SkeletalMeshObject, PositionBuffer, TangentBuffer, ColorBuffer);
	}
#endif // WITH_EDITORONLY_DATA
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGComputeCommon.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGParamData.h"
#include "PCGSubsystem.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Data/PCGPointData.h"

#include "DynamicRHI.h"
#include "RHIStats.h"
#include "RenderResource.h"

namespace PCGComputeHelpers
{
	static TAutoConsoleVariable<float> CVarMaxGPUBufferSizeProportion(
		TEXT("pcg.GraphExecution.GPU.MaxBufferSize"),
		0.5f,
		TEXT("Maximum GPU buffer size as proportion of total available graphics memory."));

	int GetElementCount(const UPCGData* InData)
	{
		if (const UPCGPointData* PointData = Cast<UPCGPointData>(InData))
		{
			return PointData->GetPoints().Num();
		}
		else if (const UPCGParamData* ParamData = Cast<UPCGParamData>(InData))
		{
			if (const UPCGMetadata* Metadata = ParamData->ConstMetadata())
			{
				return Metadata->GetItemCountForChild();
			}
		}
		else if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(InData))
		{
			return Proxy->GetElementCount();
		}

		return 0;
	}

	bool IsTypeAllowedAsInput(EPCGDataType Type)
	{
		return (Type | PCGComputeConstants::AllowedInputTypes) == PCGComputeConstants::AllowedInputTypes;
	}

	bool IsTypeAllowedAsOutput(EPCGDataType Type)
	{
		return (Type | PCGComputeConstants::AllowedOutputTypes) == PCGComputeConstants::AllowedOutputTypes;
	}

	bool IsTypeAllowedInDataCollection(EPCGDataType Type)
	{
		return (Type | PCGComputeConstants::AllowedDataCollectionTypes) == PCGComputeConstants::AllowedDataCollectionTypes;
	}

#if PCG_KERNEL_LOGGING_ENABLED
	void LogKernelWarning(const FPCGContext* Context, const UPCGSettings* Settings, const FText& InText)
	{
#if WITH_EDITOR
		if (Context && ensure(Context->SourceComponent.IsValid() && Context->SourceComponent.Get()) && Settings)
		{
			if (UPCGSubsystem* Subsystem = Context->SourceComponent->GetSubsystem())
			{
				FPCGStack StackWithNode = Context->Stack ? *Context->Stack : FPCGStack();
				StackWithNode.PushFrame(Settings->GetOuter());

				Subsystem->GetNodeVisualLogsMutable().Log(StackWithNode, ELogVerbosity::Warning, InText);
			}
		}
#endif
		PCGE_LOG_C(Warning, LogOnly, Context, InText);
	}

	void LogKernelError(const FPCGContext* Context, const UPCGSettings* Settings, const FText& InText)
	{
#if WITH_EDITOR
		if (Context && ensure(Context->SourceComponent.IsValid() && Context->SourceComponent.Get()) && Settings)
		{
			if (UPCGSubsystem* Subsystem = Context->SourceComponent->GetSubsystem())
			{
				FPCGStack StackWithNode = Context->Stack ? *Context->Stack : FPCGStack();
				StackWithNode.PushFrame(Settings->GetOuter());

				Subsystem->GetNodeVisualLogsMutable().Log(StackWithNode, ELogVerbosity::Error, InText);
			}
		}
#endif
		PCGE_LOG_C(Error, LogOnly, Context, InText);
	}
#endif

	bool IsBufferSizeTooLarge(uint64 InBufferSizeBytes, bool bInLogError)
	{
		FTextureMemoryStats TextureMemStats;
		RHIGetTextureMemoryStats(TextureMemStats);

		// If buffer size exceeds a proportion of total graphics memory, then it is deemed too large. Using this as a heuristic as there
		// is no RHI API to obtain available graphics memory outside of D3D12.
		const uint64 GPUBudgetBytes = static_cast<uint64>(TextureMemStats.TotalGraphicsMemory) * static_cast<double>(CVarMaxGPUBufferSizeProportion.GetValueOnAnyThread());

		// Buffer size also cannot exceed the max size of a uint32, otherwise the size will get truncated and other systems will break.
		// TODO: This limits the maximum number of points to around 46 million. Support uint64 max instead of uint32 to get up to 2 billion points.
		const uint64 MaxBufferSize = TNumericLimits<uint32>::Max();
		const uint64 BudgetBytes = FMath::Min(GPUBudgetBytes, MaxBufferSize);

		const bool bBufferTooLarge = TextureMemStats.TotalGraphicsMemory > 0 && InBufferSizeBytes > BudgetBytes;

		if (bBufferTooLarge && bInLogError)
		{
			UE_LOG(LogPCG, Error, TEXT("Attempted to allocate a GPU buffer of size %llu bytes which is larger than the safety threshold (%llu bytes). Compute graph execution aborted."),
				InBufferSizeBytes,
				BudgetBytes);
		}

		return bBufferTooLarge;
	}

	bool ComputeDataDescription(const FPCGTaggedData& InTaggedData, const UPCGDataBinding* InBinding, FPCGDataDesc& OutDescription)
	{
		if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(InTaggedData.Data))
		{
			if (!Proxy->GetDescription(OutDescription))
			{
				return false;
			}

			if (TSharedPtr<const FPCGProxyForGPUDataCollection> DataGPU = Proxy->GetGPUInfo())
			{
				for (FPCGKernelAttributeDesc& AttrDesc : OutDescription.AttributeDescs)
				{
					const int32 Index = PCGComputeHelpers::GetMetadataAttributeIndexFromAttributeId(AttrDesc.Index);
					if (Index == INDEX_NONE)
					{
						continue;
					}

					if (const int32* AttributeIndex = InBinding->GetAttributeIdRemap().Find(UPCGDataBinding::FSourceBufferAndAttributeIndex(DataGPU, Index)))
					{
						const int32 NewId = PCGComputeHelpers::GetAttributeIdFromMetadataAttributeIndex(*AttributeIndex);
						//UE_LOG(LogPCG, Warning, TEXT("Remapped attribute '%s' ID: %d -> %d"), *AttrDesc.Name.ToString(), AttrDesc.Index, NewId);
						AttrDesc.Index = NewId;
					}
				}
			}
		}
		else
		{
			OutDescription = FPCGDataDesc(InTaggedData, InBinding);
		}

		return true;
	}

	int32 GetAttributeIdFromMetadataAttributeIndex(int32 InAttributeIndex)
	{
		return InAttributeIndex >= 0 ? (InAttributeIndex + PCGComputeConstants::NUM_RESERVED_ATTRS) : INDEX_NONE;
	}

	int32 GetMetadataAttributeIndexFromAttributeId(int32 InAttributeId)
	{
		return InAttributeId >= PCGComputeConstants::NUM_RESERVED_ATTRS ? (InAttributeId - PCGComputeConstants::NUM_RESERVED_ATTRS) : INDEX_NONE;
	}

	FString GetPrefixedDataLabel(const FString& InLabel)
	{
		return FString::Format(TEXT("{0}:{1}"), { PCGComputeConstants::DataLabelTagPrefix, InLabel });
	}

	FString GetDataLabelResolverName(FName InPinLabel)
	{
		return FString::Format(TEXT("{0}_DataResolver"), { *InPinLabel.ToString() });
	}
}

namespace PCGComputeDummies
{
	class FPCGEmptyBufferSRV : public FRenderResource
	{
	public:
		FPCGEmptyBufferSRV(EPixelFormat InPixelFormat, const FString& InDebugName)
			: PixelFormat(InPixelFormat)
			, DebugName(InDebugName)
		{}

		EPixelFormat PixelFormat;
		FString DebugName;
		FBufferRHIRef Buffer = nullptr;
		FShaderResourceViewRHIRef BufferSRV = nullptr;
	
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
			// Create a buffer with one element.
			const uint32 NumBytes = GPixelFormats[PixelFormat].BlockBytes;

			FRHIBufferCreateDesc CreateDesc =
				FRHIBufferCreateDesc::CreateVertex(*DebugName, NumBytes)
				.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Static)
				.DetermineInitialState();

			Buffer = RHICmdList.CreateBuffer(CreateDesc.SetInitActionZeroData());
			BufferSRV = RHICmdList.CreateShaderResourceView(
				Buffer,
				FRHIViewDesc::CreateBufferSRV()
					.SetType(FRHIViewDesc::EBufferType::Typed)
					.SetFormat(PixelFormat));
		}
	
		virtual void ReleaseRHI() override
		{
			BufferSRV.SafeRelease();
			Buffer.SafeRelease();
		}
	};
	
	FRHIShaderResourceView* GetDummyFloatBuffer()
	{
		static TGlobalResource<FPCGEmptyBufferSRV> DummyFloatBuffer(PF_R32_FLOAT, TEXT("PCGDummyFloat"));
		return DummyFloatBuffer.BufferSRV;
	}
	
	FRHIShaderResourceView* GetDummyFloat2Buffer()
	{
		static TGlobalResource<FPCGEmptyBufferSRV> DummyFloat2Buffer(PF_G32R32F, TEXT("PCGDummyFloat2"));
		return DummyFloat2Buffer.BufferSRV;
	}
	
	FRHIShaderResourceView* GetDummyFloat4Buffer()
	{
		static TGlobalResource<FPCGEmptyBufferSRV> DummyFloat4Buffer(PF_A32B32G32R32F, TEXT("PCGDummyFloat4"));
		return DummyFloat4Buffer.BufferSRV;
	}
}

uint32 GetTypeHash(const FPCGPinReference& In)
{
	return HashCombine(/*GetTypeHash(In.TaskId),*/ PointerHash(In.Kernel), GetTypeHash(In.Label));
}

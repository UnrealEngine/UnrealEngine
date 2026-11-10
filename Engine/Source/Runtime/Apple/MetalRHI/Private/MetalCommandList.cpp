// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalCommandList.cpp: Metal command buffer list wrapper.
=============================================================================*/

#include "MetalRHIPrivate.h"
#include "MetalShaderTypes.h"
#include "MetalGraphicsPipelineState.h"
#include "MetalCommandQueue.h"
#include "MetalProfiler.h"
#include "MetalCommandBuffer.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"

#pragma mark - Public C++ Boilerplate -

#if PLATFORM_IOS
extern bool GIsSuspended;
#endif

namespace UE::Metal::Private
{
	static int32 GCommandBufferErrorIgnoreMaskMetal3 = PLATFORM_IOS ? (1 << MTL::CommandBufferErrorNotPermitted) : 0;
	static FAutoConsoleVariableRef CVarCommandBufferErrorIgnoreMaskMetal3(
		TEXT("rhi.Metal.CommandBufferErrorIgnoreMask.Metal3"),
		GCommandBufferErrorIgnoreMaskMetal3,
		TEXT("Decimal bitmask of MTLCommandBufferError codes (bit N = code N) logged instead of fatal on Metal 3. iOS default 128 (NotPermitted)."),
		ECVF_Default);

	static int32 GCommandBufferErrorIgnoreMaskMetal4 = PLATFORM_IOS ? (1 << MTL4::CommandQueueErrorNotPermitted) : 0;
	static FAutoConsoleVariableRef CVarCommandBufferErrorIgnoreMaskMetal4(
		TEXT("rhi.Metal.CommandBufferErrorIgnoreMask.Metal4"),
		GCommandBufferErrorIgnoreMaskMetal4,
		TEXT("Decimal bitmask of MTL4CommandQueueError codes (bit N = code N) logged instead of fatal on Metal 4. iOS default 4 (NotPermitted)."),
		ECVF_Default);

	struct FCommandBufferErrorContext
	{
		static constexpr int32 MaxCode = 32;

		std::atomic<uint32> Ignored[MaxCode];
		std::atomic<uint32> Suspended[MaxCode];

		static FString Format(const std::atomic<uint32> (&Counts)[MaxCode], int32 Api)
		{
			TStringBuilder<256> Result;
			for (int32 Code = 0; Code < MaxCode; ++Code)
			{
				if (const uint32 Count = Counts[Code].load(std::memory_order_relaxed))
				{
					if (Result.Len() > 0)
					{
						Result << TEXT(',');
					}
					Result << TEXT('M') << Api << TEXT('.');
					if (Code)
					{
						Result << Code;
					}
					else
					{
						Result << TEXT("other");
					}
					Result << TEXT('=') << Count;
				}
			}
			return FString(Result.ToView());
		}

		void Publish(int32 Api) const
		{
			FGenericCrashContext::SetEngineData(TEXT("RHI.MetalCBErrorsIgnored"), Format(Ignored, Api));
			FGenericCrashContext::SetEngineData(TEXT("RHI.MetalCBErrorsSuspended"), Format(Suspended, Api));
		}
	};

	static FCommandBufferErrorContext GCommandBufferErrorContext;
}

	
#pragma mark - Public Command List Mutators -

static const TCHAR* StringFromCommandEncoderError(MTL::CommandEncoderErrorState ErrorState)
{
    switch (ErrorState)
    {
        case MTL::CommandEncoderErrorStateUnknown: return TEXT("Unknown");
        case MTL::CommandEncoderErrorStateAffected: return TEXT("Affected");
        case MTL::CommandEncoderErrorStateCompleted: return TEXT("Completed");
        case MTL::CommandEncoderErrorStateFaulted: return TEXT("Faulted");
        case MTL::CommandEncoderErrorStatePending: return TEXT("Pending");
    }
    return TEXT("Unknown");
}

#if WITH_RHI_BREADCRUMBS
// The fault handler runs on the Metal callback thread, which must not walk PendingInterrupt, so use the range stashed on the CB.
static void DumpMetalActiveBreadcrumbs(FMetalCommandBuffer* CommandBuffer)
{
	if (CommandBuffer == nullptr || !CommandBuffer->BreadcrumbRange || !UE::RHI::UseGPUCrashBreadcrumbs())
	{
		return;
	}

	// No GPU progress markers, so MarkerIn/Out stay 0 and the whole range reports as Active.
	TMap<FRHIBreadcrumbState::FQueueID, TArray<FRHIBreadcrumbRange>> QueueRanges;
	QueueRanges.Add({ 0, ERHIPipeline::Graphics }).Add(CommandBuffer->BreadcrumbRange);

	FRHIBreadcrumbState BreadcrumbState;
	BreadcrumbState.DumpActiveBreadcrumbs(QueueRanges);
}
#endif

// Metal 4 reports a GPU page fault as MTL4CommandQueueErrorTimeout; the IOGPU reason only exists in the underlying errors.
static void AppendMetalUnderlyingErrors(NS::Error* Error, NS::String* UnderlyingErrorKey, NS::String* MultipleUnderlyingErrorsKey, uint32 Depth, FString& OutResult)
{
	NS::Dictionary* UserInfo = Depth < 4 ? Error->userInfo() : nullptr;
	if (UserInfo == nullptr)
	{
		return;
	}

	auto AppendError = [UnderlyingErrorKey, MultipleUnderlyingErrorsKey, Depth, &OutResult](NS::Error* Underlying)
	{
		NS::String* UnderlyingDomain = Underlying->domain();
		NS::String* Description = Underlying->localizedDescription();
		OutResult += FString::Printf(TEXT(" <- %ls %d: %ls"), UnderlyingDomain ? *NSStringToFString(UnderlyingDomain) : TEXT("Unknown"), (int32)Underlying->code(), Description ? *NSStringToFString(Description) : TEXT("Unknown"));
		AppendMetalUnderlyingErrors(Underlying, UnderlyingErrorKey, MultipleUnderlyingErrorsKey, Depth + 1, OutResult);
	};

	// The single key duplicates the first array entry, so prefer the array.
	NS::Array* MultipleErrors = (NS::Array*)UserInfo->object(MultipleUnderlyingErrorsKey);
	if (MultipleErrors != nullptr && MultipleErrors->count() > 0)
	{
		for (uint32 Index = 0; Index < MultipleErrors->count(); ++Index)
		{
			AppendError((NS::Error*)MultipleErrors->object(Index));
		}
	}
	else if (NS::Error* Underlying = (NS::Error*)UserInfo->object(UnderlyingErrorKey))
	{
		AppendError(Underlying);
	}
}

static FString DescribeMetalUnderlyingErrors(NS::Error* Error)
{
	// Keys by value: the engine does not compile metal-cpp's Foundation constant definitions.
	NS::String* UnderlyingErrorKey = NS::String::alloc()->init("NSUnderlyingError", NS::UTF8StringEncoding);
	NS::String* MultipleUnderlyingErrorsKey = NS::String::alloc()->init("NSMultipleUnderlyingErrorsKey", NS::UTF8StringEncoding);
	FString Result;
	AppendMetalUnderlyingErrors(Error, UnderlyingErrorKey, MultipleUnderlyingErrorsKey, 0, Result);
	UnderlyingErrorKey->release();
	MultipleUnderlyingErrorsKey->release();
	return Result.IsEmpty() ? FString(TEXT("None")) : Result;
}

extern CORE_API bool GIsGPUCrashed;
static void ReportMetalCommandBufferFailure(NS::Error* Error, TCHAR const* ErrorType, FMetalCommandBuffer* CommandBuffer = nullptr, bool bMaskable = true)
{
	using namespace UE::Metal::Private;

	int32 Code = Error->code();
	NS::String* Domain = Error->domain();
	NS::String* ErrorDesc = Error->localizedDescription();
	NS::String* FailureDesc = Error->localizedFailureReason();
	NS::String* RecoveryDesc = Error->localizedRecoverySuggestion();

	FString DomainString = Domain ? FString(Domain->cString(NS::UTF8StringEncoding)) : FString("Unknown");
	FString ErrorString = ErrorDesc ? FString(ErrorDesc->cString(NS::UTF8StringEncoding)) : FString("Unknown");
	FString FailureString = FailureDesc ? FString(FailureDesc->cString(NS::UTF8StringEncoding)) : FString("Unknown");
	FString RecoveryString = RecoveryDesc ? FString(RecoveryDesc->cString(NS::UTF8StringEncoding)) : FString("Unknown");
	FString UnderlyingString = DescribeMetalUnderlyingErrors(Error);

	UE_LOGF(LogMetal, Warning, "Metal Command Buffer Failure: %ls", ErrorType);

#if METAL_DEBUG_OPTIONS
	if (GMetalCommandTracingEnabled && CommandBuffer != nullptr)
	{
		const TArray<FMetalTraceEntry>& Trace = CommandBuffer->GetCommandTrace();
		if (Trace.Num() > 0)
		{
			UE_LOGF(LogMetal, Error, "");
			UE_LOGF(LogMetal, Error, "=== Metal Command Trace for Failed Command Buffer ===");
			UE_LOGF(LogMetal, Error, "%ls (%d entries):", *CommandBuffer->GetTraceIdentity(), Trace.Num());
			UE_LOGF(LogMetal, Error, "--------------------------------------------------------------------------------");

			// Batch entries together based on character limit to avoid UE_LOGF truncation while maintaining readability
			constexpr int32 MaxLineLength = 900; // Safe limit below UE_LOGF's ~1024 char limit
			FString BatchedLine;
			BatchedLine.Reserve(MaxLineLength + 128);

			for (const FMetalTraceEntry& Entry : Trace)
			{
				FString EntryStr = FString::Printf(TEXT("[%4u] Enc[%u:%s] %s"),
					Entry.SequenceNumber,
					Entry.EncoderIndex,
					FMetalTraceEntry::GetEncoderTypeName(Entry.EncoderType),
					*Entry.ToString());

				if (BatchedLine.Len() > 0 && (BatchedLine.Len() + EntryStr.Len() + 3) > MaxLineLength)
				{
					UE_LOGF(LogMetal, Error, "%ls", *BatchedLine);
					BatchedLine.Reset();
				}

				if (BatchedLine.Len() > 0)
				{
					BatchedLine += TEXT("\n");
				}
				BatchedLine += EntryStr;
			}

			if (BatchedLine.Len() > 0)
			{
				UE_LOGF(LogMetal, Error, "%ls", *BatchedLine);
			}

			UE_LOGF(LogMetal, Error, "--------------------------------------------------------------------------------");
		}
		else
		{
			UE_LOGF(LogMetal, Warning, "Command tracing enabled but no trace entries recorded for this command buffer.");
		}
	}
#endif // METAL_DEBUG_OPTIONS

	const int32 Api = CommandBuffer && CommandBuffer->IsMetal4() ? 4 : 3;
	const NS::Integer RawCode = Error->code();
	const int32 CountIndex = bMaskable && RawCode > 0 && RawCode < FCommandBufferErrorContext::MaxCode ? (int32)RawCode : 0;

#if PLATFORM_IOS
	if (GIsSuspended)
	{
		GCommandBufferErrorContext.Suspended[CountIndex].fetch_add(1, std::memory_order_relaxed);
		GCommandBufferErrorContext.Publish(Api);
		return;
	}
#endif

	const uint32 IgnoreMask = Api == 4 ? GCommandBufferErrorIgnoreMaskMetal4 : GCommandBufferErrorIgnoreMaskMetal3;
	const bool bIgnored = CountIndex && ((IgnoreMask >> CountIndex) & 1u);
	if (bIgnored)
	{
		const uint32 Count = GCommandBufferErrorContext.Ignored[CountIndex].fetch_add(1, std::memory_order_relaxed) + 1;
		GCommandBufferErrorContext.Publish(Api);
		if (Count > 3)
		{
			return;
		}
		UE_LOGF(LogMetal, Warning, "Metal Command Buffer Error Ignored: api=%d code=%d count=%u domain=%ls desc=%ls", Api, Code, Count, *DomainString, *ErrorString);
	}
	else
	{
		GIsGPUCrashed = true;
	}

    {
		// Dump GPU fault information for the GPU encoders
		if (&MTLCommandBufferEncoderInfoErrorKey != nullptr)
		{
			NS::Dictionary* ErrorDict = Error->userInfo();
			NS::Array* EncoderInfoArray = ErrorDict ? (NS::Array*)ErrorDict->object(MTL::CommandBufferEncoderInfoErrorKey) : nullptr;
			if (EncoderInfoArray)
			{
				UE_LOGF(LogMetal, Warning, "GPU Encoder Crash Info:");
				for(uint32 Idx = 0; Idx < EncoderInfoArray->count(); ++Idx)
				{
					MTL::CommandBufferEncoderInfo* EncoderInfo = (MTL::CommandBufferEncoderInfo*)EncoderInfoArray->object(Idx);
					UE_LOGF(LogMetal, Warning, "MTLCommandBufferEncoder - Label: %ls, State: %ls", *NSStringToFString(EncoderInfo->label()), StringFromCommandEncoderError(EncoderInfo->errorState()));
					NS::Array* SignPosts = EncoderInfo->debugSignposts();
					if (SignPosts->count() > 0)
					{
						UE_LOGF(LogMetal, Warning, "    Signposts:");
						for (uint32_t SignPostIdx = 0; SignPostIdx < SignPosts->count(); ++SignPostIdx)
						{
							NS::String* Signpost = (NS::String*)SignPosts->object(SignPostIdx);
							UE_LOGF(LogMetal, Warning, "    - %ls", *NSStringToFString(Signpost));
						}
					}
				}
			}
		}

		if (bIgnored)
		{
			return;
		}
#if WITH_RHI_BREADCRUMBS
		DumpMetalActiveBreadcrumbs(CommandBuffer);
#endif

#if PLATFORM_IOS
		UE_LOGF(LogMetal, Warning, "Command Buffer Failed with %ls Error! Error Domain: %ls Code: %d Description %ls %ls %ls Underlying: %ls", ErrorType, *DomainString, Code, *ErrorString, *FailureString, *RecoveryString, *UnderlyingString);
		// The PLCrashReporter handler may not flush the log, so flush here while still off the signal path.
		GLog->Panic();
		FIOSPlatformMisc::GPUAssert();
#else
		UE_LOGF(LogMetal, Fatal, "Command Buffer Failed with %ls Error! Error Domain: %ls Code: %d Description %ls %ls %ls Underlying: %ls", ErrorType, *DomainString, Code, *ErrorString, *FailureString, *RecoveryString, *UnderlyingString);
#endif
	}
}

static __attribute__ ((optnone)) void MetalCommandBufferFailureInternal(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("Internal"), CommandBuffer);
}

static __attribute__ ((optnone)) void MetalCommandBufferFailureTimeout(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("Timeout"), CommandBuffer);
}

static __attribute__ ((optnone)) void MetalCommandBufferFailurePageFault(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("PageFault"), CommandBuffer);
}

static __attribute__ ((optnone)) void MetalCommandBufferFailureAccessRevoked(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("AccessRevoked"), CommandBuffer);
}

static __attribute__ ((optnone)) void MetalCommandBufferFailureNotPermitted(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("NotPermitted"), CommandBuffer);
}

static __attribute__ ((optnone)) void MetalCommandBufferFailureOutOfMemory(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("OutOfMemory"), CommandBuffer);
}

static __attribute__ ((optnone)) void MetalCommandBufferFailureInvalidResource(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	ReportMetalCommandBufferFailure(Error, TEXT("InvalidResource"), CommandBuffer);
}

static void HandleMetalCommandBufferError(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	MTL::CommandBufferError Code = (MTL::CommandBufferError)Error->code();
	switch(Code)
	{
		case MTL::CommandBufferErrorInternal:
			MetalCommandBufferFailureInternal(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorTimeout:
			MetalCommandBufferFailureTimeout(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorPageFault:
			MetalCommandBufferFailurePageFault(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorAccessRevoked:
			MetalCommandBufferFailureAccessRevoked(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorNotPermitted:
			MetalCommandBufferFailureNotPermitted(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorOutOfMemory:
			MetalCommandBufferFailureOutOfMemory(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorInvalidResource:
			MetalCommandBufferFailureInvalidResource(Error, CommandBuffer);
			break;
		case MTL::CommandBufferErrorNone:
			// No error
			break;
		default:
			ReportMetalCommandBufferFailure(Error, TEXT("Unknown"), CommandBuffer);
			break;
	}
}

void FMetalCommandQueueBase::HandleMetal4CommandQueueError(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	MTL4::CommandQueueError Code = (MTL4::CommandQueueError)Error->code();
	switch(Code)
	{
		case MTL4::CommandQueueErrorInternal:
			MetalCommandBufferFailureInternal(Error, CommandBuffer);
			break;
		case MTL4::CommandQueueErrorTimeout:
			MetalCommandBufferFailureTimeout(Error, CommandBuffer);
			break;
		case MTL4::CommandQueueErrorAccessRevoked:
			MetalCommandBufferFailureAccessRevoked(Error, CommandBuffer);
			break;
		case MTL4::CommandQueueErrorNotPermitted:
			MetalCommandBufferFailureNotPermitted(Error, CommandBuffer);
			break;
		case MTL4::CommandQueueErrorOutOfMemory:
			MetalCommandBufferFailureOutOfMemory(Error, CommandBuffer);
			break;
		case MTL4::CommandQueueErrorDeviceRemoved:
			MetalCommandBufferFailureAccessRevoked(Error, CommandBuffer);
			break;
		case MTL4::CommandQueueErrorNone:
			break;
		default:
			ReportMetalCommandBufferFailure(Error, TEXT("Unknown"), CommandBuffer);
			break;
	}
}

void FMetalCommandQueueBase::HandleMetalCommandBufferFailure(NS::Error* Error, FMetalCommandBuffer* CommandBuffer)
{
	if (Error->domain()->isEqualToString(NS::String::string("MTLCommandBufferErrorDomain", NS::UTF8StringEncoding)))
	{
		HandleMetalCommandBufferError(Error, CommandBuffer);
	}
	else
	{
		ReportMetalCommandBufferFailure(Error, TEXT("Unknown"), CommandBuffer, false);
	}
}

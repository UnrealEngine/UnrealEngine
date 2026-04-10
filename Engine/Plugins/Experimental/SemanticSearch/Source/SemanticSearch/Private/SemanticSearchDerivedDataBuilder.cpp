// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchDerivedDataBuilder.h"

#include "AssetProcessorManager.h"
#include "Containers/SharedString.h"
#include "HybridSearchIndex.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Containers/StringFwd.h"
#include "DerivedDataCache.h"
#include "Interfaces/IAssetProcessor.h"
#include "Interfaces/IQuantizedVectorIndex.h"
#include "Interfaces/IVectorIndex.h"
#include "Misc/Guid.h"
#include "Misc/ScopeRWLock.h"
#include "SemanticSearchModule.h"
#include "Serialization/MemoryHasher.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "String/Find.h"
#include "Misc/StringBuilder.h"

namespace UE::SemanticSearch::Private
{

DerivedData::FValueId GetEmbeddingDatachunkId()
{
	return DerivedData::FValueId::FromName(TEXT("EmbeddingData"));
}

DerivedData::FValueId GetCaptionDatachunkId()
{
	return DerivedData::FValueId::FromName(TEXT("CaptionData"));
}

DerivedData::FValueId GetQuantizedEmbeddingDatachunkId()
{
	return DerivedData::FValueId::FromName(TEXT("QuantizedEmbeddingData"));
}

void SerializeEmbedding(FEmbeddingDerivedData& Embedding, FArchive& Archive)
{
	Archive << Embedding.Embedding;
}

void SerializeQuantizedEmbedding(FQuantizedEmbeddingDerivedData& QuantizedEmbedding, FArchive& Archive)
{
	Archive << QuantizedEmbedding.QuantizedEmbedding;
}

void SerializeCaption(FCaptionDerivedData& Caption, FArchive& Archive)
{
	Archive << Caption.Caption;
	Archive << Caption.Keywords;
}

DerivedData::ECachePolicy GetCachePolicy()
{
	using namespace DerivedData;
	// We will need to revisit the non deterministic part of that if we are to cook the embedding data in a cook editor at some point.
	return ECachePolicy::Default | ECachePolicy::NonDeterministic;
}

TSharedPtr<FSemanticSearchBuildCacheTask> FSemanticSearchBuildCacheTask::Create(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor, DerivedData::FCacheKey&& InKey)
{
	return MakeShared<FSemanticSearchBuildCacheTask>(FAssetData(InAssetData), InAssetProcessor, MoveTemp(InKey));
}

TSharedPtr<FSemanticSearchBuildCacheTask> FSemanticSearchBuildCacheTask::Create(FAssetData&& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor, DerivedData::FCacheKey&& InKey)
{
	return MakeShared<FSemanticSearchBuildCacheTask>(MoveTemp(InAssetData), InAssetProcessor, MoveTemp(InKey));
}


FSemanticSearchBuildCacheTask::FSemanticSearchBuildCacheTask(FAssetData&& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor, DerivedData::FCacheKey&& InAssetKey)
	: DerivedData::FRequestOwner(DerivedData::EPriority::Low)
	, Asset(MakeShared<FAssetData>(MoveTemp(InAssetData)))
	, AssetProcessor(InAssetProcessor)
	, AssetKey(MoveTemp(InAssetKey))
	, DDCRequestName(FString::Format(TEXT("DDCSemanticSearch:%s"), {FStringFormatArg(Asset->GetObjectPathString())}))
{
}

void FSemanticSearchBuildCacheTask::GetEmbeddingData(TUniqueFunction<void(FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage)>&& InOnDataAvailable, bool bBuildOnMiss)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetEmbeddingData");
	{
		FReadScopeLock ReadLock(IsBuildingDerivedDataLock);
		QueuedEmbeddingRequests.Enqueue(MoveTemp(InOnDataAvailable));
		bool bPreviousValue = false;
		HasActiveEmbeddingRequest.compare_exchange_strong(bPreviousValue, true);
		if (bIsBuildingDerivedData || bPreviousValue)
		{
			return;
		}
	}

	using namespace DerivedData;

	FCacheGetChunkRequest Request;
	Request.Name = DDCRequestName;
	Request.Key = AssetKey;
	Request.Id = GetEmbeddingDatachunkId();
	Request.Policy = GetCachePolicy();

	FRequestBarrier Barrier(*this);
	GetCache().GetChunks({ Request }, *this, [this, bBuildOnMiss](FCacheGetChunkResponse&& Response) mutable
		{
			if (Response.Status == EStatus::Ok && Response.RawData.GetSize() > 0)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetEmbeddingData::DDCHit");
				FEmbeddingDerivedData Data;

				FMemoryReaderView Reader(Response.RawData.GetView(), true);
				SerializeEmbedding(Data, Reader);
				Response.RawData.Reset();

				BroadcastQueuedEmbeddingRequest(MoveTemp(Data), FString());
			}
			else if (Response.Status != EStatus::Canceled)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetEmbeddingData::DDCMiss");
				if (bBuildOnMiss)
				{
					this->BuildDerivedData();
				}
				else
				{
					BroadcastQueuedEmbeddingRequest(FEmbeddingDerivedData(), FString(TEXT("Not cached")));
				}
			}
			else
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetEmbeddingData::DDCCanceled");
				BroadcastQueuedEmbeddingRequest(FEmbeddingDerivedData(), FString(TEXT("The data request was cancelled")));
			}
		});
}

void FSemanticSearchBuildCacheTask::GetCaptionData(TUniqueFunction<void(FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)>&& InOnDataAvailable)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetCaptionData");
	{
		FReadScopeLock ReadLock(IsBuildingDerivedDataLock);
		QueuedCaptionRequests.Enqueue(MoveTemp(InOnDataAvailable));
		bool bPreviousValue = false;
		HasActiveCaptionRequest.compare_exchange_strong(bPreviousValue, true);
		if (bIsBuildingDerivedData || bPreviousValue)
		{
			return;
		}
	}

	using namespace DerivedData;
	FCacheGetChunkRequest Request;
	Request.Name = DDCRequestName;
	Request.Key = AssetKey;
	Request.Id = GetCaptionDatachunkId();
	Request.Policy = GetCachePolicy();

	FRequestBarrier Barrier(*this);
	GetCache().GetChunks({ Request }, *this, [this](FCacheGetChunkResponse&& Response) mutable
		{
			if (Response.Status == EStatus::Ok && Response.RawData.GetSize() > 0)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetCaptionData::DDCHit");
				FCaptionDerivedData Data;
				FMemoryReaderView Reader(Response.RawData.GetView(), true);
				SerializeCaption(Data, Reader);
				Response.RawData.Reset();

				BroadcastQueuedCaptionRequest(MoveTemp(Data), FString());
			}
			else if (Response.Status != EStatus::Canceled)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetCaptionData::DDCMiss");
				BuildDerivedData();
			}
			else
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetCaptionData::DDCCanceled");
				BroadcastQueuedCaptionRequest(FCaptionDerivedData(), FString(TEXT("The data request was cancelled")));
			}
		});
}

void FSemanticSearchBuildCacheTask::GetQuantizedEmbeddingData(
	const FIoHash& CodebookHash,
	TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)>&& InOnDataAvailable,
	bool bBuildOnMiss)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetQuantizedEmbeddingData");

	{
		QueuedQuantizedRequests.Enqueue(MoveTemp(InOnDataAvailable));
		bool bPreviousValue = false;
		HasActiveQuantizedRequest.compare_exchange_strong(bPreviousValue, true);
		if (bPreviousValue)
		{
			return;
		}
	}

	DerivedData::FCacheKey QuantizedKey = GenerateQuantizedCacheKey(AssetKey, CodebookHash);

	using namespace DerivedData;

	FCacheGetChunkRequest Request;
	Request.Name = DDCRequestName;
	Request.Key = QuantizedKey;
	Request.Id = GetQuantizedEmbeddingDatachunkId();
	Request.Policy = GetCachePolicy();

	FRequestBarrier Barrier(*this);
	GetCache().GetChunks({ Request }, *this,
		[this, CodebookHash, bBuildOnMiss](FCacheGetChunkResponse&& Response) mutable
		{
			if (Response.Status == EStatus::Ok && Response.RawData.GetSize() > 0)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetQuantizedEmbeddingData::DDCHit");
				FQuantizedEmbeddingDerivedData Data;
				FMemoryReaderView Reader(Response.RawData.GetView(), true);
				SerializeQuantizedEmbedding(Data, Reader);
				Response.RawData.Reset();
				BroadcastQueuedQuantizedRequest(MoveTemp(Data), FString());
			}
			else
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::GetQuantizedEmbeddingData::DDCMiss");
				BuildQuantizedDerivedData(CodebookHash, bBuildOnMiss);
			}
		});
}

void FSemanticSearchBuildCacheTask::CacheData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::CacheData");
	{
		FReadScopeLock ReadLock(IsBuildingDerivedDataLock);
		if (bIsBuildingDerivedData)
		{
			return;
		}
	}

	using namespace DerivedData;

	FCacheGetRequest Request;
	Request.Name = DDCRequestName;
	Request.Key = AssetKey;
	Request.Policy = GetCachePolicy() | ECachePolicy::SkipData;

	FRequestBarrier Barrier(*this);
	GetCache().Get({ Request }, *this, [this](FCacheGetResponse&& Response) mutable
		{
			if (Response.Status != EStatus::Ok && Response.Status != EStatus::Canceled)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::CachedData::DDCMiss");
				BuildDerivedData();
			}
		});
}

DerivedData::FCacheKey FSemanticSearchBuildCacheTask::GenerateCacheKey(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor)
{
	constexpr FGuid SemanticSearchDerivedDataGuid(0x538A7DB0, 0x80304195, 0x84016942, 0xD8879E0A);
	FMemoryHasherBlake3 HashWriter;

	// The Hasher won't modify the value
	HashWriter << const_cast<FGuid&>(SemanticSearchDerivedDataGuid);
	if (!InAssetProcessor->GenerateAssetHash(InAssetData, HashWriter))
	{
		// Invalid Key Generation
		return DerivedData::FCacheKey{};
	}

	// Todo we need to make the embedding provider part of the key

	DerivedData::FCacheKey CacheKey;
	CacheKey.Hash = HashWriter.Finalize();
	CacheKey.Bucket = GetCacheKeyBucket(InAssetProcessor);
	return CacheKey;
}

DerivedData::FCacheKey FSemanticSearchBuildCacheTask::GenerateQuantizedCacheKey(
	const DerivedData::FCacheKey& BaseCacheKey, const FIoHash& CodebookHash)
{
	FMemoryHasherBlake3 HashWriter;

	// Combine base key hash with codebook hash
	FIoHash BaseHash = BaseCacheKey.Hash;
	HashWriter << BaseHash;
	FIoHash MutableCodebookHash = CodebookHash;
	HashWriter << MutableCodebookHash;

	DerivedData::FCacheKey QuantizedKey;
	QuantizedKey.Hash = HashWriter.Finalize();
	QuantizedKey.Bucket = BaseCacheKey.Bucket;
	return QuantizedKey;
}

DerivedData::FCacheBucket FSemanticSearchBuildCacheTask::GetCacheKeyBucket(const TSharedRef<IAssetProcessor>& InAssetProcessor)
{
	TStringBuilder<256> Builder;
	Builder.Append(TEXTVIEW("SemanticSearch"));
	Builder.Append(InAssetProcessor->GetProcessSubBucketName());
	return DerivedData::FCacheBucket(FStringView(Builder));
}


void FSemanticSearchBuildCacheTask::BuildDerivedData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BuildDerivedData");
	{
		FWriteScopeLock WriteLock(IsBuildingDerivedDataLock);
		if (bIsBuildingDerivedData)
		{
			return;
		}

		bIsBuildingDerivedData = true;
	}

	AssetProcessor->GenerateCaptionRequest(Asset, false, *this, [this](bool bHasGeneratedRequest, FCaptionRequest&& CaptionRequest, FString&& ErrorMessage)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BuildDerivedData::CaptionRequestReady");
			if (bHasGeneratedRequest)
			{
				if (TSharedPtr<IEmbeddingProvider> EmbeddingProvider = FSemanticSearchModule::Get().GetEmbeddingProvider())
				{
					EmbeddingProvider->GenerateCaptionAsync(MoveTemp(CaptionRequest), [this, EmbeddingProvider](FCaptionResponse&& Caption)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BuildDerivedData::CaptionResponseReceived");
							if (Caption.ErrorMessage.IsEmpty())
							{
								FString CaptionString = Caption.Caption;
								EmbeddingProvider->GenerateEmbeddingAsync(CaptionString, [this, UsedCaption = MoveTemp(Caption)](FEmbeddingResponse&& Embedding) mutable
									{
										TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BuildDerivedData::EmbeddingResponseReceived");
										if (Embedding.ErrorMessage.IsEmpty())
										{
											FCaptionDerivedData CaptionDerivedData;
											CaptionDerivedData.Caption = MoveTemp(UsedCaption.Caption);
											CaptionDerivedData.Keywords = MoveTemp(UsedCaption.Keywords);
											FEmbeddingDerivedData EmbeddingDerivedData;
											EmbeddingDerivedData.Embedding = Embedding.Embedding;

											if (AssetKey == GenerateCacheKey(*Asset, AssetProcessor))
											{
												using namespace DerivedData;

												FCacheRecordBuilder RecordBuilder(AssetKey);

												// Save the caption and keywords
												{
													TArray<uint8> Buffer;
													FMemoryWriter Writer(Buffer);
													SerializeCaption(CaptionDerivedData, Writer);
													RecordBuilder.AddValue(GetCaptionDatachunkId(), MakeSharedBufferFromArray(MoveTemp(Buffer)));
												}

												// Save the embeddings
												{
													TArray<uint8> Buffer;
													FMemoryWriter Writer(Buffer);
													SerializeEmbedding(EmbeddingDerivedData, Writer);
													RecordBuilder.AddValue(GetEmbeddingDatachunkId(), MakeSharedBufferFromArray(MoveTemp(Buffer)));
												}

												DerivedData::FCachePutRequest PutRequest{ DDCRequestName, RecordBuilder.Build(), GetCachePolicy() | ECachePolicy::SkipData };

												DerivedData::GetCache().Put(
													{ PutRequest },
													*this,
													[AssetPtr = Asset](DerivedData::FCachePutResponse&& Response)
													{
														TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BuildDerivedData::DDCPutResponse");
														if (Response.Status == EStatus::Ok)
														{
															UE_LOGF(LogSemanticSearch, Log, "Successfully stored semantic data in DDC for: %ls", *AssetPtr->GetObjectPathString());
														}
														else
														{
															UE_LOGF(LogSemanticSearch, Warning, "Failed to store data in DDC for: %ls (%ls)", *AssetPtr->GetObjectPathString(), *WriteToString<256>(Response.Status));
														}
													});

												BroadcastQueuedRequests(MoveTemp(EmbeddingDerivedData), MoveTemp(CaptionDerivedData), FString());
											}
											else
											{
												UE_LOGF(LogSemanticSearch, Log, "Data used to generate the semantic data changed while building it for: %ls, Result won't be saved to DDC since they might be inaccurate", *Asset->GetObjectPathString());
												BroadcastQueuedRequests(MoveTemp(EmbeddingDerivedData), MoveTemp(CaptionDerivedData), FString());
											}
										}
										else
										{
											// Consider passing the caption data?
											BroadcastQueuedRequests({}, {}, MoveTemp(Embedding.ErrorMessage));
										}

									}, this);
							}
							else
							{
								BroadcastQueuedRequests({}, {}, MoveTemp(Caption.ErrorMessage));
							}
						}, this);
				}
				else
				{
					BroadcastQueuedRequests({}, {}, FString(TEXT("No Embedding provider is active")));
				}
			}
			else
			{
				BroadcastQueuedRequests({}, {}, MoveTemp(ErrorMessage));
			}
		});
}


TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> FSemanticSearchBuildCacheTask::NoLock_GetEmbeddingRequest()
{
	TArray<TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)>, TInlineAllocator<4>> Callbacks;
	bool bPreviousValue = true;
	HasActiveEmbeddingRequest.compare_exchange_strong(bPreviousValue, false);
	if (bPreviousValue)
	{
		TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> Callback;
		while (QueuedEmbeddingRequests.Dequeue(Callback))
		{
			Callbacks.Add(MoveTemp(Callback));
		}
	}

	if (Callbacks.IsEmpty())
	{
		return {};
	}

	return [Callbacks = MoveTemp(Callbacks)](FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage) mutable
	{
		FEmbeddingDerivedData CopiedEmbeddingData;
		FEmbeddingDerivedData* EmbeddingDataToUse = &EmbeddingData;
		FString CopiedErrorMessage;
		FString* ErrorMessageToUse = &ErrorMessage;
		int32 Count = 0;

		for (TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)>& Callback : Callbacks)
		{
			++Count;
			if (Callback)
			{
				bool bSwapCurrentToCopied = Count < Callbacks.Num();
				if (bSwapCurrentToCopied)
				{
					CopiedEmbeddingData = *EmbeddingDataToUse;
					CopiedErrorMessage = *ErrorMessageToUse;
				}

				Callback(MoveTemp(*EmbeddingDataToUse), MoveTemp(*ErrorMessageToUse));

				if (bSwapCurrentToCopied)
				{
					EmbeddingDataToUse = &CopiedEmbeddingData;
					ErrorMessageToUse = &CopiedErrorMessage;
				}
				else
				{
					break;
				}
			}
		}
	};
}

TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> FSemanticSearchBuildCacheTask::NoLock_GetCaptionRequests()
{
	TArray<TUniqueFunction<void(FCaptionDerivedData&&, FString&&)>, TInlineAllocator<4>> Callbacks;
	bool bPreviousValue = true;
	HasActiveCaptionRequest.compare_exchange_strong(bPreviousValue, false);
	if (bPreviousValue)
	{
		TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> Callback;
		while (QueuedCaptionRequests.Dequeue(Callback))
		{
			Callbacks.Add(MoveTemp(Callback));
		}
	}

	if (Callbacks.IsEmpty())
	{
		return {};
	}

	return [Callbacks = MoveTemp(Callbacks)](FCaptionDerivedData&& CaptionData, FString&& ErrorMessage) mutable
	{
		FCaptionDerivedData CopiedCaptionData;
		FCaptionDerivedData* CaptionDataToUse = &CaptionData;
		FString CopiedErrorMessage;
		FString* ErrorMessageToUse = &ErrorMessage;
		int32 Count = 0;

		for (TUniqueFunction<void(FCaptionDerivedData&&, FString&&)>& Callback : Callbacks)
		{
			++Count;
			if (Callback)
			{
				bool bSwapCurrentToCopied = Count < Callbacks.Num();
				if (bSwapCurrentToCopied)
				{
					CopiedCaptionData = *CaptionDataToUse;
					CopiedErrorMessage = *ErrorMessageToUse;
				}

				Callback(MoveTemp(*CaptionDataToUse), MoveTemp(*ErrorMessageToUse));

				if (bSwapCurrentToCopied)
				{
					CaptionDataToUse = &CopiedCaptionData;
					ErrorMessageToUse = &CopiedErrorMessage;
				}
				else
				{
					break;
				}
			}
		}
	};
}

void FSemanticSearchBuildCacheTask::BroadcastQueuedEmbeddingRequest(FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastEmbeddingRequest");
	TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> EmbeddingCallback;
	{
		FWriteScopeLock WriteLock(IsBuildingDerivedDataLock);
		EmbeddingCallback = NoLock_GetEmbeddingRequest();
	}

	if (EmbeddingCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastEmbeddingRequest::Dispatch");
		EmbeddingCallback(MoveTemp(EmbeddingData), MoveTemp(ErrorMessage));
	}
}

void FSemanticSearchBuildCacheTask::BroadcastQueuedCaptionRequest(FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastCaptionRequest");
	TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> CaptionCallback;
	{
		FWriteScopeLock WriteLock(IsBuildingDerivedDataLock);
		CaptionCallback = NoLock_GetCaptionRequests();
	}

	if (CaptionCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastCaptionRequest::Dispatch");
		CaptionCallback(MoveTemp(CaptionData), MoveTemp(ErrorMessage));
	}
}

void FSemanticSearchBuildCacheTask::BroadcastQueuedRequests(FEmbeddingDerivedData&& EmbeddingData, FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastAllRequests");
	TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> EmbeddingCallback;
	TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> CaptionCallback;

	{
		FWriteScopeLock WriteLock(IsBuildingDerivedDataLock);
		bIsBuildingDerivedData = false;
		EmbeddingCallback = NoLock_GetEmbeddingRequest();
		CaptionCallback = NoLock_GetCaptionRequests();
	}

	if (EmbeddingCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastAllRequests::DispatchEmbedding");
		// Copy the error message if it will also be needed by CaptionCallback
		FString EmbeddingErrorMessage = CaptionCallback ? ErrorMessage : MoveTemp(ErrorMessage);
		EmbeddingCallback(MoveTemp(EmbeddingData), MoveTemp(EmbeddingErrorMessage));
	}

	if (CaptionCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastAllRequests::DispatchCaption");
		CaptionCallback(MoveTemp(CaptionData), MoveTemp(ErrorMessage));
	}
}

TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)> FSemanticSearchBuildCacheTask::NoLock_GetQuantizedRequests()
{
	TArray<TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)>, TInlineAllocator<4>> Callbacks;
	bool bPreviousValue = true;
	HasActiveQuantizedRequest.compare_exchange_strong(bPreviousValue, false);
	if (bPreviousValue)
	{
		TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)> Callback;
		while (QueuedQuantizedRequests.Dequeue(Callback))
		{
			Callbacks.Add(MoveTemp(Callback));
		}
	}

	if (Callbacks.IsEmpty())
	{
		return {};
	}

	return [Callbacks = MoveTemp(Callbacks)](FQuantizedEmbeddingDerivedData&& Data, FString&& ErrorMessage) mutable
	{
		FQuantizedEmbeddingDerivedData CopiedData;
		FQuantizedEmbeddingDerivedData* DataToUse = &Data;
		FString CopiedErrorMessage;
		FString* ErrorMessageToUse = &ErrorMessage;
		int32 Count = 0;

		for (TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)>& Callback : Callbacks)
		{
			++Count;
			if (Callback)
			{
				bool bSwapCurrentToCopied = Count < Callbacks.Num();
				if (bSwapCurrentToCopied)
				{
					CopiedData = *DataToUse;
					CopiedErrorMessage = *ErrorMessageToUse;
				}

				Callback(MoveTemp(*DataToUse), MoveTemp(*ErrorMessageToUse));

				if (bSwapCurrentToCopied)
				{
					DataToUse = &CopiedData;
					ErrorMessageToUse = &CopiedErrorMessage;
				}
				else
				{
					break;
				}
			}
		}
	};
}

void FSemanticSearchBuildCacheTask::BroadcastQueuedQuantizedRequest(FQuantizedEmbeddingDerivedData&& QuantizedData, FString&& ErrorMessage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BroadcastQuantizedRequest");
	TUniqueFunction<void(FQuantizedEmbeddingDerivedData&&, FString&&)> QuantizedCallback = NoLock_GetQuantizedRequests();

	if (QuantizedCallback)
	{
		QuantizedCallback(MoveTemp(QuantizedData), MoveTemp(ErrorMessage));
	}
}

void FSemanticSearchBuildCacheTask::BuildQuantizedDerivedData(const FIoHash& CodebookHash, bool bBuildOnMiss)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("SemanticSearch::BuildQuantizedDerivedData");

	// Get the float embedding (DDC hit in most cases, or triggers full BuildDerivedData if bBuildOnMiss)
	GetEmbeddingData([this, CodebookHash](FEmbeddingDerivedData&& EmbeddingData, FString&& Error)
		{
			if (!Error.IsEmpty() || EmbeddingData.Embedding.IsEmpty())
			{
				BroadcastQueuedQuantizedRequest(FQuantizedEmbeddingDerivedData(), MoveTemp(Error));
				return;
			}

			// Quantize using active index
			TSharedPtr<IVectorIndex> VectorIndex = FHybridSearchIndex::Get().GetVectorIndex();
			if (!VectorIndex || !VectorIndex->SupportsQuantization() || !VectorIndex->IsTrained())
			{
				BroadcastQueuedQuantizedRequest(FQuantizedEmbeddingDerivedData(), FString(TEXT("No trained quantized index")));
				return;
			}

			auto* QuantizedIdx = static_cast<IQuantizedVectorIndex*>(VectorIndex.Get());
			FQuantizedEmbeddingDerivedData QuantizedData;
			QuantizedData.QuantizedEmbedding = QuantizedIdx->Quantize(EmbeddingData.Embedding);

			// Write to DDC
			using namespace DerivedData;
			FCacheKey QuantizedKey = GenerateQuantizedCacheKey(AssetKey, CodebookHash);
			FCacheRecordBuilder RecordBuilder(QuantizedKey);
			TArray<uint8> Buffer;
			FMemoryWriter Writer(Buffer);
			SerializeQuantizedEmbedding(QuantizedData, Writer);
			RecordBuilder.AddValue(GetQuantizedEmbeddingDatachunkId(), MakeSharedBufferFromArray(MoveTemp(Buffer)));

			FCachePutRequest PutRequest{ DDCRequestName, RecordBuilder.Build(), GetCachePolicy() | ECachePolicy::SkipData };
			GetCache().Put({ PutRequest }, *this,
				[AssetPtr = Asset](FCachePutResponse&& Response)
				{
					if (Response.Status != DerivedData::EStatus::Ok)
					{
						UE_LOGF(LogSemanticSearch, Warning, "Failed to store quantized codes in DDC for: %ls", *AssetPtr->GetObjectPathString());
					}
				});

			BroadcastQueuedQuantizedRequest(MoveTemp(QuantizedData), FString());
		}, bBuildOnMiss);
}

}

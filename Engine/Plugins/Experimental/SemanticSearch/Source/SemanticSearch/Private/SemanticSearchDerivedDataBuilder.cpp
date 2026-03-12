// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchDerivedDataBuilder.h"

#include "Containers/SharedString.h"
#include "DerivedDataCache.h"
#include "Interfaces/IAssetProcessor.h"
#include "Misc/Guid.h"
#include "Misc/ScopeRWLock.h"
#include "SemanticSearchModule.h"
#include "Serialization/MemoryHasher.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "String/Find.h"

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

void SerializeEmbedding(FEmbeddingDerivedData& Embedding, FArchive& Archive)
{
	Archive << Embedding.Embedding;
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

FSemanticSearchBuildCacheTask::FSemanticSearchBuildCacheTask(const FAssetData& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor)
	: DerivedData::FRequestOwner(DerivedData::EPriority::Low)
	, Asset(MakeShared<FAssetData>(InAssetData))
	, AssetProcessor(InAssetProcessor)
	, AssetKey(GenerateCacheKey())
{
}

FSemanticSearchBuildCacheTask::FSemanticSearchBuildCacheTask(FAssetData&& InAssetData, const TSharedRef<IAssetProcessor>& InAssetProcessor)
	: DerivedData::FRequestOwner(DerivedData::EPriority::Low)
	, Asset(MakeShared<FAssetData>(MoveTemp(InAssetData)))
	, AssetProcessor(InAssetProcessor)
	, AssetKey(GenerateCacheKey())
{
}

void FSemanticSearchBuildCacheTask::GetEmbeddingData(TUniqueFunction<void(FEmbeddingDerivedData&& EmbeddingData, FString&& ErrorMessage)>&& InOnDataAvailable)
{
	{
		FReadScopeLock ReadLock(IsBuildingDerivedDataLock);
		if (bIsBuildingDerivedData)
		{
			QueuedEmbeddingRequests.Enqueue(MoveTemp(InOnDataAvailable));
			return;
		}
	}

	using namespace DerivedData;

	FCacheGetChunkRequest Request;
	Request.Key = AssetKey;
	Request.Id = GetEmbeddingDatachunkId();
	Request.Policy = GetCachePolicy();

	GetCache().GetChunks({ Request }, *this, [OnDataAvailable = MoveTemp(InOnDataAvailable), this](FCacheGetChunkResponse&& Response) mutable
		{
			if (Response.Status == EStatus::Ok && Response.RawData.GetSize() > 0)
			{
				FEmbeddingDerivedData Data;
				
				FMemoryReaderView Reader(Response.RawData.GetView(), true);
				SerializeEmbedding(Data, Reader);
				Response.RawData.Reset();
				
				OnDataAvailable(MoveTemp(Data), FString());
			}
			else if (Response.Status != EStatus::Canceled)
			{
				QueuedEmbeddingRequests.Enqueue(MoveTemp(OnDataAvailable));
				this->BuildDerivedData();
			}
			else
			{
				// Something canceled the request
				OnDataAvailable(FEmbeddingDerivedData(), FString(TEXT("The data request was cancelled")));
			}
		});
}

void FSemanticSearchBuildCacheTask::GetCaptionData(TUniqueFunction<void(FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)>&& InOnDataAvailable)
{
	{
		FReadScopeLock ReadLock(IsBuildingDerivedDataLock);
		if (bIsBuildingDerivedData)
		{
			QueuedCaptionRequests.Enqueue(MoveTemp(InOnDataAvailable));
			return;
		}
	}

	using namespace DerivedData;
	FCacheGetChunkRequest Request;
	Request.Key = AssetKey;
	Request.Id = GetCaptionDatachunkId();
	Request.Policy = GetCachePolicy();

	GetCache().GetChunks({ Request }, *this, [OnDataAvailable = MoveTemp(InOnDataAvailable), this](FCacheGetChunkResponse&& Response) mutable
		{
			if (Response.Status == EStatus::Ok && Response.RawData.GetSize() > 0)
			{
				FCaptionDerivedData Data;
				FMemoryReaderView Reader(Response.RawData.GetView(), true);
				SerializeCaption(Data, Reader);
				Response.RawData.Reset();

				OnDataAvailable(MoveTemp(Data), FString());
			}
			else if (Response.Status != EStatus::Canceled)
			{
				QueuedCaptionRequests.Enqueue(MoveTemp(OnDataAvailable));
				BuildDerivedData();
			}
			else
			{
				// Something canceled the request
				OnDataAvailable(FCaptionDerivedData(), FString(TEXT("The data request was cancelled")));
			}
		});
}

DerivedData::FCacheKey FSemanticSearchBuildCacheTask::GenerateCacheKey() const
{
	static FGuid SemanticSearchDerivedDataGuid(TEXT("A3D4A6CE-B6C0-4E41-ABC5-B4C2999D0095"));
	FMemoryHasherBlake3 HashWriter;
	HashWriter << SemanticSearchDerivedDataGuid;
	if (!AssetProcessor->GenerateAssetHash(*Asset, HashWriter))
	{
		// Invalid Key Generation
		return DerivedData::FCacheKey{};
	}

	// Todo we need to make the embedding provider part of the key

	DerivedData::FCacheKey CacheKey;
	CacheKey.Hash = HashWriter.Finalize();
	CacheKey.Bucket = DerivedData::FCacheBucket(TEXT("SemanticSearch"));
	return CacheKey;
}

void FSemanticSearchBuildCacheTask::BuildDerivedData()
{
	{
		FWriteScopeLock WriteLock(IsBuildingDerivedDataLock);
		bIsBuildingDerivedData = true;
	}

	AssetProcessor->GenerateCaptionRequest(Asset, false, *this, [this](bool bHasGeneratedRequest, FCaptionRequest&& CaptionRequest, FString&& ErrorMessage)
		{
			if (bHasGeneratedRequest)
			{
				if (TSharedPtr<IEmbeddingProvider> EmbeddingProvider = FSemanticSearchModule::Get().GetRegisteredEmbeddingProvider())
				{
					EmbeddingProvider->GenerateCaptionAsync(MoveTemp(CaptionRequest), [this, EmbeddingProvider](FCaptionResponse&& Caption)
						{
							if (Caption.ErrorMessage.IsEmpty())
							{
								FString CaptionString = Caption.Caption;
								EmbeddingProvider->GenerateEmbeddingAsync(CaptionString, [this, UsedCaption = MoveTemp(Caption)](FEmbeddingResponse&& Embedding) mutable
									{
										if (Embedding.ErrorMessage.IsEmpty())
										{
											FCaptionDerivedData CaptionDerivedData;
											CaptionDerivedData.Caption = MoveTemp(UsedCaption.Caption);
											CaptionDerivedData.Keywords = MoveTemp(UsedCaption.Keywords);
											FEmbeddingDerivedData EmbeddingDerivedData;
											EmbeddingDerivedData.Embedding = Embedding.Embedding;

											if (AssetKey == GenerateCacheKey())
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

												DerivedData::FCachePutRequest PutRequest{ FSharedString(FString::Format(TEXT("%s SemanticSearchData"), {FStringFormatArg(Asset->GetObjectPathString())})), RecordBuilder.Build(), GetCachePolicy() | ECachePolicy::SkipData };


												DerivedData::GetCache().Put(
													{ PutRequest },
													*this,
													[AssetPtr = Asset](DerivedData::FCachePutResponse&& Response)
													{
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


void FSemanticSearchBuildCacheTask::BroadcastQueuedRequests(FEmbeddingDerivedData&& EmbeddingData, FCaptionDerivedData&& CaptionData, FString&& ErrorMessage)
{
	TArray<TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)>, TInlineAllocator<4>> EmbeddingRequests;
	TArray<TUniqueFunction<void(FCaptionDerivedData&&, FString&&)>, TInlineAllocator<4>> CaptionRequests;

	{
		FWriteScopeLock WriteLock(IsBuildingDerivedDataLock);
		bIsBuildingDerivedData = false;

		// Grab Embedding Requests
		{
			TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)> Callback;
			while (QueuedEmbeddingRequests.Dequeue(Callback))
			{
				EmbeddingRequests.Add(MoveTemp(Callback));
			}
		}


		// Grab Caption Request
		{
			TUniqueFunction<void(FCaptionDerivedData&&, FString&&)> Callback;
			while (QueuedCaptionRequests.Dequeue(Callback))
			{
				CaptionRequests.Add(MoveTemp(Callback));
			}
		}
	}


	FString CopiedErrorMessage;
	FString* ErrorMessageToUse = &ErrorMessage;

	// Broadcast Embedding Requests
	{
		FEmbeddingDerivedData CopiedEmbeddingData;
		FEmbeddingDerivedData* EmbeddingDataToUse = &EmbeddingData;
		int32 Count = 0;

		for (TUniqueFunction<void(FEmbeddingDerivedData&&, FString&&)>& Callback : EmbeddingRequests)
		{
			++Count;
			if (Callback)
			{
				bool bSwapCurrentToCopied = false;
				if (Count < EmbeddingRequests.Num())
				{
					bSwapCurrentToCopied = true;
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
	}

	// Broadcast Caption Request
	{
		FCaptionDerivedData CopiedCaptionData;
		FCaptionDerivedData* CaptionDataToUse = &CaptionData;
		int32 Count = 0;

		for (TUniqueFunction<void(FCaptionDerivedData&&, FString&&)>& Callback : CaptionRequests)
		{
			++Count;
			if (Callback)
			{
				bool bSwapCurrentToCopied = false;
				if (Count < CaptionRequests.Num())
				{
					bSwapCurrentToCopied = true;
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
	}
}

}

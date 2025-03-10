// Copyright Epic Games, Inc. All Rights Reserved.
#include "JsonDomBuilder.h"
#include "Misc/ScopeLock.h"
#include "Cloud/MetaHumanTextureSynthesisServiceRequest.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ImageUtils.h"
#include "Logging/StructuredLog.h"
#include "Async/Async.h"

#include "DerivedDataCacheInterface.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheModule.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValueId.h"
#include "Settings/EditorProjectSettings.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanTextureSynthesisRequest, Log, All)

namespace UE::MetaHuman
{
	class FRequestContext : public FRequestContextBase
	{
	public:
		TSharedPtr<FHighFrequencyData> HighFrequencyData;
		ESynthesisedTextureType MapType = ESynthesisedTextureType::Basecolor;
		int32 HighFrequencyIndex = 0;
		int32 MapId = 0;
		int32 RequestedResolution = 1024;
		int32 TotalTextureCount = 0;

		FRequestContext() = default;
		FRequestContext(const FRequestContext& Rhs)
			: MapType(Rhs.MapType),
			HighFrequencyIndex(Rhs.HighFrequencyIndex),
			MapId(Rhs.MapId),
			RequestedResolution(Rhs.RequestedResolution),
			TotalTextureCount(Rhs.TotalTextureCount)
		{
		}
		~FRequestContext() = default;
	};

	struct FTextureSynthesisServiceRequest::FImpl
	{
		FTextureSynthesisRequestParams TextureSynthesisRequestParams;
		int32 CompletedRequestCount = 0;
		TAtomic<bool> bHasFailure = false;
	};

	TSharedRef<FTextureSynthesisServiceRequest> FTextureSynthesisServiceRequest::CreateRequest(const FTextureSynthesisRequestParams& Params)
	{
		TSharedRef<FTextureSynthesisServiceRequest> Client = MakeShared<FTextureSynthesisServiceRequest>();
		Client->Impl = MakePimpl<FImpl>();
		Client->Impl->TextureSynthesisRequestParams = Params;
		return Client;
	}

	// If any of the texture syntheis data we cache (DDC) changes in such a way as to invalidate old cache data this needs to be updated
	#define TEXTURE_SYNTHESIS_DERIVEDDATA_VER TEXT("af10ebc0aba1454d8d179ebc1afa23ba")
	FString FTextureSynthesisServiceRequest::GetCacheKey(int32 HighFrequency, ESynthesisedTextureType Type, int32 Resolution) const
	{
		// if the data format provided by the TS service changes this version 
		// must also change in order to invalidate older DDC TS content
		return FString::Format(TEXT("UEMHCTS_{0}_{1}{2}{3}"),
			{ 
				TEXTURE_SYNTHESIS_DERIVEDDATA_VER,
				HighFrequency, static_cast<int32>(Type), Resolution>>10u
			});
	}

	void FTextureSynthesisServiceRequest::TryHighFrequencyTextureCache(TConstArrayView<ESynthesisedTextureType> TextureTypesToRequest,
		TArray<ESynthesisedTextureType>& OutUncachedTextures, TSharedRef<FHighFrequencyData> InOutHighFrequencyData)
	{
		if (!CacheAvailable())
		{
			OutUncachedTextures = TextureTypesToRequest;
		}
		else
		{
			OutUncachedTextures.Reserve(TextureTypesToRequest.Num());
			for (const ESynthesisedTextureType Type : TextureTypesToRequest)
			{
				const FString CacheKeyString = GetCacheKey(Impl->TextureSynthesisRequestParams.HighFrequency, Type, Impl->TextureSynthesisRequestParams.Resolution);
				FSharedBuffer HighFrequencyDataBuffer = TryCacheFetch(CacheKeyString);
				if (!HighFrequencyDataBuffer.IsNull())
				{
					// in the cache, use it as is
					TArray<uint8>& Data = InOutHighFrequencyData->Get(Type);
					Data.SetNumUninitialized(HighFrequencyDataBuffer.GetSize());
					FMemory::Memcpy(Data.GetData(), HighFrequencyDataBuffer.GetData(), HighFrequencyDataBuffer.GetSize());
					MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(static_cast<float>(Type) / TextureTypesToRequest.Num());
				}
				else
				{
					OutUncachedTextures.Add(Type);
				}
			}
		}
	}

	void FTextureSynthesisServiceRequest::UpdateHighFrequencyTextureCacheAsync(FRequestContextBasePtr Context)
	{	
		FRequestContext* RequestDetails = reinterpret_cast<FRequestContext*>(Context.Get());
		const FString CacheKeyString = GetCacheKey(Impl->TextureSynthesisRequestParams.HighFrequency, RequestDetails->MapType, Impl->TextureSynthesisRequestParams.Resolution);
		TConstArrayView<uint8> Data = (*RequestDetails->HighFrequencyData)[RequestDetails->MapType];
		check(Data.Num());
		const FSharedBuffer SharedBuffer = FSharedBuffer::Clone(Data.GetData(), Data.Num());
		UpdateCacheAsync(CacheKeyString, FSharedString(TEXT("MetaHumanTextureSynthesis")), SharedBuffer);
	}

	void FTextureSynthesisServiceRequest::RequestSynthesisAsync(TConstArrayView<ESynthesisedTextureType> TextureTypesToRequest)
	{
		check(TextureTypesToRequest.Num());
		TSharedRef<FHighFrequencyData> HighFrequencyData = MakeShared<FHighFrequencyData>();

		// since we might not use all the type slots we initialise to a known empty state first
		for (ESynthesisedTextureType Type : TEnumRange<ESynthesisedTextureType>())
		{
			TArray<uint8>& Data = HighFrequencyData->Get(Type);
			// probably not really needed...?
			Data.SetNumUninitialized(0);
		}

		TArray<ESynthesisedTextureType> UncachedTexturesToRequest;
		// check if the cache contains some or all of the textures we will need and fetch the ones that are missing
		TryHighFrequencyTextureCache(TextureTypesToRequest, UncachedTexturesToRequest, HighFrequencyData);
		if (UncachedTexturesToRequest.Num()==0)
		{
			// everything we needed was in the cache
			FTextureSynthesisResponse Response(HighFrequencyData);
			TextureSynthesisRequestCompleteDelegate.ExecuteIfBound(Response);
			// done
		}
		else
		{
			for (const ESynthesisedTextureType Type : UncachedTexturesToRequest)
			{
				TSharedRef<FRequestContext> Request = MakeShared<FRequestContext>();
				Request->HighFrequencyData = HighFrequencyData;
				Request->MapType = Type;
				switch (Type)
				{
				case ESynthesisedTextureType::Basecolor_Animated_CM1:
				case ESynthesisedTextureType::Basecolor_Animated_CM2:
				case ESynthesisedTextureType::Basecolor_Animated_CM3:
					Request->MapId = static_cast<int32>(Type);
					break;
				case ESynthesisedTextureType::Normal_Animated_WM1:
				case ESynthesisedTextureType::Normal_Animated_WM2:
				case ESynthesisedTextureType::Normal_Animated_WM3:
					Request->MapId = (static_cast<int32>(Type) - static_cast<int32>(ESynthesisedTextureType::Normal));
					break;
				case ESynthesisedTextureType::Normal:
				case ESynthesisedTextureType::Basecolor:
				case ESynthesisedTextureType::Cavity:
				default:
					Request->MapId = 0;
					break;
				}
				Request->HighFrequencyIndex = Impl->TextureSynthesisRequestParams.HighFrequency;
				Request->RequestedResolution = Impl->TextureSynthesisRequestParams.Resolution;
				Request->TotalTextureCount = UncachedTexturesToRequest.Num();
				ExecuteRequestAsync(Request);
			}
		}
	}

	bool FTextureSynthesisServiceRequest::DoBuildRequest(TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context)
	{
		check(Context.IsValid());
		FRequestContext* RequestDetails = reinterpret_cast<FRequestContext*>(Context.Get());
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();

		FString RequestUrl = Settings->TextureSynthesisServiceUrl + "/v1/highFrequencyIds/" + FString::FromInt(RequestDetails->HighFrequencyIndex) + "/maps/" + FString::FromInt(RequestDetails->MapId) + "/textureTypes/";
		bool bSupportedTextureType = true;
		switch (RequestDetails->MapType)
		{
		case ESynthesisedTextureType::Cavity:
			RequestUrl += "cavity";
			break;
		case ESynthesisedTextureType::Normal:
		case ESynthesisedTextureType::Normal_Animated_WM1:
		case ESynthesisedTextureType::Normal_Animated_WM2:
		case ESynthesisedTextureType::Normal_Animated_WM3:
			RequestUrl += "normal";
			break;
		case ESynthesisedTextureType::Basecolor:
		case ESynthesisedTextureType::Basecolor_Animated_CM1:
		case ESynthesisedTextureType::Basecolor_Animated_CM2:
		case ESynthesisedTextureType::Basecolor_Animated_CM3:
			RequestUrl += "albedo";
			break;
		default:
			bSupportedTextureType = false;
			break;
		}
		check(bSupportedTextureType);

		RequestUrl += "/resolutions/" + FString::FromInt(RequestDetails->RequestedResolution >> 10u) + "k";
		HttpRequest->SetURL(RequestUrl);
		HttpRequest->SetVerb("GET");
		HttpRequest->SetHeader("Content-Type", TEXT("application/json"));
		HttpRequest->SetHeader("Accept-Encoding", TEXT("gzip"));

		return true;
	}

	void FTextureSynthesisServiceRequest::OnRequestFailed(EMetaHumanServiceRequestResult Result, FRequestContextBasePtr Context)
	{
		FRequestContext* RequestDetails = reinterpret_cast<FRequestContext*>(Context.Get());
		++Impl->CompletedRequestCount;
		bool bHasFailure = false;
		if (Impl->bHasFailure.CompareExchange(bHasFailure, true))
		{
			// only invoke this once - subsequent failures (and successes) are quieted
			FMetaHumanServiceRequestBase::OnRequestFailed(Result, Context);
		}
	}

	void FTextureSynthesisServiceRequest::OnRequestCompleted(const TArray<uint8>& Content, FRequestContextBasePtr Context)
	{
		FRequestContext* RequestDetails = reinterpret_cast<FRequestContext*>(Context.Get());
		{
			TArray<uint8>& Data = RequestDetails->HighFrequencyData->Get(RequestDetails->MapType);
			Data = Content;
			if ( Data.Num() )
			{
				if (!Impl->bHasFailure)
				{
					const bool bInvokeDelegate = ++Impl->CompletedRequestCount == RequestDetails->TotalTextureCount;
					MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(Impl->CompletedRequestCount / static_cast<float>(RequestDetails->TotalTextureCount));
					if (bInvokeDelegate)
					{
						FTextureSynthesisResponse Response(RequestDetails->HighFrequencyData.ToSharedRef());
						TextureSynthesisRequestCompleteDelegate.ExecuteIfBound(Response);
					}
				}
				// cache anything that succeeded (even if other textures have failed)
				UpdateHighFrequencyTextureCacheAsync(Context);
			}
			else
			{
				// we don't really have much context in this case, but something invalid has come back from the server
				OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
			}
		}
	}
}

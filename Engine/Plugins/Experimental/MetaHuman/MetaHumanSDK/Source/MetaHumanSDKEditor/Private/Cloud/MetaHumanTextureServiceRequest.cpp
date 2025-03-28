// Copyright Epic Games, Inc. All Rights Reserved.
#include "JsonDomBuilder.h"
#include "Misc/ScopeLock.h"
#include "Cloud/MetaHumanTextureSynthesisServiceRequest.h"
#include "Cloud/MetaHumanCloudServicesSettings.h"
#include "MetaHumanDdcUtils.h"

#include "Policies/CondensedJsonPrintPolicy.h"
#include "ImageUtils.h"
#include "Logging/StructuredLog.h"
#include "Async/Async.h"
#include "Misc/EngineVersion.h"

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
#define MH_CLOUD_TEXTURE_SERVICE_API_VERSION "v1"

	namespace detail
	{
		class FTextureRequestContextBase : public FRequestContextBase
		{
		public:
			int32 Index = 0;
			int32 RequestedResolution = 1024;
			int32 TotalTextureCount = 0;

			FTextureRequestContextBase() = default;
			FTextureRequestContextBase(const FTextureRequestContextBase& Rhs)
				: Index(Rhs.Index),
				RequestedResolution(Rhs.RequestedResolution),
				TotalTextureCount(Rhs.TotalTextureCount)
			{
			}
		};

		template<typename EnumType>
		class TRequestContext : public FTextureRequestContextBase
		{
		public:
			TSharedPtr<THighFrequencyData<EnumType>> HighFrequencyData;
			EnumType Type;
			
			TRequestContext() = default;
			TRequestContext(const TRequestContext& Rhs)
				: FTextureRequestContextBase(Rhs),
				HighFrequencyData(Rhs.HighFrequencyData),
				Type(Rhs.Type)
			{
			}
		};

		using FFaceRequestContext = TRequestContext<EFaceTextureType>;
		using FBodyRequestContext = TRequestContext<EBodyTextureType>;
		using FChestRequestContext = TRequestContext<EChestTextureType>;

		enum ERequestCategory
		{
			Face,
			Body,
			Chest
		};
		
		// If any of the texture syntheis data we cache (DDC) changes in such a way as to invalidate old cache data this needs to be updated
#define TEXTURE_SYNTHESIS_DERIVEDDATA_VER TEXT("28d3a3cbfb14086xb4c778efa57a176c")
		FString GetCacheKey(ERequestCategory RequestCategory, int32 HighFrequency, int32 TypeIndex, int32 Resolution)
		{
			// if the data format provided by the TS service changes this version 
			// must also change in order to invalidate older DDC TS content
			return FString::Format(TEXT("UEMHCTS_{0}_{1}{2}{3}{4}"),
				{
					TEXTURE_SYNTHESIS_DERIVEDDATA_VER,
					static_cast<int32>(RequestCategory), HighFrequency, TypeIndex, Resolution >> 10u
				});
		}

		bool TryGetCachedData(TArray<uint8>& OutData, ERequestCategory RequestCategory, int32 Index, int32 TypeIndex, int32 Resolution)
		{
			const FString CacheKeyString = GetCacheKey(RequestCategory, Index, TypeIndex, Resolution);
			FSharedBuffer HighFrequencyDataBuffer = TryCacheFetch(CacheKeyString);
			if (!HighFrequencyDataBuffer.IsNull())
			{
				// in the cache, use it as is
				OutData.SetNumUninitialized(HighFrequencyDataBuffer.GetSize());
				FMemory::Memcpy(OutData.GetData(), HighFrequencyDataBuffer.GetData(), HighFrequencyDataBuffer.GetSize());
			}
			return !HighFrequencyDataBuffer.IsNull();
		}

		DECLARE_DELEGATE_OneParam(FExecuteRequestDelegate, FRequestContextBasePtr);
		template<uint8 CategoryId, 
			typename TTextureType, 
			typename THighFrequencyData, 
			typename TRequestParams>
			[[nodiscard]] TSharedPtr<THighFrequencyData> RequestTexturesAsyncImpl(int32 Index, 
				TConstArrayView<TRequestParams> TextureTypesToRequest, 
				FMetaHumanServiceRequestProgressDelegate& MetaHumanServiceRequestProgressDelegate,

				FExecuteRequestDelegate&& ExecuteRequestAsyncFunc)
			{
				check(TextureTypesToRequest.Num());
				TArray<TRequestParams> UncachedTexturesToRequest;
				TSharedPtr<THighFrequencyData> HighFrequencyData = MakeShared<THighFrequencyData>();
				// check if the cache contains some or all of the textures we will need and fetch the ones that are missing			
				if (!CacheAvailable())
				{
					UncachedTexturesToRequest = TextureTypesToRequest;
				}
				else
				{
					UncachedTexturesToRequest.Reserve(TextureTypesToRequest.Num());
					float Counter = 1.0f;
					for (const TRequestParams& RequestParams : TextureTypesToRequest)
					{
						TArray<uint8>& Data = HighFrequencyData->GetMutable(RequestParams.Type);
						if (TryGetCachedData(Data, static_cast<ERequestCategory>(CategoryId), Index, static_cast<int32>(RequestParams.Type), RequestParams.Resolution))
						{
							MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(Counter / TextureTypesToRequest.Num());
							Counter += 1.0f;
						}
						else
						{
							UncachedTexturesToRequest.Add(RequestParams);
						}
					}
				}
				if (UncachedTexturesToRequest.Num() == 0)
				{
					// everything we needed was in the cache
					return HighFrequencyData;
				}
				else
				{
					using TRequestContext = TRequestContext<TTextureType>;
					for (const TRequestParams& RequestParams : UncachedTexturesToRequest)
					{
						TSharedPtr<TRequestContext> Request = MakeShared<TRequestContext>();
						Request->HighFrequencyData = HighFrequencyData;
						Request->Type = RequestParams.Type;
						Request->Index = Index;
						Request->RequestedResolution = RequestParams.Resolution;
						Request->TotalTextureCount = UncachedTexturesToRequest.Num();
						ExecuteRequestAsyncFunc.Execute(Request);
					}
				}
				return {};
			}
	}
	using namespace detail;

	struct FTextureSynthesisServiceRequestBase::FImpl
	{
		union
		{
			FFaceTextureRequestCreateParams Face;
			FBodyTextureRequestCreateParams Body;
			FChestTextureRequestCreateParams Chest;
		}
		CreateParams;

		ERequestCategory RequestCategory;
		int32 CompletedRequestCount = 0;
		TAtomic<bool> bHasFailure = false;
	};

	TSharedRef<FFaceTextureSynthesisServiceRequest> FTextureSynthesisServiceRequestBase::CreateRequest(const FFaceTextureRequestCreateParams& Params)
	{
		TSharedRef<FFaceTextureSynthesisServiceRequest> Client = MakeShared<FFaceTextureSynthesisServiceRequest>();
		Client->Impl = MakePimpl<FImpl>();
		Client->Impl->RequestCategory = ERequestCategory::Face;
		Client->Impl->CreateParams.Face = Params;
		return Client;
	}

	TSharedRef<FBodyTextureSynthesisServiceRequest> FTextureSynthesisServiceRequestBase::CreateRequest(const FBodyTextureRequestCreateParams& Params)
	{
		TSharedRef<FBodyTextureSynthesisServiceRequest> Client = MakeShared<FBodyTextureSynthesisServiceRequest>();
		Client->Impl = MakePimpl<FImpl>();
		Client->Impl->RequestCategory = ERequestCategory::Body;
		Client->Impl->CreateParams.Body = Params;
		return Client;
	}

	TSharedRef<FChestTextureSynthesisServiceRequest> FTextureSynthesisServiceRequestBase::CreateRequest(const FChestTextureRequestCreateParams& Params)
	{
		TSharedRef<FChestTextureSynthesisServiceRequest> Client = MakeShared<FChestTextureSynthesisServiceRequest>();
		Client->Impl = MakePimpl<FImpl>();
		Client->Impl->RequestCategory = ERequestCategory::Chest;
		Client->Impl->CreateParams.Chest = Params;
		return Client;
	}

	bool FTextureSynthesisServiceRequestBase::DoBuildRequest(TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context)
	{
		check(Context.IsValid());
		const UMetaHumanCloudServicesSettings* Settings = GetDefault<UMetaHumanCloudServicesSettings>();		
#if 1
		FString RequestUrl = Settings->TextureSynthesisServiceUrl + "/v1";
#else
		FString RequestUrl = Settings->TextureSynthesisServiceUrl + "/" + MH_CLOUD_TEXTURE_SERVICE_API_VERSION + "/" + FString::FromInt(FEngineVersion::Current().GetMajor()) + "." + FString::FromInt(FEngineVersion::Current().GetMinor()) + "/areas";
#endif
		if (!DoBuildRequestImpl(RequestUrl, HttpRequest, Context))
		{
			return false;
		}

		HttpRequest->SetURL(RequestUrl);
		HttpRequest->SetVerb("GET");
		HttpRequest->SetHeader("Content-Type", TEXT("application/json"));
		HttpRequest->SetHeader("Accept-Encoding", TEXT("gzip"));

		return true;
	}

	void FTextureSynthesisServiceRequestBase::OnRequestFailed(EMetaHumanServiceRequestResult Result, FRequestContextBasePtr Context)
	{
		FTextureRequestContextBase* RequestDetails = reinterpret_cast<FTextureRequestContextBase*>(Context.Get());
		++Impl->CompletedRequestCount;
		bool bHasFailure = false;
		if (Impl->bHasFailure.CompareExchange(bHasFailure, true))
		{
			// only invoke this once - subsequent failures (and successes) are quieted
			FMetaHumanServiceRequestBase::OnRequestFailed(Result, Context);
		}
	}

	// ========================================================================================================= Face

	void FFaceTextureSynthesisServiceRequest::UpdateHighFrequencyFaceTextureCacheAsync(FRequestContextBasePtr Context)
	{
		FFaceRequestContext* RequestDetails = reinterpret_cast<FFaceRequestContext*>(Context.Get());
		const FString CacheKeyString = GetCacheKey(ERequestCategory::Face, Impl->CreateParams.Face.HighFrequency, static_cast<int32>(RequestDetails->Type), RequestDetails->RequestedResolution);
		TConstArrayView<uint8> Data = (*RequestDetails->HighFrequencyData)[RequestDetails->Type];
		check(Data.Num());
		const FSharedBuffer SharedBuffer = FSharedBuffer::Clone(Data.GetData(), Data.Num());
		UpdateCacheAsync(CacheKeyString, FSharedString(TEXT("MetaHumanTextureSynthesis")), SharedBuffer);
	}

	void FFaceTextureSynthesisServiceRequest::RequestTexturesAsync(TConstArrayView<FFaceTextureRequestParams> TextureTypesToRequest)
	{
		TSharedPtr<FFaceHighFrequencyData> HighFrequencyData;
		HighFrequencyData = RequestTexturesAsyncImpl<ERequestCategory::Face, EFaceTextureType, FFaceHighFrequencyData>(Impl->CreateParams.Face.HighFrequency,
			TextureTypesToRequest,
			MetaHumanServiceRequestProgressDelegate,
			FExecuteRequestDelegate::CreateSP(this, &FFaceTextureSynthesisServiceRequest::ExecuteRequestAsync));
		if (HighFrequencyData.IsValid())
		{
			FaceTextureSynthesisRequestCompleteDelegate.ExecuteIfBound(HighFrequencyData);
		}
	}
	
	bool FFaceTextureSynthesisServiceRequest::DoBuildRequestImpl(FString& InOutRequestUrl, TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context)
	{
		check(Context.IsValid());
		FFaceRequestContext* RequestDetails = reinterpret_cast<FFaceRequestContext*>(Context.Get());
#if 1
		InOutRequestUrl += "/highFrequencyIds/" + FString::FromInt(RequestDetails->Index) + "/maps/";
		int32 MapId = 0;
		switch (RequestDetails->Type)
		{
		case EFaceTextureType::Basecolor:
		case EFaceTextureType::Basecolor_Animated_CM1:
		case EFaceTextureType::Basecolor_Animated_CM2:
		case EFaceTextureType::Basecolor_Animated_CM3:
			MapId = static_cast<int32>(RequestDetails->Type);
			InOutRequestUrl += FString::FromInt(MapId) + "/textureTypes/albedo";
			break;
		case EFaceTextureType::Normal:
		case EFaceTextureType::Normal_Animated_WM1:
		case EFaceTextureType::Normal_Animated_WM2:
		case EFaceTextureType::Normal_Animated_WM3:
			MapId = (static_cast<int32>(RequestDetails->Type) - static_cast<int32>(EFaceTextureType::Normal));
			InOutRequestUrl += FString::FromInt(MapId) + "/textureTypes/normal";
			break;
		case EFaceTextureType::Cavity:
			InOutRequestUrl += FString::FromInt(MapId) + "/textureTypes/cavity";
			break;
		default:;
		}		
		InOutRequestUrl += "/resolutions/" + FString::FromInt(RequestDetails->RequestedResolution >> 10u) + "k";
#else
		/*
		/v1/versions/5.6/areas/face/textureTypes/cavity/highFrequencyIds/61/animatedMaps/0/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/normal/highFrequencyIds/61/animatedMaps/0/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/normal/highFrequencyIds/61/animatedMaps/1/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/normal/highFrequencyIds/61/animatedMaps/2/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/normal/highFrequencyIds/61/animatedMaps/3/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/albedo/highFrequencyIds/61/animatedMaps/0/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/albedo/highFrequencyIds/61/animatedMaps/1/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/albedo/highFrequencyIds/61/animatedMaps/2/resolutions/2k
		/v1/versions/5.6/areas/face/textureTypes/albedo/highFrequencyIds/61/animatedMaps/3/resolutions/2k			 
		*/
		RequestUrl += "/face/textureTypes";
		int32 AnimatedMapIndex = 0;
		bool bSupportedTextureType = true;
		switch (RequestDetails->Type)
		{
		case EFaceTextureType::Cavity:
			RequestUrl += "/cavity/surfaceMaps";
			break;
		case EFaceTextureType::Normal:
		case EFaceTextureType::Normal_Animated_WM1:
		case EFaceTextureType::Normal_Animated_WM2:
		case EFaceTextureType::Normal_Animated_WM3:
			RequestUrl += "/normal/surfaceMaps";
			AnimatedMapIndex = static_cast<int32>(RequestDetails->Type) - static_cast<int32>(EFaceTextureType::Normal);
			break;
		case EFaceTextureType::Basecolor:
		case EFaceTextureType::Basecolor_Animated_CM1:
		case EFaceTextureType::Basecolor_Animated_CM2:
		case EFaceTextureType::Basecolor_Animated_CM3:
			RequestUrl += "/albedo/tones";
			AnimatedMapIndex = static_cast<int32>(RequestDetails->Type) - static_cast<int32>(EFaceTextureType::Basecolor);
			break;
		default:
			bSupportedTextureType = false;
			break;
		}
		check(bSupportedTextureType);
		RequestUrl += "/highFrequencyIds/" + FString::FromInt(RequestDetails->Index) + "/animatedMaps/" + FString::FromInt(AnimatedMapIndex);
		RequestUrl += "/resolutions/" + FString::FromInt(RequestDetails->RequestedResolution >> 10u) + "k";
#endif

		return true;
	}

	void FFaceTextureSynthesisServiceRequest::OnRequestCompleted(const TArray<uint8>& Content, FRequestContextBasePtr Context)
	{
		FFaceRequestContext* RequestDetails = reinterpret_cast<FFaceRequestContext*>(Context.Get());
		{
			TArray<uint8>& Data = RequestDetails->HighFrequencyData->GetMutable(RequestDetails->Type);
			Data = Content;
			if ( Data.Num() )
			{
				if (!Impl->bHasFailure)
				{
					const bool bInvokeDelegate = ++Impl->CompletedRequestCount == RequestDetails->TotalTextureCount;
					MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(Impl->CompletedRequestCount / static_cast<float>(RequestDetails->TotalTextureCount));
					if (bInvokeDelegate)
					{
						TSharedRef<FFaceHighFrequencyData> Response(RequestDetails->HighFrequencyData.ToSharedRef());
						FaceTextureSynthesisRequestCompleteDelegate.ExecuteIfBound(Response);
					}
				}
				// cache anything that succeeded (even if other textures have failed)
				UpdateHighFrequencyFaceTextureCacheAsync(Context);
			}
			else
			{
				// we don't really have much context in this case, but something invalid has come back from the server
				OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
			}
		}
	}

	// ========================================================================================================= Body

	void FBodyTextureSynthesisServiceRequest::RequestTexturesAsync(TConstArrayView<FBodyTextureRequestParams> TextureTypesToRequest)
	{
		TSharedPtr<FBodyHighFrequencyData> HighFrequencyData;
		HighFrequencyData = RequestTexturesAsyncImpl<ERequestCategory::Body, EBodyTextureType, FBodyHighFrequencyData>(Impl->CreateParams.Body.SurfaceMap,
			TextureTypesToRequest, 
			MetaHumanServiceRequestProgressDelegate, 
			FExecuteRequestDelegate::CreateSP(this, &FBodyTextureSynthesisServiceRequest::ExecuteRequestAsync));
		if (HighFrequencyData.IsValid())
		{
			BodyTextureSynthesisRequestCompleteDelegate.ExecuteIfBound(HighFrequencyData);
		}
	}

	bool FBodyTextureSynthesisServiceRequest::DoBuildRequestImpl(FString& InOutRequestUrl, TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context)
	{
		check(Context.IsValid());
		FBodyRequestContext* RequestDetails = reinterpret_cast<FBodyRequestContext*>(Context.Get());
		/*
			/v1/versions/5.6/areas/body/textureTypes/normal/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/body/textureTypes/cavity/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/body/textureTypes/albedo/tones/2/resolutions/2k
			/v1/versions/5.6/areas/chest/textureTypes/normal/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/chest/textureTypes/cavity/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/chest/textureTypes/albedo/tones/2/resolutions/2k
		*/
		
		InOutRequestUrl += "/body/textureTypes";
		bool bSupportedTextureType = true;
		switch (RequestDetails->Type)
		{
		case EBodyTextureType::Basecolor:
			InOutRequestUrl += "/albedo/tones";
			break;
		case EBodyTextureType::Normal:
			InOutRequestUrl += "/normal/surfaceMaps";
			break;
		case EBodyTextureType::Cavity:
			InOutRequestUrl += "/cavity/surfaceMaps";
			break;
		default:
			bSupportedTextureType = false;
			break;
		}
		check(bSupportedTextureType);
		InOutRequestUrl += "/" + FString::FromInt(RequestDetails->Index);
		InOutRequestUrl += "/resolutions/" + FString::FromInt(RequestDetails->RequestedResolution >> 10u) + "k";
		
		return true;
	}

	void FBodyTextureSynthesisServiceRequest::UpdateHighFrequencyBodyTextureCacheAsync(FRequestContextBasePtr Context)
	{
		FBodyRequestContext* RequestDetails = reinterpret_cast<FBodyRequestContext*>(Context.Get());
		const FString CacheKeyString = GetCacheKey(ERequestCategory::Body, 0, static_cast<int32>(RequestDetails->Type), RequestDetails->RequestedResolution);
		TConstArrayView<uint8> Data = (*RequestDetails->HighFrequencyData)[RequestDetails->Type];
		check(Data.Num());
		const FSharedBuffer SharedBuffer = FSharedBuffer::Clone(Data.GetData(), Data.Num());
		UpdateCacheAsync(CacheKeyString, FSharedString(TEXT("MetaHumanTextureSynthesis")), SharedBuffer);
	}

	void FBodyTextureSynthesisServiceRequest::OnRequestCompleted(const TArray<uint8>& Content, FRequestContextBasePtr Context)
	{
		FBodyRequestContext* RequestDetails = reinterpret_cast<FBodyRequestContext*>(Context.Get());
		{
			TArray<uint8>& Data = RequestDetails->HighFrequencyData->GetMutable(RequestDetails->Type);
			Data = Content;
			if (Data.Num())
			{
				if (!Impl->bHasFailure)
				{
					const bool bInvokeDelegate = ++Impl->CompletedRequestCount == RequestDetails->TotalTextureCount;
					MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(Impl->CompletedRequestCount / static_cast<float>(RequestDetails->TotalTextureCount));
					if (bInvokeDelegate)
					{
						TSharedRef<FBodyHighFrequencyData> Response(RequestDetails->HighFrequencyData.ToSharedRef());
						BodyTextureSynthesisRequestCompleteDelegate.ExecuteIfBound(Response);
					}
				}
				// cache anything that succeeded (even if other textures have failed)
				UpdateHighFrequencyBodyTextureCacheAsync(Context);
			}
			else
			{
				// we don't really have much context in this case, but something invalid has come back from the server
				OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
			}
		}
	}

	// ========================================================================================================= Chest

	void FChestTextureSynthesisServiceRequest::RequestTexturesAsync(TConstArrayView<FChestTextureRequestParams> TextureTypesToRequest)
	{
		TSharedPtr<FChestHighFrequencyData> HighFrequencyData;
		HighFrequencyData = RequestTexturesAsyncImpl<ERequestCategory::Chest, EChestTextureType, FChestHighFrequencyData>(Impl->CreateParams.Chest.Tone,
			TextureTypesToRequest,
			MetaHumanServiceRequestProgressDelegate,
			FExecuteRequestDelegate::CreateSP(this, &FChestTextureSynthesisServiceRequest::ExecuteRequestAsync));
		if (HighFrequencyData.IsValid())
		{
			ChestTextureSynthesisRequestCompleteDelegate.ExecuteIfBound(HighFrequencyData);
		}		
	}

	bool FChestTextureSynthesisServiceRequest::DoBuildRequestImpl(FString& InOutRequestUrl, TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context)
	{
		check(Context.IsValid());
		FBodyRequestContext* RequestDetails = reinterpret_cast<FBodyRequestContext*>(Context.Get());
		
		/*
			/v1/versions/5.6/areas/body/textureTypes/normal/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/body/textureTypes/cavity/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/body/textureTypes/albedo/tones/2/resolutions/2k
			/v1/versions/5.6/areas/chest/textureTypes/normal/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/chest/textureTypes/cavity/surfaceMaps/13/resolutions/2k
			/v1/versions/5.6/areas/chest/textureTypes/albedo/tones/2/resolutions/2k
		*/
		InOutRequestUrl += "/chest/textureTypes/";
		bool bSupportedTextureType = true;
		switch (RequestDetails->Type)
		{
		case EBodyTextureType::Basecolor:
			InOutRequestUrl += "albedo/tones/";
			break;
		case EBodyTextureType::Normal:
			InOutRequestUrl += "normal/surfaceMaps/";
			break;
		case EBodyTextureType::Cavity:
			InOutRequestUrl += "cavity/surfaceMaps/";
			break;
		default:
			bSupportedTextureType = false;
			break;
		}
		check(bSupportedTextureType);
		InOutRequestUrl += FString::FromInt(RequestDetails->Index);
		InOutRequestUrl += "/resolutions/" + FString::FromInt(RequestDetails->RequestedResolution >> 10u) + "k";
		
		return true;
	}

	void FChestTextureSynthesisServiceRequest::UpdateHighFrequencyChestTextureCacheAsync(FRequestContextBasePtr Context)
	{
		FChestRequestContext* RequestDetails = reinterpret_cast<FChestRequestContext*>(Context.Get());
		const FString CacheKeyString = GetCacheKey(ERequestCategory::Chest, 0, static_cast<int32>(RequestDetails->Type), RequestDetails->RequestedResolution);
		TConstArrayView<uint8> Data = (*RequestDetails->HighFrequencyData)[RequestDetails->Type];
		check(Data.Num());
		const FSharedBuffer SharedBuffer = FSharedBuffer::Clone(Data.GetData(), Data.Num());
		UpdateCacheAsync(CacheKeyString, FSharedString(TEXT("MetaHumanTextureSynthesis")), SharedBuffer);
	}

	void FChestTextureSynthesisServiceRequest::OnRequestCompleted(const TArray<uint8>& Content, FRequestContextBasePtr Context)
	{
		FChestRequestContext* RequestDetails = reinterpret_cast<FChestRequestContext*>(Context.Get());
		{
			TArray<uint8>& Data = RequestDetails->HighFrequencyData->GetMutable(RequestDetails->Type);
			Data = Content;
			if (Data.Num())
			{
				if (!Impl->bHasFailure)
				{
					const bool bInvokeDelegate = ++Impl->CompletedRequestCount == RequestDetails->TotalTextureCount;
					MetaHumanServiceRequestProgressDelegate.ExecuteIfBound(Impl->CompletedRequestCount / static_cast<float>(RequestDetails->TotalTextureCount));
					if (bInvokeDelegate)
					{
						TSharedRef<FChestHighFrequencyData> Response(RequestDetails->HighFrequencyData.ToSharedRef());
						ChestTextureSynthesisRequestCompleteDelegate.ExecuteIfBound(Response);
					}
				}
				// cache anything that succeeded (even if other textures have failed)
				UpdateHighFrequencyChestTextureCacheAsync(Context);
			}
			else
			{
				// we don't really have much context in this case, but something invalid has come back from the server
				OnRequestFailed(EMetaHumanServiceRequestResult::ServerError, Context);
			}
		}
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Cloud/MetaHumanServiceRequest.h"
#include "Templates/PimplPtr.h"
#include "MetaHumanTypes.h"

namespace UE::MetaHuman
{
	/*
	* Convenience and shareability of an array of textures by type as delivered by the TS service
	*/
	class METAHUMANSDKEDITOR_API FHighFrequencyData : public TSharedFromThis<FHighFrequencyData, ESPMode::ThreadSafe>
	{
		friend class FTextureSynthesisServiceRequest;
	public:
		FHighFrequencyData()
		{
			FMemory::Memset(HighFrequencyDataArray, 0);
		}
		TConstArrayView<uint8> operator[](ESynthesisedTextureType Type) const
		{
			const TArray<uint8>& Data = HighFrequencyDataArray[static_cast<size_t>(Type)];
			return MakeConstArrayView<uint8>(Data.GetData(), Data.Num());
		}
	private:
		using FHighFrequencyDataArray = TStaticArray<TArray<uint8>, static_cast<uint32>(ESynthesisedTextureType::Count)>;
		FHighFrequencyDataArray HighFrequencyDataArray;
		TArray<uint8>& Get(ESynthesisedTextureType Type)
		{
			return HighFrequencyDataArray[static_cast<size_t>(Type)];
		}
	};

	/*
	* TS service response adapter
	* An instance of this class is passed to the TS completion delegate and contains the high frequency data returned from the service
	*/
	class METAHUMANSDKEDITOR_API FTextureSynthesisResponse
	{
		friend class FTextureSynthesisServiceRequest;
		explicit FTextureSynthesisResponse(TSharedRef<FHighFrequencyData> InHighFrequencyData)
			: HighFrequencyData(InHighFrequencyData)
		{}
	public:
		TSharedPtr<FHighFrequencyData> GetData() const
		{
			return HighFrequencyData;
		}
	private:
		TSharedPtr<FHighFrequencyData> HighFrequencyData;
	};

	struct FTextureSynthesisRequestParams
	{
		ESynthesisedTextureType Type;
		// HighFrequencyIndex which must be in the range [0, FMetaHumanFaceTextureSynthesizer::GetMaxHighFrequencyIndex() - 1]
		int32 HighFrequency;
		// requested resolution (if the service is unable to provide this resolution the request will fail)
		int32 Resolution;
	};

	/*
	* A texture synthesis service request
	* Usage
	*	* Bind to the required Delegates (in this class and in FMetaHumanServiceRequestBase as needed)
	*	* Create an instance of a request using CreateRequest
	*	* Run the request
	* 
	* The request will return 8 separate textures identified by the FTextureSynthesisResponse instance passed to the completion delegate 
	*/
	class METAHUMANSDKEDITOR_API FTextureSynthesisServiceRequest final
		: public FMetaHumanServiceRequestBase
	{
		
	public:
		FTextureSynthesisServiceRequest() = default;

		// this delegate is invoked for each completed synthesis request
		DECLARE_DELEGATE_OneParam(FTextureSynthesisRequestCompleteDelegate, const FTextureSynthesisResponse& Response);
		FTextureSynthesisRequestCompleteDelegate TextureSynthesisRequestCompleteDelegate;

		// create a request instance that can live for long enough
		static TSharedRef<FTextureSynthesisServiceRequest> CreateRequest(const FTextureSynthesisRequestParams& Params);
		// Issue requests for the given list of texture types 
		// NOTE that only ONE success OR ONE failure callback will be invoked
		void RequestSynthesisAsync(TConstArrayView<ESynthesisedTextureType> TextureTypesToRequest);
		
	protected:
		virtual void OnRequestCompleted(const TArray<uint8>& Response, FRequestContextBasePtr Context) override;
		virtual bool DoBuildRequest(TSharedRef<IHttpRequest> HttpRequest, FRequestContextBasePtr Context) override;
		virtual void OnRequestFailed(EMetaHumanServiceRequestResult Result, FRequestContextBasePtr MaybeContext) override;
	private:
		struct FImpl;
		TPimplPtr<FImpl> Impl;
		
		FString GetCacheKey(int32 HighFrequency, ESynthesisedTextureType Type, int32 Resolution) const;
		void UpdateHighFrequencyTextureCacheAsync(FRequestContextBasePtr Context);
		void TryHighFrequencyTextureCache(TConstArrayView<ESynthesisedTextureType> ImagesToTry, TArray<ESynthesisedTextureType>& UncachedTextures, TSharedRef<FHighFrequencyData> SynthesisedImageArray);
	};
}

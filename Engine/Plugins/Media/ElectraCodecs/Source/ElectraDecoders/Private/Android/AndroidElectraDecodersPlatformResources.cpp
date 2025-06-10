// Copyright Epic Games, Inc. All Rights Reserved.

#include "Android/AndroidElectraDecodersPlatformResources.h"
#include "Misc/ScopeLock.h"
#include "ElectraTextureSample.h"

#include <atomic>



namespace ElectraCodecResourcesAndroid
{
	static FCriticalSection Lock;
	static TMap<int64, TWeakPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe>> HandlerMap;
	std::atomic<int64> NextPoolID { 0 };


	class FDecoderResourceInstance : public FElectraDecodersPlatformResourcesAndroid::IDecoderResourceInstance
	{
	public:
		FDecoderResourceInstance(int64 InResourceID)
		{
			FScopeLock lock(&ElectraCodecResourcesAndroid::Lock);
			if (ElectraCodecResourcesAndroid::HandlerMap.Contains(InResourceID))
			{
				TexturePool = ElectraCodecResourcesAndroid::HandlerMap[InResourceID];
			}
		}

		virtual ~FDecoderResourceInstance()
		{
		}

		void RequestSurface(TWeakPtr<ISurfaceRequestCallback, ESPMode::ThreadSafe> InRequestCallback) override
		{
			TSharedPtr<ISurfaceRequestCallback, ESPMode::ThreadSafe> ReqCB = InRequestCallback.Pin();
			if (ReqCB)
			{
				TSharedPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> Pool = TexturePool.Pin();
				if (Pool)
				{
					jobject Surface = (jobject) Pool->GetCodecSurface();
					ReqCB->OnNewSurface(Surface ? ISurfaceRequestCallback::ESurfaceType::Surface : ISurfaceRequestCallback::ESurfaceType::Error, Surface);
				}
				else
				{
					ReqCB->OnNewSurface(ISurfaceRequestCallback::ESurfaceType::Error, nullptr);
				}
			}
		}

	private:
		TWeakPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> TexturePool;
	};


}


int64 FElectraDecodersPlatformResourcesAndroid::RegisterOutputTexturePool(TSharedPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> InTexturePool)
{
	FScopeLock lock(&ElectraCodecResourcesAndroid::Lock);
	int64 PoolID = ++ElectraCodecResourcesAndroid::NextPoolID;
	ElectraCodecResourcesAndroid::HandlerMap.Add(PoolID, InTexturePool);
	return PoolID;
}

void FElectraDecodersPlatformResourcesAndroid::UnregisterOutputTexturePool(int64 InTexturePoolID)
{
	FScopeLock lock(&ElectraCodecResourcesAndroid::Lock);
	ElectraCodecResourcesAndroid::HandlerMap.Remove(InTexturePoolID);
}



FElectraDecodersPlatformResourcesAndroid::IDecoderResourceInstance* FElectraDecodersPlatformResourcesAndroid::CreateResourceInstance(int64 InResourceID)
{
	return new ElectraCodecResourcesAndroid::FDecoderResourceInstance(InResourceID);
}

void FElectraDecodersPlatformResourcesAndroid::ReleaseResourceInstance(IDecoderResourceInstance* InInstanceToRelease)
{
	ElectraCodecResourcesAndroid::FDecoderResourceInstance* Inst = static_cast<ElectraCodecResourcesAndroid::FDecoderResourceInstance*>(InInstanceToRelease);
	delete Inst;
}

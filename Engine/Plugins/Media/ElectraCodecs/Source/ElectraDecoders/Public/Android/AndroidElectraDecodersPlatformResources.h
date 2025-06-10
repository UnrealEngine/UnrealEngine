// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"
#include "Misc/Optional.h"

#include "Android/AndroidPlatform.h"
#include "Android/AndroidJava.h"


class FElectraTextureSamplePool;

class FElectraDecodersPlatformResourcesAndroid
{
public:

	class IDecoderResourceInstance
	{
	public:
		virtual ~IDecoderResourceInstance() = default;

		class ISurfaceRequestCallback : public TSharedFromThis<ISurfaceRequestCallback, ESPMode::ThreadSafe>
		{
		public:
			virtual ~ISurfaceRequestCallback() = default;
			enum class ESurfaceType
			{
				NoSurface,		// No decoding surface. Must use CPU side buffer.
				Surface,
				Error
			};
			virtual void OnNewSurface(ESurfaceType InSurfaceType, jobject InSurface) = 0;
		};
		// The decoder calls this to request a surface onto which to decode.
		virtual void RequestSurface(TWeakPtr<ISurfaceRequestCallback, ESPMode::ThreadSafe> InRequestCallback) = 0;
	};

	static ELECTRADECODERS_API const FName OptionKeyOutputTexturePoolID()
	{ return TEXT("output_texturepool_id"); }
	static ELECTRADECODERS_API int64 RegisterOutputTexturePool(TSharedPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> InTexturePool);
	static ELECTRADECODERS_API void UnregisterOutputTexturePool(int64 InTexturePoolID);

	static ELECTRADECODERS_API IDecoderResourceInstance* CreateResourceInstance(int64 InResourceID);
	static ELECTRADECODERS_API void ReleaseResourceInstance(IDecoderResourceInstance* InInstanceToRelease);
};

using FElectraDecodersPlatformResources = FElectraDecodersPlatformResourcesAndroid;

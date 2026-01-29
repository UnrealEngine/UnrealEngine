// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "epic_rtc/core/platform.h"

#define UE_API PIXELSTREAMING2RTC_API

#if PLATFORM_ANDROID
	
    #include "Android/AndroidApplication.h"
    
	#if USE_ANDROID_JNI
		#include "Android/AndroidJNI.h"
	#endif // USE_ANDROID_JNI

    namespace UE::PixelStreaming2
    {
        class FEpicRtcAndroidPlatform : public EpicRtcAndroidPlatformInterface
        {
            UE_API virtual JavaVM* GetJavaVM() override;
            
            virtual ~FEpicRtcAndroidPlatform() = default;
        };
    }
    
#endif // PLATFORM_ANDROID

#undef UE_API
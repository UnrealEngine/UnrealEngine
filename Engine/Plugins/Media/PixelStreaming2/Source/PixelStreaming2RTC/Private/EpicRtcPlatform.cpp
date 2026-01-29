// Copyright Epic Games, Inc. All Rights Reserved.

#include "EpicRtcPlatform.h"

#if PLATFORM_ANDROID
	#include "Android/AndroidApplication.h"

	#if USE_ANDROID_JNI
		#include "Android/AndroidJNI.h"
        #include "Android/AndroidJavaEnv.h"
	#endif // USE_ANDROID_JNI

    namespace UE::PixelStreaming2
    {
        JavaVM* FEpicRtcAndroidPlatform::GetJavaVM() 
        {
            return GJavaVM;
        }
    }

#endif // PLATFORM_ANDROID
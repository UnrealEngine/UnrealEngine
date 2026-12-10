// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(PLATFORM_ANDROID)
#include "TestRunner.h"

#include <jni.h>
#include <string>
#include <vector>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>

const char* AndroidPath;

// The file layer resolves relative paths against these and looks up what is not on disk in the asset manager. The game
// activity sets them through the Launch module, which the test activity does not go through.
extern FString GFilePathBase;
extern FString GInternalFilePath;
extern FString GExternalFilePath;
#if !USE_ANDROID_JNI
extern AAssetManager* GAndroidAssetManager;
#endif

// AndroidThunkCpp_GetAssetManager is defined in Launch (AndroidJNI.cpp) and called by FAndroidPlatformFile.
// In a normal game, it lazily initializes from JNI. Here we pre-initialize the asset manager
// in runTests and provide it via this function. The weak attribute ensures that if Launch is
// also linked, its definition takes precedence.
static AAssetManager* LowLevelTestsAssetManager = nullptr;
static jobject LowLevelTestsAssetManagerJavaRef = nullptr;

__attribute__((weak)) AAssetManager* AndroidThunkCpp_GetAssetManager()
{
	return LowLevelTestsAssetManager;
}

extern "C" int LowLevelTestsMain(int argc, const char* argv[])
{
	return RunTests(argc, argv);
}

const char* GetCacheDirectory()
{
	return AndroidPath;
}

const char* GetProcessExecutablePath()
{
	return AndroidPath;
}

extern "C"
{
	// Maps to runTests in TestActivity.java
	JNIEXPORT jint JNICALL
		Java_com_epicgames_unreal_tests_TestActivity_runTests(
			JNIEnv* env,
			jclass jclazz, jstring jpath, jstring jinternalFilePath, jstring jexternalFilePath, jobjectArray jargs, jobject jassetManager)
	{
		// Initialize the asset manager so FAndroidPlatformFile can access APK assets.
		// The AssetManager is passed from Java since this is a static native method
		// and we don't have an Activity instance to call getAssets() on.
		if (jassetManager != nullptr && LowLevelTestsAssetManagerJavaRef == nullptr)
		{
			// Initialised once and held for the life of the process: FAndroidPlatformFile caches the native pointer, which
			// AAssetManager_fromJava only keeps valid while this global reference to the Java object is alive.
			LowLevelTestsAssetManagerJavaRef = env->NewGlobalRef(jassetManager);
			LowLevelTestsAssetManager = AAssetManager_fromJava(env, LowLevelTestsAssetManagerJavaRef);
		}
#if !USE_ANDROID_JNI
		// Builds without JNI do not ask AndroidThunkCpp_GetAssetManager, the file layer reads this instead.
		GAndroidAssetManager = LowLevelTestsAssetManager;
#endif

		jboolean isCopy;
		const char* Path = env->GetStringUTFChars(jpath, &isCopy);

		const char* InternalFilePath = env->GetStringUTFChars(jinternalFilePath, nullptr);
		const char* ExternalFilePath = env->GetStringUTFChars(jexternalFilePath, nullptr);
		GInternalFilePath = UTF8_TO_TCHAR(InternalFilePath);
		GExternalFilePath = UTF8_TO_TCHAR(ExternalFilePath);
		GFilePathBase = GExternalFilePath;
		env->ReleaseStringUTFChars(jinternalFilePath, InternalFilePath);
		env->ReleaseStringUTFChars(jexternalFilePath, ExternalFilePath);

		const jsize jargsCount = env->GetArrayLength(jargs);

		TUniquePtr<const char* []> Args = MakeUnique<const char* []>(jargsCount + 1);
		if (Path != nullptr)
		{
			Args[0] = AndroidPath = Path;
		}

		for (int i = 0; i < jargsCount; i++) {
			jboolean isArgCopy;
			jstring jarg = (jstring)env->GetObjectArrayElement(jargs, i);
			const char* Arg = env->GetStringUTFChars(jarg, &isArgCopy);
			if (Arg != nullptr)
			{
				char* ArgCpy = new char[strlen(Arg) + 1];
				strcpy(ArgCpy, Arg);
				Args[i + 1] = ArgCpy;
				env->ReleaseStringUTFChars(jarg, Arg);
			}
		}

		int MainReturn = LowLevelTestsMain(jargsCount + 1, Args.Get());

		env->ReleaseStringUTFChars(jpath, Path);

		return MainReturn;
	}

	JNIEXPORT jint JNI_OnLoad(JavaVM* InJavaVM, void* InReserved)
	{
		return JNI_VERSION_1_6;
	}
}

#endif
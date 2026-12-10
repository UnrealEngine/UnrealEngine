// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if PLATFORM_ANDROID

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "Misc/OutputDeviceHelper.h"
#include "Misc/OutputDeviceRedirector.h"

#include <jni.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <string>
#include <vector>

// On Android the program is a library in an APK, started by the low level tests' TestActivity, which calls runTests.

// VerseCLR's main, renamed on Android.
int VerseCLRMain(int ArgC, char* ArgV[]);

// Set by Launch, which the program doesn't link; the engine resolves relative paths, configs included, against them.
extern FString GFilePathBase;
extern FString GInternalFilePath;
extern FString GExternalFilePath;

static FString JStringToFString(JNIEnv* Env, jstring JString)
{
	const char* Chars = JString ? Env->GetStringUTFChars(JString, nullptr) : nullptr;
	FString Result = UTF8_TO_TCHAR(Chars ? Chars : "");
	if (Chars)
	{
		Env->ReleaseStringUTFChars(JString, Chars);
	}
	return Result;
}

static std::string JStringToUTF8(JNIEnv* Env, jstring JString)
{
	const char* Chars = JString ? Env->GetStringUTFChars(JString, nullptr) : nullptr;
	std::string Result(Chars ? Chars : "");
	if (Chars)
	{
		Env->ReleaseStringUTFChars(JString, Chars);
	}
	return Result;
}

// TestActivity passes getFilesDir() and getExternalFilesDir(null). As Launch does, the engine's files live under the external one.
static bool SetFilePathGlobals(const FString& InternalPath, const FString& ExternalPath)
{
	if (InternalPath.IsEmpty() || ExternalPath.IsEmpty())
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VerseCLR: missing files dir (internal '%s', external '%s')\n"), *InternalPath, *ExternalPath);
		return false;
	}
	GInternalFilePath = InternalPath;
	GInternalFilePath.RemoveFromEnd(TEXT("/"));
	GExternalFilePath = ExternalPath;
	GExternalFilePath.RemoveFromEnd(TEXT("/"));
	GFilePathBase = GExternalFilePath;
	return true;
}

// Without JNI there is no asset manager, but Core can still pass its null one here (routed here by --wrap).
extern "C" AAsset* __real_AAssetManager_open(AAssetManager* Manager, const char* Filename, int Mode);
extern "C" AAssetDir* __real_AAssetManager_openDir(AAssetManager* Manager, const char* DirName);
extern "C" AAsset* __wrap_AAssetManager_open(AAssetManager* Manager, const char* Filename, int Mode)
{
	return Manager != nullptr ? __real_AAssetManager_open(Manager, Filename, Mode) : nullptr;
}
extern "C" AAssetDir* __wrap_AAssetManager_openDir(AAssetManager* Manager, const char* DirName)
{
	return Manager != nullptr ? __real_AAssetManager_openDir(Manager, DirName) : nullptr;
}

#if UE_BUILD_SHIPPING
// Shipping compiles out the engine's logcat output (FAndroidMisc::LocalPrint), and Dev.py reads the benchmark timings from logcat.
class FVerseCLRLogcatOutputDevice : public FOutputDevice
{
public:
	using FOutputDevice::Serialize;

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		__android_log_write(ANDROID_LOG_INFO, "UE", TCHAR_TO_UTF8(*FOutputDeviceHelper::FormatLogLine(Verbosity, Category, Message)));
	}

	// __android_log_write is thread safe; unbuffered and panic-safe so a Shipping assert still reaches logcat.
	virtual bool CanBeUsedOnMultipleThreads() const override
	{
		return true;
	}

	virtual bool CanBeUsedOnPanicThread() const override
	{
		return true;
	}
};
#endif

// Called by Core's Android startup and defined by OpenGLDrv, which the program doesn't link: it has no renderer.
namespace FAndroidAppEntry
{
	void PlatformInit();
}

__attribute__((weak)) void FAndroidAppEntry::PlatformInit()
{
}

__attribute__((weak)) FString FAndroidMisc::GetGPUFamily()
{
	return FString();
}

extern "C"
{
	// Must match TestActivity.java's native runTests declaration exactly. The asset manager is unused: without JNI, Core's
	// asset manager stays null and the --wrap functions above skip it.
	JNIEXPORT jint JNICALL Java_com_epicgames_unreal_tests_TestActivity_runTests(JNIEnv* Env, jclass Class, jstring JPath,
		jstring JInternalFilePath, jstring JExternalFilePath, jobjectArray JArgs, jobject JAssetManager)
	{
		// The engine and uLang initialize once per process; Dev.py starts the app again for every benchmark.
		static bool bRan = false;
		if (bRan)
		{
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VerseCLR: runTests can only run once per process\n"));
			return 1;
		}
		bRan = true;

#if UE_BUILD_SHIPPING
		static FVerseCLRLogcatOutputDevice LogcatOutputDevice;
		GLog->AddOutputDevice(&LogcatOutputDevice);
#endif

		std::vector<std::string> Args;
		Args.push_back(JStringToUTF8(Env, JPath));
		const jsize ArgCount = Env->GetArrayLength(JArgs);
		for (jsize Index = 0; Index < ArgCount; ++Index)
		{
			jstring JArg = (jstring)Env->GetObjectArrayElement(JArgs, Index);
			std::string Arg = JStringToUTF8(Env, JArg);
			Env->DeleteLocalRef(JArg);
			// TestActivity passes one empty argument for an empty command line.
			if (!Arg.empty())
			{
				Args.push_back(MoveTemp(Arg));
			}
		}

		if (!SetFilePathGlobals(JStringToFString(Env, JInternalFilePath), JStringToFString(Env, JExternalFilePath)))
		{
			return 1;
		}

		std::vector<char*> ArgV;
		for (std::string& Arg : Args)
		{
			ArgV.push_back(Arg.data());
		}
		ArgV.push_back(nullptr);
		return VerseCLRMain(int(Args.size()), ArgV.data());
	}

	JNIEXPORT jint JNI_OnLoad(JavaVM* InJavaVM, void* Reserved)
	{
		return JNI_VERSION_1_6;
	}
}

#endif // PLATFORM_ANDROID

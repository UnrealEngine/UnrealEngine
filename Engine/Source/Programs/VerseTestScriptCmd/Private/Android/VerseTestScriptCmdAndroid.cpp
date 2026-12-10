// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if PLATFORM_ANDROID

#include "CoreMinimal.h"
#include "Containers/StringConv.h"
#include "HostProperties.h"

#include <jni.h>
#include <android/asset_manager.h>

// On Android the program is a library in an APK, started by the low level tests' TestActivity, which calls runTests.

int32 tchar_main(int32 ArgC, TCHAR* ArgV[]);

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

// TestActivity passes getFilesDir() and getExternalFilesDir(null). As Launch does, the engine's files live under the external one.
static bool SetFilePathGlobals(const FString& InternalPath, const FString& ExternalPath)
{
	if (InternalPath.IsEmpty() || ExternalPath.IsEmpty())
	{
		FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VerseTestScriptCmd: missing files dir (internal '%s', external '%s')\n"), *InternalPath, *ExternalPath);
		return false;
	}
	GInternalFilePath = InternalPath;
	GInternalFilePath.RemoveFromEnd(TEXT("/"));
	GExternalFilePath = ExternalPath;
	GExternalFilePath.RemoveFromEnd(TEXT("/"));
	GFilePathBase = GExternalFilePath;
	FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VerseTestScriptCmd: InternalFilePath '%s', ExternalFilePath '%s', FilePathBase '%s'\n"),
		*GInternalFilePath, *GExternalFilePath, *GFilePathBase);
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
		// The engine and uLang initialize once per process.
		static bool bRan = false;
		if (bRan)
		{
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("VerseTestScriptCmd: runTests can only run once per process\n"));
			return 1;
		}
		bRan = true;

		const jsize ArgCount = Env->GetArrayLength(JArgs);
		TArray<FString> Args;
		const char* Path = Env->GetStringUTFChars(JPath, nullptr);
		Args.Add(UTF8_TO_TCHAR(Path ? Path : ""));
		Env->ReleaseStringUTFChars(JPath, Path);
		for (jsize Index = 0; Index < ArgCount; ++Index)
		{
			jstring JArg = (jstring)Env->GetObjectArrayElement(JArgs, Index);
			const char* Arg = Env->GetStringUTFChars(JArg, nullptr);
			// TestActivity passes one empty argument for an empty command line.
			if (Arg != nullptr && *Arg != '\0')
			{
				Args.Add(UTF8_TO_TCHAR(Arg));
			}
			Env->ReleaseStringUTFChars(JArg, Arg);
			Env->DeleteLocalRef(JArg);
		}

		if (!SetFilePathGlobals(JStringToFString(Env, JInternalFilePath), JStringToFString(Env, JExternalFilePath)))
		{
			return 1;
		}

		// The allocator asserts on a single multi-GiB block (MallocBinned3.cpp), even on phones with more than 8 GB.
		FHostProperties::DisableLargeAllocations();

		TArray<TCHAR*> ArgV;
		for (FString& Arg : Args)
		{
			ArgV.Add(Arg.GetCharArray().GetData());
		}
		return tchar_main(ArgV.Num(), ArgV.GetData());
	}

	JNIEXPORT jint JNI_OnLoad(JavaVM* InJavaVM, void* Reserved)
	{
		return JNI_VERSION_1_6;
	}
}

#endif // PLATFORM_ANDROID

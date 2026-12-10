// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebGPUTint.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <pthread.h>
#endif

#if WITH_UE_TINT
THIRD_PARTY_INCLUDES_START
#include "ue_tint.h"
THIRD_PARTY_INCLUDES_END
#endif

namespace UE::WebGPUShaderFormat
{
#if WITH_UE_TINT
	// Tint recurses with a shader's nesting; deep shaders need more stack than a task thread has
	static constexpr uint32 TintStackBytes = 8u << 20;

	class FTintCall final : public FRunnable
	{
	public:
		explicit FTintCall(TFunctionRef<void()> InWork)
			: Work(InWork)
		{
		}

		virtual uint32 Run() override
		{
			Work();
			return 0;
		}

	private:
		TFunctionRef<void()> Work;
	};

	static uint64 GetCurrentThreadStackBytes()
	{
		thread_local const uint64 Bytes = []() -> uint64
		{
#if PLATFORM_WINDOWS
			ULONG_PTR Low = 0;
			ULONG_PTR High = 0;
			::GetCurrentThreadStackLimits(&Low, &High);
			return uint64(High - Low);
#elif PLATFORM_MAC
			return uint64(pthread_get_stacksize_np(pthread_self()));
#else
			size_t Size = 0;
			pthread_attr_t Attr;
			if (pthread_getattr_np(pthread_self(), &Attr) == 0)
			{
				pthread_attr_getstacksize(&Attr, &Size);
				pthread_attr_destroy(&Attr);
			}
			return uint64(Size);
#endif
		}();
		return Bytes;
	}

#if !PLATFORM_WINDOWS
	static bool RunOnOwnThread(TFunctionRef<void()> Work)
	{
		pthread_attr_t Attr;
		if (pthread_attr_init(&Attr) != 0)
		{
			return false;
		}
		pthread_attr_setstacksize(&Attr, TintStackBytes);
		pthread_t Thread;
		const int Error = pthread_create(&Thread, &Attr, [](void* Arg) -> void*
		{
			(*static_cast<TFunctionRef<void()>*>(Arg))();
			return nullptr;
		}, &Work);
		pthread_attr_destroy(&Attr);
		if (Error != 0)
		{
			return false;
		}
		pthread_join(Thread, nullptr);
		return true;
	}
#endif

	static bool RunWithTintStack(TFunctionRef<void()> Work)
	{
		if (GetCurrentThreadStackBytes() >= TintStackBytes)
		{
			Work();
			return true;
		}
#if !PLATFORM_WINDOWS
		if (!FPlatformProcess::SupportsMultithreading())
		{
			return RunOnOwnThread(Work);
		}
#endif
		FTintCall Call(Work);
		FRunnableThread* Thread = FRunnableThread::Create(&Call, TEXT("WebGPUTintCall"), TintStackBytes, TPri_Normal);
		if (!Thread)
		{
			return false;
		}

		Thread->WaitForCompletion();
		delete Thread;
		return true;
	}

	static FString TintText(const char* Text, size_t Len)
	{
		if (!Text || Len == 0)
		{
			return FString();
		}
		const FUTF8ToTCHAR Converted(Text, int32(Len));
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}
#endif

	uint32 GetTintVersionHash()
	{
#if WITH_UE_TINT
		static const uint32 Hash = HashCombine(GetTypeHash(FString(UTF8_TO_TCHAR(UETint_Version()))), GetTypeHash(FString(TEXT(UETINT_KIT_VERSION))));
		return Hash;
#else
		return 0;
#endif
	}

	ETintResult TranslateSpirvToWgsl(TConstArrayView<uint32> Spirv, FString& OutWgsl, FString& OutError)
	{
#if WITH_UE_TINT
		if (UETint_ApiVersion() != UETINT_API_VERSION)
		{
			OutError = FString::Printf(TEXT("ue_tint API version %u, expected %u"), UETint_ApiVersion(), UETINT_API_VERSION);
			return ETintResult::Unavailable;
		}

		UETintOptions Options = {};
		Options.struct_size = sizeof(Options);
		Options.flags = UETINT_FLAG_ALLOW_NON_UNIFORM_DERIVATIVES | UETINT_FLAG_DISABLE_IR_VALIDATION_ASSERTS | UETINT_FLAG_SKIP_REDUNDANT_IR_VALIDATION;

		UETintResult Result = {};
		if (!RunWithTintStack([&]() { UETint_SpirvToWgsl(Spirv.GetData(), size_t(Spirv.Num()), &Options, &Result); }))
		{
			OutError = TEXT("Tint could not run: its call thread did not start");
			return ETintResult::Unavailable;
		}

		ETintResult Status = ETintResult::Translated;
		switch (Result.status)
		{
		case UETINT_STATUS_OK:
			OutWgsl = TintText(Result.wgsl, Result.wgsl_len);
			break;
		case UETINT_STATUS_ERROR:
		case UETINT_STATUS_ICE:
			Status = ETintResult::ShaderFailed;
			OutError = FString::Printf(TEXT("Tint %s: %s%s"), Result.status == UETINT_STATUS_ICE ? TEXT("internal compiler error") : TEXT("error"),
				*TintText(Result.out_text, Result.out_len), *TintText(Result.err_text, Result.err_len));
			break;
		default:
			Status = ETintResult::Unavailable;
			OutError = FString::Printf(TEXT("Tint could not run (status %d): %s"), Result.status, *TintText(Result.err_text, Result.err_len));
			break;
		}
		UETint_FreeResult(&Result);
		return Status;
#else
		OutError = TEXT("This host has no Tint library: the WebGPU shader format compiles on Win64 x64, Mac and Linux only");
		return ETintResult::Unavailable;
#endif
	}

	ETintResult ValidateWgsl(const FString& Wgsl, FString& OutError)
	{
#if WITH_UE_TINT
		UETintOptions Options = {};
		Options.struct_size = sizeof(Options);
		Options.flags = UETINT_FLAG_VALIDATE_SKIP_GENERATE;
		const FTCHARToUTF8 Text(*Wgsl);
		UETintResult Result = {};
		if (!RunWithTintStack([&]() { UETint_ValidateWgsl(Text.Get(), size_t(Text.Length()), "shader.wgsl", &Options, &Result); }))
		{
			OutError = TEXT("Tint could not run: its call thread did not start");
			return ETintResult::Unavailable;
		}
		ETintResult Status = ETintResult::Translated;
		if (Result.status == UETINT_STATUS_ERROR || Result.status == UETINT_STATUS_ICE)
		{
			Status = ETintResult::ShaderFailed;
			OutError = FString::Printf(TEXT("Tint rejected the WGSL: %s%s"), *TintText(Result.out_text, Result.out_len), *TintText(Result.err_text, Result.err_len));
		}
		else if (Result.status != UETINT_STATUS_OK)
		{
			Status = ETintResult::Unavailable;
			OutError = FString::Printf(TEXT("Tint could not run (status %d): %s"), Result.status, *TintText(Result.err_text, Result.err_len));
		}
		UETint_FreeResult(&Result);
		return Status;
#else
		OutError = TEXT("This host has no Tint library");
		return ETintResult::Unavailable;
#endif
	}
}

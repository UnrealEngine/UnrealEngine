// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTEnvironment.h"

#if WITH_NNE_RUNTIME_LITERT

#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "NNELiteRT.h"
#include "NNERuntimeLiteRTLog.h"

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
#include "Containers/StringConv.h"
#endif

DEFINE_LOG_CATEGORY(LogNNELiteRT);

namespace UE::NNERuntimeLiteRT::Private
{
	namespace DllHelper
	{
		static bool GetDllHandle(const FString& DllPath, TArray<void*>& DllHandles)
		{
#if !defined(LITERT_SHAREDLIB_FILENAME_ONLY)
			if (!FPaths::FileExists(DllPath))
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to find the third party library %ls.", *DllPath);
				return false;
			}
#endif

			void* DllHandle = FPlatformProcess::GetDllHandle(*DllPath);
			if (!DllHandle)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to load the third party library %ls.", *DllPath);
				return false;
			}

			DllHandles.Add(DllHandle);
			return true;
		}
	} // namespace DllHelper

	TSharedPtr<FLiteRTEnvironment> FLiteRTEnvironment::Make(const FString& SharedLibPath, const TOptional<FNpuDispatchSetup>& NpuSetup)
	{
		TSharedRef<FLiteRTEnvironment> NewEnvironment = MakeShared<FLiteRTEnvironment>();
		NewEnvironment->NpuDispatchSetup = NpuSetup;

		if (!DllHelper::GetDllHandle(SharedLibPath, NewEnvironment->Runtime.DllHandles.Handles))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "Failed to load LiteRT shared library. NNERuntimeLiteRT will not be available.");
			return {};
		}

		UE_LOGF(LogNNERuntimeLiteRT, Display, "LiteRT shared library loaded successfully (%ls)", *SharedLibPath);

		int Resolved = 0;
		int Total = 0;
		if (!UE::NNELiteRT::PopulateRuntimeCApi(NewEnvironment->Runtime.DllHandles.Handles[0], NewEnvironment->Runtime.CApiTable, &Resolved, &Total))
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "LiteRT C-API resolution failed (resolved %d/%d function pointers). NNERuntimeLiteRT will not be available.", Resolved, Total);
			return {};
		}
		UE_LOGF(LogNNERuntimeLiteRT, Display, "LiteRT C-API resolved (%d/%d function pointers)", Resolved, Total);

		TArray<litert::EnvironmentOptions::Option> EnvironmentOptionList;
		EnvironmentOptionList.Emplace(litert::EnvironmentOptions::Tag::kSystemRuntimeHandle, static_cast<const void*>(&NewEnvironment->Runtime.CApiTable));

		// LiteRT's own logging goes to stderr: info at Verbose, silent otherwise.
		EnvironmentOptionList.Emplace(litert::EnvironmentOptions::Tag::kMinLoggerSeverity, static_cast<int64_t>(UE_LOG_ACTIVE(LogNNERuntimeLiteRT, Verbose) ? kLiteRtLogSeverityInfo : kLiteRtLogSeveritySilent));

		// LiteRT's default also probes GPU and NPU and warns when they fail to load.
		LiteRtHwAcceleratorSet AutoRegisterAccelerators = kLiteRtHwAcceleratorCpu;

		if (NewEnvironment->NpuDispatchSetup.IsSet())
		{
#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
			const auto NpuLibraryDirUtf8 = StringCast<UTF8CHAR>(*NewEnvironment->NpuDispatchSetup->Directory);
			const absl::string_view NpuLibraryDirView((const char*)NpuLibraryDirUtf8.Get(), NpuLibraryDirUtf8.Length());

			EnvironmentOptionList.Emplace(litert::EnvironmentOptions::Tag::kDispatchLibraryDir, NpuLibraryDirView);
			AutoRegisterAccelerators |= kLiteRtHwAcceleratorNpu;
			if (NewEnvironment->NpuDispatchSetup->bJitCompilerPresent)
			{
				EnvironmentOptionList.Emplace(litert::EnvironmentOptions::Tag::kCompilerPluginLibraryDir, NpuLibraryDirView);
			}
#endif
		}

		EnvironmentOptionList.Emplace(litert::EnvironmentOptions::Tag::kAutoRegisterAccelerators, static_cast<int64_t>(AutoRegisterAccelerators));

		const litert::EnvironmentOptions EnvironmentOptions(absl::MakeConstSpan(EnvironmentOptionList.GetData(), EnvironmentOptionList.Num()));

		litert::Expected<litert::Environment> EnvironmentOr = litert::Environment::Create(EnvironmentOptions);
		if (!EnvironmentOr)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Error, "litert::Environment::Create failed: %hs", EnvironmentOr.Error().Message().c_str());
			return {};
		}
		NewEnvironment->LiteRTEnvironment.Emplace(MoveTemp(*EnvironmentOr));
		UE_LOGF(LogNNERuntimeLiteRT, Display, "LiteRT environment created");

		return NewEnvironment;
	}
} // namespace UE::NNERuntimeLiteRT::Private

#endif // WITH_NNE_RUNTIME_LITERT

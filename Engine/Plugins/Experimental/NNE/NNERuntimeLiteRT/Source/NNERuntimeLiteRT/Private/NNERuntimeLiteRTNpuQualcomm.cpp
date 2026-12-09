// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeLiteRTNpuQualcomm.h"

#if WITH_NNE_LITERT_NPU_QUALCOMM

#include "Misc/Optional.h"
#include "NNERuntimeLiteRTNpuQualcommSocTable.h"
#include "NNERuntimeLiteRTNpuSupport.h"
#include "NNERuntimeLiteRTNpuVendor.h"

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include <cstdlib>
#endif

namespace UE::NNERuntimeLiteRT::Private
{
	namespace QualcommDetail
	{
		TOptional<int32> FindHexagonArch(FStringView CanonicalSoc)
		{
			for (const FQualcommSoc& Entry : QualcommSocTable::GStagedSocs)
			{
				if (CanonicalSoc.Equals(Entry.Model, ESearchCase::CaseSensitive))
				{
					return Entry.HexagonArch;
				}
			}
			return {};
		}

		bool IsSocDeployable(FStringView CanonicalSoc)
		{
			return FindHexagonArch(CanonicalSoc).IsSet();
		}

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
		constexpr const TCHAR* AssetDirectory = TEXT("NNERuntimeLiteRT/Npu/Qualcomm"); // APK asset folder
		constexpr const TCHAR* ImageDirectoryLeaf = TEXT("NNERuntimeLiteRT/Npu/QualcommDsp"); // under codeCacheDir, beside the shim leaf the core resets after PrepareDevice
		constexpr const char* DspLibraryPathVariable = "ADSP_LIBRARY_PATH"; // the cDSP loads the Hexagon skel through this, not the host linker

		FString ImageName(int32 HexagonArch)
		{
			return FString::Printf(TEXT("libQnnHtpV%dSkel.so"), HexagonArch);
		}

		// Distinct staged architectures, ascending; the generator guarantees each has a Skel+Stub pair in the APK.
		TArray<int32> StagedHexagonArchs()
		{
			TArray<int32> HexagonArchs;
			for (const FQualcommSoc& Entry : QualcommSocTable::GStagedSocs)
			{
				HexagonArchs.AddUnique(Entry.HexagonArch);
			}
			HexagonArchs.Sort();
			return HexagonArchs;
		}
#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
	}

	constinit const FNpuVendorIdentity GQualcommVendorIdentity = { TEXT("Qualcomm"), TEXT("Qualcomm"), /*bSupportsJit=*/ true, &QualcommDetail::IsSocDeployable };

#if WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
	// ro.soc.manufacturer ("QTI") exists from API 31; ro.hardware ("qcom") also covers devices that do not set it.
	bool IsQualcommSoc()
	{
		return ReadSystemProperty("ro.soc.manufacturer").Equals(TEXT("QTI"), ESearchCase::IgnoreCase) ||
			ReadSystemProperty("ro.hardware").Contains(TEXT("qcom"), ESearchCase::IgnoreCase);
	}

	// FNpuVendor::PrepareDevice: stages this device's Hexagon image(s) and exports the DSP loader path.
	ENpuDeviceDecision PrepareQualcommDevice(AAssetManager& Manager, FStringView DeviceSocModel, const FString& CodeCacheDir, FString& OutSummary, FString& OutReason)
	{
		using namespace QualcommDetail;

		// A resolved SoC stages its own image. An unresolved one stages every image, because QNN identifies the chip by
		// numeric id and its stub loads the skel matching its own architecture by name.
		TArray<int32> HexagonArchs;
		if (DeviceSocModel.IsEmpty())
		{
			HexagonArchs = StagedHexagonArchs();
		}
		else
		{
			const TOptional<int32> HexagonArch = FindHexagonArch(DeviceSocModel);
			if (!HexagonArch.IsSet())
			{
				OutReason = FString::Printf(TEXT("SoC '%.*s' is not in this build's staged support matrix"), DeviceSocModel.Len(), DeviceSocModel.GetData());
				return ENpuDeviceDecision::Unsupported;
			}
			HexagonArchs.Add(HexagonArch.GetValue());
		}

		// Recreated every launch; the cDSP opens the images by path.
		const FString ImageDirectory = CodeCacheDir / ImageDirectoryLeaf;
		if (!RemovePathRecursively(ImageDirectory))
		{
			OutReason = FString::Printf(TEXT("could not reset the image directory '%s'"), *ImageDirectory);
			return ENpuDeviceDecision::Failed;
		}
		FString Error;
		if (!EnsureDirectory(CodeCacheDir / TEXT("NNERuntimeLiteRT"), Error) ||
			!EnsureDirectory(CodeCacheDir / TEXT("NNERuntimeLiteRT") / TEXT("Npu"), Error) ||
			!EnsureDirectory(ImageDirectory, Error))
		{
			OutReason = FString::Printf(TEXT("could not create the image directory (%s)"), *Error);
			return ENpuDeviceDecision::Failed;
		}

		for (const int32 Arch : HexagonArchs)
		{
			const FString Name = ImageName(Arch);
			if (!CopyAssetToFile(Manager, FString(AssetDirectory) / Name, ImageDirectory / Name, Error))
			{
				OutReason = FString::Printf(TEXT("could not stage '%s' into '%s' (%s)"), *Name, *ImageDirectory, *Error);
				return ENpuDeviceDecision::Failed;
			}
		}

		// The DSP-side loader finds the images through this variable; set before the LiteRT environment is created.
		const auto ImageDirectoryUtf8 = StringCast<UTF8CHAR>(*ImageDirectory);
		setenv(DspLibraryPathVariable, (const char*)ImageDirectoryUtf8.Get(), /*overwrite=*/ 1);

		if (DeviceSocModel.IsEmpty())
		{
			OutSummary = FString::Printf(TEXT("all %d DSP images in '%s' (SoC unresolved)"), HexagonArchs.Num(), *ImageDirectory);
		}
		else
		{
			OutSummary = FString::Printf(TEXT("DSP image '%s' in '%s'"), *ImageName(HexagonArchs[0]), *ImageDirectory);
		}
		return ENpuDeviceDecision::Ready;
	}

	constinit const FNpuVendor GQualcommVendor =
	{
		&GQualcommVendorIdentity,
		QualcommDetail::AssetDirectory,
		TEXT("libLiteRtDispatch_Qualcomm.so"),
		TEXT("libLiteRtCompilerPlugin_Qualcomm.so"),
		"libcdsprpc.so", // FastRPC; DT_NEEDED by every libQnnHtpV*Stub.so
		&PrepareQualcommDevice
	};
#endif // WITH_NNE_RUNTIME_LITERT_NPU && PLATFORM_ANDROID
}

#endif // WITH_NNE_LITERT_NPU_QUALCOMM

// Copyright Epic Games, Inc. All Rights Reserved.

#include "NNERuntimeLiteRT.h"

#if WITH_NNE_RUNTIME_LITERT

#include "NNEModelData.h"
#include "NNERuntimeLiteRTEnvironment.h"
#include "NNERuntimeLiteRTLog.h"
#include "NNERuntimeLiteRTModel.h"
#include "NNERuntimeLiteRTModelData.h"
#include "NNERuntimeLiteRTSettings.h"
#include "NNERuntimeLiteRTNpuVendor.h"

#if WITH_EDITOR
#include "Interfaces/ITargetPlatform.h"
#include "Misc/ConfigCacheIni.h"
#include "NNERuntimeLiteRTAotCompiler.h"
#include "NNERuntimeLiteRTAotEmit.h"

namespace UE::NNERuntimeLiteRT::Private::CookDetail
{
	bool IsAndroidTarget(const ITargetPlatform* TargetPlatform)
	{
		return TargetPlatform && TargetPlatform->IniPlatformName().StartsWith(TEXT("Android"));
	}

	bool GetBoolConfig(const ITargetPlatform* TargetPlatform, const TCHAR* Key, bool bDefault)
	{
		bool bValue = bDefault;
		TargetPlatform->GetConfigSystem()->GetBool(TEXT("NNERuntimeLiteRT"), Key, bValue, GEngineIni);
		return bValue;
	}

	// Per-vendor NPU config lives under [NNERuntimeLiteRT.<VendorTag>], can be empty
	TArray<FString> GetConfiguredSocs(const ITargetPlatform* TargetPlatform, const FString& VendorTag)
	{
		TArray<FString> Raw;
		TargetPlatform->GetConfigSystem()->GetArray(*(FString(TEXT("NNERuntimeLiteRT.")) + VendorTag), TEXT("SocModels"), Raw, GEngineIni);
		return CanonicalizeSocModels(Raw);
	}
}
#endif // WITH_EDITOR

FString UNNERuntimeLiteRT::GetRuntimeName() const
{
	return TEXT("NNERuntimeLiteRT");
}

UObject* UNNERuntimeLiteRT::CreateDefaultRuntimeSettings() const
{
	return NewObject<UNNERuntimeLiteRTSettings>();
}

UNNERuntimeLiteRT::ECanCreateModelDataStatus UNNERuntimeLiteRT::CanCreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const
{
	return (!FileData.IsEmpty() && FileType.Compare(TEXT("tflite"), ESearchCase::IgnoreCase) == 0)
		? ECanCreateModelDataStatus::Ok
		: ECanCreateModelDataStatus::FailFileIdNotSupported;
}

TSharedPtr<UE::NNE::FSharedModelData> UNNERuntimeLiteRT::CreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform)
{
#if WITH_EDITOR
	if (CanCreateModelData(FileType, FileData, AdditionalFileData, FileId, TargetPlatform) != ECanCreateModelDataStatus::Ok)
	{
		UE_LOGF(LogNNERuntimeLiteRT, Error, "Cannot create the model data with id %ls (Filetype: %ls)", *FileId.ToString(EGuidFormats::Digits).ToLower(), *FileType);
		return {};
	}

	using namespace UE::NNERuntimeLiteRT::Private;

	FModelData ModelData;
	ModelData.FileData = FileData;

	UNNERuntimeLiteRTSettings* Settings = NewObject<UNNERuntimeLiteRTSettings>();
	if (UNNEModelData::DeserializeRuntimeSettings(AdditionalFileData, *Settings) != UNNEModelData::EDeserializeRuntimeSettings::Success)
	{
		UE_LOGF(LogNNERuntimeLiteRT, Warning, "Failed to deserialize LiteRT runtime settings for id %ls.", *FileId.ToString(EGuidFormats::Digits).ToLower());
		return {};
	}
	const bool bRequireAot = Settings->NpuCompilationPolicy == ENNERuntimeLiteRTNpuCompilationPolicy::AotOnly;
	const bool bEnableAot = Settings->NpuCompilationPolicy != ENNERuntimeLiteRTNpuCompilationPolicy::JitOnly;
	ModelData.bRequireAot = bRequireAot;

	// OwnedBuffers backs the AOT variant byte views; it must outlive Store below.
	TArray<TArray64<uint8>> OwnedBuffers;
	if (bEnableAot && CookDetail::IsAndroidTarget(TargetPlatform))
	{
		TArray<FAotCompileTarget> Targets;
		for (const FNpuVendorIdentity& Vendor : GetNpuVendorRegistry())
		{
			TArray<FString> TargetSocs = CookDetail::GetConfiguredSocs(TargetPlatform, Vendor.VendorTag);
			
#if WITH_NNE_LITERT_AOT_HOST
			FAotToolchainManifest Toolchain;
			FString ToolchainError;
			if (GetAotToolchainManifest(Vendor, Toolchain, ToolchainError))
			{
				if (!TargetSocs.IsEmpty())
				{
					const TArray<FString> Unsupported = TargetSocs.FilterByPredicate([&Toolchain](const FString& Soc) { return !Toolchain.SocModels.Contains(Soc); });
					if (Unsupported.Num() > 0)
					{
						UE_LOGF(LogNNERuntimeLiteRT, Warning, "SoC(s) '%ls' are not supported by the %ls AOT toolchain; fix [NNERuntimeLiteRT.%ls] SocModels. Aborting model data for id %ls",
							*FString::Join(Unsupported, TEXT("', '")), Vendor.ManufacturerTag, Vendor.VendorTag, *FileId.ToString(EGuidFormats::Digits).ToLower());
						return {};
					}
				}
				else
				{
					TargetSocs = MoveTemp(Toolchain.SocModels);
				}
			}
			else
			{
				UE_LOGF(LogNNERuntimeLiteRT, Display, "Cannot pre-validate [NNERuntimeLiteRT.%ls] SocModels against the %ls AOT toolchain: %ls", Vendor.VendorTag, Vendor.ManufacturerTag, *ToolchainError);
			}
#endif

			for (const FString& Soc : TargetSocs)
			{
				Targets.Add(FAotCompileTarget{ &Vendor, Soc });
			}
		}
		if (Targets.IsEmpty())
		{
			if (GetNpuVendorRegistry().IsEmpty())
			{
				UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU AOT enabled but no NPU vendor is compiled into this build; SocModels configuration is ignored");
			}
			else
			{
				UE_LOGF(LogNNERuntimeLiteRT, Warning, "NPU AOT enabled but no SoCs configured");
			}
		}

		const bool bStrict = CookDetail::GetBoolConfig(TargetPlatform, TEXT("bStrictAotCook"), false);
#if WITH_NNE_LITERT_AOT_HOST
		TUniquePtr<ILiteRTAotCompiler> Compiler = MakeLiteRTAotCompiler();
#else
		TUniquePtr<ILiteRTAotCompiler> Compiler = MakeUnavailableAotCompiler(TEXT("the AOT host toolchain is not available on this cook platform"));
#endif

		FAotEmitSummary Summary;
		const bool bProceed = EmitAotVariants(ModelData, FileData, *Compiler, Targets, bRequireAot, bStrict,
			TEXT("Android"), TEXT("arm64-v8a"), OwnedBuffers, Summary);

		UE_LOGF(LogNNERuntimeLiteRT, Verbose, "AOT cook summary for id %ls: %ls", *FileId.ToString(EGuidFormats::Digits).ToLower(), *Summary.FinalDecision);
		for (const FAotVariant& Variant : ModelData.AotVariants)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Verbose, "AOT variant emitted: soc=%ls compiler='%ls' plugin='%ls' payload_sha=%ls",
				*Variant.Manifest.SocModel, *Variant.Manifest.CompilerVersion, *Variant.Manifest.CompilerPluginVersion, *Variant.Manifest.PayloadHash.ToString());
		}
		for (const FString& Reason : Summary.Reasons)
		{
			UE_LOGF(LogNNERuntimeLiteRT, Warning, "AOT variant omitted: %ls", *Reason);
		}
		if (!bProceed)
		{
			// A strict cook surfaces the abort as a cook error so CI fails; a local cook degrades with a warning.
			if (bStrict)
			{
				UE_LOGF(LogNNERuntimeLiteRT, Error, "AOT cook failed for id %ls; aborting model data", *FileId.ToString(EGuidFormats::Digits).ToLower());
			}
			else
			{
				UE_LOGF(LogNNERuntimeLiteRT, Warning, "AOT cook failed for id %ls; aborting model data", *FileId.ToString(EGuidFormats::Digits).ToLower());
			}
			return {};
		}
	}

	TArray64<uint8> SerializedBytes;
	if (!ModelData.Store(SerializedBytes))
	{
		UE_LOGF(LogNNERuntimeLiteRT, Warning, "Failed to serialize LiteRT model data for id %ls", *FileId.ToString(EGuidFormats::Digits).ToLower());
		return {};
	}

	UE_LOGF(LogNNERuntimeLiteRT, Display, "Cooked LiteRT blob v%d for %ls: plain=%" INT64_FMT " B, %d AOT variant(s)",
		FModelData::FormatVersion, TargetPlatform ? *TargetPlatform->IniPlatformName() : TEXT("editor"), FileData.Num(), ModelData.AotVariants.Num());

	return MakeShared<UE::NNE::FSharedModelData>(MakeSharedBufferFromArray(MoveTemp(SerializedBytes)), 0);
#else
	return {};
#endif
}

FString UNNERuntimeLiteRT::GetModelDataIdentifier(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const
{
	return FString::Printf(TEXT("NNERuntimeLiteRT-0x%08X-v%d"),
		UE::NNERuntimeLiteRT::Private::FModelData::FormatMagic,
		UE::NNERuntimeLiteRT::Private::FModelData::FormatVersion);
}

void UNNERuntimeLiteRTCpu::Init(TSharedRef<UE::NNERuntimeLiteRT::Private::FLiteRTEnvironment> InEnvironment)
{
	Environment = InEnvironment;
}

UNNERuntimeLiteRTCpu::ECanCreateModelCPUStatus UNNERuntimeLiteRTCpu::CanCreateModelCPU(const TObjectPtr<UNNEModelData> ModelData) const
{
	check(ModelData != nullptr);

	const TSharedPtr<UE::NNE::FSharedModelData> SharedData = ModelData->GetModelData(GetRuntimeName());
	if (!SharedData.IsValid())
	{
		return ECanCreateModelCPUStatus::Fail;
	}

	return UE::NNERuntimeLiteRT::Private::FModelData::IsCompatible(SharedData->GetView())
		? ECanCreateModelCPUStatus::Ok
		: ECanCreateModelCPUStatus::Fail;
}

TSharedPtr<UE::NNE::IModelCPU> UNNERuntimeLiteRTCpu::CreateModelCPU(const TObjectPtr<UNNEModelData> ModelData)
{
	check(ModelData != nullptr);

	// Defensive: module init guarantees this, but the check survives future refactors.
	if (!Environment.IsValid())
	{
		UE_LOGF(LogNNERuntimeLiteRT, Error, "LiteRT environment is not initialized; cannot create CPU model.");
		return {};
	}

	// Single lookup: inline validation avoids CanCreateModelCPU's extra fetch.
	const TSharedPtr<UE::NNE::FSharedModelData> SharedData = ModelData->GetModelData(GetRuntimeName());
	if (!SharedData.IsValid() ||
		!UE::NNERuntimeLiteRT::Private::FModelData::IsCompatible(SharedData->GetView()))
	{
		UE_LOGF(LogNNERuntimeLiteRT, Error, "Cannot create a CPU model from the model data with id %ls", *ModelData->GetFileId().ToString(EGuidFormats::Digits));
		return {};
	}

	return UE::NNERuntimeLiteRT::Private::FModelCpu::Make(Environment.ToSharedRef(), SharedData.ToSharedRef());
}

UNNERuntimeLiteRTCpuNpu::ECanCreateModelNPUStatus UNNERuntimeLiteRTCpuNpu::CanCreateModelNPU(const TObjectPtr<UNNEModelData> ModelData) const
{
	check(ModelData != nullptr);

	if (!Environment.IsValid())
	{
		return ECanCreateModelNPUStatus::Fail;
	}

	const TSharedPtr<UE::NNE::FSharedModelData> SharedData = ModelData->GetModelData(GetRuntimeName());
	if (!SharedData.IsValid())
	{
		return ECanCreateModelNPUStatus::Fail;
	}

	return UE::NNERuntimeLiteRT::Private::FModelData::IsCompatible(SharedData->GetView())
		? ECanCreateModelNPUStatus::Ok
		: ECanCreateModelNPUStatus::Fail;
}

TSharedPtr<UE::NNE::IModelNPU> UNNERuntimeLiteRTCpuNpu::CreateModelNPU(const TObjectPtr<UNNEModelData> ModelData)
{
	check(ModelData != nullptr);

	if (!Environment.IsValid())
	{
		UE_LOGF(LogNNERuntimeLiteRT, Error, "LiteRT environment is not initialized; cannot create NPU model.");
		return {};
	}

	// Single lookup: inline validation avoids CanCreateModelNPU's extra fetch.
	const TSharedPtr<UE::NNE::FSharedModelData> SharedData = ModelData->GetModelData(GetRuntimeName());
	if (!SharedData.IsValid() ||
		!UE::NNERuntimeLiteRT::Private::FModelData::IsCompatible(SharedData->GetView()))
	{
		UE_LOGF(LogNNERuntimeLiteRT, Error, "Cannot create an NPU model from the model data with id %ls", *ModelData->GetFileId().ToString(EGuidFormats::Digits));
		return {};
	}

	return UE::NNERuntimeLiteRT::Private::FModelNpu::Make(Environment.ToSharedRef(), SharedData.ToSharedRef());
}

#endif // WITH_NNE_RUNTIME_LITERT

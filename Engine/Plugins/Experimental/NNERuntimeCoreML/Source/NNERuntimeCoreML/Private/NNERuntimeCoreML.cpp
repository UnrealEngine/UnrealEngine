// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifdef WITH_NNE_RUNTIME_COREML

#include "NNERuntimeCoreML.h"

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCoreMLHelper.h"
#include "NNERuntimeCoreMLLog.h"
#include "NNERuntimeCoreMLModel.h"
#include "NNERuntimeCoreMLModelData.h"
#include "NNERuntimeCoreMLUtils.h"

namespace UE::NNERuntimeCoreML::Private::Details
{
	UE::NNE::EResultStatus CanCreateModel(const TObjectPtr<UNNEModelData> ModelData, const FString& RuntimeName)
	{
		check(ModelData != nullptr);

		const TSharedPtr<UE::NNE::FSharedModelData> SharedData = ModelData->GetModelData(RuntimeName);
		if (!SharedData.IsValid())
		{
			return UE::NNE::EResultStatus::Fail;
		}

		FModelData CoreMLModelData;
		if (!CoreMLModelData.Load(SharedData->GetView()))
		{
			return UE::NNE::EResultStatus::Fail;
		}

		return UE::NNE::EResultStatus::Ok;
	}

	TSharedPtr<UE::NNERuntimeCoreML::Private::FModelCoreML> CreateModel(const TObjectPtr<UNNEModelData> ModelData, const FString& RuntimeName)
	{
		check(ModelData != nullptr);

		const TSharedPtr<UE::NNE::FSharedModelData> SharedData = ModelData->GetModelData(RuntimeName);
		if (!SharedData.IsValid())
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Cannot create a model with id %ls, since GetModelData failed", *ModelData->GetFileId().ToString(EGuidFormats::Digits));
			return {};
		}

		FModelData CoreMLModelData;
		if (!CoreMLModelData.Load(SharedData->GetView()))
		{
			UE_LOGF(LogNNERuntimeCoreML, Error, "Cannot create a model with id %ls, since loading of shared data failed", *ModelData->GetFileId().ToString(EGuidFormats::Digits));
			return {};
		}

		return MakeShared<UE::NNERuntimeCoreML::Private::FModelCoreML>(SharedData.ToSharedRef());
	}

	bool ModelTypeFromExtension(const FString& Extension, EModelType& OutModelType)
	{
		if (Extension == TEXT("mlmodel"))
		{
			OutModelType = EModelType::MLModel;
			return true;
		}
		if (Extension == TEXT("mlpackage"))
		{
			OutModelType = EModelType::MLPackage;
			return true;
		}
		return false;
	}
} // UE::NNERuntimeCoreML::Private::Details

UNNERuntimeCoreML::ECanCreateModelDataStatus UNNERuntimeCoreML::CanCreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const
{
#if WITH_EDITOR
	using namespace UE::NNERuntimeCoreML::Private;

	if (FileData.IsEmpty())
	{
		return ECanCreateModelDataStatus::Fail;
	}
	EModelType ModelType;
	if (!Details::ModelTypeFromExtension(FileType, ModelType))
	{
		return ECanCreateModelDataStatus::FailFileIdNotSupported;
	}
	return ECanCreateModelDataStatus::Ok;
#else
	return ECanCreateModelDataStatus::Fail;
#endif // WITH_EDITOR
}

TSharedPtr<UE::NNE::FSharedModelData> UNNERuntimeCoreML::CreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform)
{
#if WITH_EDITOR
	using namespace UE::NNERuntimeCoreML;
	using namespace UE::NNERuntimeCoreML::Private;

	if (CanCreateModelData(FileType, FileData, AdditionalFileData, FileId, TargetPlatform) != ECanCreateModelDataStatus::Ok)
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Cannot create the model data with id %ls (Filetype: %ls)", *FileId.ToString(EGuidFormats::Digits).ToLower(), *FileType);
		return {};
	}

	EModelType ModelType;
	if (!Details::ModelTypeFromExtension(FileType, ModelType))
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to get model type from extension '%ls'", *FileType);
		return {};
	}

	FModelDescription ModelDescription;
	FString Error;
	bool bSuccess = false;
	switch (ModelType)
	{
		case EModelType::MLModel:
			bSuccess = LoadDescriptionFromMLModel(FileData, ModelDescription, Error);
			break;
		case EModelType::MLPackage:
			bSuccess = LoadDescriptionFromMLPackage(FileData, ModelDescription, Error);
			break;
		default:
			Error = FString::Printf(TEXT("Unexpected model type %i"), static_cast<int>(ModelType));
			break;
	}
	if (!bSuccess)
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Failed to load model description: %ls", *Error);
		return {};
	}

	TConstArrayView64<uint8> ModelFileData = FileData;
#if defined(__APPLE__)
	TArray64<uint8> CompiledModel;
	FString CompiledModelPath;
	if (!CompileModel(FileData, FileId, ModelType, /*bCached*/false, CompiledModelPath, Error))
	{
		UE_LOGF(LogNNERuntimeCoreML, Warning, "Model compilation of model with id %ls and file type %ls failed with error: '%ls'. Falling back to compiling at runtime.", 
				*FileId.ToString(EGuidFormats::Digits).ToLower(), *FileType, *Error);
	}
	else
	{
		if (!UE::NNERuntimeCoreML::LoadDirectoryToArray(CompiledModel, CompiledModelPath))
		{
			UE_LOGF(LogNNERuntimeCoreML, Warning, "Failed to load compiled model with id %ls and file type %ls. Falling back to compiling at runtime.", 
				*FileId.ToString(EGuidFormats::Digits).ToLower(), *FileType);
		}
		else
		{
			ModelFileData = CompiledModel;
			ModelType = EModelType::MLModelC;
		}
		if (!FPlatformFileManager::Get().GetPlatformFile().DeleteDirectoryRecursively(*CompiledModelPath))
		{
			UE_LOGF(LogNNERuntimeCoreML, Warning, "Could not cleanup model temp directory %ls.", *CompiledModelPath);
		}
	}
#else
	UE_LOGF(LogNNERuntimeCoreML, Display, "Model compilation of model with file type %ls is only possible on Mac. Falling back to compiling at runtime.", *FileType);
#endif // defined(__APPLE__)

	FModelData ModelData
	{
		.ModelType = ModelType,
		.ModelDescription = ModelDescription,
		.FileId = FileId,
		.FileDataView = ModelFileData
	};
	
	TArray64<uint8> Result;
	if (!ModelData.Store(Result))
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Model data serialization failed");
		return {};
	}

	return MakeShared<UE::NNE::FSharedModelData>(MakeSharedBufferFromArray(MoveTemp(Result)), 0);
#else
	return {};
#endif // WITH_EDITOR
}

FString UNNERuntimeCoreML::GetModelDataIdentifier(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const
{
	return FileId.ToString(EGuidFormats::Digits) + "-" + FString::FromInt(UE::NNERuntimeCoreML::Private::FModelData::LatestVersion);
}

FString UNNERuntimeCoreML::GetRuntimeName() const
{
	return TEXT("NNERuntimeCoreML");
}

const TArray<FString>& UNNERuntimeCoreML::GetSupportedPlatforms() const
{
	static const TArray<FString> SupportedPlatforms = { TEXT("IOS"), TEXT("Mac") };
	return SupportedPlatforms;
}

UNNERuntimeCoreMLCpuGpu::ECanCreateModelCPUStatus UNNERuntimeCoreMLCpuGpu::CanCreateModelCPU(const TObjectPtr<UNNEModelData> ModelData) const
{
	return UE::NNERuntimeCoreML::Private::Details::CanCreateModel(ModelData, GetRuntimeName());
}

UNNERuntimeCoreMLCpuGpu::ECanCreateModelGPUStatus UNNERuntimeCoreMLCpuGpu::CanCreateModelGPU(const TObjectPtr<UNNEModelData> ModelData) const
{
	return UE::NNERuntimeCoreML::Private::Details::CanCreateModel(ModelData, GetRuntimeName());
}

UNNERuntimeCoreMLCpuGpuNpu::ECanCreateModelNPUStatus UNNERuntimeCoreMLCpuGpuNpu::CanCreateModelNPU(const TObjectPtr<UNNEModelData> ModelData) const
{
	if (!UE::NNERuntimeCoreML::Private::IsNPUAvailable())
	{
		return UNNERuntimeCoreMLCpuGpuNpu::ECanCreateModelNPUStatus::Fail;
	}
	return UE::NNERuntimeCoreML::Private::Details::CanCreateModel(ModelData, GetRuntimeName());
}

TSharedPtr<UE::NNE::IModelCPU> UNNERuntimeCoreMLCpuGpu::CreateModelCPU(const TObjectPtr<UNNEModelData> ModelData)
{
	return UE::NNERuntimeCoreML::Private::Details::CreateModel(ModelData, GetRuntimeName());
}

TSharedPtr<UE::NNE::IModelGPU> UNNERuntimeCoreMLCpuGpu::CreateModelGPU(const TObjectPtr<UNNEModelData> ModelData)
{
	return UE::NNERuntimeCoreML::Private::Details::CreateModel(ModelData, GetRuntimeName());
}

TSharedPtr<UE::NNE::IModelNPU> UNNERuntimeCoreMLCpuGpuNpu::CreateModelNPU(const TObjectPtr<UNNEModelData> ModelData)
{
	if (!UE::NNERuntimeCoreML::Private::IsNPUAvailable())
	{
		return TSharedPtr<UE::NNE::IModelNPU>{};
	}
	return UE::NNERuntimeCoreML::Private::Details::CreateModel(ModelData, GetRuntimeName());
}

#endif // WITH_NNE_RUNTIME_COREML

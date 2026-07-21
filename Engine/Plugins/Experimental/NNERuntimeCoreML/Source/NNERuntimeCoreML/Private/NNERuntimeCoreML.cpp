// Copyright Epic Games, Inc. All Rights Reserved.

#ifdef WITH_NNE_RUNTIME_COREML

#include "NNERuntimeCoreML.h"

#include "CoreMinimal.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCoreMLLog.h"
#include "NNERuntimeCoreMLModel.h"
#include "NNERuntimeCoreMLModelData.h"
#include "NNERuntimeCoreMLNPUHelper.h"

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
} // UE::NNERuntimeCoreML::Private::Details

UNNERuntimeCoreML::ECanCreateModelDataStatus UNNERuntimeCoreML::CanCreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const
{
	if (FileData.IsEmpty())
	{
		return ECanCreateModelDataStatus::Fail;
	}

	const bool bIsMLModel = FileType.Compare("mlmodel", ESearchCase::IgnoreCase) == 0;
	const bool bIsMLPackage = FileType.Compare("mlpackage", ESearchCase::IgnoreCase) == 0;
	if (!bIsMLModel && !bIsMLPackage)
	{
		return ECanCreateModelDataStatus::FailFileIdNotSupported;
	}

	return ECanCreateModelDataStatus::Ok;
}

TSharedPtr<UE::NNE::FSharedModelData> UNNERuntimeCoreML::CreateModelData(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform)
{
	using namespace UE::NNERuntimeCoreML;

	if (CanCreateModelData(FileType, FileData, AdditionalFileData, FileId, TargetPlatform) != ECanCreateModelDataStatus::Ok)
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Cannot create the model data with id %ls (Filetype: %ls)", *FileId.ToString(EGuidFormats::Digits).ToLower(), *FileType);
		return {};
	}
	//Note: here the model should be optimized and the related mlmodelc binary blob saved instead of source model
	
	const bool bIsMLModel = FileType.Compare("mlmodel", ESearchCase::IgnoreCase) == 0;
	
	FModelData ModelData
	{
		.ModelType = bIsMLModel ? EModelType::MLModel : EModelType::MLPackage,
		.FileId = FileId,
		.FileDataView = FileData
	};
	
	TArray64<uint8> Result;
	if (!ModelData.Store(Result))
	{
		UE_LOGF(LogNNERuntimeCoreML, Error, "Model data serialization failed");
		return {};
	}

	return MakeShared<UE::NNE::FSharedModelData>(MakeSharedBufferFromArray(MoveTemp(Result)), 0);
}

FString UNNERuntimeCoreML::GetModelDataIdentifier(const FString& FileType, TConstArrayView64<uint8> FileData, const TMap<FString, TConstArrayView64<uint8>>& AdditionalFileData, const FGuid& FileId, const ITargetPlatform* TargetPlatform) const
{
	return FileId.ToString(EGuidFormats::Digits) + "-" + FString::FromInt(UE::NNERuntimeCoreML::FModelData::FormatVersion);
}

FString UNNERuntimeCoreML::GetRuntimeName() const
{
	return TEXT("NNERuntimeCoreML");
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

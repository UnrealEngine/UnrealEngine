// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef WITH_NNE_RUNTIME_COREML

#include "CoreMinimal.h"
#include "NNERuntimeCPU.h"
#include "NNETensor.h"
#include "NNETypes.h"

#if defined(__APPLE__)
@class MLModel;
#endif

namespace UE::NNE
{
	class FSharedModelData;
}

namespace UE::NNERuntimeCoreML::Private
{

class FModelInstanceCoreMLCpu : public NNE::IModelInstanceCPU
{
public:
	FModelInstanceCoreMLCpu() = default;
	virtual ~FModelInstanceCoreMLCpu();

	using ESetInputTensorShapesStatus = UE::NNE::IModelInstanceCPU::ESetInputTensorShapesStatus;
	using ERunSyncStatus = UE::NNE::IModelInstanceCPU::ERunSyncStatus;
	
	bool Init(TConstArrayView64<uint8> ModelData);

	virtual TConstArrayView<NNE::FTensorDesc> GetInputTensorDescs() const override;
	virtual TConstArrayView<NNE::FTensorDesc> GetOutputTensorDescs() const override;
	virtual TConstArrayView<NNE::FTensorShape> GetInputTensorShapes() const override;
	virtual TConstArrayView<NNE::FTensorShape> GetOutputTensorShapes() const override;
	virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<NNE::FTensorShape> InInputShapes) override;
	virtual ERunSyncStatus RunSync(TConstArrayView<NNE::FTensorBindingCPU> InInputTensors, TConstArrayView<NNE::FTensorBindingCPU> InOutputTensors) override;

private:
	TArray<NNE::FTensorShape>	InputTensorShapes;
	TArray<NNE::FTensorShape>	OutputTensorShapes;
	TArray<NNE::FTensorDesc>	InputSymbolicTensors;
	TArray<NNE::FTensorDesc>	OutputSymbolicTensors;
#if defined(__APPLE__)
	TArray<FString>				InputFeatureNames;
	TArray<FString>				OutputFeatureNames;
	MLModel *					CoreMLModelInstance;
#endif
};

class FModelCoreMLCpu : public NNE::IModelCPU
{
public:
	FModelCoreMLCpu(TSharedRef<NNE::FSharedModelData> InModelData);
	virtual ~FModelCoreMLCpu() = default;

	virtual TSharedPtr<NNE::IModelInstanceCPU> CreateModelInstanceCPU() override;

private:
	TSharedRef<NNE::FSharedModelData> ModelData;
};
	
} // UE::NNERuntimeCoreML::Private

#endif // WITH_NNE_RUNTIME_COREML

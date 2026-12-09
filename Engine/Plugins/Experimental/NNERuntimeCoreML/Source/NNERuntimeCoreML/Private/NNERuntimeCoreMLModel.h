// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef WITH_NNE_RUNTIME_COREML

#include "CoreMinimal.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeGPU.h"
#include "NNERuntimeNPU.h"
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

enum class EComputeDevice : uint8
{
	CPU,
	GPU,
	NPU
};

class FModelInstanceCoreML : public NNE::IModelInstanceCPU, public NNE::IModelInstanceGPU, public NNE::IModelInstanceNPU
{
public:
	FModelInstanceCoreML();
	virtual ~FModelInstanceCoreML();

	using ESetInputTensorShapesStatus = UE::NNE::IModelInstanceCPU::ESetInputTensorShapesStatus;
	using ERunSyncStatus = UE::NNE::IModelInstanceCPU::ERunSyncStatus;
	
	bool Init(TConstArrayView64<uint8> ModelData, EComputeDevice ComputeDevice);

	virtual TConstArrayView<NNE::FTensorDesc> GetInputTensorDescs() const override;
	virtual TConstArrayView<NNE::FTensorDesc> GetOutputTensorDescs() const override;
	virtual TConstArrayView<NNE::FTensorShape> GetInputTensorShapes() const override;
	virtual TConstArrayView<NNE::FTensorShape> GetOutputTensorShapes() const override;
	virtual ESetInputTensorShapesStatus SetInputTensorShapes(TConstArrayView<NNE::FTensorShape> InInputShapes) override;
	virtual ERunSyncStatus RunSync(TConstArrayView<NNE::FTensorBindingCPU> InInputTensors, TConstArrayView<NNE::FTensorBindingCPU> InOutputTensors) override;

private:
	TArray<NNE::FTensorShape>	InputTensorShapes;
	TArray<NNE::FTensorShape>	OutputTensorShapes;
	TArray<NNE::FTensorDesc>	InputTensorDescs;
	TArray<NNE::FTensorDesc>	OutputTensorDescs;
	bool bOutputTensorDescsValid = false;
#if defined(__APPLE__)
	MLModel* CoreMLModelInstance;
#endif
};

class FModelCoreML : public NNE::IModelCPU, public NNE::IModelGPU, public NNE::IModelNPU
{
public:
	FModelCoreML(TSharedRef<NNE::FSharedModelData> InModelData) : ModelData(InModelData) {};
	virtual ~FModelCoreML() = default;

	virtual TSharedPtr<NNE::IModelInstanceCPU> CreateModelInstanceCPU() override;
	virtual TSharedPtr<NNE::IModelInstanceGPU> CreateModelInstanceGPU() override;
	virtual TSharedPtr<NNE::IModelInstanceNPU> CreateModelInstanceNPU() override;

private:
	TSharedPtr<FModelInstanceCoreML> CreateModelInstance(EComputeDevice ComputeDevice);

	TSharedRef<NNE::FSharedModelData> ModelData;
};
	
} // UE::NNERuntimeCoreML::Private

#endif // WITH_NNE_RUNTIME_COREML

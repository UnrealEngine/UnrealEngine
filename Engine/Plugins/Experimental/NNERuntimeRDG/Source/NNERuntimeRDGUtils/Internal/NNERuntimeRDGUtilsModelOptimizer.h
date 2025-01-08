// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "NNERuntimeFormat.h"
#include "NNERuntimeRDGUtilsModelOptimizerInterface.h"

namespace UE::NNE { class FAttributeMap; }

namespace UE::NNERuntimeRDGUtils::Internal
{

using FOptimizerOptionsMap = NNE::FAttributeMap;
	
NNERUNTIMERDGUTILS_API TUniquePtr<IModelOptimizer> CreateModelOptimizer(ENNEInferenceFormat InputFormat, ENNEInferenceFormat OutputFormat);

inline TUniquePtr<IModelOptimizer> CreateONNXToNNEModelOptimizer()
{
	return CreateModelOptimizer(ENNEInferenceFormat::ONNX, ENNEInferenceFormat::NNERT);
}

inline TUniquePtr<IModelOptimizer> CreateONNXToORTModelOptimizer()
{
	return CreateModelOptimizer(ENNEInferenceFormat::ONNX, ENNEInferenceFormat::ORT);
}

inline TUniquePtr<IModelOptimizer> CreateONNXToONNXModelOptimizer()
{
	return CreateModelOptimizer(ENNEInferenceFormat::ONNX, ENNEInferenceFormat::ONNX);
}

} // UE::NNERuntimeRDGUtils::Internal

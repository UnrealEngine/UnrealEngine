// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conversion/CascadeNiagaraUtils.h"

#include "Core/CascadeNiagaraConversionContexts.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"

namespace CascadeConv::Utils
{
	UCascadeConvScriptInput* TransformLocalToSimulation(UCascadeConvScriptInput* Input)
	{
		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Input);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
		return CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);
	}
}

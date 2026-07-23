// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/CascadeNiagaraConversionTypes.h"

class UCascadeConvScriptInput;

namespace CascadeConv::Utils
{
	UCascadeConvScriptInput* TransformLocalToSimulation(UCascadeConvScriptInput* Input);
}

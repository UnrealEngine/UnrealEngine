// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

class UNiagaraNodeAssignment;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeInput;
class UNiagaraNodeOutput;

namespace NiagaraAssetOperationsTests
{

UNiagaraNodeAssignment* AddAssignment(UNiagaraNodeOutput& Output, FName Name);
UNiagaraNodeInput* AddCurveInput(UNiagaraNodeFunctionCall& Module, FName Name);

}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"
#include "NiagaraTypes.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "UObject/StrongObjectPtr.h"

class UEdGraphPin;
class UNiagaraEmitter;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScriptVariable;
class UNiagaraSystem;

namespace NiagaraStandardConversion
{
/** Authors only existing Niagara modules and nested stock dynamic inputs. No Set rows or generated code. */
class FGraphBuilder
{
public:
	FGraphBuilder(UNiagaraEmitter& InEmitter, TArray<FString>& OutErrors, TArray<FString>& OutWarnings, const UNiagaraSystem* SourceSystem = nullptr);
	UNiagaraNodeFunctionCall* AddModule(const TCHAR* AssetPath, ENiagaraScriptUsage Usage);
	UNiagaraNodeFunctionCall* SetDynamic(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraTypeDefinition& Type, const TCHAR* AssetPath);
	bool SetEnum(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const TCHAR* DisplayValue);
	bool SetBool(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, bool Value);
	bool SetFloat(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, float Value);
	bool SetInt(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, int32 Value);
	bool SetVector2(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FVector2f Value);
	bool SetVector(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FVector3f Value);
	bool SetQuaternion(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FQuat4f Value);
	bool SetLinked(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FNiagaraVariableBase Value);
	bool SetEditCondition(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, bool bEnabled);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeFloat& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeInt& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeVector2& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionRangeVector3& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionFloat& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionVector2& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionVector3& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionColor& Value);
	bool SetDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionPosition& Value);
	bool SetCurveData(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionFloat& Value);
	/** Final publication guard, also checks that every authored function references a stock asset. */
	bool ValidateStandardStack();

private:
	bool Error(const UNiagaraNodeFunctionCall* Node, const TCHAR* InputName, const FString& Message);
	bool ValidateRead(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FNiagaraVariableBase Value);
	/** True for the parameters a Lightweight distribution can bind: the source system's User parameters and System attributes, and parameter collection parameters. */
	bool IsSourceBinding(const FNiagaraVariableBase& Value) const;
	bool ConfigureRandom(UNiagaraNodeFunctionCall& Node);
	UNiagaraNodeOutput* FindOutput(ENiagaraScriptUsage Usage, const TCHAR* Context);
	bool ResolveInput(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, FNiagaraVariable& OutVariable, UEdGraphPin*& OutStaticPin, UNiagaraScriptVariable*& OutScriptVariable, bool bRequireActive = true);
	UEdGraphPin* OverridePin(UNiagaraNodeFunctionCall& Node, const FNiagaraVariable& Variable, const UNiagaraScriptVariable* ScriptVariable);
	bool SetLiteral(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraVariable& Value);
	bool SetFloatDistribution(UNiagaraNodeFunctionCall& Node, const TCHAR* InputName, const FNiagaraDistributionBase& Distribution,
		TConstArrayView<float> Values, FVector2f TimeRange, int32 Channels, const FNiagaraTypeDefinition& Type, bool bAllowCurve);

	UNiagaraEmitter& Emitter;
	TArray<FString>& Errors;
	TArray<FString>& Warnings;
	TStrongObjectPtr<UNiagaraSystem> TraversalContext;
	TMap<const UNiagaraNodeFunctionCall*, ENiagaraScriptUsage> NodeUsages;
	TSet<FNiagaraVariableBase> UserBindings;
	TSet<FNiagaraVariableBase> SystemBindings;
};
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Core/CascadeNiagaraConversionTypes.h"

class UCascadeConvScriptInput;
class UCascadeConvScriptContext;
class UNiagaraClipboardFunctionInput;
class UNiagaraDataInterface;
class UNiagaraDataInterfaceCurve;
class UNiagaraDataInterfaceVector2DCurve;
class UNiagaraDataInterfaceVectorCurve;
class UNiagaraDataInterfaceVector4Curve;
class UUserDefinedStruct;

/**
 * Free-function port of the script-input / data-interface factory helpers from the original
 * UFXConverterUtilitiesLibrary. No Blueprint exposure.
 */
namespace CascadeConv
{
	FName GetNiagaraScriptInputTypeName(ECascadeConvScriptInputType InputType);

	FAssetData CreateAssetData(const FString& InPath);

	UCascadeConvScriptInput* CreateScriptInputLinkedEnum(const FString& ParameterNameString, const FString& UserDefinedEnumAssetPath);
	UCascadeConvScriptInput* CreateScriptInputLinkedParameter(FString ParameterNameString, ECascadeConvScriptInputType InputType);
	UCascadeConvScriptInput* CreateScriptInputFloat(float Value);
	UCascadeConvScriptInput* CreateScriptInputLinearColor(FLinearColor Value);
	UCascadeConvScriptInput* CreateScriptInputVec2(FVector2D Value);
	UCascadeConvScriptInput* CreateScriptInputVec4(FVector4f Value);
	UCascadeConvScriptInput* CreateScriptInputVector(FVector Value);
	UCascadeConvScriptInput* CreateScriptInputStruct(UUserDefinedStruct* Value);
	UCascadeConvScriptInput* CreateScriptInputEnum(const FString& UserDefinedEnumAssetPath, const FString& UserDefinedEnumValueNameString);
	UCascadeConvScriptInput* CreateScriptInputInt(int32 Value);
	UCascadeConvScriptInput* CreateScriptInputBool(bool Value);
	/** Wrap an already-built clipboard input (e.g. one extracted from a script context) so it can be reused as a nested input. */
	UCascadeConvScriptInput* CreateScriptInputFromExisting(const UNiagaraClipboardFunctionInput* Existing, ECascadeConvScriptInputType InputType);
	UCascadeConvScriptInput* CreateScriptInputDynamic(UCascadeConvScriptContext* DynamicInputScriptContext, ECascadeConvScriptInputType InputType);
	UCascadeConvScriptInput* CreateScriptInputDI(UNiagaraDataInterface* Value);

	UNiagaraDataInterfaceCurve* CreateFloatCurveDI(const TArray<FCascadeConvRichCurveKey>& Keys);
	UNiagaraDataInterfaceVector2DCurve* CreateVec2CurveDI(const TArray<FCascadeConvRichCurveKey>& X_Keys, const TArray<FCascadeConvRichCurveKey>& Y_Keys);
	UNiagaraDataInterfaceVectorCurve* CreateVec3CurveDI(const TArray<FCascadeConvRichCurveKey>& X_Keys, const TArray<FCascadeConvRichCurveKey>& Y_Keys, const TArray<FCascadeConvRichCurveKey>& Z_Keys);
	UNiagaraDataInterfaceVector4Curve* CreateVec4CurveDI(const TArray<FCascadeConvRichCurveKey>& X_Keys, const TArray<FCascadeConvRichCurveKey>& Y_Keys, const TArray<FCascadeConvRichCurveKey>& Z_Keys, const TArray<FCascadeConvRichCurveKey>& W_Keys);
}

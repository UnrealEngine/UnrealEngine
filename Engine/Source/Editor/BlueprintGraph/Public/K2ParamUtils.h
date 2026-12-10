// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"

#define UE_API BLUEPRINTGRAPH_API

class UEdGraphNode;
class UEdGraphPin;
class UFunction;

/** Helpers for the container/wildcard-parameter function metadata (FBlueprintMetadata::MD_*Param). */
struct FK2ParamUtils
{
	/** returns true if the ParameterName is marked as a SetParam in the relevant Function */
	static UE_API bool IsSetParam(const UFunction* Function, const FName ParameterName);

	/** returns true if the ParameterName is marked as a MapParam, MapKeyParam, or MapValueParam in the relevant Function */
	static UE_API bool IsMapParam(const UFunction* Function, const FName ParameterName);

	/** returns true if the ParameterName is marked as ArrayTypeDependentParams */
	static UE_API bool IsArrayDependentParam(const UFunction* Function, const FName ParameterName);

	/** returns true if the ParamaterName is marked as a Set, Map, or array param in the relevant function */
	static UE_API bool IsDynamicContainerParam(const UFunction* Function, const FName ParameterName);

	/** returns the first pin marked as an ArrayParam, usually returning nullptr */
	static UE_API UEdGraphPin* FindArrayParamPin(const UFunction* Function, const UEdGraphNode* Node);

	/** returns the first pin marked as an SetParam, usually returning nullptr */
	static UE_API UEdGraphPin* FindSetParamPin(const UFunction* Function, const UEdGraphNode* Node);

	/** returns the first pin marked as an MapParam, usually returning nullptr */
	static UE_API UEdGraphPin* FindMapParamPin(const UFunction* Function, const UEdGraphNode* Node);

	/** returns the first pin referred to in a , and | delineated list of pin names */
	static UE_API UEdGraphPin* FindPinFromMetaData(const UFunction* Function, const UEdGraphNode* Node, FName MetaData);

	/** Copy pin default values between nodes for any pins with matching names */
	static UE_API void CopyPinDefaults(const UEdGraphNode* NodeFrom, UEdGraphNode* NodeTo);
};

#undef UE_API

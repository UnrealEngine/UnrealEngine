// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

struct FLinearColor;

/** The UGraphEditorSettings colors K2 nodes and the K2 schema read. */
enum class EK2NodeColor : uint8
{
	BooleanPinType,
	BytePinType,
	ClassPinType,
	DefaultPinType,
	DelegatePinType,
	ExecutionPinType,
	IndexPinType,
	IntPinType,
	Int64PinType,
	InterfacePinType,
	NamePinType,
	ObjectPinType,
	RealPinType,
	RotatorPinType,
	SoftClassPinType,
	SoftObjectPinType,
	StringPinType,
	StructPinType,
	TextPinType,
	TransformPinType,
	VectorPinType,
	WildcardPinType,
	EventNodeTitle,
	ExecBranchNodeTitle,
	FunctionCallNodeTitle,
	FunctionTerminatorNodeTitle,
	ParentFunctionCallNodeTitle,
	PureFunctionCallNodeTitle,
};

/**
 * GraphEditor-implemented provider giving BlueprintGraph its UGraphEditorSettings node/pin colors
 * without a BlueprintGraph->GraphEditor link dependency. The implementation forwards to the live
 * settings CDO on every call (the settings can change at runtime). GraphEditor binds it at
 * static-init; the getters only run from node-rendering paths driven by GraphEditor UI, so the
 * provider is always bound by the time they are called.
 */
class IK2NodeColorProvider
{
public:
	virtual FLinearColor GetColor(EK2NodeColor Color) const = 0;

protected:
	~IK2NodeColorProvider() = default;
};

BLUEPRINTGRAPH_API void SetK2NodeColorProvider(const IK2NodeColorProvider* Provider);
BLUEPRINTGRAPH_API const IK2NodeColorProvider& GetK2NodeColorProvider();

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Math/Vector2D.h"

class UBehaviorTreeGraphNode;

/** The one measure of the script API's Auto Arrange copy that tests need; the rest is module-internal (BehaviorTreeGraphScriptingUtilsPrivate.h). */
namespace UE::BehaviorTreeScripting
{
	/** A node's size without a widget: fixed estimates, a row per decorator and service added to the base height. */
	BEHAVIORTREEEDITOR_API FVector2D EstimateNodeSize(const UBehaviorTreeGraphNode& Node);
}

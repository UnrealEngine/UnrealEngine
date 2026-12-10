// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

class UAnimBlueprint;
class UEdGraphNode;
class UObject;
class UPoseWatch;

// Editor-side animation-editor-utils operations callable from the runtime Engine module.
// The OnPoseWatchesChanged multicast delegate cannot be returned across the boundary, so its
// broadcast is exposed as BroadcastPoseWatchesChanged instead.
class IEditorAnimationEditorUtilsProvider
{
public:
	virtual ~IEditorAnimationEditorUtilsProvider() = default;

	virtual void BroadcastPoseWatchesChanged(UAnimBlueprint* AnimBlueprint, UEdGraphNode* Node) = 0;
	virtual void RemovePoseWatch(UPoseWatch* PoseWatch, UAnimBlueprint* AnimBlueprintIfKnown = nullptr) = 0;
	virtual void SetupDebugLinkedAnimInstances(UAnimBlueprint* InAnimBlueprint, UObject* InRootObjectBeingDebugged) = 0;
};

extern ENGINE_API IEditorAnimationEditorUtilsProvider* GEditorAnimationEditorUtilsProvider;

#endif // WITH_EDITOR

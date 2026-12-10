// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

#include "Containers/UnrealString.h"
#include "GameFramework/Actor.h"
#include "Templates/SubclassOf.h"

class UActorComponent;
class FProperty;

// Editor-side component-utils operations callable from the runtime Engine module.
class IEditorComponentUtilsProvider
{
public:
	virtual ~IEditorComponentUtilsProvider() = default;

	virtual UActorComponent* FindMatchingComponent(const UActorComponent* ComponentInstance, const TInlineComponentArray<UActorComponent*>& ComponentList) = 0;
	virtual FString GenerateValidVariableName(TSubclassOf<UActorComponent> InComponentClass, AActor* ComponentOwner) = 0;
	virtual FProperty* GetPropertyForEditableNativeComponent(const UActorComponent* NativeComponent) = 0;
	virtual bool IsValidVariableNameString(const UActorComponent* InComponent, const FString& InString) = 0;
};

extern ENGINE_API IEditorComponentUtilsProvider* GEditorComponentUtilsProvider;

#endif // WITH_EDITOR

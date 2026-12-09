// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityContainerInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityContainerInterface)

TMulticastDelegate<void(TNotNull<IEntityContainerInterface*>)> IEntityContainerInterface::OnAddEntitiesToScene;
TMulticastDelegate<void(TNotNull<IEntityContainerInterface*>)> IEntityContainerInterface::OnRemoveEntitiesFromScene;

UEntityContainerInterface::UEntityContainerInterface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{}
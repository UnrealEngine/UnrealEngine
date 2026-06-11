// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityContainerInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityContainerInterface)

TMulticastDelegate<void(TNotNull<IEntityContainerInterface*>)> IEntityContainerInterface::OnAddEntitiesToScene;
TMulticastDelegate<void(TNotNull<IEntityContainerInterface*>)> IEntityContainerInterface::OnRemoveEntitiesFromScene;

UEntityContainerInterface::UEntityContainerInterface(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{}
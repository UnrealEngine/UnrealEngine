// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityStateStream.h"
#include "StateStream/LightStateStream.h"
#include "StateStream/StateStreamTypes.h"

/** Registration of the light entity state streams */
REGISTER_ENTITY_STATE_STREAM(LightStateStream, UE::StateStream::Light::FEntity, UE::StateStream::FGameProducerType)
#if WITH_EDITOR
REGISTER_ENTITY_STATE_STREAM(InvisibleLightStateStream, UE::StateStream::Light::FInvisibleEntity, UE::StateStream::FGameProducerType)
#endif


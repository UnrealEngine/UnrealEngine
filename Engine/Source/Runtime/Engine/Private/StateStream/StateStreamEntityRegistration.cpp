// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityStateStream.h"
#include "StateStream/LightStateStream.h"
#include "StateStream/LocalFogVolumeStateStream.h"
#include "StateStream/SkyLightStateStream.h"
#include "StateStream/StateStreamTypes.h"

/** Registration of the light entity state streams */
REGISTER_ENTITY_STATE_STREAM(LightStateStream, UE::StateStream::Light::FEntity, UE::StateStream::FGameProducerType)
#if WITH_EDITOR
REGISTER_ENTITY_STATE_STREAM(InvisibleLightStateStream, UE::StateStream::Light::FInvisibleEntity, UE::StateStream::FGameProducerType)
#endif

REGISTER_ENTITY_STATE_STREAM(SkyLightStateStream, UE::StateStream::SkyLight::FEntity, UE::StateStream::FGameProducerType)
REGISTER_ENTITY_STATE_STREAM(LocalFogVolumeStateStream, UE::StateStream::LocalFogVolume::FEntity, UE::StateStream::FGameProducerType)

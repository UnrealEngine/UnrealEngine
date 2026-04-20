// Copyright Epic Games, Inc. All Rights Reserved.

#include "Net/Iris/ReplicationSystem/NetRootObjectFactoryConfig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetRootObjectFactoryConfig)

TConstArrayView<FNetRootObjectFactoryExtensionConfig> UNetRootObjectFactoryConfig::GetFactoryExtensionConfigs() const
{
	return MakeArrayView(FactoryExtensionConfigs);
}

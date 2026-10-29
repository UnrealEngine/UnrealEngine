// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Assembly/CharacterAssemblyConfig.h"

#include "MetaHumanCollectionPipeline.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterAssemblyConfig)

TSubclassOf<UMetaHumanCollectionPipeline> UCharacterAssemblyConfig::GetDefaultCollectionPipelineClass() const
{
	return DefaultCollectionPipelineClass.LoadSynchronous();
}

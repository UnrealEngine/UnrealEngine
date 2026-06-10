// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetsConfig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseAssetsConfig)

bool FVerseAssetConfig::IsParameterAvailableAtUploadedFNVersion(const FString& ParameterType, uint32 InVerseUploadedAtFNVersion) const
{
	const FVerseAssetParameterConfig* ParameterConfig = ParameterConfigs.FindByPredicate([ParameterType](const FVerseAssetParameterConfig& Config) { return Config.ParameterType == ParameterType; });
	return !ParameterConfig || ParameterConfig->PublicVersion <= InVerseUploadedAtFNVersion;
}

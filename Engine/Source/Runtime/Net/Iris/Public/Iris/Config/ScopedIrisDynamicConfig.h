// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Iris/Config/IrisDynamicConfig.h"
#include "Containers/Set.h"

namespace UE::Net
{

/**
 * FScopedIrisDynamicConfig is a helper class for FIrisDynamicConfig that unregisters all registered dynamic configs in its destructor.
 * Configs can be unregistered manually if desired. The API mimics FIrisDynamicConfig when it comes to registering and unregistering individual configs.
 */
class UE_EXPERIMENTAL(5.8, "Iris dynamic config API is experimental and subject to change.") FScopedIrisDynamicConfig
{
public:
	~FScopedIrisDynamicConfig()
	{
		UnregisterAllDynamicConfigs();
	}

	void RegisterDynamicConfig(FName UniqueConfigName, const FString& FilePath)
	{
		RegisteredConfigs.Add(UniqueConfigName);
		FIrisDynamicConfig::RegisterDynamicConfig(UniqueConfigName, FilePath);
	}

	void RegisterDynamicConfigBuffer(FName UniqueConfigName, const FString& VirtualFilePath, const FString& ConfigContents)
	{
		RegisteredConfigs.Add(UniqueConfigName);
		FIrisDynamicConfig::RegisterDynamicConfigBuffer(UniqueConfigName, VirtualFilePath, ConfigContents);
	}

	void RegisterDynamicConfigBuffer(FName UniqueConfigName, const FString& VirtualFilePath, FUtf8StringView ConfigContents)
	{
		RegisteredConfigs.Add(UniqueConfigName);
		FIrisDynamicConfig::RegisterDynamicConfigBuffer(UniqueConfigName, VirtualFilePath, ConfigContents);
	}

	void UnregisterDynamicConfig(FName UniqueConfigName)
	{
		RegisteredConfigs.Remove(UniqueConfigName);
		FIrisDynamicConfig::UnregisterDynamicConfig(UniqueConfigName);
	}

	void UnregisterAllDynamicConfigs()
	{
		for (FName ConfigName : RegisteredConfigs)
		{
			FIrisDynamicConfig::UnregisterDynamicConfig(ConfigName);
		}
		RegisteredConfigs.Empty();
	}
private:
	TSet<FName, DefaultKeyFuncs<FName>, TInlineSetAllocator<1>> RegisteredConfigs;
};

}

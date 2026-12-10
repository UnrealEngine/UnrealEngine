// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonValue.h"
#include "Templates/SharedPointer.h"
#include "Interfaces/IPluginManager.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

struct FPluginDescriptor;
class FPluginManager;
class IPlugin;
class FText;

namespace UE::Projects::Testing
{
/** Internal backing for content-free test fixtures. Not a runtime plugin/provider API. */
class FTransientPluginRegistry
{
public:
	/**
	 * Register an immutable descriptor without filesystem IO. Game thread only.
	 * A name stays owned until its registration is removed, and each registration gets a distinct filename.
	 * Type selects the root, SubDirectory the folder beneath it, matching where such a plugin really lives.
	 * Names and subdirectories are restricted to letters, digits, underscores and separators.
	 */
	static PROJECTS_API TSharedPtr<IPlugin> Register(const FString& PluginName, const FString& DescriptorJson, FText& OutError, EPluginType Type = EPluginType::Project, const FString& SubDirectory = FString());

	/**
	 * Remove precisely this unmounted instance. Never removes a same-name replacement. Game thread only.
	 * Terminate any game feature using this definition first: the mount flags checked here do not see a
	 * plugin that is still being resolved.
	 */
	static PROJECTS_API bool Unregister(const TSharedPtr<IPlugin>& Plugin, FText& OutError);

	/**
	 * Serialise a descriptor the way a real .uplugin stores one, then apply AdditionalFields on top.
	 * Non-editor equivalent of FPluginDescriptor::AdditionalFieldsToWrite, so the output is identical in
	 * every config: a descriptor read from disk contributes only the fields FPluginDescriptor itself models.
	 */
	static PROJECTS_API FString MakeDescriptorJson(const FPluginDescriptor& Descriptor, const TMap<FString, TSharedPtr<FJsonValue>>& AdditionalFields = TMap<FString, TSharedPtr<FJsonValue>>());

	/** Thread-safe immutable snapshot; null for an unknown/retired identity. */
	static PROJECTS_API TSharedPtr<const FString, ESPMode::ThreadSafe> ReadDescriptor(const FString& DescriptorFilename);

	/** True for identities this registry owns, which callers must never resolve against the filesystem. */
	static PROJECTS_API bool IsTransientPath(const FString& DescriptorFilename);

private:
	/** Re-publish registered definitions after a discovery pass, the way disk restores real plugins. */
	static void RestoreAfterDiscovery();

	FTransientPluginRegistry() = delete;

	friend class ::FPluginManager;
};
}

#endif

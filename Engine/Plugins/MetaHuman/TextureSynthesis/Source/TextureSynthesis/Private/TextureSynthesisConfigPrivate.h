// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FPackageReloadedEvent;
enum class EPackageReloadPhase : uint8;

namespace UE::TextureSynthesis
{
class IResourceSource;
}

namespace UE::TextureSynthesis::ConfigPrivate
{
/**
 * The resolver of the default model source that the module registers in TextureSynthesisCore
 * (SetDefaultResourceSourceResolver): the default TS config asset of the texture synthesis settings. On the game thread it reads
 * the settings and loads the asset when needed; on other threads it returns the asset that the game thread resolved.
 */
TSharedPtr<const IResourceSource> ResolveDefaultConfigSource(FString& OutError);

/**
 * The default model source when it is resolved already: the settings override folder, or the default TS config asset
 * once a game-thread resolve loaded it. Never loads anything. Any thread. Null otherwise.
 */
TSharedPtr<const IResourceSource> FindResolvedDefaultSource();

/** Releases the default asset before the object system shuts down. */
void ResetDefaultConfig();

/**
 * The handler of FCoreUObjectDelegates::OnPackageReloaded that the module registers. A reload (or revert) makes a new
 * object at the path of a config asset; the sources made of the old one become stale, the default config forgets it, and
 * the shared models of its content are dropped, so that the next load reads the new object.
 */
void HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event);
}

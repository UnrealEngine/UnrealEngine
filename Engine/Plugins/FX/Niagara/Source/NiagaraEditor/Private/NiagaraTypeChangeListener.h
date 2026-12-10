// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Finishes Niagara compiles before a registered type is edited, restored by undo, reloaded, remounted, replaced or deleted.
 * Compile workers read types through the type registry, so a type that changed partway through a compile would give that
 * compile a mix of old and new definitions. Compiles also finish before a plugin holding registered types unmounts, so they
 * don't keep its packages alive through the unload.
 */
namespace UE::Niagara::TypeChangeListener
{
	void Startup();
	void Shutdown();
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Generated::Private
{

/**
 * The delegate InvalidateGeneratedStructs broadcasts for this module's own caches.
 *
 * When: after the cache is emptied, before the handler other modules register (SetGeneratedStructsInvalidatedHandler) runs.
 *
 * Why:
 *   - this module's caches built from generated structs (defaults levels, key classes, usable mappings, record source fields) reset here and
 *     do nothing else;
 *   - so every cache is reset before anything composes or reads again.
 *
 * Edge cases:
 *   - not exported: consumers follow UEntityClassMetaData::OnClassesInvalidated and UEntityWorldMetaData::OnStoreChanged.
 */
FSimpleMulticastDelegate& OnGeneratedStructsInvalidated();

/** Whether an FMetaDataUseScope is open, ignoring the test bypass of IsMetaDataInUse (Tests::Hooks::FMetaDataUseScopeBypass). Game thread only. */
bool IsMetaDataUseScopeOpen();

} // namespace UE::EntityMetaData::Generated::Private

#endif // WITH_EDITORONLY_DATA

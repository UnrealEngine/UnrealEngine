// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/Symbol.h"

#define UE_API 

namespace VerseLegacy
{
class CAstPackage;
class CLogicalScope;

/**
 * A host-supplied source of definitions that do not come from parsed source. When a name lookup in a logical scope
 * misses, the provider is asked to materialize definitions for that name into the scope; the lookup is then retried.
 * Solaris implements this to bind UE reflection (UClass/UScriptStruct/UEnum/UFunction/FProperty) into Verse at the
 * moment a name is used, without generating declarations ahead of time.
 *
 * The provider is called from `CLogicalScope::FindDefinitions`, which is const; it may add definitions to `Scope`
 * (and, while doing so, to other scopes) but must not remove or reorder existing ones. It is responsible for its own
 * re-entrancy: materializing one definition may look up others.
 */
class IDefinitionProvider
{
public:
    virtual ~IDefinitionProvider() = default;

    /// Returns true if it added at least one definition named `Name` to `Scope`.
    virtual bool Materialize(CLogicalScope& Scope, const CSymbol& Name, const CAstPackage* ContextPackage) = 0;
};

/// Installs (or, with nullptr, removes) the process-wide definition provider consulted on lookup misses.
UE_API void SetDefinitionProvider(IDefinitionProvider* Provider);
UE_API IDefinitionProvider* GetDefinitionProvider();
}

#undef UE_API

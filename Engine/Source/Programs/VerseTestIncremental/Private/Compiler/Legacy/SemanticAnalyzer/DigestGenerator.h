// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang Semantic Analyzer Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/Symbol.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Misc/Optional.h"

namespace VerseLegacy
{

class CSemanticProgram;
class CAstPackage;
class CDiagnostics;

namespace DigestGenerator
{

enum class EDigestGenerationMode : uint8_t
{
    Unfiltered = 0,
    /// Only includes definitions that are reachable from the current Verse scope.
    Filtered
};

/**
 * Generates a text digest for a given program and a package within it.
 *
 * @param Program                       The semantic program that the package was analyzed in.
 * @param Package                       The package to generate the digest for.
 * @param Mode                          Unfiltered generates an unfiltered digest containing every definition except IR-generated ones.
 *                                      Filtered generates a digest containing only the definitions accessible from FilterVersePath.
 * @param FilterVersePath               The Verse path of the module that a filtered digest is viewed from. If unset or empty, only
 *                                      definitions accessible from anywhere are included. Ignored for unfiltered digests.
 * @param Diagnostics                   Receives any errors encountered while generating the digest.
 * @param Notes                         Optional text to prepend to the digest.
 * @param OutDigestCode                 Receives the digest text.
 * @param OutDigestPackageDependencies  Receives the packages that the digest refers to.
 *
 * @return Whether the digest was generated.
 */
bool Generate(
    CSemanticProgram& Program,
    const CAstPackage& Package,
    const EDigestGenerationMode Mode,
    const TOptional<CUTF8String>& FilterVersePath,
    const TSRef<CDiagnostics>& Diagnostics,
    const CUTF8String* Notes,
    CUTF8String& OutDigestCode,
    TArray<const CAstPackage*>& OutDigestPackageDependencies);

} // namespace DigestGenerator
} // namespace uLang

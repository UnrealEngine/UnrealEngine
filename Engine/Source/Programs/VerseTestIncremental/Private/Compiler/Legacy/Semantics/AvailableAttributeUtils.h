// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/MathUtils.h"
#include "uLang/Common/Misc/Optional.h"
#include "Compiler/Legacy/SourceProject/UploadedAtFNVersion.h"
#include <cstdint>

namespace VerseLegacy
{
    class CAstPackage;
    class CDefinition;
    class CSemanticProgram;
    struct SAttribute;

    TOptional<uint64_t> GetAvailableAttributeVersion(const SAttribute& AvailableAttribute, const CSemanticProgram& SemanticProgram);
    TOptional<uint64_t> GetAvailableAttributeVersion(const CDefinition& Definition, const CSemanticProgram& SemanticProgram);
    // The definition's own version combined with the versions of its enclosing scopes, the definition-site view used by the dependency checks.
    TOptional<uint64_t> CalculateCombinedAvailableAttributeVersion(const CDefinition& Definition, const CSemanticProgram& SemanticProgram);
    // The lookup view: a member without its own version takes the version of the nearest enclosing class or interface that has one, an explicit version on the member wins even when lower, enclosing modules always apply.
    TOptional<uint64_t> CalculateLookupAvailableAttributeVersion(const CDefinition& Definition, const CSemanticProgram& SemanticProgram);
    bool IsDefinitionAvailableAtVersion(const CDefinition& Definition, uint64_t Version, const CSemanticProgram& SemanticProgram);
    // Whether a lookup from Package finds Definition. API packages see everything, user packages see their own definitions and what is available at their upload version.
    bool IsDefinitionVisibleFromPackage(const CDefinition& Definition, const CAstPackage& Package, const CSemanticProgram& SemanticProgram);
}
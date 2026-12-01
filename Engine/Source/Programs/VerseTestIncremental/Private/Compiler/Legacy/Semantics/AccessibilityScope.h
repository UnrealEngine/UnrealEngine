// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"

namespace VerseLegacy
{
class CClass;
class CDefinition;
class CScope;
class CTypeBase;
struct SAccessLevel;

struct SDigestScope
{
    bool bEpicInternal{false};
    bool bInternal{false};
};

struct SAccessibilityScope
{
    enum class EKind
    {
        Universal,
        EpicInternal,
        Scope
    };

    EKind _Kind{ EKind::Universal };
    TArray<const CScope*> _Scopes;
    const CTypeBase* _SuperType{ nullptr };

    bool IsUniversal() const       { return _Kind == SAccessibilityScope::EKind::Universal; }
    bool IsEpicInternal() const { return _Kind == SAccessibilityScope::EKind::EpicInternal; }

    bool IsVisibleInDigest(SDigestScope DigestScope) const
    {
        switch (_Kind)
        {
        case EKind::Universal: return true;
        case EKind::EpicInternal: return DigestScope.bEpicInternal;
        case EKind::Scope: return DigestScope.bInternal;
        default:
            ULANG_UNREACHABLE();
        }
    }

    bool IsMoreAccessibleThan(const SAccessibilityScope& Other, const uint32_t UploadedAtFnVersion) const { return !IsSubsetOf(Other, UploadedAtFnVersion); }
    bool IsLessAccessibleThan(const SAccessibilityScope& Other, const uint32_t UploadedAtFnVersion) const { return Other.IsMoreAccessibleThan(*this, UploadedAtFnVersion); }
    bool IsSubsetOf(const SAccessibilityScope& Other, const uint32_t UploadedAtFnVersion) const;
    CUTF8String Describe() const;
};

SAccessibilityScope GetAccessibilityScope(const CDefinition& Definition, const SAccessLevel& InitialAccessLevel);
SAccessibilityScope GetAccessibilityScope(const CDefinition& Definition);

SAccessibilityScope GetConstructorAccessibilityScope(const CClass& Class);

} // namespace uLang

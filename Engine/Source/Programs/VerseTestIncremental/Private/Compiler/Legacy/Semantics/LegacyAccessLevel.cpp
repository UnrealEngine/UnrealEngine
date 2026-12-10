// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/Semantics/AccessLevel.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "Compiler/Legacy/Semantics/SemanticScope.h"

namespace VerseLegacy
{
CUTF8String SAccessLevel::AsCode() const
{
    CUTF8StringBuilder Builder;
    const char* LevelString = SAccessLevel::KindAsCString(_Kind);
    Builder.Append(LevelString);

    if (_Kind == SAccessLevel::EKind::Scoped)
    {
        Builder.Append("{");
        const char* Seperator = "";
        for (const CScope* Scope : _Scopes)
        {
            Builder.AppendFormat("%s%s", Seperator, Scope->GetScopePath('/', CScope::EPathMode::PrefixSeparator).AsCString());
            Seperator = ", ";
        }
        for (const CUTF8String& Path : _UnresolvedScopePaths)
        {
            Builder.AppendFormat("%s%s", Seperator, Path.AsCString());
            Seperator = ", ";
        }

        Builder.Append("}");
    }

    return Builder.MoveToString();
}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Inc/Semantics/AccessLevel.h"
#include "Compiler/Inc/VerseIncPrelude.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "Compiler/Inc/Semantics/SemanticScope.h"

namespace VerseInc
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

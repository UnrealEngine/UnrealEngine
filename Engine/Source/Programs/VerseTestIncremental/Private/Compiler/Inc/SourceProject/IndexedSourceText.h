// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/SourceProject/IFileSystem.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Containers/Array.h"

namespace VerseInc
{

struct SIndexedSourceText
{
    const CUTF8String _SourceText;
    TArray<int64_t>& _LineIndexCache;
    int64_t CalculateOffsetForLine(const int32_t TargetLine) const;
};

}
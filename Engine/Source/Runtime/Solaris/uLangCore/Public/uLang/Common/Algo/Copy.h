// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace uLang {
template <typename TFirst, typename TLast, typename TResult>
TResult Copy(TFirst First, TLast Last, TResult Result)
{
    for (; First != Last; ++First, ++Result)
    {
        *Result = *First;
    }
    return Result;
}
}

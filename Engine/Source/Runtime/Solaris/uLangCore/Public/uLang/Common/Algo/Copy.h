// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

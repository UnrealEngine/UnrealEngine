// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Containers/Set.h"

namespace VerseLegacy
{
class CVisitKey {};

class CVisitSet
{
public:
    CVisitSet() = default;
    CVisitSet(const CVisitSet&) = delete;
    CVisitSet& operator=(const CVisitSet&) = delete;

    bool TryVisit(const CVisitKey& Key)
    {
        if (NumInlineKeys != KeysInSet)
        {
            // Most keys are new, and a clear bit proves that without scanning the inline keys.
            const uint64_t KeyBit = uint64_t(1) << ((uint64_t(reinterpret_cast<uintptr_t>(&Key)) * 0x9E3779B97F4A7C15ull) >> 58);
            if (InlineKeyMask & KeyBit)
            {
                for (uint32_t Index = 0; Index < NumInlineKeys; ++Index)
                {
                    if (InlineKeys[Index] == &Key)
                    {
                        return false;
                    }
                }
            }
            if (NumInlineKeys < MaxInlineKeys)
            {
                InlineKeys[NumInlineKeys++] = &Key;
                InlineKeyMask |= KeyBit;
                return true;
            }
            for (const CVisitKey* InlineKey : InlineKeys)
            {
                Set.Insert(InlineKey);
            }
            NumInlineKeys = KeysInSet;
        }
        if (!Set.Find(&Key))
        {
            Set.Insert(&Key);
            return true;
        }
        return false;
    }
private:
    static constexpr uint32_t MaxInlineKeys = 32;
    static constexpr uint32_t KeysInSet = UINT32_MAX;

    uint32_t NumInlineKeys = 0;
    uint64_t InlineKeyMask = 0;
    const CVisitKey* InlineKeys[MaxInlineKeys];
    TSet<const CVisitKey*> Set;
};
}
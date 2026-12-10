// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "uLang/Syntax/VstNode.h"

#include "VerseArgument.h"

namespace CmdRunner
{
class AUTORTFM_DISABLE ArgumentsBuilder
{
public:    
    bool BuildArguments(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& ArgumentsVst)
    {
        using namespace Verse::Vst;
        _Arguments.Reserve(ArgumentsVst->GetChildCount());
        for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& V : ArgumentsVst->GetChildren())
        {
            if (!ExtractArgumentInfo<IntLiteral, FloatLiteral, StringLiteral>(V))
            {
                return false;
            }
        }
        return true;
    }

    int GetNumberOfArguments() const { return _Arguments.Num(); }

    const uLang::TArray<VerseArgument>& GetArguments() const { return _Arguments; }

    void ExtractArguments(uLang::TArray<VerseArgument>& Dst)
    { 
        Dst = uLang::Move(_Arguments);
        _Arguments.Empty();
    }

private:

    template <typename HeadType> bool ExtractArgumentInfo(const Verse::Vst::TNodeRef<Verse::Vst::Node>& V)
    {
        if (V->IsA<HeadType>())
        {
            _Arguments.Emplace(CreateVerseArgument(V->As<HeadType>()));
            return true;
        }
        return false;
    }

    template <typename HeadType,
              typename... ArgumentTypes,
              typename = std::enable_if_t<(sizeof...(ArgumentTypes) > 0)>>
    bool ExtractArgumentInfo(const Verse::Vst::TNodeRef<Verse::Vst::Node>& V)
    {
        return ExtractArgumentInfo<HeadType>(V) || ExtractArgumentInfo<ArgumentTypes...>(V);
    }

private:
    uLang::TArray<VerseArgument> _Arguments;
};

}
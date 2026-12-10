// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Toolchain/ModularFeature.h"
#include "Compiler/Legacy/Syntax/VstNode.h" // for Vst::Node
#include "uLang/Common/Containers/Array.h"

namespace VerseLegacy
{

class IParserPass : public TModularFeature<IParserPass>
{
    ULANG_FEATURE_ID_DECL(IParserPass);

public:
    virtual void ProcessSnippet(const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>& OutVst, const CUTF8StringView& TextViewSnippet, const SBuildContext& BuildContext, const uint32_t VerseVersion, const uint32_t UploadedAtFNVersion) const = 0;
};

}

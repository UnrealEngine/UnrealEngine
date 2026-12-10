// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "uLang/Toolchain/ModularFeature.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/Symbol.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Syntax/VstNode.h" // for Vst::Node

namespace uLang
{
struct SCodeCompleteItem
{
    CUTF8String _DisplayText;
    CSymbol     _ReferenceId;
    CUTF8String _CompletionText;
};

// TODO: (YiLiangSiew) This whole context doesn't really need to be cached anymore.
// This should just be directly passed to the NTM's data source refresh functions.
struct SCodeCompleteContext
{
    // For the VPL, an Vst node is the equivalent of a line number for text
    TOptional<Verse::Vst::TNodeRef<Verse::Vst::Node>> _VstLoc;

    CSemanticProgram* _SemanticProgram;

    // Was the VstLoc selected in the Interline state?
    bool bInterlinePicked;

	// Are we inserting or editing?
	bool IsEditMode;
};

} // namespace uLang

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "CVerseScriptVstFilter.h"

#include "ULangUEUtils.h" // for FULangConversionUtils
#include "uLang/Syntax/VstPrint.h"

#include "VerseFunctionNodeUtils.h"

namespace CmdRunner
{
namespace
{
AUTORTFM_DISABLE bool AddFunctionArguments(const TSRefNode& IdentifierChild,
                          FunctionToCall& CurrentFunction,
                          const LoggableObject::TLogFunction& LogFunction)
{
    using namespace Verse::Vst;
    if (const Node* ArgumentsNodes = FindArgumentsNode(IdentifierChild))
    {
        CurrentFunction.Arguments.Reserve(ArgumentsNodes->GetChildCount());
        for (const Node* ArgumentTypeSpecNode : ArgumentsNodes->GetChildren())
        {
            if (const Node* TypeIdentifierNode = GetArgumentTypeNode(ArgumentTypeSpecNode))
            {
                CurrentFunction.Arguments.Emplace(TypeIdentifierNode->As<Identifier>().GetSourceText());
            }
            else
            {
                LogFunction(uLang::ELogVerbosity::Verbose,
                            {"Skip function %s since such arguments are not supported yet", *CurrentFunction.Name});
                return false;
            }
        }
    }
    return true;
}

AUTORTFM_DISABLE void AddFunctionEffects(const TSRefNode& IdentifierChild, FunctionToCall& CurrentFunction)
{
    using namespace Verse::Vst;
    if (TNodePtr<Clause> AuxNode = IdentifierChild->GetParent()->GetAux())
    {
        TArrayNodes Identifiers = FindChildren<Clause, Identifier>(AuxNode);
        for (TSPtrNode IdentifierNode : Identifiers)
        {
            CurrentFunction.Effects.Add(IdentifierNode.As<Identifier>()->GetSourceText());
        }
    }
}

AUTORTFM_DISABLE uLang::TOptional<FunctionToCall> CreateFunctionToCall(const TSRefNode& TopLevelNode,
                                                      const TSRefNode& IdentifierChild,
                                                      const LoggableObject::TLogFunction& LogFunction)
{
    using namespace Verse::Vst;

    uLang::TOptional<FunctionToCall> InvalidFunction{uLang::EResult::Unspecified};
    const uLang::CUTF8StringView FunctionName = IdentifierChild->As<Identifier>().GetSourceText();

    FunctionToCall OutFunction;
    if (const Package* PackagePtr = FindSpecificParent<Package>(TopLevelNode))
    {
        if (const Module* ModulePtr = FindSpecificParent<Module>(TopLevelNode))
        {
            OutFunction.ModuleName = ModulePtr->GetName();
        }

        const Snippet& SnippetNode = TopLevelNode->GetParent()->As<Snippet>();
        OutFunction.Name = FunctionName;
        OutFunction.PackageName = PackagePtr->GetName();
        OutFunction.VersePath = PackagePtr->GetVersePath();
        OutFunction.VerseFilePath = SnippetNode.GetPath();

        if (const Node* ReturnNode = FindReturnNode(IdentifierChild))
        {
            OutFunction.ReturnType = ReturnNode->As<Identifier>().GetSourceText();
        }
        else
        {
            LogFunction(uLang::ELogVerbosity::Verbose, {"Could not find return type for %s", *OutFunction.Name});
        }

        if (!AddFunctionArguments(IdentifierChild, OutFunction, LogFunction))
        {
            return InvalidFunction;
        }

        AddFunctionEffects(IdentifierChild, OutFunction);

        TArrayNodes TagIdentifiers = FindTagIdentifier(TopLevelNode);
        for (const TSPtrNode& Tag : TagIdentifiers)
        {
            const uLang::CUTF8String& TagName = Tag->As<Identifier>().GetSourceText();
            if (TagName == DocTagName)
            {
                OutFunction.Doc = GetDocText(Tag.AsRef());
            }
        }

        return OutFunction;
    }
    else
    {
        LogFunction(uLang::ELogVerbosity::Error, {"Could not find Package for %s", *OutFunction.Name});
    }

    return InvalidFunction;
}
}

void CVerseScriptVstFilter::Filter(Verse::Vst::TNodeRef<Verse::Vst::Snippet>& VstSnippet,
                                  const uLang::SBuildContext& BuildContext)
{
    using Verse::SLocus;
    using namespace Verse::Vst;

    if (_bPrintVst)
    {
        Log(uLang::ELogVerbosity::Display, Verse::PrettyPrintVst(VstSnippet).ToStringView());
    }    

    // Find top-level test script commands
    for (int32_t TopLevelChildIndex = 0; TopLevelChildIndex < VstSnippet->GetChildCount(); ++TopLevelChildIndex)
    {
        TSRefNode TopLevelNode = VstSnippet->GetChildren()[TopLevelChildIndex];
        TArrayNodes IdentifierChildren =
            FindChildren<TypeSpec, PrePostCall, Identifier>(TopLevelNode);
        IdentifierChildren.Append(FindChildren<PrePostCall, Identifier>(TopLevelNode));
        for (const TSPtrNode& IdentifierChild : IdentifierChildren)
        {
            uLang::TOptional<FunctionToCall> CurrentFunction =
                CreateFunctionToCall(TopLevelNode, IdentifierChild.AsRef(), GetLogFunction());
            if (!CurrentFunction.IsSet())
            {
                continue;
            }
            _VerseFunctions.Add(CurrentFunction.GetValue());
        }
    }
}
}

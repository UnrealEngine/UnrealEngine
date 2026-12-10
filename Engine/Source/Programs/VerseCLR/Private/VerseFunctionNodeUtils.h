// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Syntax/VstNode.h"

namespace CmdRunner
{
constexpr const char* DocTagName = "doc";

using VNode = Verse::Vst::Node;
using TSPtrNode = Verse::Vst::TNodePtr<VNode>;
using TSRefNode = Verse::Vst::TNodeRef<VNode>;
using TArrayNodes = uLang::TArray<TSPtrNode>;

template <typename ChildType>
TArrayNodes FindChildrenImpl(const TArrayNodes& Nodes)
{
    TArrayNodes Childs;
    for (const TSPtrNode& Node : Nodes)
    {
        for (int Index = 0; Index < Node->GetChildCount(); ++Index)
        {
            if (Node->GetChild(Index)->IsA<ChildType>())
            {
                Childs.Add(Node->GetChild(Index));
            }
        }
    }
    return Childs;
}

template <typename ChildType>
TArrayNodes FindChildren(const TArrayNodes& Nodes)
{ 
    return FindChildrenImpl<ChildType>(Nodes);
}

template <typename TopChild, typename... Childs, 
    typename = std::enable_if_t<(sizeof...(Childs) > 0)>>
TArrayNodes FindChildren(const TArrayNodes& Nodes)
{
    return FindChildren<Childs...>(FindChildrenImpl<TopChild>(Nodes));
}

template <typename... Childs>
TArrayNodes FindChildren(const TSPtrNode& Node)
{
    TArrayNodes Nodes{Node};
    return FindChildren<Childs...>(Nodes);
}

template <typename ChildType>
const VNode* FindFirstChild(const VNode* Node)
{
    if (Node != nullptr)
    {
        for (const VNode* Child : Node->GetChildren())
        {
            if (Child->IsA<ChildType>())
            {
                return Child;
            }
        }
    }
    return nullptr;
}

template <typename ParentType> const ParentType* FindSpecificParent(const VNode* CurrentNode)
{
    if (CurrentNode != nullptr)
    {
        while (const VNode* Parent = CurrentNode->GetParent())
        {
            if (Parent->IsA<ParentType>())
            {
                return Parent->AsNullable<ParentType>();
            }
            CurrentNode = Parent;
        }
    }
    return nullptr;
}

AUTORTFM_DISABLE TArrayNodes FindTagIdentifier(const TSPtrNode& Node)
{
    using namespace Verse::Vst;
    if (Node->HasAttributes())
    {
        const TNodePtr<Clause>& AuxClause = Node->GetAux();
        TArrayNodes IdentifierTags = FindChildren<Clause, PrePostCall, Identifier>(AuxClause);
        IdentifierTags.Append(FindChildren<Clause, Identifier>(AuxClause));
        return IdentifierTags;        
    }
    return {};
}

AUTORTFM_DISABLE const VNode* GetArgumentTypeNode(const VNode* TypeSpecParent)
{
    using namespace Verse::Vst;
    if (TypeSpecParent != nullptr)
    {
        if (TypeSpecParent->GetChildCount() > 1 && 
            TypeSpecParent->GetChild(1)->IsA<Identifier>())
        {
            return TypeSpecParent->GetChild(1);
        }
    }    
    return nullptr;
}

AUTORTFM_DISABLE const VNode* FindReturnNode(const TSRefNode& Node)
{
    using namespace Verse::Vst;
    return GetArgumentTypeNode(FindSpecificParent<TypeSpec>(Node.Get()));
}

AUTORTFM_DISABLE const VNode* FindArgumentsNode(const TSRefNode& Node)
{    
    using namespace Verse::Vst;
    if (const VNode* PrePostCallNode = FindSpecificParent<PrePostCall>(Node.Get()))
    {
        return FindFirstChild<Clause>(PrePostCallNode);
    }
    return nullptr;
}

AUTORTFM_DISABLE const uLang::CUTF8String& GetDocText(const TSRefNode& Node)
{
    using namespace Verse::Vst;
    if (const VNode* Parent = Node->GetParent())
    {
        for (const TSRefNode& Child : Parent->GetChildren())
        {
           if (const VNode* StringLiteralNode = FindFirstChild<StringLiteral>(Child))
           {
               return StringLiteralNode->As<StringLiteral>().GetSourceText();
           }
        }
    }
    return uLang::CUTF8String::GetEmpty();
}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

#include "AstMatcher.h"
#include "uLang/Semantics/DataDefinition.h"
#include "uLang/Semantics/SemanticProgram.h"


const uLang::Matcher::FMatch uLang::Matcher::FMatcherFinder::EmptyMatch = {};

uLang::Matcher::FMatcherFinder::FMatcherFinder(const CSemanticProgram& InProgram, const FMatch& InStartMatch):
Program(InProgram),
StartMatch(InStartMatch)
{
}

uLang::Matcher::FMatcherFinder::FMatcherFinder(const FMatcherFinder& Finder, const FMatch& InStartMatch):
Program(Finder.Program),
StartMatch(InStartMatch)
{
}

uLang::Matcher::FMatcherFinder& uLang::Matcher::FMatcherFinder::Run(const FASTMatcher2& M, CAstNode* RootNode)
{
    Matches.Empty();
    CurrentMatcher = &M;
    Visit(RootNode ? *RootNode : *Program._AstProject);
    CurrentMatcher = nullptr;
    return *this;
}

uLang::Matcher::FMatcherFinder& uLang::Matcher::FMatcherFinder::MatchNode(const FASTMatcher2& Matcher, CAstNode* NodeToMatch)
{
	Matches.Empty();
	if (NodeToMatch)
	{
		CurrentMatcher = &Matcher;
		if (FMatches Result = CurrentMatcher->CheckMatch(*NodeToMatch, *this, StartMatch); !Result.IsEmpty())
		{
			for (FMatch& Match : Result)
			{
				Match.Add(GetBaseMatchName(), NodeToMatch);
			}
			Matches.Append(MoveTemp(Result));

		}
		CurrentMatcher = nullptr;
	}
	return *this;
}

const FString& uLang::Matcher::FMatcherFinder::GetBaseMatchName() const
{
    static const FString BaseMatchName{"__Base__"};
    return BaseMatchName;
}

void uLang::Matcher::FMatcherFinder::Visit(CAstNode& AstNode)
{
    check(CurrentMatcher);
    if (FMatches Result = CurrentMatcher->CheckMatch(AstNode, *this, StartMatch); !Result.IsEmpty())
    {
        for (FMatch& M : Result)
        {
            M.Add(GetBaseMatchName(), &AstNode);
        }
        Matches.Append(MoveTemp(Result));

    }
    AstNode.VisitChildren(*this);
}


void uLang::Matcher::FMatcherFinder::Visit(const char* FieldName, CAstNode& AstNode)
{
    Visit(AstNode);
}

void uLang::Matcher::FMatcherFinder::VisitElement(CAstNode& AstNode)
{
    Visit(AstNode);
}

uLang::Matcher::FASTMatcher2::FASTMatcher2():
FASTMatcher2([](CAstNode& , FMatcherFinder& , const FMatch& CurMatch) -> FMatches 
    {
        return {CurMatch};
    })
{
}

uLang::Matcher::FMatches uLang::Matcher::FASTMatcher2::CheckMatch(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) const
{
    FMatches ResultFromImplem = Implem->CheckMatch(AstNode, Finder, CurMatch);
    if (!ResultFromImplem.IsEmpty())
    {
        for (FMatch& M : ResultFromImplem)
        {
            if (Binding)
            {
                M.Add(*Binding, &AstNode);
            }
        }
        if (NextMatcher)
        {
            FMatches CrossProductMatches;
            for (FMatch& M : ResultFromImplem)
            {
                FMatches NextMatcherMatches = NextMatcher->CheckMatch(AstNode, Finder, M);
                CrossProductMatches.Append(NextMatcherMatches);
            }
            return CrossProductMatches;
        }
        else
        {
            return ResultFromImplem;
        }
    }
    return {};
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::FASTMatcher2::Bind(const FString& BoundName) &&
{
    FASTMatcher2 Res(MoveTemp(*this));
    Res.Binding = BoundName;
    return Res;
}

uLang::TOptional<FString> uLang::Matcher::GetNodeName(const FMatcherFinder& Finder, CAstNode& AstNode)
{
    return GetNodeName(Finder.GetProgram(), AstNode);
}

uLang::TOptional<FString> uLang::Matcher::GetNodeName(const CSemanticProgram& Program, CAstNode& AstNode)
{
    if (CExpressionBase* ExprNode = AstNode.AsExpression())
    {
        if (const CExprClassDefinition* ClassDef = CastNode<CExprClassDefinition>(ExprNode))
        {
            return {FString(UTF8_TO_TCHAR(ClassDef->_Class.GetName().AsCString()))};
        }
        if (const CExprModuleDefinition* ModuleDef = CastNode<CExprModuleDefinition>(ExprNode))
        {
            return {FString(UTF8_TO_TCHAR(ModuleDef->_Name.AsCString()))};
        }
        if (const CExprDataDefinition* DataDef = CastNode<CExprDataDefinition>(ExprNode))
        {
            return {FString(UTF8_TO_TCHAR(DataDef->_DataMember->GetName().AsCString()))};
        }
        if (const CExprFunctionDefinition* FunctionDef = CastNode<CExprFunctionDefinition>(ExprNode))
        {
            return {FString(UTF8_TO_TCHAR(FunctionDef->_Function->GetName().AsCString()))};
        }
        if (const CExprIdentifierFunction* FunctionIdent = CastNode<CExprIdentifierFunction>(ExprNode))
        {
            return {FString(UTF8_TO_TCHAR(FunctionIdent->_Function.GetName().AsCString()))};
        }
        if (const CExprIdentifierOverloadedFunction* OverloadedFunctionIdent = CastNode<CExprIdentifierOverloadedFunction>(ExprNode))
        {
            return {FString(UTF8_TO_TCHAR(OverloadedFunctionIdent->_Symbol.AsCString()))};
        }
        if (const CExprIdentifierData* DataIdent = CastNode<CExprIdentifierData>(ExprNode))
        {
	        return {FString(UTF8_TO_TCHAR(DataIdent->_DataDefinition.GetName().AsCString()))};
        }
        if (const CExprIdentifierClass* ClassIdent = CastNode<CExprIdentifierClass>(ExprNode))
        {
        	if (const CClass* ClassDef = ClassIdent->GetClass(Program))
        	{
        		return {FString(UTF8_TO_TCHAR(ClassDef->GetName().AsCString()))};
        	}
        }
    }
    return {};
}

uLang::CExpressionBase* uLang::Matcher::GetCoercionArgument(CAstNode& AstNode)
{
    CExpressionBase* Expression = AstNode.AsExpression();
    while (Expression)
    {
        const EAstNodeType NodeType = Expression->GetNodeType();
        if (NodeType == EAstNodeType::Invoke_Type)
        {
            Expression = static_cast<CExprInvokeType*>(Expression)->_Argument.Get();
        }
        else if (NodeType == EAstNodeType::Invoke_NewPointer)
        {
            Expression = static_cast<CExprNewPointer*>(Expression)->_Value.Get();
        }
        else if (NodeType == EAstNodeType::Invoke_PointerToReference || NodeType == EAstNodeType::Invoke_ReferenceToValue)
        {
            Expression = static_cast<CExprUnaryOp*>(Expression)->Operand().Get();
        }
        else
        {
            return Expression;
        }
    }
    return nullptr;
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::IsVar()
{
    return FASTMatcher2([](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            const CExprDataDefinition* DataDef = CastNode<CExprDataDefinition>(&AstNode);
            if (DataDef && DataDef->_DataMember->IsVar())
            {
                return {CurMatch};
            }
            return FMatches{};
        });
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::HasName(const FString& Name)
{
    return FASTMatcher2([Name](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (TOptional<FString> NodeName = GetNodeName(Finder, AstNode); NodeName && NodeName->Equals(Name, ESearchCase::CaseSensitive))
            {
                return {CurMatch};
            }
            return FMatches{};
        });
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::IsFinal()
{
    return FASTMatcher2([](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (const CExprClassDefinition* ClassDef = CastNode<CExprClassDefinition>(&AstNode))
            {
				const uLang::CAstPackage* Package = ClassDef->_Class._EnclosingScope.GetPackage();
                if (ClassDef->_Class.GetEffectAttributable().HasAttributeClass(Finder.GetProgram()._finalClass, Finder.GetProgram()))
                {
                    return {CurMatch};
                }
            }
            return FMatches{};
        });
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::HasAttributeClass(const CClass* AttributeClass)
{
    return FASTMatcher2([AttributeClass](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            const CAttributable* Attributable = nullptr;
            if (const CExprClassDefinition* ClassDef = CastNode<CExprClassDefinition>(&AstNode))
            {
                Attributable = &ClassDef->_Class.GetAttributes();
            }
            else if (const CExprFunctionDefinition* FunctionDef = CastNode<CExprFunctionDefinition>(&AstNode))
            {
                Attributable = &FunctionDef->_Function->GetAttributes();
            }
            if (AttributeClass && Attributable && Attributable->HasAttributeClass(AttributeClass, Finder.GetProgram()))
            {
                return {CurMatch};
            }
            return FMatches{};
        });
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::HasMappedVstNode()
{
    return FASTMatcher2([](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            return AstNode.GetMappedVstNode() ? FMatches{CurMatch} : FMatches{};
        });
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::HasStringValue(const FString& Value)
{
    return FASTMatcher2([Value](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (const CExprString* StringLiteral = CastNode<CExprString>(&AstNode))
            {
                if (FString(UTF8_TO_TCHAR(StringLiteral->_String.AsCString())).Equals(Value, ESearchCase::CaseSensitive))
                {
                    return {CurMatch};
                }
            }
            return FMatches{};
        });
}

uLang::Matcher::FASTMatcher2 uLang::Matcher::HasVersePath(const FString& Path)
{
    return FASTMatcher2([Path](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (const CAstPackage* PackageNode = CastNode<CAstPackage>(&AstNode))
            {
                if (Path.Equals(FString{PackageNode->_VersePath.AsCString()}, ESearchCase::CaseSensitive))
                    return FMatches{CurMatch};
            }
            return FMatches{};
        });
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

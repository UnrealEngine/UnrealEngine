// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once

#include "Expression.h"
#include "SemanticFunction.h"
#include "uLang/Common/Algo/AnyOf.h"

namespace uLang {
class UE_EXPERIMENTAL(5.9, "Ast matchers are experimental") AUTORTFM_DISABLE AstBaseMatcher : public SAstVisitor
{
public:
    virtual ~AstBaseMatcher() = default;
    virtual bool CheckMatch(CAstNode& AstNode) = 0;
    virtual bool MatchVisit(CAstNode& AstNode) = 0;

    virtual void StartVisit(CAstNode& AstNode) {};
    virtual void EndVisit(CAstNode& AstNode) {};
    void Visit(CAstNode& AstNode)
    {
        StartVisit(AstNode);
        
        bool ShouldContinue = true;
        if (CheckMatch(AstNode))
        {
            ShouldContinue = MatchVisit(AstNode);
        }
        if (ShouldContinue)
        {
            AstNode.VisitChildren(*this);
        }
        
        EndVisit(AstNode);
    }

    virtual void Visit(const char* FieldName, CAstNode& AstNode) override
    {
        Visit(AstNode);
    }
    virtual void VisitElement(CAstNode& AstNode) override
    {
        Visit(AstNode);
    }
    
    AstBaseMatcher(AstBaseMatcher&& Other) = default;
    AstBaseMatcher() = default;

};

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

template <typename _NodeType, EAstNodeType _EnumValue>
class UE_EXPERIMENTAL(5.9, "Ast matchers are experimental") AUTORTFM_DISABLE AstMatcher : public AstBaseMatcher
{
public:
    using NodeType = _NodeType;
    static constexpr EAstNodeType EnumValue = _EnumValue;
    using ThisMatcherType = AstMatcher<NodeType, EnumValue>;
    using MatchFuncType = TFunction<bool(NodeType&)>;
    static bool DefaultMatchFunc(NodeType&) {return true;} 
    template <typename FuncType>
    explicit AstMatcher(FuncType&& MatchFunc): AstBaseMatcher(),  MatchFunc(std::forward<FuncType>(MatchFunc)) {}
    AstMatcher(): AstBaseMatcher(),  MatchFunc(DefaultMatchFunc) {}
    
    virtual bool CheckMatch(CAstNode& AstNode) override
    {
        if constexpr (std::is_same_v<NodeType, CAstNode>)
        {
            return MatchFunc(AstNode);
        }
        else
        {
            if (AstNode.GetNodeType() == EnumValue)
            {
                NodeType& TypedAstNode = static_cast<NodeType&>(AstNode);
                return MatchFunc(TypedAstNode);
            }
        }
        return false;
    }
    virtual bool MatchVisit(CAstNode& AstNode) override
    {
        NodeType& TypedAstNode = static_cast<NodeType&>(AstNode);
        return VisitFunc && VisitFunc(TypedAstNode);
    }
    
    virtual void PreRun() {}
    virtual void PostRun() {}

    using VisitFuncType = TFunction<bool(NodeType&)>;
    virtual void Run(CAstNode& AstNode, VisitFuncType InVisitFunc)
    {
        PreRun();
        VisitFunc = InVisitFunc;
        Visit(AstNode);
        PostRun();
        VisitFunc = {};
    }
    
    TArray<NodeType*> GetList(CAstNode& AstNode, MatchFuncType OptMatchFunc = {})
    {
        TArray<NodeType*> Found = {};
        VisitFuncType LocalVisitFunc = [&Found, &OptMatchFunc](NodeType& AstNode) -> bool {
                if (!OptMatchFunc || OptMatchFunc(AstNode))
                {
                    Found.Add(&AstNode);
                }
                return true;
        };
        Run(AstNode, LocalVisitFunc);
        return Found;
    }
    
    NodeType* First(CAstNode& AstNode, MatchFuncType OptMatchFunc = {})
    {
        NodeType* Found = nullptr;
        VisitFuncType LocalVisitFunc = [&Found, &OptMatchFunc](NodeType& AstNode) -> bool {
            if (!OptMatchFunc || OptMatchFunc(AstNode))
            {
                // Stop visit is not working yet, this is a kldge.
                if (!Found)
                    Found = &AstNode;
                return false;
            }
            else
            {
                return true;
            }
        };
        Run(AstNode, LocalVisitFunc);
        return Found;
    }
    
    template <typename OtherMatcherType>
    auto Then(OtherMatcherType && OtherMatcher)&&;

protected:
    MatchFuncType MatchFunc;
    VisitFuncType VisitFunc = {};
};

template <typename FirstMatcherType, typename SecondMatcherType>
class UE_EXPERIMENTAL(5.9, "Ast matchers are experimental") AUTORTFM_DISABLE ThenAstMatcher : public AstMatcher<typename SecondMatcherType::NodeType, SecondMatcherType::EnumValue>
{
public:
    using FirstMatcherNodetype = typename FirstMatcherType::NodeType;
    using SecondMatcherNodetype = typename SecondMatcherType::NodeType;
    using MyBase = AstMatcher<typename SecondMatcherType::NodeType, SecondMatcherType::EnumValue>;
    ThenAstMatcher(FirstMatcherType&& FirstMatcher, SecondMatcherType&& SecondMatcher):
        MyBase(MyBase::DefaultMatchFunc),
        FirstMatcher(std::move(FirstMatcher)),
        SecondMatcher(std::move(SecondMatcher))
    {}

    virtual void StartVisit(CAstNode& AstNode) override
    {
        FirstMatcher.StartVisit(AstNode);
        if (FirstMatcher.CheckMatch(AstNode))
        {
            FirstMatched.Add(static_cast<FirstMatcherNodetype*>(&AstNode));
        }
    }
    virtual void EndVisit(CAstNode& AstNode) override
    {
        if (!FirstMatched.IsEmpty() && FirstMatched.Last() == &AstNode)
        {
            FirstMatched.Pop();
        }
        FirstMatcher.EndVisit(AstNode);
    }
    
    virtual bool CheckMatch(CAstNode& AstNode) override
    {
        if (!FirstMatched.IsEmpty())
        {
            return SecondMatcher.CheckMatch(AstNode);
        }
        return false;
    }
    
    virtual void PreRun() override
    {
        MyBase::PreRun();
        FirstMatcher.PreRun();
        SecondMatcher.PreRun();
        FirstMatched.Empty();
    }

    template <typename OtherMatcherType>
    auto Then(OtherMatcherType && OtherMatcher)&&
    {
        return ThenAstMatcher<ThenAstMatcher, OtherMatcherType>(std::move(*this), std::forward<OtherMatcherType>(OtherMatcher));
    }

    using Run2VisitFuncType = TFunction< bool(typename FirstMatcherType::NodeType&, typename MyBase::NodeType&) >;
    void Run2(CAstNode& RootAstNode, Run2VisitFuncType InVisitFunc)
    {
        auto LocalVisitFunc = [&InVisitFunc, this](SecondMatcherNodetype& AstNode) {
            return InVisitFunc(*this->FirstMatched.Last(), AstNode);
        };
        this->Run(RootAstNode, LocalVisitFunc);
    }
    TPair<typename FirstMatcherType::NodeType*, typename MyBase::NodeType*> First2(CAstNode& RootAstNode, Run2VisitFuncType InVisitFunc = {})
    {
        TPair<typename FirstMatcherType::NodeType*, typename MyBase::NodeType*> ReturnedPair{};
        auto LocalVisitFunc = [&InVisitFunc, this, &ReturnedPair](SecondMatcherNodetype& AstNode) {
                if (!InVisitFunc || InVisitFunc(*this->FirstMatched.Last(), AstNode))
                {
                    // Stop visit is not working yet, this is a kldge.
                    if (!ReturnedPair.template Get<0>())
                        ReturnedPair = {this->FirstMatched.Last(), &AstNode};
                    return false;
                }
                else
                {
                    return true;
                }
        };
        this->Run(RootAstNode, LocalVisitFunc);
        return ReturnedPair;
    }

    FirstMatcherType FirstMatcher; 
    SecondMatcherType SecondMatcher;
    
    TArray<FirstMatcherNodetype*> FirstMatched;
};


template <typename NodeType, EAstNodeType EnumValue>
template <typename OtherMatcherType>
auto AstMatcher<NodeType, EnumValue>::Then(OtherMatcherType&& OtherMatcher)&&
{
    return ThenAstMatcher<ThisMatcherType, OtherMatcherType>(std::move(*this), std::forward<OtherMatcherType>(OtherMatcher));
}

AUTORTFM_DISABLE inline auto HasModuleName(const CUTF8String& ModuleName)
{
    return [ModuleName](const CExprModuleDefinition& ModuleDef) -> bool {
        return ModuleDef._Name  == ModuleName;
    };
}

AUTORTFM_DISABLE inline auto HasName(const CUTF8String& DataName)
{
    return [DataName](const CExprDataDefinition& DataDef) -> bool {
        return DataDef._DataMember->GetName().AsString()  == DataName;
    };
}

AUTORTFM_DISABLE inline auto HasFuncName(const CUTF8String& FuncName)
{
    return [FuncName](const CExprFunctionDefinition& FuncDef) -> bool {
            return FuncDef._Function->GetName().AsString()  == FuncName;
    };
}

AUTORTFM_DISABLE inline auto PackageHasVersePath(const CUTF8String& VersePath)
{
    return [VersePath](const CAstPackage& Package) -> bool {
            return Package._VersePath == VersePath;
    };
}

AUTORTFM_DISABLE inline auto ClassHasName(const CUTF8String& ClassName)
{
    return [ClassName](const CExprClassDefinition& ClassDef) -> bool {
            return ClassDef._Class.GetName().AsString() == ClassName;
    };
}

AUTORTFM_DISABLE inline auto ClassHasSuperClass(const CExprClassDefinition* SuperClass)
{
    return [SuperClass](const CExprClassDefinition& ClassDef) -> bool {
            return SuperClass && SuperClass->_Class != ClassDef._Class && ClassDef._Class.IsSubtypeOf(SuperClass->_Class);
    };
}
    
AUTORTFM_DISABLE inline auto ClassHasAttrib()
{
    return [](const CExprClassDefinition& ClassDef) -> bool {
            return ClassDef._Class.GetAttributes().HasAttributes();
    };
}

    
AUTORTFM_DISABLE inline auto FuncHasAttrib(CClass* AttributeClass)
{
    return [AttributeClass](const CExprFunctionDefinition& FuncDef) -> bool {
            return AttributeClass && FuncDef._Function->GetAttributes().HasAttributeClass(AttributeClass , AttributeClass->GetProgram()); 
    };
}
    
AUTORTFM_DISABLE inline auto ClassHasAttrib(CClass* AttributeClass)
{
    return [AttributeClass](const CExprClassDefinition& ClassDef) -> bool {
            return AttributeClass && ClassDef._Class.GetAttributes().HasAttributeClass(AttributeClass , AttributeClass->GetProgram()); 
    };
}

template <typename ... ClassType>
AUTORTFM_DISABLE inline auto ClassHasAtLeastOneAttrib(ClassType*... AttributeClasses)
{
    return [AttributeClasses...](const CExprClassDefinition& ClassDef) -> bool {
            return (... || (AttributeClasses && ClassDef._Class.GetAttributes().HasAttributeClass(AttributeClasses , AttributeClasses->GetProgram())));
    };
}

AUTORTFM_DISABLE inline auto ClassHasSuperClass(const CUTF8String& SuperClassName)
{
    return [SuperClassName](const CExprClassDefinition& ClassDef) -> bool {
        return AnyOf(ClassDef.SuperTypes(), [SuperClassName](const TSRef<CExpressionBase> & Expression) -> bool {
            if (const Verse::Vst::Node* VstNode = Expression->GetMappedVstNode())
                {
                    if (const Verse::Vst::Identifier* IdNode = VstNode->AsNullable<const Verse::Vst::Identifier>())
                    {
                        return SuperClassName == IdNode->GetSourceText();
                    }
                }
                return false;
        });
    };
    
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}
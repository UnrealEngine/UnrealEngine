// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once

#include "Expression.h"
#include "SemanticFunction.h"
#include "uLang/Common/Algo/AnyOf.h"

namespace uLang {
class UE_EXPERIMENTAL(5.9, "Ast matchers are experimental") AUTORTFM_DISABLE SAstBaseMatcher : public SAstVisitor
{
public:
    virtual ~SAstBaseMatcher() = default;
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

    SAstBaseMatcher(SAstBaseMatcher&& Other) = default;
    SAstBaseMatcher() = default;

};

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

template <typename _NodeType, EAstNodeType _EnumValue>
class UE_EXPERIMENTAL(5.9, "Ast matchers are experimental") AUTORTFM_DISABLE TAstMatcher : public SAstBaseMatcher
{
public:
    using NodeType = _NodeType;
    static constexpr EAstNodeType EnumValue = _EnumValue;
    using ThisMatcherType = TAstMatcher<NodeType, EnumValue>;
    using MatchFuncType = TFunction<bool(NodeType&)>;
    static bool DefaultMatchFunc(NodeType&) {return true;}
    template <typename FuncType>
    explicit TAstMatcher(FuncType&& MatchFunc): SAstBaseMatcher(),  MatchFunc(std::forward<FuncType>(MatchFunc)) {}
    TAstMatcher(): SAstBaseMatcher(),  MatchFunc(DefaultMatchFunc) {}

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
                // Stop visit is not working yet, this is a kludge.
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
class UE_EXPERIMENTAL(5.9, "Ast matchers are experimental") AUTORTFM_DISABLE TThenAstMatcher : public TAstMatcher<typename SecondMatcherType::NodeType, SecondMatcherType::EnumValue>
{
public:
    using FirstMatcherNodetype = typename FirstMatcherType::NodeType;
    using SecondMatcherNodetype = typename SecondMatcherType::NodeType;
    using MyBase = TAstMatcher<typename SecondMatcherType::NodeType, SecondMatcherType::EnumValue>;
    TThenAstMatcher(FirstMatcherType&& FirstMatcher, SecondMatcherType&& SecondMatcher):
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
        return TThenAstMatcher<TThenAstMatcher, OtherMatcherType>(std::move(*this), std::forward<OtherMatcherType>(OtherMatcher));
    }

    using Run2VisitFuncType = TFunction< bool(typename FirstMatcherType::NodeType&, typename MyBase::NodeType&) >;
    void Run2(CAstNode& RootAstNode, Run2VisitFuncType InVisitFunc)
    {
        auto LocalVisitFunc = [&InVisitFunc, this](SecondMatcherNodetype& AstNode) {
            return InVisitFunc(*this->FirstMatched.Last(), AstNode);
        };
        this->Run(RootAstNode, LocalVisitFunc);
    }

    TArray<TPair<typename FirstMatcherType::NodeType*, typename MyBase::NodeType*>> GetListBoth(CAstNode& AstNode, Run2VisitFuncType OptMatchFunc = {})
    {
        TArray<TPair<typename FirstMatcherType::NodeType*, typename MyBase::NodeType*>> Found = {};
        auto LocalVisitFunc = [&OptMatchFunc, this, &Found](SecondMatcherNodetype& AstNode) {
                if (!OptMatchFunc || OptMatchFunc(*this->FirstMatched.Last(), AstNode))
                {
                    Found.Add({this->FirstMatched.Last(), &AstNode});
                }
                return true;
        };
        this->Run(AstNode, LocalVisitFunc);
        return Found;
    }

    TArray<typename FirstMatcherType::NodeType*> GetListFirst(CAstNode& AstNode, Run2VisitFuncType OptMatchFunc = {})
    {
        TArray<typename FirstMatcherType::NodeType*> Found = {};
        auto LocalVisitFunc = [&OptMatchFunc, this, &Found](SecondMatcherNodetype& AstNode) {
                if (!OptMatchFunc || OptMatchFunc(*this->FirstMatched.Last(), AstNode))
                {
                    Found.AddUnique(this->FirstMatched.Last());
                }
                return true;
        };
        this->Run(AstNode, LocalVisitFunc);
        return Found;
    }

    TPair<typename FirstMatcherType::NodeType*, typename MyBase::NodeType*> First2(CAstNode& RootAstNode, Run2VisitFuncType InVisitFunc = {})
    {
        TPair<typename FirstMatcherType::NodeType*, typename MyBase::NodeType*> ReturnedPair{};
        auto LocalVisitFunc = [&InVisitFunc, this, &ReturnedPair](SecondMatcherNodetype& AstNode) {
                if (!InVisitFunc || InVisitFunc(*this->FirstMatched.Last(), AstNode))
                {
                    // Stop visit is not working yet, this is a kludge.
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
auto TAstMatcher<NodeType, EnumValue>::Then(OtherMatcherType&& OtherMatcher)&&
{
    return TThenAstMatcher<ThisMatcherType, OtherMatcherType>(std::move(*this), std::forward<OtherMatcherType>(OtherMatcher));
}

template <typename NodeType>
class TMatchPredicate
{
public:
    using PredType = TFunction<bool(const NodeType&)>;
    TMatchPredicate(PredType InPred): Pred(MoveTemp(InPred)) {}
    bool Call(const NodeType& Node) const { return Pred(Node); }
    bool operator()(const NodeType& Node) const { return Call(Node); }

    TMatchPredicate operator&&(const TMatchPredicate& Other) const
    {
        return {[Pred=Pred, Other](const NodeType& Node) -> bool
            {
                return Pred(Node) && Other(Node);
            }};
    }
    TMatchPredicate operator||(const TMatchPredicate& Other) const
    {
        return {[Pred=Pred, Other](const NodeType& Node) -> bool
            {
                return Pred(Node) || Other(Node);
            }};
    }
    TMatchPredicate operator!() const
    {
        return {[Pred=Pred](const NodeType& Node) -> bool
            {
                return !Pred(Node);
            }};
    }


private:
    PredType Pred;
};


AUTORTFM_DISABLE inline TMatchPredicate<CExprClassDefinition> ClassHasName(const CUTF8String& Name)
{
    return TMatchPredicate<CExprClassDefinition>{[Name](const CExprClassDefinition& ClassDef) -> bool {
            return ClassDef._Class.GetName().AsStringView() == Name;
    }};
}

template <typename NodeType>
AUTORTFM_DISABLE inline TMatchPredicate<NodeType> MatchEqual(const NodeType* OtherNode)
{
    return {[OtherNode](const NodeType& ThisNode) -> bool {
            return &ThisNode == OtherNode;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprFunctionDefinition> FunctionHasReturnType(const CExprClassDefinition* ReturnType)
{
    return {
        [ReturnType](const CExprFunctionDefinition& FunctionDef) -> bool
            {
                if (ReturnType && FunctionDef._Function->_Signature.GetFunctionType())
                {
                    return FunctionDef._Function->_Signature.GetReturnType() == &ReturnType->_Class;
                }
                return false;
            }
    };
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprModuleDefinition> HasModuleName(const CUTF8String& ModuleName)
{
    return {[ModuleName](const CExprModuleDefinition& ModuleDef) -> bool {
        return ModuleDef._Name  == ModuleName;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprDataDefinition> HasName(const CUTF8String& DataName)
{
    return {[DataName](const CExprDataDefinition& DataDef) -> bool {
        return DataDef._DataMember->GetName().AsStringView()  == DataName;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprFunctionDefinition> HasFuncName(const CUTF8String& FuncName)
{
    return {[FuncName](const CExprFunctionDefinition& FuncDef) -> bool {
            return FuncDef._Function->GetName().AsStringView()  == FuncName;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprDataDefinition> DataHasType(const CClass* Class)
{
    return {[Class](const CExprDataDefinition& DataDef) -> bool {
            if (DataDef._DataMember->GetType())
            {
                if (auto DataClass = DataDef._DataMember->GetType()->GetNormalType().AsNullable<CClass>())
                {
                    return DataClass == Class;
                }
            }
            return false;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CAstPackage> PackageHasVersePath(const CUTF8String& VersePath)
{
    return {[VersePath](const CAstPackage& Package) -> bool {
            return Package._VersePath == VersePath;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprClassDefinition> ClassHasSuperClass(const CExprClassDefinition* SuperClass)
{
    return {[SuperClass](const CExprClassDefinition& ClassDef) -> bool {
            return SuperClass && SuperClass->_Class != ClassDef._Class && ClassDef._Class.IsSubtypeOf(SuperClass->_Class);
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprClassDefinition> ClassHasAttrib()
{
    return {[](const CExprClassDefinition& ClassDef) -> bool {
            return ClassDef._Class.GetAttributes().HasAttributes();
    }};
}


AUTORTFM_DISABLE inline TMatchPredicate<CExprFunctionDefinition> FuncHasAttrib(const CClass* AttributeClass)
{
    return {[AttributeClass](const CExprFunctionDefinition& FuncDef) -> bool {
            return AttributeClass && FuncDef._Function->GetAttributes().HasAttributeClass(AttributeClass , AttributeClass->GetProgram());
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprInvocation> CalleeIsFunction(const CFunction* Function)
{
    return {[Function](const CExprInvocation& Invocation) -> bool {
            if (const CExprIdentifierFunction* Callee = AsNullable<CExprIdentifierFunction>(Invocation.GetCallee().Get()))
            {
                return &Callee->_Function == Function;
            }
            return false;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprIdentifierFunction> IdentifierIsFunction(const CFunction* Function)
{
    return {[Function](const CExprIdentifierFunction& IdentifierFunc) -> bool {
            return Function == &IdentifierFunc._Function;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprIdentifierClass> IdentifierIsOfTypeClass(const CClass* Class)
{
    return {[Class](const CExprIdentifierClass& IdentifierClass) -> bool {
            return Class && IdentifierClass.GetClass(Class->GetProgram()) == Class;
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprArchetypeInstantiation> ArchetypeIsOfClass(const CClass* Class)
{
    return {[Class](const CExprArchetypeInstantiation& ArchetypeInstantiation) -> bool {
            if (Class)
            {
                if (const CTypeBase* ResultType = ArchetypeInstantiation.GetResultType(Class->GetProgram()))
                {
                    return &ResultType->GetNormalType() == Class;
                }
            }
            return false;
    }};
}


AUTORTFM_DISABLE inline TMatchPredicate<CExprClassDefinition> ClassHasAttrib(const CClass* AttributeClass)
{
    return {[AttributeClass](const CExprClassDefinition& ClassDef) -> bool {
            return AttributeClass && ClassDef._Class.GetAttributes().HasAttributeClass(AttributeClass , AttributeClass->GetProgram());
    }};
}

template <typename ... ClassType>
AUTORTFM_DISABLE inline TMatchPredicate<CExprClassDefinition> ClassHasAtLeastOneAttrib(const ClassType*... AttributeClasses)
{
    return {[AttributeClasses...](const CExprClassDefinition& ClassDef) -> bool {
            return (... || (AttributeClasses && ClassDef._Class.GetAttributes().HasAttributeClass(AttributeClasses , AttributeClasses->GetProgram())));
    }};
}

AUTORTFM_DISABLE inline TMatchPredicate<CExprClassDefinition> ClassHasSuperClass(const CUTF8String& SuperClassName)
{
    return {[SuperClassName](const CExprClassDefinition& ClassDef) -> bool {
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
    }};

}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

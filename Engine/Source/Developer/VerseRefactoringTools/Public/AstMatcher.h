// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Verse Refactoring Tools Public API

#pragma once

#include "Templates/UniquePtr.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Common/Algo/AnyOf.h"

#define AST_MATCHER_EXPERIMENTAL UE_EXPERIMENTAL(5.9, "Ast matchers are experimental")
namespace uLang {

namespace Matcher
{
class FASTMatcher2;
using FMatch = ::TMap<FString, CAstNode*>;
using FMatches = ::TArray<FMatch>;

template <EAstNodeType> struct TAstNodeClass;
template <typename> struct TAstNodeType;
#define VISIT_AST_NODE_TYPE(Name, Class) \
template <> struct TAstNodeClass<EAstNodeType::Name> { using Type = Class; }; \
template <> struct TAstNodeType<Class> { static constexpr EAstNodeType Value = EAstNodeType::Name; };
VERSE_VISIT_AST_NODE_TYPES(VISIT_AST_NODE_TYPE)
#undef VISIT_AST_NODE_TYPE

template <EAstNodeType NodeTypeValue>
using TAstNodeClassOf = typename TAstNodeClass<NodeTypeValue>::Type;
template <typename NodeType>
inline constexpr EAstNodeType TAstNodeTypeValue = TAstNodeType<NodeType>::Value;

template <typename T>
concept StringLikeType = std::is_constructible_v<FString, T>;

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS // for usage of experimental inside experimental.

// Casts a node to the given node type with type checking first. Note that this will not in general work with non-leaf nodes (node types that have subclasses.) 
//  ex.: CExprIdentifierBase
// In these cases, we would need a specialization of the TNodeTypeMatcher.
template<typename NodeType>
AST_MATCHER_EXPERIMENTAL AUTORTFM_DISABLE NodeType* CastNode(CAstNode* Node)
{
    if (Node &&  Node->GetNodeType() == TAstNodeTypeValue<NodeType>)
    {
        return static_cast<NodeType*>(Node);
    }
    return nullptr;
}

template<>
AUTORTFM_DISABLE inline CExprDefinition* CastNode<CExprDefinition>(CAstNode* Node)
{
    if (Node &&
        (Node->GetNodeType() == EAstNodeType::Definition ||
            Node->GetNodeType() == EAstNodeType::Definition_Data ||
            Node->GetNodeType() == EAstNodeType::Definition_IterationPair ||
            Node->GetNodeType() == EAstNodeType::Definition_TypeAlias ||
            Node->GetNodeType() == EAstNodeType::Definition_Function)
    )
    {
        return static_cast<CExprDefinition*>(Node);
    }
    return nullptr;
}

template<>
AUTORTFM_DISABLE inline CExprIdentifierBase* CastNode<CExprIdentifierBase>(CAstNode* Node)
{
	if (Node && Node->AsIdentifierBase())
	{
		// AsIdentifierBase() returns a const ptr, we need the non-const.
        return static_cast<CExprIdentifierBase*>(Node);
	}
	return nullptr;
}

template<>
AUTORTFM_DISABLE inline CExpressionBase* CastNode<CExpressionBase>(CAstNode* Node)
{
	return Node ? Node->AsExpression() : nullptr;
}

template<>
AUTORTFM_DISABLE inline CAstNode* CastNode<CAstNode>(CAstNode* Node)
{
	return Node;
}

class AST_MATCHER_EXPERIMENTAL AUTORTFM_DISABLE FMatcherFinder : public SAstVisitor
{
public:
    VERSEREFACTORINGTOOLS_API static const FMatch EmptyMatch;
    VERSEREFACTORINGTOOLS_API FMatcherFinder(const CSemanticProgram& InProgram, const FMatch& InStartMatch = EmptyMatch);
    VERSEREFACTORINGTOOLS_API FMatcherFinder(const FMatcherFinder& Finder, const FMatch& InStartMatch = EmptyMatch);
    virtual ~FMatcherFinder() = default;
    
	VERSEREFACTORINGTOOLS_API FMatcherFinder& Run(const FASTMatcher2& M, CAstNode* RootNode = nullptr);
	VERSEREFACTORINGTOOLS_API FMatcherFinder& MatchNode(const FASTMatcher2& Matcher, CAstNode* NodeToMatch);

    // Get raw matches. Should prefer typed getter (GetBaseMatchesAs, ...) for better readability.
    const FMatches& GetMatches() const {return Matches;}

    VERSEREFACTORINGTOOLS_API const FString& GetBaseMatchName() const;

    template <typename NodeType>
    ::TArray<NodeType*> GetBaseMatchesAs() const
    {
        return GetBoundMatchesAs<NodeType>(GetBaseMatchName());
    }

    template <typename NodeType, StringLikeType StringType>
    ::TArray<NodeType*> GetBoundMatchesAs(StringType&& BoundName) const
    {
        ::TArray<NodeType*> Res;
        for (const FMatch& Match : Matches)
        {
            if (NodeType* Node = GetSingleBoundMatchAs<NodeType>(Match, BoundName))
            {
                Res.AddUnique(Node);
            }
        }
        return Res;
    }
    
    template <typename... NodeTypes, StringLikeType ... StringTypes>
    ::TArray<TTuple<NodeTypes*...>> GetBoundMatchesAs(StringTypes&& ...BoundNames) const
    {
        ::TArray<TTuple<NodeTypes*...>> Res;
        for (const FMatch& Match : Matches)
        {
            if (TOptional<TTuple<NodeTypes*...>> PtrTuple = GetBoundMatchAsTuple<NodeTypes...>(Match, BoundNames...))
            {
                Res.AddUnique(*PtrTuple);
            }
        }
        return Res;
    }
    
    template <StringLikeType StringType>
    ::TArray<FString> GetBoundMatchesNames(StringType&& BoundName) const;
    ::TArray<FString> GetBaseMatchesNames() const
    {
        return GetBoundMatchesNames(GetBaseMatchName());
    }

    template <typename... NodeTypes, typename MapFuncType, StringLikeType ... StringTypes>
    ::TArray<std::invoke_result_t<MapFuncType, NodeTypes&...>> GetMatchListMap(MapFuncType MapFunc, StringTypes&& ...BoundNames) const
    {
        ::TArray<std::invoke_result_t<MapFuncType, NodeTypes&...>> Res;
        for (const FMatch& Match : Matches)
        {
            if (TOptional<TTuple<NodeTypes*...>> PtrTuple = GetBoundMatchAsTuple<NodeTypes...>(Match, BoundNames...))
            {
                Res.Emplace(PtrTuple->ApplyBefore([&MapFunc](auto*... Nodes) { return MapFunc(*Nodes...); }));
            }
        }
        return Res;
    }
    
    template <typename NodeType>
    NodeType* FirstBaseMatch() const
    {
        return FirstBoundMatch<NodeType>(GetBaseMatchName());
    }
    template <typename NodeType, StringLikeType StringType>
    NodeType* FirstBoundMatch(StringType&& BoundName) const;

    template <typename... NodeTypes, StringLikeType ... StringTypes>
    TTuple<NodeTypes*...> FirstBoundMatch(StringTypes&& ...BoundNames) const
    {
        for (const FMatch& Match : Matches)
        {
            if (TOptional<TTuple<NodeTypes*...>> PtrTuple = GetBoundMatchAsTuple<NodeTypes...>(Match, BoundNames...))
            {
                return MoveTemp(*PtrTuple);
            }
        }
        return {};
    }

    const CSemanticProgram& GetProgram() const { return Program; }
    VERSEREFACTORINGTOOLS_API virtual void Visit(const char* FieldName, CAstNode& AstNode) override;
    VERSEREFACTORINGTOOLS_API virtual void VisitElement(CAstNode& AstNode) override;

private:
    template <typename NodeType, StringLikeType StringType>
    NodeType* GetSingleBoundMatchAs(const FMatch& Match, StringType&& BoundName) const;

    // Returns the bound nodes for BoundNames as a tuple, or an unset optional if any name is
    // missing from Match or is bound to a node of the wrong type.
    template <typename... NodeTypes, StringLikeType ... StringTypes>
    TOptional<TTuple<NodeTypes*...>> GetBoundMatchAsTuple(const FMatch& Match, StringTypes&& ...BoundNames) const
    {
        static_assert(sizeof...(BoundNames) == sizeof...(NodeTypes), "Expected one bound name per node type");
        TTuple<NodeTypes*...> PtrTuple = MakeTuple(GetSingleBoundMatchAs<NodeTypes>(Match, BoundNames)...);
        const bool bAllNodesValid = PtrTuple.ApplyBefore([](auto*... Nodes) { return ((Nodes != nullptr) && ...); });
        if (!bAllNodesValid)
        {
            return {};
        }
        return MoveTemp(PtrTuple);
    }

    VERSEREFACTORINGTOOLS_API void Visit(CAstNode& AstNode);

    const FASTMatcher2 * CurrentMatcher = nullptr;
    const CSemanticProgram& Program;
    const FMatch& StartMatch;

    FMatches Matches = {};
};


// Type erased class for the concept of 
// FMatches Function(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch)
class AST_MATCHER_EXPERIMENTAL AUTORTFM_DISABLE FASTMatcher2
{
public:
    // Always true Matcher.
    VERSEREFACTORINGTOOLS_API FASTMatcher2();
    
    // Matcher that will call the Impl to check for a match.
    template <typename MatchImpl>
    FASTMatcher2(MatchImpl Impl) : Implem(MakeUnique<FModel<MatchImpl>>(MoveTemp(Impl)))
    {}

    // Matcher that will call the Impl to check for a match, if it succeeds, it will then call the next implementations.
    // The matcher succeeds if all the Impls succeed.
    template <typename MatchImpl, typename... ArgTypes>
    FASTMatcher2(MatchImpl FirstImpl, ArgTypes&&... NextImplems) : Implem(MakeUnique<FModel<MatchImpl>>(MoveTemp(FirstImpl)))
    {
        NextMatcher = MakeUnique<FASTMatcher2>(std::forward<ArgTypes>(NextImplems) ...);
    }

    // Binds the given name to the matched node so it can be retrieved later.
    VERSEREFACTORINGTOOLS_API FASTMatcher2 Bind(const FString& BoundName)&&;

    FASTMatcher2(FASTMatcher2&&) = default;
    FASTMatcher2& operator=(FASTMatcher2&&) = default;

    VERSEREFACTORINGTOOLS_API FMatches CheckMatch(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) const;
    FMatches operator()(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) const
    {
        return CheckMatch(AstNode, Finder, CurMatch);
    }


private:
    struct FConcept {
        virtual ~FConcept() = default;
        virtual FMatches CheckMatch(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) const = 0;
    };

    template <typename T>
    struct FModel : FConcept {
        T Func;
        FModel(T x) : Func(MoveTemp(x)) {}

        virtual FMatches CheckMatch(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) const override
        {
            return Func(AstNode, Finder, CurMatch);
        }
    };
    
    TUniquePtr<FConcept> Implem;
    
    TUniquePtr<FASTMatcher2> NextMatcher;
    TOptional<FString> Binding;
};


// Matches a given node type. Note that this will use CastNode, and possibly have the same issues with non-leaf nodes ex.: CExprIdentifierBase
// In theses cases, we would need a specialization of the TNodeTypeMatcher.
template <typename NodeType>
struct AUTORTFM_DISABLE TNodeTypeMatcher
{
    struct FImpl
    {
        FMatches operator()(CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) const
        {
            return CastNode<NodeType>(&AstNode) ? FMatches{CurMatch} : FMatches{};
        }
    };

    template <typename... ArgTypes>
    FASTMatcher2 operator()(ArgTypes&&... InArgs) const
    {
        return FASTMatcher2(FImpl{}, std::forward<ArgTypes>(InArgs)...);
    }
};

// These instanciations make the matchers more readable at the call site.
inline constexpr TNodeTypeMatcher<CExprDefinition>  ExprDefinition{};
inline constexpr TNodeTypeMatcher<CExprClassDefinition>  ClassDefinition{};
inline constexpr TNodeTypeMatcher<CExprModuleDefinition> ModuleDefinition{};
inline constexpr TNodeTypeMatcher<CExprDataDefinition> DataDefinition{};
inline constexpr TNodeTypeMatcher<CExprFunctionDefinition> FunctionDefinition{};
inline constexpr TNodeTypeMatcher<CExprInvocation> Invocation{};
inline constexpr TNodeTypeMatcher<CExprIdentifierClass> ClassIdentifier{};
inline constexpr TNodeTypeMatcher<CExprIdentifierFunction> FunctionIdentifier{};
inline constexpr TNodeTypeMatcher<CExprIdentifierData> DataIdentifier{};
inline constexpr TNodeTypeMatcher<CExprArchetypeInstantiation> ArchetypeInstantiation{};
inline constexpr TNodeTypeMatcher<CExprIf> IfExpression{};
inline constexpr TNodeTypeMatcher<CAstPackage> ContextPackage{};
inline constexpr TNodeTypeMatcher<CExprInvokeType> InvokeType{};

namespace Private
{
// Matchers that will delegate to a given node.
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 DelegateMatcher(TFunction<CAstNode*(CAstNode& , FMatcherFinder&)> DelegateMapFunc, ArgTypes&&... InArgs)
{
    FASTMatcher2 NextMatcherDef(std::forward<ArgTypes>(InArgs)...);
    return FASTMatcher2([DelegateMapFunc, NextMatcherDef = MoveTemp(NextMatcherDef)](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (CAstNode * DelegatedNode = DelegateMapFunc(AstNode, Finder))
            {
                return NextMatcherDef.CheckMatch(*DelegatedNode, Finder, CurMatch);
            }
            return FMatches{};
        });
}

// Matchers that will delegate to a given array of nodes.
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 DelegateMatcher(TFunction<::TArray<CAstNode*>(CAstNode& , FMatcherFinder&)> DelegateMapFunc, ArgTypes&&... InArgs)
{
    FASTMatcher2 NextMatcherDef(std::forward<ArgTypes>(InArgs)...);
    return FASTMatcher2(
        [DelegateMapFunc, NextMatcherDef = MoveTemp(NextMatcherDef)](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
            {
                FMatches Result;
                for (CAstNode* DelegateNode : DelegateMapFunc(AstNode, Finder))
                {
                    if (DelegateNode)
                    {
                        Result.Append(NextMatcherDef(*DelegateNode, Finder, CurMatch));
                    }
                }
                return Result;
            });
}

}

// Matcher that is always true, useful to get a binding on the node rather than on its parent.
AUTORTFM_DISABLE inline FASTMatcher2 Binder()
{
	return FASTMatcher2();
}
// Will match if the current node as a child that matches the matcher implementation
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Contains(ArgTypes&&... InArgs)
{
    FASTMatcher2 ContainDef(std::forward<ArgTypes>(InArgs)...);
    return FASTMatcher2([ContainDef = MoveTemp(ContainDef)](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            Matcher::FMatcherFinder SubFinder(Finder, CurMatch);
            SubFinder.Run(ContainDef, &AstNode);
            return SubFinder.GetMatches(); 
        });
}

// Will match if the current node as a member definition that matches the matcher implementation
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 MemberDefinitions(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> ::TArray<CAstNode*>
        {
            if (const CExprClassDefinition* ClassDef = CastNode<CExprClassDefinition>(&AstNode))
            {
                ::TArray<CAstNode*> Result;
                for (CExpressionBase* Member : ClassDef->Members())
                {
                    Result.Emplace(Member);
                }
                return Result;
            }
            return {};
        },
    std::forward<ArgTypes>(InArgs)...);
}

// Will match if one of the super type of this class matches the arguments.
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 SuperTypes(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> ::TArray<CAstNode*>
        {
            if (const CExprClassDefinition* ClassDef = CastNode<CExprClassDefinition>(&AstNode))
            {
                ::TArray<CAstNode*> Result;
                for (CExpressionBase* CurSuperType : ClassDef->SuperTypes())
                {
                    Result.Emplace(CurSuperType);
                }
                return Result;
            }
            return {};
        },
    std::forward<ArgTypes>(InArgs)...);
}


// Will match if the current node as an attribute that matches the matcher implementation.
// Handles class and function definitions.
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Attributes(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> ::TArray<CAstNode*>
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
            if (Attributable)
            {
                ::TArray<CAstNode*> Result;
                for (const SAttribute& Attribute : Attributable->_Attributes)
                {
                    Result.Emplace(Attribute._Expression);
                }
                return Result;
            }
            return {};
        },
    std::forward<ArgTypes>(InArgs)...);
}

// Reverse the condition: Will match if the current node does not match matcher implementations
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Unless(ArgTypes&&... InArgs)
{
    FASTMatcher2 UnlessDef(std::forward<ArgTypes>(InArgs)...);
    return FASTMatcher2([UnlessDef = MoveTemp(UnlessDef)](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (const FMatches Results = UnlessDef.CheckMatch(AstNode, Finder, CurMatch); Results.IsEmpty())
            {
                return {CurMatch};
            }
            return {};
        });
}

// Will match if the current node matches at least one of the matcher implementations
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 AnyOf(ArgTypes&&... InArgs)
{
    return FASTMatcher2([...Matchers = FASTMatcher2(std::forward<ArgTypes>(InArgs))](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            auto MatchUntil = [&]<typename FirstMatcherType, typename... RestMatcherTypes>(auto& SelfLambda, FirstMatcherType&& FirstMatcher, RestMatcherTypes&&... RestMatchers) -> FMatches
                {
                    if (FMatches TryFirst = FirstMatcher.CheckMatch(AstNode, Finder, CurMatch); !TryFirst.IsEmpty())
                    {
                        return TryFirst;
                    }
                    if constexpr (sizeof...(RestMatchers) > 0)
                    {
                        return SelfLambda(SelfLambda, RestMatchers...);
                    }
                    else
                    {
                        return {};
                    }
                };
            
            return MatchUntil(MatchUntil, Matchers...);
        });
}

AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API TOptional<FString> GetNodeName(const FMatcherFinder& Finder, CAstNode& AstNode);
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API TOptional<FString> GetNodeName(const CSemanticProgram& Program, CAstNode& AstNode);
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 HasName(const FString& Name);

AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 IsFinal();

// Matches a class or function definition carrying the given attribute class.
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 HasAttributeClass(const CClass* AttributeClass);

// Matches a node that maps back to a VST node. Nodes the compiler synthesizes do not.
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 HasMappedVstNode();

// Matches a string literal with exactly this value (case-sensitive).
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 HasStringValue(const FString& Value);


AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 HasVersePath(const FString& Path);

// The expression behind the wrappers semantic analysis adds around a value -- a type coercion, a `var`
// initializer, pointer/reference plumbing -- or the node itself when it has none.
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API CExpressionBase* GetCoercionArgument(CAstNode& AstNode);

// Matches a data definition declared `var`.
AUTORTFM_DISABLE VERSEREFACTORINGTOOLS_API FASTMatcher2 IsVar();

AUTORTFM_DISABLE inline FASTMatcher2 HasSuperClass(CExprClassDefinition* SuperClassDefinition)
{
    return FASTMatcher2([SuperClassDefinition](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            if (const CExprClassDefinition* ClassDef = CastNode<CExprClassDefinition>(&AstNode))
            {
                if (SuperClassDefinition && SuperClassDefinition->_Class != ClassDef->_Class && ClassDef->_Class.IsSubtypeOf(SuperClassDefinition->_Class))
                {
                    return {CurMatch};
                }
            }
            return FMatches{};
        });
}

template<typename NodeType>
AUTORTFM_DISABLE FASTMatcher2 Equal(NodeType* NodeToFind)
{
    return FASTMatcher2([NodeToFind](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
        {
            return NodeToFind==&AstNode ? FMatches{CurMatch} : FMatches{};
        });
}

template<typename NodeType>
AUTORTFM_DISABLE FASTMatcher2 IsIn(const ::TArray<NodeType*>& NodesToFind)
{
	return FASTMatcher2([NodesToFind](CAstNode& AstNode, FMatcherFinder& Finder, const FMatch& CurMatch) -> FMatches
		{
			return NodesToFind.IndexOfByPredicate([&AstNode](NodeType* NodeToFind)
				{
					return NodeToFind == &AstNode;
				}) != INDEX_NONE ? FMatches{CurMatch} : FMatches{};
		});
}


AUTORTFM_DISABLE inline FASTMatcher2 HasSuperClassIncl(CExprClassDefinition* SuperClassDefinition)
{
	return AnyOf(HasSuperClass(SuperClassDefinition), Equal(SuperClassDefinition));
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Ref(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprReferenceToValue* ThisRef = CastNode<CExprReferenceToValue>(&AstNode))
            {
                return ThisRef->Operand();
            }
            return nullptr;
        }, std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Definition(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprIdentifierClass* ThisClassIdentifier = CastNode<CExprIdentifierClass>(&AstNode))
            {
                if (const CClass* Class = ThisClassIdentifier->GetClass(Finder.GetProgram()))
                {
                    return Class->GetAstNode();
                }
            }
            if (const CExprIdentifierFunction* ThisFuncIdentifier = CastNode<CExprIdentifierFunction>(&AstNode))
            {
                return ThisFuncIdentifier->_Function.GetAstNode();
            }
            if (const CExprIdentifierData* ThisDataIdentifier = CastNode<CExprIdentifierData>(&AstNode))
            {
                // Resolves through the prototype definition, so an instantiated class's member yields the field it came from.
                return ThisDataIdentifier->_DataDefinition.GetAstNode();
            }
            return nullptr;
        }, std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 InvokeArgument(ArgTypes&&... InArgs)
{
	return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
		{
			if (const CExprInvokeType* ThisInvoke = CastNode<CExprInvokeType>(&AstNode))
			{
				return ThisInvoke->_Argument;
			}
			return nullptr;
		}, 
	std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 InvokeTypeType(ArgTypes&&... InArgs)
{
	return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
		{
			if (const CExprInvokeType* ThisInvoke = CastNode<CExprInvokeType>(&AstNode))
			{
				return ThisInvoke->_TypeAst;
			}
			return nullptr;
		}, 
	std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Body(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprFunctionDefinition* ThisFuncDefinition = CastNode<CExprFunctionDefinition>(&AstNode))
            {
                return ThisFuncDefinition->_Function->GetBodyAst();
            }
            return nullptr;
        }, 
    std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Condition(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprIf* ThisIfExpr = CastNode<CExprIf>(&AstNode))
            {
                return ThisIfExpr->GetCondition().Get();
            }
            return nullptr;
        }, 
    std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Element(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprDefinition* ThisExprDef = CastNode<CExprDefinition>(&AstNode))
            {
                return ThisExprDef->Element();
            }
            return nullptr;
        }, 
    std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 ValueDomain(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprDefinition* ThisExprDef = CastNode<CExprDefinition>(&AstNode))
            {
                return ThisExprDef->ValueDomain();
            }
            return nullptr;
        }, 
    std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Value(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
        {
            if (const CExprDefinition* ThisExprDef = CastNode<CExprDefinition>(&AstNode))
            {
                return ThisExprDef->Value();
            }
            return nullptr;
        }, 
    std::forward<ArgTypes>(InArgs)...);
}


template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Type(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
            {
                if (const CExprDataDefinition* ThisDataDefinition = CastNode<CExprDataDefinition>(&AstNode))
                {
                    if (ThisDataDefinition->_DataMember->GetType())
                    {
                        if (const CClass* DataClass = ThisDataDefinition->_DataMember->GetType()->GetNormalType().AsNullable<CClass>())
                        {
                            return DataClass->GetAstNode();
                        }
                    }
                }
                return nullptr;
            },
        std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 ReturnType(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
            {
                if (const CExprFunctionDefinition* ThisFunctionDefinition = CastNode<CExprFunctionDefinition>(&AstNode))
                {
                    if (ThisFunctionDefinition->_Function->_Signature.GetFunctionType())
                    {
                        if (const CTypeBase* ReturnType = ThisFunctionDefinition->_Function->_Signature.GetReturnType())
                        {
                            if (const CClass* DataClass = ReturnType->GetNormalType().AsNullable<CClass>())
                            {
                                return DataClass->GetAstNode();
                            }
                        }
                    }
                }
                if (const CExprArchetypeInstantiation* ThisArchetypeInstantiation = CastNode<CExprArchetypeInstantiation>(&AstNode))
                {
                    if (const CTypeBase* ResultType = ThisArchetypeInstantiation->GetResultType(Finder.GetProgram()))
                    {
                        if (const CClass* DataClass = ResultType->GetNormalType().AsNullable<CClass>())
                        {
                            return DataClass->GetAstNode();
                        }
                    }
                }
                return nullptr;
            },
        std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 ResultType(ArgTypes&&... InArgs)
{
	return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
			{
				if (const CExpressionBase* ThisExpression = CastNode<CExpressionBase>(&AstNode))
				{
					if (const CTypeBase* CurResultType = ThisExpression->GetResultType(Finder.GetProgram()))
					{
						if (const CClass* DataClass = CurResultType->GetNormalType().AsNullable<CClass>())
						{
							return DataClass->GetAstNode();
						}
					}
				}
				return nullptr;
			},
		std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Callee(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
            {
                if (const CExprInvocation* ExprInvocation = CastNode<CExprInvocation>(&AstNode))
                {
                    return ExprInvocation->GetCallee();
                }
                return nullptr;
            },
        std::forward<ArgTypes>(InArgs)...);
}

template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 Arguments(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> ::TArray<CAstNode*>
            {
                if (const CExprInvocation* ExprInvocation = CastNode<CExprInvocation>(&AstNode))
                {
                    CExpressionBase* Argument = ExprInvocation->GetArgument();
                    if (CExprMakeTuple* TupleArgument = CastNode<CExprMakeTuple>(Argument))
                    {
                        ::TArray<CAstNode*> Result;
                        for (CExpressionBase* A :  TupleArgument->GetSubExprs())
                        {
                            Result.Emplace(A);
                        }
                        return Result;
                    }
                    else
                    {
                        return {Argument};
                    }
                }
                return {};
            },
        std::forward<ArgTypes>(InArgs)...);
}

// Delegates to each argument of an archetype instantiation `foo{A := x, B := y}`. Arguments handles invocations only.
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 ArchetypeArguments(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> ::TArray<CAstNode*>
            {
                if (const CExprArchetypeInstantiation* Archetype = CastNode<CExprArchetypeInstantiation>(&AstNode))
                {
                    ::TArray<CAstNode*> Result;
                    for (const TSRef<CExpressionBase>& Argument : Archetype->Arguments())
                    {
                        Result.Emplace(Argument.Get());
                    }
                    return Result;
                }
                return {};
            },
        std::forward<ArgTypes>(InArgs)...);
}

// Delegates to the expression behind the implicit wrappers (see GetCoercionArgument).
template <typename... ArgTypes>
AUTORTFM_DISABLE FASTMatcher2 CoercionArgument(ArgTypes&&... InArgs)
{
    return Private::DelegateMatcher([](CAstNode& AstNode, FMatcherFinder& Finder) -> CAstNode*
            {
                return GetCoercionArgument(AstNode);
            },
        std::forward<ArgTypes>(InArgs)...);
}

template <StringLikeType StringType>
::TArray<FString> FMatcherFinder::GetBoundMatchesNames(StringType&& BoundName) const
{
    ::TArray<FString> Res;
    for (const FMatch& Match : Matches)
    {
        if (CAstNode* const* Node = Match.Find(BoundName); Node && *Node)
        {
            if (auto NodeName = Matcher::GetNodeName(*this, **Node))
            {
                // FString equality ignores case, so dedupe with an explicit case-sensitive comparison.
                if (!Res.ContainsByPredicate([&NodeName](const FString& Existing) { return Existing.Equals(*NodeName, ESearchCase::CaseSensitive); }))
                {
                    Res.Add(*NodeName);
                }
            }
        }
    }
    return Res;
}

template <typename NodeType, StringLikeType StringType>
NodeType* FMatcherFinder::FirstBoundMatch(StringType&& BoundName) const
{
    for (const FMatch & M : Matches)
    {
        CAstNode* const* Node = M.Find(BoundName);
        if (NodeType* TypedNode = Node ? CastNode<NodeType>(*Node) : nullptr)
        {
           return TypedNode;
        }
    }
    return nullptr;
}

template <typename NodeType, StringLikeType StringType>
NodeType* FMatcherFinder::GetSingleBoundMatchAs(const FMatch& Match, StringType&& BoundName) const
{
    CAstNode* const* Node = Match.Find(BoundName);
    return Node ? CastNode<NodeType>(*Node) : nullptr;
}
}


class AST_MATCHER_EXPERIMENTAL AUTORTFM_DISABLE SAstBaseMatcher : public SAstVisitor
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


template <typename _NodeType, EAstNodeType _EnumValue>
class AST_MATCHER_EXPERIMENTAL AUTORTFM_DISABLE TAstMatcher : public SAstBaseMatcher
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
class AST_MATCHER_EXPERIMENTAL AUTORTFM_DISABLE TThenAstMatcher : public TAstMatcher<typename SecondMatcherType::NodeType, SecondMatcherType::EnumValue>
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

#undef AST_MATCHER_EXPERIMENTAL
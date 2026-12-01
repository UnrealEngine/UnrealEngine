// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Misc/VersePath.h"
#include "Compiler/Legacy/Semantics/SemanticClass.h"
#include "Compiler/Legacy/Semantics/DataDefinition.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Semantics/SemanticScope.h"
#include "Compiler/Legacy/Semantics/SemanticTypes.h"

namespace VerseLegacy
{
SQualifier SQualifier::GetConstrainedQualifier() const
{
    if (_Type == EType::NominalType)
    {
        const CDefinition* ConstrainedDefinition = U._NominalType->Definition()->GetConstrainedDefinition();
        ULANG_ASSERT(ConstrainedDefinition);
        const CLogicalScope* ConstrainedLogicalScope = ConstrainedDefinition->DefinitionAsLogicalScopeNullable();
        ULANG_ASSERT(ConstrainedLogicalScope);
        const CTypeBase* ConstrainedType = ConstrainedLogicalScope->ScopeAsType();
        ULANG_ASSERT(ConstrainedType);
        const CNominalType* ConstrainedNominalType = ConstrainedType->GetNormalType().AsNominalType();
        ULANG_ASSERT(ConstrainedNominalType);
        return SQualifier::NominalType(ConstrainedNominalType);
    }
    if (_Type == EType::LogicalScope)
    {
        const CDefinition* Definition = U._LogicalScope->ScopeAsDefinition();
        ULANG_ASSERT(Definition);
        const CDefinition* ConstrainedDefinition = Definition->GetConstrainedDefinition();
        ULANG_ASSERT(ConstrainedDefinition);
        const CLogicalScope* ConstrainedLogicalScope = ConstrainedDefinition->DefinitionAsLogicalScopeNullable();
        ULANG_ASSERT(ConstrainedLogicalScope);
        return SQualifier::LogicalScope(ConstrainedLogicalScope);
    }
    return *this;
}

UE::Core::FStrongVersePath CDefinition::GetVersePath() const
{
    CUTF8StringBuilder Builder;
    if (const CLogicalScope* AsScope = DefinitionAsLogicalScopeNullable())
    {
        AsScope->GetScopePath(Builder, '/', CScope::EPathMode::PrefixSeparator);
    }
    else
    {
        // Data/TypeAlias are not scopes so we must append the leaf name from their enclosing scope's path.
        // We intentionally do not call CDataDefinition::GetScopePath (which hardcodes '.' and is not a valid Verse path).
        _EnclosingScope.GetScopePath(Builder, '/', CScope::EPathMode::PrefixSeparator);
        check(!Builder.IsEmpty());
        Builder.AppendFormat("/%s", AsNameCString());
    }

    const CUTF8StringView PathView = Builder.ToStringView();
    return UE::Core::FStrongVersePath(FUtf8StringView((const UTF8CHAR*)PathView.Data(), PathView.ByteLen()));
}

CDefinition::CDefinition(EKind Kind, CScope& EnclosingScope, const CSymbol& Name)
    : CNamed(Name)
    , _EnclosingScope(EnclosingScope)
    , _ParentScopeOrdinal(IndexNone)
    , _Qualifier{SQualifier::Unknown()}
    , _Kind(Kind)
{
    // _GlobalSymbolMap only tracks module/snippet-level definitions because its
    // sole consumer (NeedsQualification in the digest generator) only needs global
    // definitions here - digest amalgamation can only introduce new visibility
    // through `using` of module scopes. Non-global definitions visible from a
    // given scope are found via CLogicalScope::FindDefinitions instead.
    if (EnclosingScope.IsModuleOrSnippet())
    {
        EnclosingScope.GetProgram()._GlobalSymbolMap.FindOrInsert(Name)._Value.Add(this);
    }
}

CDefinition::~CDefinition()
{
    // Hack to allow CDefinition to reference a default expression for a non CExprDataDefinition named argument.
    // @JIRA SOL-2695 Named parameter needs to detach double link with AST
    //ULANG_ASSERTF(!GetAstNode(), "Expected %s definition AST node link to be cleared before definition is destroyed", DefinitionKindAsCString(GetKind()));
    //ULANG_ASSERTF(!GetIrNode(true), "Expected %s definition IR node link to be cleared before definition is destroyed", DefinitionKindAsCString(GetKind()));
}

const CDefinition& CDefinition::GetBaseClassOverriddenDefinition() const 
{
    const CDefinition* BaseOverriddenDefinition = this;
    while (BaseOverriddenDefinition->GetOverriddenDefinition() != nullptr
        && !BaseOverriddenDefinition->GetOverriddenDefinition()->_EnclosingScope.AsClass(EClassKind::Interface))
    {
        BaseOverriddenDefinition = BaseOverriddenDefinition->GetOverriddenDefinition();
    }
    return *BaseOverriddenDefinition;
}

SAccessLevel CDefinition::DerivedAccessLevel() const
{
    const CDefinition& DefinitionAccessibilityRoot = GetDefinitionAccessibilityRoot();
    if (DefinitionAccessibilityRoot._AccessLevel.IsSet())
    {
        return DefinitionAccessibilityRoot._AccessLevel.GetValue();
    }
    else
    {
        return DefinitionAccessibilityRoot._EnclosingScope.GetDefaultDefinitionAccessLevel();
    }
}

bool CDefinition::IsInstanceMember() const
{
    return _EnclosingScope.GetKind() == CScope::EKind::Class;
}

bool CDefinition::IsDeprecated() const
{
    return HasAttributeClass(_EnclosingScope.GetProgram()._deprecatedClass, _EnclosingScope.GetProgram());
}

bool CDefinition::IsExperimental() const
{
    return HasAttributeClass(_EnclosingScope.GetProgram()._experimentalClass, _EnclosingScope.GetProgram());
}

namespace
{
    void ForEachAttributeSource(
        const CDefinition& Definition,
        bool (CDefinition::*HasAttribute)() const,
        TFunctionRef<bool(const CDefinition&)> ShouldContinue)
    {
        const CDefinition* DefinitionPrototype = Definition.GetPrototypeDefinition();
        if ((DefinitionPrototype->*HasAttribute)() && !ShouldContinue(*DefinitionPrototype))
        {
            return;
        }
        for (const CScope* Scope = &Definition._EnclosingScope; Scope; Scope = Scope->GetParentScope())
        {
            if (const CDefinition* EnclosingDefinition = Scope->ScopeAsDefinition())
            {
                const CDefinition* EnclosingPrototype = EnclosingDefinition->GetPrototypeDefinition();
                if ((EnclosingPrototype->*HasAttribute)() && !ShouldContinue(*EnclosingPrototype))
                {
                    return;
                }
            }
        }
    }

    // Returns the nearest definition carrying the attribute, or nullptr if nothing in the chain does.
    const CDefinition* FindAttributeSource(const CDefinition& Definition, bool (CDefinition::*HasAttribute)() const)
    {
        const CDefinition* Source = nullptr;
        ForEachAttributeSource(Definition, HasAttribute, [&Source](const CDefinition& Candidate)
        {
            Source = &Candidate;
            return false;
        });
        return Source;
    }
}

bool CDefinition::IsDeprecatedIncludingEnclosing() const
{
    return FindAttributeSource(*this, &CDefinition::IsDeprecated) != nullptr;
}

void CDefinition::ForEachDeprecatedSource(TFunctionRef<void(const CDefinition&)> Visitor) const
{
    ForEachAttributeSource(*this, &CDefinition::IsDeprecated, [Visitor](const CDefinition& Source)
    {
        Visitor(Source);
        return true;
    });
}

const CDefinition* CDefinition::GetExperimentalSource() const
{
    return FindAttributeSource(*this, &CDefinition::IsExperimental);
}

bool CDefinition::IsFinal(uint32_t UploadedAtFNVersion) const
{
    if (GetPrototypeDefinition() == this
        || VerseLegacy::VerseFN::UploadedAtFNVersion::FixOverrideOfParametricFinalFields(UploadedAtFNVersion))
    {
        return GetPrototypeDefinition()->HasAttributeClass(_EnclosingScope.GetProgram()._finalClass, _EnclosingScope.GetProgram());
    }
    else
    {
        return false;
    }
}

const CExpressionBase* CDefinition::GetNativeSpecifierExpression() const
{
    return GetPrototypeDefinition()->GetAttributes().FindAttributeExpr(_EnclosingScope.GetProgram()._nativeClass, _EnclosingScope.GetProgram());
}

bool CDefinition::IsNative() const
{
    return GetNativeSpecifierExpression() != nullptr;
}

bool CDefinition::IsBuiltIn() const
{
    return _EnclosingScope.IsBuiltInScope();
}

CUTF8String GetQualifiedNameString(const CDefinition& Definition)
{
    return CUTF8String("(%s:)%s", Definition._EnclosingScope.GetScopePath('/', CScope::EPathMode::PrefixSeparator).AsCString(), Definition.AsNameCString());
}

CUTF8String GetCrcNameString(const CDefinition& Definition)
{
    if (Definition.GetKind() == CDefinition::EKind::Data && Definition._EnclosingScope.AsClass(EClassKind::Interface))
    {
        return GetQualifiedNameString(Definition);
    }
    else
    {
        return Definition.AsNameCString();
    }
}

const char* DefinitionKindAsCString(CDefinition::EKind Kind)
{
    switch(Kind)
    {
#define VISIT_KIND(Name, String) case CDefinition::EKind::Name: return String;
    VERSE_ENUM_DEFINITION_KINDS(VISIT_KIND)
#undef VISIT_KIND
    default: ULANG_UNREACHABLE();
    };
}

bool CDefinition::IsAccessibleFrom(const CScope& Scope) const
{
    const CDefinition& Definition = GetDefinitionAccessibilityRoot();
    return Scope.CanAccess(Definition, Definition.DerivedAccessLevel());
}

const CDefinition* CDefinition::GetEnclosingDefinition() const
{
    for (const CScope* Scope = &_EnclosingScope; Scope; Scope = Scope->GetParentScope())
    {
        if (const CDefinition* EnclosingScopeDefinition = Scope->ScopeAsDefinition())
        {
            return EnclosingScopeDefinition;
        }
    }
    return nullptr;
}

bool CDefinition::IsExplicitlyLocallyQualified() const
{
    return _Qualifier._Type == SQualifier::EType::Local;
}

bool CDefinition::IsLocallyQualified() const
{
    // If it's explicitly `(local:)`-qualified, it's still local.
    if (IsExplicitlyLocallyQualified())
    {
        return true;
    }
    // Anything within a function local-scope and which isn't explicitly-qualified
    // is implicitly `(local:)`.
    return _Qualifier._Type == SQualifier::EType::Unknown && _EnclosingScope.GetScopeOfKind(CScope::EKind::Function) != nullptr;
}

SQualifier CDefinition::GetImplicitQualifier() const
{
    const CDefinition& BaseDefinition = GetBaseOverriddenDefinition();
    return BaseDefinition._EnclosingScope.GetLogicalScope().AsQualifier();
}

void CDefinition::SetName(const CSymbol& NewName)
{
    const CSymbol& OldName = GetName();

    if (CLogicalScope* EnclosingLogicalScope = _EnclosingScope.AsLogicalScopeNullable())
    {
        // Renaming a definition requires that we reindex it into the Name map.
        if (SmallDefinitionArray* ScopeDefinitions = EnclosingLogicalScope->GetDefinitionNameMap().Find(OldName))
        {
            ScopeDefinitions->Remove(this);
            if (ScopeDefinitions->IsEmpty())
            {
                EnclosingLogicalScope->GetDefinitionNameMap().Remove(OldName);
            }
        }
        EnclosingLogicalScope->GetDefinitionNameMap().FindOrInsert(NewName)._Value.Add(this);
    }

    // Update the program-wide CSymbol->Definition map (only tracks module/snippet definitions)
    if (_EnclosingScope.IsModuleOrSnippet())
    {
        if (SSymbolDefinitionArray* SymbolDefinitions = _EnclosingScope.GetProgram()._GlobalSymbolMap.Find(OldName))
        {
            SymbolDefinitions->Remove(this);
            if (SymbolDefinitions->IsEmpty())
            {
                _EnclosingScope.GetProgram()._GlobalSymbolMap.Remove(OldName);
            }
        }
        _EnclosingScope.GetProgram()._GlobalSymbolMap.FindOrInsert(NewName)._Value.Add(this);
    }

    _Name = NewName;
}

void CDefinition::SetInstantiatedOverriddenDefinition(const CNormalType& InstType, const CDefinition& GeneralizedDefinition)
{
    const CDefinition* OverriddenDefinition = GeneralizedDefinition.GetOverriddenDefinition();
    if (!OverriddenDefinition)
    {
        return;
    }
    for (const CDefinition* SuperDefinition : InstType.FindInstanceMember(GeneralizedDefinition.GetName(), EMemberOrigin::Inherited, GeneralizedDefinition.GetImplicitQualifier()))
    {
        if (OverriddenDefinition->GetPrototypeDefinition() == SuperDefinition->GetPrototypeDefinition())
        {
            SetOverriddenDefinition(SuperDefinition);
            break;
        }
    }
}

}  // namespace uLang

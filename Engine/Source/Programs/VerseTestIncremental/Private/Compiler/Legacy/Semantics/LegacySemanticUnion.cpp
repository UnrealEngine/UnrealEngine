// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang Compiler Public API

#include "Compiler/Legacy/Semantics/SemanticUnion.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/MemberOrigin.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Semantics/SemanticScope.h"
#include "Compiler/Legacy/Semantics/SmallDefinitionArray.h"
#include "Compiler/Legacy/Semantics/VisitSet.h"

namespace VerseLegacy
{
//=======================================================================================
// CUnionVariant
//=======================================================================================

CUnionVariant::CUnionVariant(CUnion& Union, const CSymbol& Name, int32_t TagOrdinal)
    : CDefinition(StaticDefinitionKind, Union, Name)
    , _Union(&Union)
    , _TagOrdinal(TagOrdinal)
{}

CUTF8String CUnionVariant::AsCode() const
{
    CUTF8StringBuilder Code;
    Code.Append(_Union->AsNameStringView());
    Code.Append(".");
    Code.Append(GetName().AsStringView());
    return Code.MoveToString();
}

void CUnionVariant::SetAstNode(CExprUnionVariant* AstNode) { CDefinition::SetAstNode(AstNode); }
CExprUnionVariant* CUnionVariant::GetAstNode() const { return static_cast<CExprUnionVariant*>(CDefinition::GetAstNode()); }
void CUnionVariant::SetIrNode(CExprUnionVariant* AstNode) { CDefinition::SetIrNode(AstNode); }
CExprUnionVariant* CUnionVariant::GetIrNode(bool bForce) const { return static_cast<CExprUnionVariant*>(CDefinition::GetIrNode(bForce)); }

bool CUnionVariant::IsPersistenceCompatConstraint() const { return _Union->IsPersistable(); }

//=======================================================================================
// CUnion
//=======================================================================================

CUnion::CUnion(const CSymbol& Name, CScope& EnclosingScope)
    : CDefinition(StaticDefinitionKind, EnclosingScope, Name)
    , CLogicalScope(CScope::EKind::Union, &EnclosingScope, EnclosingScope.GetProgram())
    , CNominalType(ETypeKind::Union, EnclosingScope.GetProgram())
{}

CUnionVariant& CUnion::CreateVariant(const CSymbol& VariantName, int32_t TagOrdinal)
{
    TSRef<CUnionVariant> NewVariant = TSRef<CUnionVariant>::New(*this, VariantName, TagOrdinal);
    CUnionVariant& Variant = *NewVariant;
    _VariantsByName.Insert(VariantName, &Variant);
    _Variants.Add(NewVariant);
    AddDefinitionToLogicalScope(Move(NewVariant));
    return Variant;
}

CUnionVariant* CUnion::FindVariant(const CSymbol& Name) const
{
    if (CUnionVariant* const* Found = _VariantsByName.Find(Name)) { return *Found; }
    return nullptr;
}

CUTF8String CUnion::AsCode() const
{
    return GetName().AsString();
}

void CUnion::SetAstNode(CExprUnionDefinition* AstNode) { CDefinition::SetAstNode(AstNode); }
CExprUnionDefinition* CUnion::GetAstNode() const { return static_cast<CExprUnionDefinition*>(CDefinition::GetAstNode()); }
void CUnion::SetIrNode(CExprUnionDefinition* AstNode) { CDefinition::SetIrNode(AstNode); }
CExprUnionDefinition* CUnion::GetIrNode(bool bForce) const { return static_cast<CExprUnionDefinition*>(CDefinition::GetIrNode(bForce)); }

SAccessLevel CUnion::GetDefaultDefinitionAccessLevel() const { return SAccessLevel::EKind::Public; }

CUnion::EUnionOpenness CUnion::GetOpenness() const
{
    const bool bHasOpen = _EffectAttributable.HasAttributeClass(GetProgram()._openClass, GetProgram());

    if (bHasOpen)
    {
        const bool bHasClosed = _EffectAttributable.HasAttributeClass(GetProgram()._closedClass, GetProgram());
        return bHasClosed ? EUnionOpenness::Invalid : EUnionOpenness::Open;
    }

    return EUnionOpenness::Closed;
}

SmallDefinitionArray CUnion::FindTypeMember(const CSymbol& Name, EMemberOrigin Origin, const SQualifier& Qualifier, CVisitSet& VisitSet) const
{
    return CLogicalScope::FindDefinitions(Name, Origin, Qualifier, nullptr, VisitSet);
}

EComparability CUnion::GetComparability() const
{
    if (bIsComparing)
    {
        return EComparability::ComparableAndHashable;
    }
    bIsComparing = true;

    bool bAllPayloadsAreHashable = true;
    for (const TSRef<CUnionVariant>& Variant : _Variants)
    {
        const CTypeBase* PayloadType = Variant->GetPayloadField()->GetType();
        if (PayloadType->GetNormalType().GetKind() == ETypeKind::Void) { continue; }
        switch (Variant->GetPayloadField()->GetType()->GetNormalType().GetComparability())
        {
            case EComparability::Incomparable:          bIsComparing = false; return EComparability::Incomparable;
            case EComparability::Comparable:            bAllPayloadsAreHashable = false; break;
            case EComparability::ComparableAndHashable: break;
            default: ULANG_UNREACHABLE();
        }
    }

    bIsComparing = false;
    return bAllPayloadsAreHashable ? EComparability::ComparableAndHashable : EComparability::Comparable;
}

bool CUnion::IsPersistable() const
{
    if(_EffectAttributable.HasAttributeClassHack(GetProgram()._persistableClass, GetProgram()))
    { 
        for (const TSRef<CUnionVariant>& Variant : _Variants)
        {
            const CDataDefinition* PayloadField = Variant->GetPayloadField().Get();
            if (PayloadField && !PayloadField->GetType()->GetNormalType().IsPersistable())
            {
                return false;
            }
        }
        return true;
    }
    else
    {
        return false;
    }
}

}
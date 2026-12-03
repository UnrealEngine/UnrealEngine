// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Common.h"
#include "Compiler/Ast/Attributable.h"
#include "Compiler/Inc/Semantics/Definition.h"
#include "Compiler/Inc/Semantics/MemberOrigin.h"
#include "Compiler/Inc/Semantics/SemanticScope.h"
#include "Compiler/Inc/Semantics/SemanticTypes.h"
#include "Compiler/Inc/Semantics/SmallDefinitionArray.h"
#include "Compiler/Inc/Semantics/VisitSet.h"

#define UE_API 

namespace VerseInc
{
class CUnion;
class CDataDefinition;
class CExprUnionDefinition;
class CExprUnionVariant;

/**
 * A single variant of a discriminated union.
 **/
class CUnionVariant : public CDefinition
{
public:
    static constexpr CDefinition::EKind StaticDefinitionKind = CDefinition::EKind::UnionVariant;

    CUnion* _Union{nullptr};
    int32_t _TagOrdinal{-1};
    TSPtr<CDataDefinition> _PayloadField;

    // Static type of a first-class reference to this variant; built in Deferred_PropagateAttributes.
    const CFunctionType* _ConstructorType{nullptr};

    UE_API CUnionVariant(CUnion& Union, const CSymbol& Name, int32_t TagOrdinal);

    const TSPtr<CDataDefinition>& GetPayloadField() const { return _PayloadField; }

    UE_API CUTF8String AsCode() const;

    // CDefinition interface.
    UE_API void SetAstNode(CExprUnionVariant* AstNode);
    UE_API CExprUnionVariant* GetAstNode() const;
    UE_API void SetIrNode(CExprUnionVariant* AstNode);
    UE_API CExprUnionVariant* GetIrNode(bool bForce = false) const;
    UE_API virtual bool IsPersistenceCompatConstraint() const override;
    virtual bool IsEntitlementCompatConstraint() const override { return false; }
};

/**
 * Discriminated union type.
 **/
class CUnion : public CDefinition, public CLogicalScope, public CNominalType
{
public:
    static const ETypeKind StaticTypeKind = ETypeKind::Union;
    static const CDefinition::EKind StaticDefinitionKind = CDefinition::EKind::Union;

    CAttributable _EffectAttributable;

    UE_API CUnion(const CSymbol& Name, CScope& EnclosingScope);

    UE_API CUnionVariant& CreateVariant(const CSymbol& VariantName, int32_t TagOrdinal);
    const TArray<TSRef<CUnionVariant>>& GetVariants() const { return _Variants; }
    UE_API CUnionVariant* FindVariant(const CSymbol& Name) const;
    int32_t GetVariantCount() const { return _Variants.Num(); }

    UE_API CUTF8String AsCode() const;

    // CDefinition interface.
    UE_API void SetAstNode(CExprUnionDefinition* AstNode);
    UE_API CExprUnionDefinition* GetAstNode() const;
    UE_API void SetIrNode(CExprUnionDefinition* AstNode);
    UE_API CExprUnionDefinition* GetIrNode(bool bForce = false) const;
    virtual bool IsPersistenceCompatConstraint() const override { return IsPersistable(); }
    virtual bool IsEntitlementCompatConstraint() const override { return false; }

    // CScope / CLogicalScope.
    virtual CSymbol GetScopeName() const override { return GetName(); }
    virtual const CTypeBase* ScopeAsType() const override { return this; }
    virtual const CDefinition* ScopeAsDefinition() const override { return this; }
    virtual const CLogicalScope* DefinitionAsLogicalScopeNullable() const override { return this; }
    UE_API virtual SAccessLevel GetDefaultDefinitionAccessLevel() const override;

    // CTypeBase / CNominalType.
    using CTypeBase::GetProgram;
    UE_API virtual SmallDefinitionArray FindTypeMember(const CSymbol& Name, EMemberOrigin Origin, const SQualifier& Qualifier, CVisitSet& VisitSet) const override;
    virtual EComparability GetComparability() const override;
    virtual bool IsPersistable() const override;
    virtual bool CanBeCustomAccessorDataType() const override { return true; }
    virtual bool CanBePredictsVarDataType(const CDataDefinition& DataDefinition) const override { return false; }
    virtual const CDefinition* Definition() const override { return this; }

    bool IsOpen() const { return GetOpenness() == EUnionOpenness::Open; }
    bool IsClosed() const { return GetOpenness() == EUnionOpenness::Closed; }

    enum class EUnionOpenness
    {
        Closed,
        Open,
        Invalid,
    };

    UE_API EUnionOpenness GetOpenness() const;

private:
    mutable bool bIsComparing = false;
    TArray<TSRef<CUnionVariant>> _Variants;
    TMap<CSymbol, CUnionVariant*> _VariantsByName;

};

}

#undef UE_API

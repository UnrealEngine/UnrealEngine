// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Common.h"
#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Semantics/SemanticTypes.h"

namespace VerseLegacy
{
class CTypeAlias;
enum class EPathMode : uint8_t;

/** Encodes a type alias as a non-normal CTypeBase. */
class CAliasType : public CTypeBase
{
public:

    CAliasType(CTypeAlias& Definition, const CTypeBase* AliasedType) : CTypeBase(AliasedType->GetProgram()), _Definition(Definition), _AliasedType(AliasedType)
    {}

    CTypeAlias& GetDefinition() const { return _Definition; }
    const CTypeBase* GetAliasedType() const { return _AliasedType; }

    // CTypeBase interface.
    virtual const CNormalType& GetNormalType() const override
    {
        return _AliasedType->GetNormalType();
    }

    virtual const CAliasType* AsAliasType() const override
    {
        return this;
    }

    virtual bool CanBeCustomAccessorDataType() const override { return _AliasedType->CanBeCustomAccessorDataType(); }
    virtual bool CanBePredictsVarDataType(const CDataDefinition& DataDefinition) const override
    {
        return _AliasedType->CanBePredictsVarDataType(DataDefinition);
    }

    virtual CUTF8String AsCodeRecursive(ETypeSyntaxPrecedence OuterPrecedence, TArray<const CFlowType*>& VisitedFlowTypes, bool bLinkable, ETypeStringFlag Flag) const override
    {
        return _AliasedType->AsCodeRecursive(OuterPrecedence, VisitedFlowTypes, bLinkable, Flag);
    }

private:

    CTypeAlias& _Definition;
    const CTypeBase* _AliasedType;
};

/** Maps a name to a type */
class CTypeAlias : public CDefinition
{
public:
    static const CDefinition::EKind StaticDefinitionKind = CDefinition::EKind::TypeAlias;

    CTypeAlias(const CSymbol& Name, CScope& EnclosingScope)
        : CDefinition(StaticDefinitionKind, EnclosingScope, Name)
    {
    }

    bool IsInitialized() const
    {
        return _PositiveAliasType != nullptr;
    }

    /// The type of this alias as a value, i.e. the range of types it may
    /// denote, carrying the constraints of the aliased range (see
    /// `ETypeConstraintFlags`).  Like any other type literal, an alias of a
    /// single type also carries the constraints that type satisfies.  These
    /// are derived on demand, as whether a class is concrete is not known
    /// until its members have been analyzed.  Whether the class's constructor
    /// is accessible is decided where the alias is defined, not where it is
    /// used (see `SemanticTypeUtils::TypeLiteralConstraints`).
    const CTypeType* GetTypeType() const
    {
        if (!_PositiveAliasType)
        {
            return nullptr;
        }
        const CTypeBase* NegativeType = _NegativeAliasType ? _NegativeAliasType.Get() : _PositiveAliasType.Get();
        const CTypeBase* PositiveType = _PositiveAliasType.Get();
        return &_EnclosingScope.GetProgram().GetOrCreateTypeType(
            NegativeType,
            PositiveType,
            _Constraints | TypeLiteralConstraints(*NegativeType, *PositiveType));
    }

    const CTypeBase* GetType() const
    {
        if (!_PositiveAliasType)
        {
            return nullptr;
        }
        return _PositiveAliasType.Get();
    }
    
    const CTypeBase* GetPositiveAliasedType() const
    {
        ULANG_ASSERT(_PositiveAliasType);
        return _PositiveAliasType->GetAliasedType();
    }

    void InitType(const CTypeBase* NegativeAliasedType, const CTypeBase* PositiveAliasedType, ETypeConstraintFlags Constraints = ETypeConstraintFlags::None)
    {
        ULANG_ASSERT(!_PositiveAliasType);
        _PositiveAliasType = TURef<CAliasType>::New(*this, PositiveAliasedType);
        if (PositiveAliasedType != NegativeAliasedType)
        {
            _NegativeAliasType = TURef<CAliasType>::New(*this, NegativeAliasedType);
        }
        _Constraints = Constraints;
    }

    // CDefinition interface.
    void SetAstNode(CExprTypeAliasDefinition* AstNode) { CDefinition::SetAstNode(AstNode); }
    CExprTypeAliasDefinition* GetAstNode() const { return static_cast<CExprTypeAliasDefinition*>(CDefinition::GetAstNode()); }

    void SetIrNode(CExprTypeAliasDefinition* AstNode) { CDefinition::SetIrNode(AstNode); }
    CExprTypeAliasDefinition* GetIrNode(bool bForce = false) const { return static_cast<CExprTypeAliasDefinition*>(CDefinition::GetIrNode(bForce)); }

    virtual bool IsPersistenceCompatConstraint() const override { return false; }

    virtual bool IsEntitlementCompatConstraint() const override { return false; }

    void GetPath(uLang::CUTF8StringBuilder& OutBuilder, const uLang::UTF8Char SeparatorChar, const VerseLegacy::EPathMode Mode) const
    {
        OutBuilder.Reset();
        _EnclosingScope.GetScopePath(OutBuilder, SeparatorChar, Mode);
        if (OutBuilder.IsEmpty())
        {
            OutBuilder.AppendFormat("%s", AsNameCString());
        }
        else
        {
            OutBuilder.AppendFormat("%c%s", SeparatorChar, AsNameCString());
        }
    }

    CUTF8String GetPath(const uLang::UTF8Char SeparatorChar, const VerseLegacy::EPathMode Mode) const
    {
        CUTF8StringBuilder Path;
        GetPath(Path, SeparatorChar, Mode);
        return Path.MoveToString();
    }

private:
    /// The constraints the type bounded by `NegativeType` and `PositiveType`
    /// satisfies, if it is a single type, so a type literal.  Otherwise none.
    ETypeConstraintFlags TypeLiteralConstraints(const CTypeBase& NegativeType, const CTypeBase& PositiveType) const
    {
        return SemanticTypeUtils::IsSingleType(NegativeType.GetNormalType(), PositiveType.GetNormalType())
            ? SemanticTypeUtils::TypeLiteralConstraints(PositiveType, _EnclosingScope)
            : ETypeConstraintFlags::None;
    }

    TUPtr<CAliasType> _NegativeAliasType;
    TUPtr<CAliasType> _PositiveAliasType;
    ETypeConstraintFlags _Constraints = ETypeConstraintFlags::None;
};
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "uLang/Semantics/DataDefinition.h"
#include "uLang/Semantics/ClassKind.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticScope.h"
#include "uLang/Semantics/SemanticTypes.h"

namespace uLang
{
EPersistenceExternalAccess GetPersistenceExternalAccess(const CAttributable& Attributes, const CSemanticProgram& Program)
{
    EPersistenceExternalAccess Result = EPersistenceExternalAccess::Internal;
    if (Attributes.HasAttributeClassHack(Program._expose_to_web_data_sync_service_reads, Program))
    {
        Result = static_cast<EPersistenceExternalAccess>(static_cast<std::uint8_t>(Result) | static_cast<std::uint8_t>(EPersistenceExternalAccess::Read));
    }
    if (Attributes.HasAttributeClassHack(Program._expose_to_web_data_sync_service_writes, Program))
    {
        Result = static_cast<EPersistenceExternalAccess>(static_cast<std::uint8_t>(Result) | static_cast<std::uint8_t>(EPersistenceExternalAccess::Write));
    }
    return Result;
}

bool HasMatchmakingRatingAttribute(const CAttributable& Attributes, const CSemanticProgram& Program)
{
    // All queries run at or after Deferred_FinalValidation, so attributes are resolved and the
    // pre-resolution name-matching of HasAttributeClassHack is not needed.
    return Attributes.HasAttributeClass(Program._matchmaking_attribute_rating, Program);
}

bool HasDuplicateMatchmakingRatingAttribute(const CAttributable& Attributes, const CSemanticProgram& Program)
{
    return Attributes.FindAttributes(Program._matchmaking_attribute_rating, Program).Num() > 1;
}

namespace
{
CSymbol GetRatingArgumentName(const CExprDefinition& FieldDef)
{
    const TSPtr<CExpressionBase>& Element = FieldDef.Element();
    if (TSPtr<CExprIdentifierData> IdData = AsNullable<CExprIdentifierData>(Element))
    {
        return IdData->GetName();
    }
    if (TSPtr<CExprIdentifierUnresolved> IdUnresolved = AsNullable<CExprIdentifierUnresolved>(Element))
    {
        return IdUnresolved->_Symbol;
    }
    return CSymbol();
}

TOptional<Float> GetRatingArgumentValue(const CExprDefinition& FieldDef)
{
    TSPtr<CExpressionBase> ValueExpr = FieldDef.Value();
    if (TSPtr<CExprInvokeType> InvokeType = AsNullable<CExprInvokeType>(ValueExpr))
    {
        ValueExpr = InvokeType->_Argument;
    }
    if (TSPtr<CExprNumber> NumberExpr = AsNullable<CExprNumber>(ValueExpr); NumberExpr && NumberExpr->IsFloat())
    {
        return NumberExpr->GetFloatValue();
    }
    return {};
}
}    // namespace

EMatchmakingRatingArgs GetMatchmakingRatingAttributeArgs(const CAttributable& Attributes, const CSemanticProgram& Program, SMatchmakingRatingAttributeArgs& OutArgs)
{
    TOptional<Float> Default;
    TOptional<Float> Duration;
    TOptional<Float> ExpansionLimit;
    bool bAnyArgument = false;
    for (const SAttribute& Attribute : Attributes.FindAttributes(Program._matchmaking_attribute_rating, Program))
    {
        const CExprArchetypeInstantiation* Archetype = AsNullable<CExprArchetypeInstantiation>(Attribute._Expression);
        if (!Archetype)
        {
            continue;
        }
        auto ExtractArgument = [&Program, &Default, &Duration, &ExpansionLimit, &bAnyArgument](const CExpressionBase& Expr)
        {
            const CExprDefinition* FieldDef = AsNullable<CExprDefinition>(&Expr);
            if (!FieldDef)
            {
                return;
            }
            bAnyArgument = true;
            const CSymbol ArgumentName = GetRatingArgumentName(*FieldDef);
            if (ArgumentName == Program._IntrinsicSymbols._Default)
            {
                Default = GetRatingArgumentValue(*FieldDef);
            }
            else if (ArgumentName == Program._IntrinsicSymbols._Duration)
            {
                Duration = GetRatingArgumentValue(*FieldDef);
            }
            else if (ArgumentName == Program._IntrinsicSymbols._ExpansionLimit)
            {
                ExpansionLimit = GetRatingArgumentValue(*FieldDef);
            }
        };
        for (const TSRef<CExpressionBase>& Argument : Archetype->Arguments())
        {
            ExtractArgument(*Argument);
        }
        for (const TSRef<CExpressionBase>& BodyExpr : Archetype->_BodyAst.Exprs())
        {
            ExtractArgument(*BodyExpr);
        }
    }
    if (!bAnyArgument)
    {
        return EMatchmakingRatingArgs::None;
    }
    if (!Default.IsSet() || !Duration.IsSet() || !ExpansionLimit.IsSet())
    {
        return EMatchmakingRatingArgs::Invalid;
    }
    OutArgs.Default = *Default;
    OutArgs.Duration = *Duration;
    OutArgs.ExpansionLimit = *ExpansionLimit;
    return EMatchmakingRatingArgs::Valid;
}

const CDataDefinition* FindMatchmakingRatingDataMember(const CTypeBase* WeakMapValueType)
{
    if (!WeakMapValueType)
    {
        return nullptr;
    }
    const CDataDefinition* RatingMember = nullptr;
    SemanticTypeUtils::ForEachAncestorClass(WeakMapValueType->GetNormalType().AsNullable<CClass>(), [&RatingMember](const CClass& Class)
    {
        for (const CDataDefinition* DataMember : Class.GetDefinitionsOfKind<CDataDefinition>())
        {
            if (DataMember->HasMatchmakingRatingAttribute())
            {
                RatingMember = DataMember;
                return false;
            }
        }
        return true;
    });
    return RatingMember;
}

void CDataDefinition::SetAstNode(CExprDefinition* AstNode)
{
    CDefinition::SetAstNode(AstNode);
}
CExprDefinition* CDataDefinition::GetAstNode() const
{
    return static_cast<CExprDefinition*>(CDefinition::GetAstNode());
}

void CDataDefinition::SetIrNode(CExprDefinition* AstNode)
{
    CDefinition::SetIrNode(AstNode);
}
CExprDefinition* CDataDefinition::GetIrNode(bool bForce) const
{
    return static_cast<CExprDefinition*>(CDefinition::GetIrNode(bForce));
}

// Only callable Phase > Deferred_Attributes
bool CDataDefinition::IsNativeRepresentation() const
{
    if (IsNative())
    {
        return true;
    }

    if (HasPredictsAttribute())
    {
        // A data member with <predicts> and non-class type uses a native representation.
        const CClass* MaybeClass = SemanticTypeUtils::RemovePointer(GetType(), ETypePolarity::Positive)->GetNormalType().AsNullable<CClass>();
        if (!MaybeClass)
        {
            return true;
        }
    }

    CSemanticProgram& Program = _EnclosingScope.GetProgram();
    CClass* ReplicatedClass = Program._replicated.Get();
    if (ReplicatedClass && HasAttributeClass(ReplicatedClass, Program))
    {
        return true;
    }
    CClass* ReplicatableClass = Program._replicatable.Get();
    CClass* EnclosingClass = _EnclosingScope.AsClass();
    if (ReplicatableClass && EnclosingClass && EnclosingClass->HasAttributeClass(ReplicatableClass, Program))
    {
        return true;
    }

    return false;
}

void CDataDefinition::GetScopePath(uLang::CUTF8StringBuilder& OutBuilder, uLang::UTF8Char SeparatorChar, EPathMode Mode) const
{
    _EnclosingScope.GetScopePath(OutBuilder, SeparatorChar, Mode);
    if (OutBuilder.IsEmpty())
    {
        OutBuilder.AppendFormat("%s", AsNameCString());
    }
    else
    {
        // Note this seems wrong since it assumes the separator is '.' and correcting this causes weak_map tests to fail.
        // TODO: consider adjusting persitence code to pass in a EPathMode allowing this code to stop assume `.` for the separator
        OutBuilder.AppendFormat(".%s", AsNameCString());
    }
}

CUTF8String CDataDefinition::GetScopePath(uLang::UTF8Char SeparatorChar, CScope::EPathMode Mode) const
{
    CUTF8StringBuilder Path;
    GetScopePath(Path, SeparatorChar, Mode);
    return Path.MoveToString();
}

bool CDataDefinition::IsVarWritableFrom(const CScope& Scope) const
{
    const CDataDefinition& Definition = GetDefinitionVarAccessibilityRoot();
    return Scope.CanAccess(Definition, Definition.DerivedVarAccessLevel());
}

bool CDataDefinition::IsModuleScopedVar() const
{
    if (!IsVar())
    {
        return false;
    }
    if (_EnclosingScope.GetLogicalScope().GetKind() != CScope::EKind::Module)
    {
        return false;
    }
    return true;
}

EPersistenceExternalAccess CDataDefinition::GetPersistenceExternalAccess() const
{
    return uLang::GetPersistenceExternalAccess(GetPrototypeDefinition()->GetAttributes(), _EnclosingScope.GetProgram());
}

bool CDataDefinition::HasMatchmakingRatingAttribute() const
{
    return uLang::HasMatchmakingRatingAttribute(GetPrototypeDefinition()->GetAttributes(), _EnclosingScope.GetProgram());
}

bool CDataDefinition::HasDuplicateMatchmakingRatingAttribute() const
{
    return uLang::HasDuplicateMatchmakingRatingAttribute(GetPrototypeDefinition()->GetAttributes(), _EnclosingScope.GetProgram());
}

EMatchmakingRatingArgs CDataDefinition::GetMatchmakingRatingAttributeArgs(SMatchmakingRatingAttributeArgs& OutArgs) const
{
    return uLang::GetMatchmakingRatingAttributeArgs(GetPrototypeDefinition()->GetAttributes(), _EnclosingScope.GetProgram(), OutArgs);
}

void CDataDefinition::MarkPersistenceCompatConstraint() const
{
    if (IsPersistenceCompatConstraint())
    {
        return;
    }
    _bPersistenceCompatConstraint = true;
    if (const CModule* EnclosingModule = _EnclosingScope.GetModule())
    {
        EnclosingModule->MarkPersistenceCompatConstraint();
    }
}

bool CDataDefinition::IsPersistenceCompatConstraint() const
{
    return _bPersistenceCompatConstraint;
}

bool CDataDefinition::CanHaveCustomAccessors() const
{
    return IsVar()
        && _EnclosingScope.GetLogicalScope().GetKind() == uLang::CScope::EKind::Class
        && GetType()->GetNormalType().AsChecked<uLang::CPointerType>().NegativeValueType()->CanBeCustomAccessorDataType();
}

bool CDataDefinition::HasPredictsAttribute() const
{
    return GetPrototypeDefinition()->HasAttributeClass(_EnclosingScope.GetProgram()._predictsClass, _EnclosingScope.GetProgram());
}

bool CDataDefinition::HasPredictsExternAttribute() const
{
    return GetPrototypeDefinition()->HasAttributeClass(_EnclosingScope.GetProgram()._predictsExternClass, _EnclosingScope.GetProgram());
}

bool CDataDefinition::CanBeAccessedFromPredicts() const
{
    return HasPredictsAttribute();
}

void CDataDefinition::InstantiateDefinition(CScope& InstPositiveScope, CScope& InstNegativeScope, const CNormalType& InstType, const TArray<STypeVariableSubstitution>& Substitutions) const
{
    TSRef<CDataDefinition> InstDataMember = InstPositiveScope.CreateDataDefinition(GetName());
    InstDataMember->SetPrototypeDefinition(*GetPrototypeDefinition());
    InstDataMember->SetInstantiatedOverriddenDefinition(InstType, *this);
    const CTypeBase* NegativeDataMemberType = _NegativeType;
    const CTypeBase* PositiveDataMemberType = GetType();
    NegativeDataMemberType = SemanticTypeUtils::Substitute(*NegativeDataMemberType, ETypePolarity::Negative, Substitutions);
    PositiveDataMemberType = SemanticTypeUtils::Substitute(*PositiveDataMemberType, ETypePolarity::Positive, Substitutions);
    InstDataMember->_NegativeType = NegativeDataMemberType;
    InstDataMember->SetType(PositiveDataMemberType);
    InstDataMember->CreateNegativeDefinition(InstNegativeScope);
}

void CDataDefinition::CreateNegativeDefinition(CScope& NegativeScope) const
{
    TSRef<CDataDefinition> NegativeDataDefinition = NegativeScope.CreateDataDefinition(GetName());
    NegativeDataDefinition->SetPrototypeDefinition(*GetPrototypeDefinition());
}
}    // namespace uLang

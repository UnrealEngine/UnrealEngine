// Copyright Epic Games, Inc. All Rights Reserved.
#include "VerseAssist.h"

#include "VerseAssistStrings.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/EnumUtils.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/LSP/LSPUtils.h"
#include "uLang/Semantics/Attributable.h"
#include "uLang/Semantics/Definition.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/ModuleAlias.h"
#include "uLang/Semantics/SemanticEnumeration.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticTypes.h"
#include "uLang/Semantics/TypeAlias.h"
#include "uLang/Semantics/TypeVariable.h"
#include "uLang/Semantics/VisitSet.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Syntax/vsyntax_types.h"

namespace uLang
{
namespace VerseAssist
{

CUTF8String GetAttributeTextImpl(const TArray<const CAttributable*> Attributables, const CSemanticProgram& SemanticProgram)
{
    TArray<CUTF8String> AttributeNames;
    for (const CAttributable* CurrentAttributable : Attributables)
    {
        ULANG_ASSERTF(CurrentAttributable != nullptr, "Invalid `nullptr` passed in instead of a `CAttributable`!");
        for (const SAttribute& Attribute : CurrentAttributable->_Attributes)
        {
            const TSPtr<CExpressionBase>& AttributeExpr = Attribute._Expression;
            ULANG_ASSERTF(AttributeExpr.IsValid(), "Invalid `nullptr` encountered instead of a `CExpressionBase !");
            const EAstNodeType AttributeExprNodeType = AttributeExpr->GetNodeType();
            if (AttributeExprNodeType == EAstNodeType::Invoke_Invocation)
            {
                const CExprInvocation& Invocation = static_cast<const CExprInvocation&>(*AttributeExpr);
                const TSPtr<CExpressionBase>& Callee = Invocation.GetCallee();
                ULANG_ASSERTF(Callee.IsValid(), "Invalid `CExpressionBase` callee encountered!");
                if (Callee->GetNodeType() == EAstNodeType::Identifier_Function)
                {
                    const CExprIdentifierFunction& FunctionIdentifier = static_cast<const CExprIdentifierFunction&>(*Callee);
                    CUTF8StringBuilder IdentifierName(FunctionIdentifier._Function.GetName().AsStringView());
                    IdentifierName.Append("(...)");
                    AttributeNames.Add(IdentifierName.MoveToString());
                }
            }
            else if (AttributeExprNodeType == EAstNodeType::Identifier_Class)
            {
                AttributeNames.Add(static_cast<const CExprIdentifierClass&>(*AttributeExpr).GetClass(SemanticProgram)->Definition()->AsNameStringView());
            }
        }
    }

    // Sort alphabetically in ascending order and remove duplicates
    AttributeNames.Sort();
    AttributeNames.RemoveSuccessiveDuplicates();

    // Assemble into string
    CUTF8StringBuilder AttributeText;
    for (const CUTF8String& AttributeName : AttributeNames)
    {
        AttributeText.AppendFormat("<%s>", AttributeName.AsCString());
    }

    return AttributeText.MoveToString();
}

CUTF8String GetAttributeText(const CAttributable* Attributable, const CSemanticProgram& SemanticProgram)
{
    if (Attributable->_Attributes.IsEmpty())
    {
        return CUTF8String();
    }

    return GetAttributeTextImpl({Attributable}, SemanticProgram);
}

CUTF8String GetAttributeText(const CClass* Class, const CSemanticProgram& SemanticProgram)
{
    return GetAttributeTextImpl({&Class->GetAttributes(), &Class->_EffectAttributable}, SemanticProgram);
}

/**
 * Get string representation of a class name
 */
CUTF8String GetClassText(const CClass* Class, const CSemanticProgram& SemanticProgram)
{
    CUTF8StringBuilder TypeToolTip;
    for (const CClass* Ancestor = Class; Ancestor; Ancestor = Ancestor->_Superclass)
    {
        TypeToolTip.AppendFormat("%s%s%s", TypeToolTip.IsFilled() ? " : " : "", GetQualifiedNameString(*Ancestor).AsCString(), GetAttributeText(Ancestor, SemanticProgram).AsCString());
    }
    return TypeToolTip.MoveToString();
}

/**
 * Get string representation of an interface name
 */
CUTF8String GetInterfaceText(const CClass* Interface, const CSemanticProgram& SemanticProgram)
{
    CUTF8StringBuilder TypeToolTip;
    TypeToolTip.AppendFormat("%s%s%s", TypeToolTip.IsFilled() ? " : " : "", GetQualifiedNameString(*Interface).AsCString(), GetAttributeText(&Interface->GetAttributes(), SemanticProgram).AsCString());

    return TypeToolTip.MoveToString();
}

/**
 * Get string representation of a module name
 */
CUTF8String GetModuleText(const CModule* Module, const CSemanticProgram& SemanticProgram)
{
    CUTF8StringBuilder TypeToolTip;
    if (Module)
    {
        TypeToolTip.AppendFormat("%s%s", GetQualifiedNameString(*Module).AsCString(), GetAttributeText(&Module->GetAttributes(), SemanticProgram).AsCString());
    }
    return TypeToolTip.MoveToString();
}

bool AreSCompletionItemsEqual(const SCompletionItem& a, const SCompletionItem& b)
{
    if (a.SourceString != b.SourceString)
    {
        return false;
    }
    if (a.Detail != b.Detail)
    {
        return false;
    }
    if (a.DisplayType != b.DisplayType)
    {
        return false;
    }
    if (a.Kind != b.Kind)
    {
        return false;
    }
    if (a.Type != b.Type)
    {
        return false;
    }
    if (a.CharToType != b.CharToType)
    {
        return false;
    }
    return true;
}

bool IsECompletionItemKindValidForFilters(const LSP::ECompletionItemKind Kind, const ESearchFilters Filters)
{
    if (Enum_HasAnyFlags(Filters, ESearchFilters::All))
    {
        return true;
    }

    ESearchFilters KindValidForFilters = ESearchFilters::All;
    switch (Kind)
    {
        case LSP::ECompletionItemKind::Class:
        case LSP::ECompletionItemKind::Struct:
        case LSP::ECompletionItemKind::Interface:
            KindValidForFilters |= (ESearchFilters::Types | ESearchFilters::Classes);
            break;
        case LSP::ECompletionItemKind::Property:
            KindValidForFilters |= (ESearchFilters::Members | ESearchFilters::Variables);
            break;
        case LSP::ECompletionItemKind::Unit:
            KindValidForFilters |= ESearchFilters::Types;
            break;
        case LSP::ECompletionItemKind::Enum:
            KindValidForFilters |= ESearchFilters::Enums;
            break;
        case LSP::ECompletionItemKind::Color:
        case LSP::ECompletionItemKind::File:
        case LSP::ECompletionItemKind::Reference:
        case LSP::ECompletionItemKind::Folder:
        case LSP::ECompletionItemKind::Event:
        case LSP::ECompletionItemKind::TypeParameter:
            KindValidForFilters |= ESearchFilters::Types;
            break;
        case LSP::ECompletionItemKind::Keyword:
        case LSP::ECompletionItemKind::Text:
        case LSP::ECompletionItemKind::Snippet:
            KindValidForFilters |= ESearchFilters::Text;
            break;
        case LSP::ECompletionItemKind::Method:
            KindValidForFilters |= (ESearchFilters::Functions | ESearchFilters::Members);
            break;
        case LSP::ECompletionItemKind::Function:
            KindValidForFilters |= ESearchFilters::Functions;
            break;
        case LSP::ECompletionItemKind::Constructor:
        case LSP::ECompletionItemKind::Operator:
            KindValidForFilters |= (ESearchFilters::Functions | ESearchFilters::Members);
            break;
        case LSP::ECompletionItemKind::Field:
            KindValidForFilters |= (ESearchFilters::Variables | ESearchFilters::Members);
            break;
        case LSP::ECompletionItemKind::Variable:
        case LSP::ECompletionItemKind::Value:
        case LSP::ECompletionItemKind::Constant:
            KindValidForFilters |= ESearchFilters::Variables;
            break;
        case LSP::ECompletionItemKind::Module:
            KindValidForFilters |= ESearchFilters::Modules;
            break;
        case LSP::ECompletionItemKind::EnumMember:
            KindValidForFilters = ESearchFilters::Members | ESearchFilters::Enums;
            break;
        case LSP::ECompletionItemKind::Invalid:
        default:
            break;
    }

    return static_cast<bool>(KindValidForFilters & Filters);
}

bool IsSCompletionItemValidForFilters(const SCompletionItem& Item, const ESearchFilters Filters)
{
    if (Item.Kind == LSP::ECompletionItemKind::Invalid)
    {
        return false;
    }
    if (Filters == ESearchFilters::All)
    {
        return true;
    }
    if (IsECompletionItemKindValidForFilters(Item.Kind, Filters))
    {
        return true;
    }
    return false;
}

SCompletionItem PopulateSCompletionItemFromModule(const CModule& Module)
{
    return {Module.AsNameStringView(), Module.IsModuleOrSnippet() ? "Module" : "Snippet", "", LSP::ECompletionItemKind::Module, &Module, 0};
}

SCompletionItem PopulateSCompletionItemsFromAlias(const CTypeAlias& Alias, SCompletionItem* AliasCompletion, bool& bWasAliasCompletionPopulated)
{
    const CSemanticProgram& SemanticProgram = Alias._EnclosingScope.GetProgram();
    if (AliasCompletion == nullptr)
    {
        bWasAliasCompletionPopulated = false;
    }
    const CTypeType* TypeType = Alias.GetTypeType();
    if (TypeType == nullptr)
    {
        if (AliasCompletion != nullptr)
        {
            bWasAliasCompletionPopulated = false;
            *AliasCompletion = {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
        }
        return {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
    }
    // NOTE: (ysiew) We need to re-construct the original code of the `typedef` since the way
    // it's returned to us is kinda weird.
    CUTF8StringBuilder TypeStr;
    const CNormalType& ValueType = TypeType->PositiveType()->GetNormalType();
    LSP::ECompletionItemKind ItemType = LSP::ECompletionItemKind::Invalid;
    CUTF8String DetailStr = "";
    CUTF8String StubStr = "";
    switch (ValueType.GetKind())
    {
        case ETypeKind::Function:
        {
            const CFunctionType& ProcType = ValueType.AsChecked<CFunctionType>();
            const CTypeBase& ReturnType = ProcType.GetReturnType();
            TypeStr.Append("(");
            bool bFirst = true;
            for (const CTypeBase* ParamType : ProcType.GetParamTypes())
            {
                if (bFirst)
                {
                    bFirst = false;
                }
                else
                {
                    TypeStr.Append(", ");
                }
                TypeStr.Append(ParamType->AsCode());
            }
            TypeStr.AppendFormat("): %s", ReturnType.AsCode().AsCString());
            ItemType = LSP::ECompletionItemKind::Keyword;
            StubStr = Alias.AsNameStringView();
            bWasAliasCompletionPopulated = true;
            break;
        }
        // NOTE: (YiLiangSiew) For basic types, we populate stubs for more useful results in autocomplete.
        case ETypeKind::Int:
        {
            ItemType = LSP::ECompletionItemKind::Keyword;
            DetailStr = "Define a new integer.";
            CUTF8StringBuilder StubString("stub{}:");
            StubString.AppendFormat("%s = stub{}", Alias.AsNameCString());
            StubStr = StubString.MoveToString();
            bWasAliasCompletionPopulated = true;
            break;
        }
        case ETypeKind::Float:
        {
            ItemType = LSP::ECompletionItemKind::Keyword;
            DetailStr = "Define a new floating-point number.";
            CUTF8StringBuilder StubString("stub{}:");
            StubString.AppendFormat("%s = stub{}", Alias.AsNameCString());
            StubStr = StubString.MoveToString();
            bWasAliasCompletionPopulated = true;
            break;
        }
        case ETypeKind::Char8:
        {
            ItemType = LSP::ECompletionItemKind::Keyword;
            DetailStr = "Define a new character literal";
            CUTF8StringBuilder StubString("stub{}:");
            StubString.AppendFormat("%s = stub{}", Alias.AsNameCString());
            StubStr = StubString.MoveToString();
            bWasAliasCompletionPopulated = true;
            break;
        }
        case ETypeKind::Char32:
        {
            ItemType = LSP::ECompletionItemKind::Keyword;
            DetailStr = "Define a new character literal";
            CUTF8StringBuilder StubString("stub{}:");
            StubString.AppendFormat("%s = stub{}", Alias.AsNameCString());
            StubStr = StubString.MoveToString();
            bWasAliasCompletionPopulated = true;
            break;
        }
        case ETypeKind::True:
        {
            ItemType = LSP::ECompletionItemKind::Keyword;
            DetailStr = "Define a new `true` logic.";
            CUTF8StringBuilder StubString("stub{}:");
            StubString.AppendFormat("%s = stub{}", Alias.AsNameCString());
            StubStr = StubString.MoveToString();
            bWasAliasCompletionPopulated = true;
            break;
        }
        case ETypeKind::False:
        {
            ItemType = LSP::ECompletionItemKind::Keyword;
            DetailStr = "Define a new `false` logic.";
            CUTF8StringBuilder StubString("stub{}:");
            StubString.AppendFormat("%s = stub{}", Alias.AsNameCString());
            StubStr = StubString.MoveToString();
            bWasAliasCompletionPopulated = true;
            break;
        }
        // TODO: (ysiew) Support other kinds of typedefs other than function typedefs...
        case ETypeKind::Unknown:
        case ETypeKind::Void:
        case ETypeKind::Any:
        case ETypeKind::Comparable:
        case ETypeKind::Object:
        case ETypeKind::Persistable:
        case ETypeKind::Castable:
        case ETypeKind::Concrete:
        case ETypeKind::Logic:
        case ETypeKind::Rational:
        case ETypeKind::Path:
        case ETypeKind::Range:
        case ETypeKind::Type:
        case ETypeKind::Class:
        case ETypeKind::Module:
        case ETypeKind::Enumeration:
        case ETypeKind::Array:
        case ETypeKind::Generator:
        case ETypeKind::Map:
        case ETypeKind::Pointer:
        case ETypeKind::Reference:
        case ETypeKind::Option:
        case ETypeKind::Tuple:
        case ETypeKind::Union:
        case ETypeKind::Variable:
        case ETypeKind::Named:
        default:
            ItemType = LSP::ECompletionItemKind::Keyword;
            break;
    }
    if (AliasCompletion != nullptr && bWasAliasCompletionPopulated == true)
    {
        *AliasCompletion = {Alias.AsNameStringView(), Alias.AsNameStringView(), "", ItemType, &ValueType, 0};
    }
    return {StubStr, DetailStr, TypeStr.MoveToString(), ItemType, &ValueType, 0};
}

SCompletionItem PopulateSCompletionItemFromFunction(const CFunction& Proc)
{
    // TODO: (ysiew) We handle prefix/postfix special cases manually for now.
    const CSemanticProgram& SemanticProgram = Proc.GetProgram();
    const CSymbol& ProcSymbol = Proc.GetName();
    if (SemanticProgram._IntrinsicSymbols.IsPrefixOpName(ProcSymbol) || SemanticProgram._IntrinsicSymbols.IsPostfixOpName(ProcSymbol))
    {
        return {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
    }
    const SSignature& ProcSignature = Proc._Signature;
    CUTF8StringBuilder CompletionStr;
    LSP::ECompletionItemKind CompletionKind;
    if (SemanticProgram._IntrinsicSymbols.IsOperatorOpName(Proc.GetName()))
    {
        if (Proc._ExtensionFieldAccessorKind != EExtensionFieldAccessorKind::ExtensionMethod)
        {
            // We trim the `operator'` and trailing `'` character
            const CUTF8StringView& OperatorName = Proc.GetName().AsStringView().SubViewTrimBegin(static_cast<int32_t>(strlen("operator'"))).SubViewTrimEnd(1);
            // Also get the operand LHS/RHS types since they can be overloaded for different types.
            const CFunctionType* ProcType = ProcSignature.GetFunctionType();
            if (ProcType == nullptr)
            {
                return {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
            }
            CFunctionType::ParamTypes ProcParamsType = ProcType->GetParamTypes();
            if (ProcParamsType.Num() != 2)
            {
                return {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
            }
            const CTypeBase* LHSType = ProcParamsType[0];
            const CTypeBase* RHSType = ProcParamsType[1];
            if (LHSType == nullptr || RHSType == nullptr)
            {
                return {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
            }
            CUTF8StringBuilder StubBuilder;
            StubBuilder.AppendFormat("stub{\"%s\"} %s stub{\"%s\"}", LHSType->AsCode().AsCString(), CUTF8String(OperatorName).AsCString(), RHSType->AsCode().AsCString());
            return {StubBuilder.MoveToString(), "", "", LSP::ECompletionItemKind::Operator, ProcSignature.GetReturnType(), 0};
        }

        // We trim the `operator'.` and trailing `'` character
        const CUTF8StringView& OperatorName = Proc.GetName().AsStringView().SubViewTrimBegin(static_cast<int32_t>(strlen("operator'."))).SubViewTrimEnd(1);
        CompletionStr.AppendFormat("%s", CUTF8String(OperatorName).AsCString());
        CompletionKind = LSP::ECompletionItemKind::Operator;
    }
    else
    {
        CompletionStr.Append(Proc.AsNameStringView());
        CompletionKind = Proc.IsInstanceMember() ? LSP::ECompletionItemKind::Method : LSP::ECompletionItemKind::Function;
    }

    // early out as we don't support function parameter completions yet... just return the function name for now.
    for (const CTypeBase* ParamType : ProcSignature.GetFunctionType()->GetParamTypes())
    {
        if (ParamType->GetNormalType().IsA<CFunctionType>())
        {
            return {CompletionStr.MoveToString(), "", ProcSignature.GetFunctionType()->AsCode(), Proc.IsInstanceMember() ? LSP::ECompletionItemKind::Method : LSP::ECompletionItemKind::Function, ProcSignature.GetReturnType(), 0};
        }
    }

    char OpenCharToType = ProcSignature.GetEffects()[EEffect::decides] ? '[' : '(';
    char CloseCharToType = ProcSignature.GetEffects()[EEffect::decides] ? ']' : ')';
    CompletionStr.Append(OpenCharToType);

    // skip first parameter of operators as it is the extension argument which is what we are 'dotting' off of, ie:
    //  (A:int).Divide(B:int):int = A / B
    //  CFunction Params = (A:int, B:int) <-- we don't want to print A here
    uint32_t Index = CompletionKind == LSP::ECompletionItemKind::Operator ? 1 : 0;
    const TArray<CDataDefinition*>& Params = ProcSignature.GetParams();
    bool bFirst = true;
    for (uint32_t End = Params.Num(); Index < End; ++Index)
    {
        if (bFirst)
        {
            bFirst = false;
        }
        else
        {
            CompletionStr.Append(", ");
        }
        const CTypeBase* ParamType = Params[Index]->GetType();
        const CUTF8String ParamTypeStr = ParamType->AsCode();
        CompletionStr.AppendFormat("stub{\"%s:%s\"}", Params[Index]->AsNameCString(), ParamTypeStr.AsCString());
    }
    CompletionStr.Append(CloseCharToType);
    const CTypeBase* ReturnType = ProcSignature.GetReturnType();
    return {CompletionStr.MoveToString(), "", ReturnType->AsCode(), CompletionKind, ReturnType, 0};
}

/**
 * Given a class, generates both the detailed (with member initialization stubs) and basic (just class name alone)
 * completion items for it.
 *
 * @param ItemDetail               The detailed version of the completion, with stubs for member initialization.
 * @param WasItemDetailPopulated   If the item detail was populated, this will be set to `true` and vice versa.
 * @param Class                    The class to use for generating the stubs from.
 *
 * @return                         The basic version of the completion, with just the class name alone.
 */
const SCompletionItem PopulateSCompletionItemsFromClass(SCompletionItem* ItemDetail, bool& bWasItemDetailPopulated, const CClass& Class)
{
    const CSemanticProgram& SemanticProgram = Class.GetProgram();

    CUTF8StringView ClassName = Class.Definition()->AsNameStringView();
    // NOTE: (ysiew) $ is internal type information and meant to make sure that
    // users can't interact with it; we don't need to put it here for Verse code.
    if (ClassName.StartsWith("$"))
    {
        if (ItemDetail != nullptr)
        {
            *ItemDetail = {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
            bWasItemDetailPopulated = false;
        }
        return {"", "", "", LSP::ECompletionItemKind::Invalid, SemanticProgram.GetDefaultUnknownType(), 0};
    }

    const LSP::ECompletionItemKind CompletionKind = Class.IsInterface() ? LSP::ECompletionItemKind::Interface : Class.IsStruct() ? LSP::ECompletionItemKind::Struct : LSP::ECompletionItemKind::Class;
    SCompletionItem Completion = {Class.Definition()->AsNameStringView(), "", "", CompletionKind, &Class, 0};

    if (ItemDetail != nullptr)
    {
        *ItemDetail = Completion;
    }

    TArray<CDataDefinition*> DataMembers;
    for (CDataDefinition* DataMember : Class.GetDefinitionsOfKind<CDataDefinition>())
    {
        DataMembers.Add(DataMember);
    }
    const int32_t NumDataMembers = DataMembers.Num();
    bool bSkipComma = false;
    if (NumDataMembers > 0)
    {
        bWasItemDetailPopulated = true;
        CUTF8StringBuilder StringBuilder(Completion.SourceString);
        StringBuilder.Append(" {");
        for (int32_t i = 0; i < NumDataMembers; ++i)
        {
            if (i != 0 && !bSkipComma)
            {
                StringBuilder.Append(", ");
                bSkipComma = false;
            }
            const CDataDefinition* DataDefinition = DataMembers[i];
            const CTypeBase* DataMemberType = DataDefinition->GetType();
            if (DataMemberType == nullptr)
            {
                StringBuilder.AppendFormat("%s := stub{}", DataDefinition->AsNameCString());
            }
            else
            {
                const CExprDefinition* DataDefinitionAstNode = DataDefinition->GetAstNode();
                if (DataDefinitionAstNode == nullptr)
                {
                    bSkipComma = true;
                    continue;
                }
                const TSPtr<CExpressionBase>& DataDefinitionValue = DataDefinitionAstNode->Value();
                if (!DataDefinitionValue.IsValid())
                {
                    bSkipComma = true;
                    continue;
                }
                switch (DataDefinitionValue->GetNodeType())
                {
                    case EAstNodeType::Literal_Logic:
                    {
                        const CExprLogic* ExprLogic = static_cast<CExprLogic*>(DataDefinitionValue.Get());
                        StringBuilder.AppendFormat("%s:%s := %s", DataDefinition->AsNameCString(), DataMemberType->AsCode().AsCString(), ExprLogic->GetErrorDesc().AsCString());
                        break;
                    }
                    case EAstNodeType::Literal_Number:
                    {
                        const CExprNumber* ExprNum = static_cast<CExprNumber*>(DataDefinitionValue.Get());
                        if (ExprNum->IsFloat())
                        {
                            StringBuilder.AppendFormat("%s:%s := %f", DataDefinition->AsNameCString(), DataMemberType->AsCode().AsCString(), ExprNum->GetFloatValue());
                        }
                        else
                        {
                            StringBuilder.AppendFormat("%s:%s := %llu", DataDefinition->AsNameCString(), DataMemberType->AsCode().AsCString(), ExprNum->GetIntValue());
                        }
                        break;
                    }
                    case EAstNodeType::Literal_Char:
                    {
                        const CExprChar* ExprChar = static_cast<CExprChar*>(DataDefinitionValue.Get());
                        const SUTF8CodePoint UTF8Char = CUnicode::EncodeUTF8(ExprChar->_CodePoint);
                        StringBuilder.AppendFormat("%s:%s := %s", DataDefinition->AsNameCString(), DataMemberType->AsCode().AsCString(), UTF8Char.Units);
                        break;
                    }
                    case EAstNodeType::Literal_String:
                    {
                        const CExprString* ExprStr = static_cast<CExprString*>(DataDefinitionValue.Get());
                        StringBuilder.AppendFormat("%s:%s := %s", DataDefinition->AsNameCString(), DataMemberType->AsCode().AsCString(), ExprStr->_String.AsCString());
                        break;
                    }
                    case EAstNodeType::Literal_Enum:    // TODO: (YiLiangSiew) Need to find the right way to support this.
                    case EAstNodeType::Error_:
                    case EAstNodeType::Noop_:
                    case EAstNodeType::Placeholder_:
                    case EAstNodeType::External:
                    case EAstNodeType::PathPlusSymbol:
                    case EAstNodeType::Literal_Path:
                    case EAstNodeType::Literal_Type:
                    case EAstNodeType::Literal_Function:
                    case EAstNodeType::Identifier_Unresolved:
                    case EAstNodeType::Identifier_Class:
                    case EAstNodeType::Identifier_Module:
                    case EAstNodeType::Identifier_ModuleAlias:
                    case EAstNodeType::Identifier_Enum:
                    case EAstNodeType::Identifier_Data:
                    case EAstNodeType::Identifier_TypeAlias:
                    case EAstNodeType::Identifier_TypeVariable:
                    case EAstNodeType::Identifier_Function:
                    case EAstNodeType::Identifier_OverloadedFunction:
                    case EAstNodeType::Identifier_Self:
                    case EAstNodeType::Identifier_BuiltInMacro:
                    case EAstNodeType::Identifier_Local:
                    case EAstNodeType::Definition:
                    case EAstNodeType::MacroCall:
                    case EAstNodeType::Invoke_Invocation:
                    case EAstNodeType::Invoke_UnaryArithmetic:
                    case EAstNodeType::Invoke_BinaryArithmetic:
                    case EAstNodeType::Invoke_ShortCircuitAnd:
                    case EAstNodeType::Invoke_ShortCircuitOr:
                    case EAstNodeType::Invoke_LogicalNot:
                    case EAstNodeType::Invoke_Comparison:
                    case EAstNodeType::Invoke_QueryValue:
                    case EAstNodeType::Invoke_MakeOption:
                    case EAstNodeType::Invoke_MakeArray:
                    case EAstNodeType::Invoke_MakeMap:
                    case EAstNodeType::Invoke_MakeTuple:
                    case EAstNodeType::Invoke_TupleElement:
                    case EAstNodeType::Invoke_MakeRange:
                    case EAstNodeType::Invoke_Type:
                    case EAstNodeType::Invoke_PointerToReference:
                    case EAstNodeType::Invoke_Set:
                    case EAstNodeType::Invoke_NewPointer:
                    case EAstNodeType::Invoke_ReferenceToValue:
                    case EAstNodeType::Assignment:
                    case EAstNodeType::Invoke_TypeTypeFormer:
                    case EAstNodeType::Invoke_ArrayFormer:
                    case EAstNodeType::Invoke_GeneratorFormer:
                    case EAstNodeType::Invoke_MapFormer:
                    case EAstNodeType::Invoke_OptionFormer:
                    case EAstNodeType::Invoke_Subtype:
                    case EAstNodeType::Invoke_TupleType:
                    case EAstNodeType::Invoke_Arrow:
                    case EAstNodeType::Invoke_ArchetypeInstantiation:
                    case EAstNodeType::Invoke_MakeNamed:
                    case EAstNodeType::Flow_CodeBlock:
                    case EAstNodeType::Flow_Let:
                    case EAstNodeType::Flow_Defer:
                    case EAstNodeType::Flow_If:
                    case EAstNodeType::Flow_First:
                    case EAstNodeType::Flow_Iteration:
                    case EAstNodeType::Flow_Loop:
                    case EAstNodeType::Flow_Break:
                    case EAstNodeType::Flow_Return:
                    case EAstNodeType::Flow_ProfileBlock:
                    case EAstNodeType::Ir_AllOne:
                    case EAstNodeType::Ir_For:
                    case EAstNodeType::Ir_IteratedBody:
                    case EAstNodeType::Ir_ArrayAdd:
                    case EAstNodeType::Ir_MapAdd:
                    case EAstNodeType::Ir_ArrayUnsafeCall:
                    case EAstNodeType::Ir_ConvertToDynamic:
                    case EAstNodeType::Ir_ConvertFromDynamic:
                    case EAstNodeType::Ir_DataOfDynamic:
                    case EAstNodeType::Concurrent_Sync:
                    case EAstNodeType::Concurrent_Rush:
                    case EAstNodeType::Concurrent_Race:
                    case EAstNodeType::Concurrent_SyncIterated:
                    case EAstNodeType::Concurrent_RushIterated:
                    case EAstNodeType::Concurrent_RaceIterated:
                    case EAstNodeType::Concurrent_Branch:
                    case EAstNodeType::Concurrent_Spawn:
                    case EAstNodeType::Concurrent_Await:
                    case EAstNodeType::Concurrent_Batch:
                    case EAstNodeType::Concurrent_Upon:
                    case EAstNodeType::Concurrent_When:
                    case EAstNodeType::Definition_ScopedAccessLevel:
                    case EAstNodeType::Definition_Module:
                    case EAstNodeType::Definition_Enum:
                    case EAstNodeType::Definition_Class:
                    case EAstNodeType::Definition_Data:
                    case EAstNodeType::Definition_IterationPair:
                    case EAstNodeType::Definition_Function:
                    case EAstNodeType::Definition_TypeAlias:
                    case EAstNodeType::Definition_Using:
                    case EAstNodeType::Definition_Import:
                    case EAstNodeType::Definition_Where:
                    case EAstNodeType::Definition_Var:
                    case EAstNodeType::Definition_Live:
                    case EAstNodeType::Context_Project:
                    case EAstNodeType::Context_CompilationUnit:
                    case EAstNodeType::Context_Package:
                    case EAstNodeType::Context_Snippet:
                    case EAstNodeType::Literal_UnionVariant:
                    case EAstNodeType::Identifier_Union:
                    case EAstNodeType::Invoke_MakeUnion:
                    case EAstNodeType::Invoke_UnionPayload:
                    case EAstNodeType::Invoke_UnionTag:
                    case EAstNodeType::Definition_Union:
                    case EAstNodeType::Definition_UnionVariant:
                    default:
                        StringBuilder.AppendFormat("%s:%s := stub{}", DataDefinition->AsNameCString(), DataMemberType->AsCode().AsCString());
                        break;
                }
            }
        }
        StringBuilder.Append("}");
        if (ItemDetail != nullptr)
        {
            ItemDetail->SourceString = StringBuilder.MoveToString();
        }
    }
    else
    {
        bWasItemDetailPopulated = false;
    }
    return Completion;
}

const CScope* FindCScopeFromVstNode(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram)
{
    const CScope* Scope = nullptr;
    const CAstNode* CurAstNode = VstNode.GetMappedAstNode();
    if (CurAstNode == nullptr)
    {
        return nullptr;
    }
    const EAstNodeType AstNodeType = CurAstNode->GetNodeType();
    switch (AstNodeType)
    {
        case EAstNodeType::Context_Snippet:
        {
            const CExprSnippet* SnippetContext = static_cast<const CExprSnippet*>(CurAstNode);
            const CSnippet* TheSnippet = SnippetContext->_SemanticSnippet;
            if (TheSnippet == nullptr)
            {
                break;
            }
            Scope = TheSnippet;
            break;
        }
        case EAstNodeType::Definition_Module:
        {
            const CExprModuleDefinition* ModuleDefinition = static_cast<const CExprModuleDefinition*>(CurAstNode);
            const CModulePart* TheModule = ModuleDefinition->_SemanticModule;
            if (TheModule == nullptr)
            {
                break;
            }
            Scope = TheModule;
            break;
        }
        case EAstNodeType::Definition_Class:
        {
            const CExprClassDefinition* ClassDefinition = static_cast<const CExprClassDefinition*>(CurAstNode);
            const CClass& TheClass = ClassDefinition->_Class;
            Scope = &TheClass;
            break;
        }
        case EAstNodeType::Definition_Function:
        {
            const CExprFunctionDefinition* ProcDefinition = static_cast<const CExprFunctionDefinition*>(CurAstNode);
            const TSPtr<CFunction> TheProc = ProcDefinition->_Function;
            Scope = TheProc.Get();
            break;
        }
        case EAstNodeType::Flow_CodeBlock:
        {
            const CExprCodeBlock* CodeBlock = static_cast<const CExprCodeBlock*>(CurAstNode);
            const TSPtr<CControlScope> ControlScope = CodeBlock->_AssociatedScope;
            Scope = ControlScope.Get();
            break;
        }
        case EAstNodeType::Flow_Iteration:
        {
            const CExprIteration* Iteration = static_cast<const CExprIteration*>(CurAstNode);
            Scope = Iteration->_Filters ? Iteration->_Filters->_AssociatedScope : nullptr;
            break;
        }

        // These are cases that occur when you "dot" on a symbol (i.e. in a non-interline context).
        case EAstNodeType::Identifier_Class:
        {
            const CExprIdentifierClass* ClassIdentifier = static_cast<const CExprIdentifierClass*>(CurAstNode);
            const CClass* Class = ClassIdentifier->GetClass(SemanticProgram);
            Scope = Class;
            break;
        }
        case EAstNodeType::Identifier_Unresolved:
        {
            const CTypeBase* ResultType = static_cast<const CExpressionBase*>(CurAstNode)->GetResultType(SemanticProgram);
            if (ResultType == nullptr)
            {
                break;
            }
            if (const CClass* Class = ResultType->GetNormalType().AsNullable<CClass>())
            {
                Scope = Class;
                break;
            }
            // TODO: (YiLiangSiew) Need to find out if I can handle other unresolved identifier cases.
            break;
        }
        // These do not have scopes associated with them, only enclosing/parent scopes.
        case EAstNodeType::Definition_ScopedAccessLevel:
        case EAstNodeType::Definition_Data:
        case EAstNodeType::Definition_Enum:
        case EAstNodeType::Definition_Using:
        case EAstNodeType::Definition_Where:
        case EAstNodeType::Definition_Var:
        case EAstNodeType::Definition_Live:
        case EAstNodeType::Definition:
        case EAstNodeType::Error_:
        case EAstNodeType::Placeholder_:
        case EAstNodeType::Noop_:
        case EAstNodeType::External:
        case EAstNodeType::PathPlusSymbol:
        case EAstNodeType::Literal_Logic:
        case EAstNodeType::Literal_Number:
        case EAstNodeType::Literal_Char:
        case EAstNodeType::Literal_String:
        case EAstNodeType::Literal_Path:
        case EAstNodeType::Literal_Enum:
        case EAstNodeType::Literal_Type:
        case EAstNodeType::Literal_Function:
        case EAstNodeType::Identifier_Module:
        case EAstNodeType::Identifier_ModuleAlias:
        case EAstNodeType::Identifier_Enum:
        case EAstNodeType::Identifier_Data:
        case EAstNodeType::Identifier_TypeAlias:
        case EAstNodeType::Identifier_TypeVariable:
        case EAstNodeType::Identifier_Function:
        case EAstNodeType::Identifier_OverloadedFunction:
        case EAstNodeType::Identifier_Self:
        case EAstNodeType::Identifier_BuiltInMacro:
        case EAstNodeType::Identifier_Local:
        case EAstNodeType::MacroCall:
        case EAstNodeType::Invoke_Invocation:
        case EAstNodeType::Invoke_UnaryArithmetic:
        case EAstNodeType::Invoke_BinaryArithmetic:
        case EAstNodeType::Invoke_ShortCircuitAnd:
        case EAstNodeType::Invoke_ShortCircuitOr:
        case EAstNodeType::Invoke_LogicalNot:
        case EAstNodeType::Invoke_Comparison:
        case EAstNodeType::Invoke_QueryValue:
        case EAstNodeType::Invoke_MakeOption:
        case EAstNodeType::Invoke_MakeArray:
        case EAstNodeType::Invoke_MakeMap:
        case EAstNodeType::Invoke_MakeTuple:
        case EAstNodeType::Invoke_TupleElement:
        case EAstNodeType::Invoke_MakeRange:
        case EAstNodeType::Invoke_Type:
        case EAstNodeType::Invoke_PointerToReference:
        case EAstNodeType::Invoke_Set:
        case EAstNodeType::Invoke_NewPointer:
        case EAstNodeType::Invoke_ReferenceToValue:
        case EAstNodeType::Assignment:
        case EAstNodeType::Invoke_TypeTypeFormer:
        case EAstNodeType::Invoke_ArrayFormer:
        case EAstNodeType::Invoke_GeneratorFormer:
        case EAstNodeType::Invoke_MapFormer:
        case EAstNodeType::Invoke_OptionFormer:
        case EAstNodeType::Invoke_Subtype:
        case EAstNodeType::Invoke_TupleType:
        case EAstNodeType::Invoke_Arrow:
        case EAstNodeType::Invoke_ArchetypeInstantiation:
        case EAstNodeType::Invoke_MakeNamed:
        case EAstNodeType::Flow_Let:
        case EAstNodeType::Flow_Defer:
        case EAstNodeType::Flow_First:
        case EAstNodeType::Flow_If:
        case EAstNodeType::Flow_Loop:
        case EAstNodeType::Flow_Break:
        case EAstNodeType::Flow_Return:
        case EAstNodeType::Flow_ProfileBlock:
        case EAstNodeType::Ir_AllOne:
        case EAstNodeType::Ir_For:
        case EAstNodeType::Ir_IteratedBody:
        case EAstNodeType::Ir_ArrayAdd:
        case EAstNodeType::Ir_MapAdd:
        case EAstNodeType::Ir_ArrayUnsafeCall:
        case EAstNodeType::Ir_ConvertToDynamic:
        case EAstNodeType::Ir_ConvertFromDynamic:
        case EAstNodeType::Ir_DataOfDynamic:
        case EAstNodeType::Concurrent_Sync:
        case EAstNodeType::Concurrent_Rush:
        case EAstNodeType::Concurrent_Race:
        case EAstNodeType::Concurrent_SyncIterated:
        case EAstNodeType::Concurrent_RushIterated:
        case EAstNodeType::Concurrent_RaceIterated:
        case EAstNodeType::Concurrent_Branch:
        case EAstNodeType::Concurrent_Spawn:
        case EAstNodeType::Concurrent_Await:
        case EAstNodeType::Concurrent_Batch:
        case EAstNodeType::Concurrent_Upon:
        case EAstNodeType::Concurrent_When:
        case EAstNodeType::Definition_IterationPair:
        case EAstNodeType::Definition_TypeAlias:
        case EAstNodeType::Definition_Import:
        case EAstNodeType::Context_Project:
        case EAstNodeType::Context_CompilationUnit:
        case EAstNodeType::Context_Package:
        case EAstNodeType::Definition_Union:
        case EAstNodeType::Definition_UnionVariant:
        case EAstNodeType::Literal_UnionVariant:
        case EAstNodeType::Identifier_Union:
        case EAstNodeType::Invoke_MakeUnion:
        case EAstNodeType::Invoke_UnionPayload:
        case EAstNodeType::Invoke_UnionTag:
        default:
            return nullptr;
    }
    return Scope;
}

const CScope* FindClosestCScopeWithDefinitionsFromVstNode(const Verse::Vst::Node& Node, const CSemanticProgram& SemanticProgram)
{
    const CScope* TheScope = nullptr;
    const Verse::Vst::Node* CurVstNode = nullptr;
    CurVstNode = &Node;
    while (!TheScope && CurVstNode != nullptr)
    {
        if (CurVstNode->IsA<Verse::Vst::Snippet>())
        {
            CurVstNode = CurVstNode->GetParent();
            continue;
        }
        TheScope = FindCScopeFromVstNode(*CurVstNode, SemanticProgram);
        // NOTE: (YiLiangSiew) Snippets may have scopes, but their scopes don't have definitions; only the modules
        // that are their parents have definitions.
        if (TheScope != nullptr)
        {
            break;
        }
        CurVstNode = CurVstNode->GetParent();
    }
    return TheScope;
}

/**
 * Given an existing scope, adds completion item candidates to an existing array of completion items.
 *
 * @param Scope			The scope to start gathering completion items for.
 * @param Filters			Limit completion results to only those that fall within this category/categories. Multiple flags may
 *                      	be specified together.
 * @param FilterType		If specified, will further filter only results that match this exact type. To not filter by this criteria,
 *                      	pass `nullptr` for this parameter.
 * @param OutItems			The storage for the completion items.
 * @param VisitSet		Used for determining if the scope has already been visited previously to avoid adding duplicate
 *                      	completion results.
 */
int AccumulateSCompletionItemsFromCScope(const CScope& Scope, const ESearchFilters Filters, const CTypeBase* FilterType, TArray<SCompletionItem>& OutItems, CVisitSet& VisitSet)
{
    // TODO: (YiLiangSiew) Everything needs to consider `FilterType`, potentially?
    // TODO: (YiLiangSiew) Revisit all the C string stuff because we _do_ want to support Unicode but right now
    // there is a mismatch of expectations during rendering.
    // NOTE: We do this because if the scope is a snippet, we actually want to walk up to the module instead
    // before we try getting definitions on it.
    int NumOfCompletionsAdded = 0;
    if (Scope.IsLogicalScope() && Scope.GetLogicalScope().TryMarkVisited(VisitSet))
    {
        const CLogicalScope& LogicalScope = Scope.GetLogicalScope();
        // TODO: (ysiew) This current sorting is completely arbitrary and probably there should
        // be flags to actually sort it according to the way the user wants with sane defaults.
        // Also should sort by locus position
        for (const TSRef<CDefinition>& Definition : LogicalScope.GetDefinitions())
        {
            if (Definition->TryMarkOverriddenAndConstrainedDefinitionsVisited(VisitSet))
            {
                switch (Definition->GetKind())
                {
                    case CDefinition::EKind::Data:
                    {
                        const CDataDefinition* DataMember = &Definition->AsChecked<CDataDefinition>();
                        if (IsECompletionItemKindValidForFilters(LSP::ECompletionItemKind::Variable, Filters))
                        {
                            SCompletionItem Completion = {DataMember->AsNameStringView(), "", DataMember->GetType()->AsCode(), LSP::ECompletionItemKind::Variable, DataMember->GetType(), 0};
                            if (!FilterType || SemanticTypeUtils::IsSubtype(FilterType, Completion.Type, Scope.GetPackage()->_UploadedAtFNVersion))
                            {
                                OutItems.Add(Completion);
                                ++NumOfCompletionsAdded;
                            }
                        }
                        break;
                    }
                    case CDefinition::EKind::TypeAlias:
                    {
                        const CTypeAlias* Alias = &Definition->AsChecked<CTypeAlias>();
                        SCompletionItem Completion;
                        bool bWasCompletionPopulated = false;
                        SCompletionItem AliasStubCompletion = PopulateSCompletionItemsFromAlias(*Alias, &Completion, bWasCompletionPopulated);
                        if (IsSCompletionItemValidForFilters(Completion, Filters) && (!FilterType || SemanticTypeUtils::IsSubtype(FilterType, Completion.Type, Scope.GetPackage()->_UploadedAtFNVersion)))
                        {
                            if (bWasCompletionPopulated)
                            {
                                OutItems.Add(Completion);
                                ++NumOfCompletionsAdded;
                            }
                            OutItems.Add(AliasStubCompletion);
                            ++NumOfCompletionsAdded;
                        }
                        break;
                    }
                    case CDefinition::EKind::Function:
                    {
                        const CFunction* Proc = &Definition->AsChecked<CFunction>();
                        SCompletionItem Completion = PopulateSCompletionItemFromFunction(*Proc);
                        if (IsSCompletionItemValidForFilters(Completion, Filters) && (!FilterType || SemanticTypeUtils::IsSubtype(FilterType, Completion.Type, Scope.GetPackage()->_UploadedAtFNVersion)))
                        {
                            OutItems.Add(Completion);
                            ++NumOfCompletionsAdded;
                        }
                        break;
                    }
                    case CDefinition::EKind::Class:
                    {
                        const CClass* Class = &Definition->AsChecked<CClass>();
                        // NOTE: (YiLiangSiew) We will provide two completions: one of just the class symbol
                        // itself, and one with all its members available to be initialized as well with their
                        // default values.
                        SCompletionItem ItemDetail;
                        bool bWasItemDetailPopulated = false;
                        const SCompletionItem Completion = PopulateSCompletionItemsFromClass(&ItemDetail, bWasItemDetailPopulated, *Class);
                        if (IsSCompletionItemValidForFilters(Completion, Filters) && (!FilterType || SemanticTypeUtils::IsSubtype(FilterType, Completion.Type, Scope.GetPackage()->_UploadedAtFNVersion)))
                        {
                            OutItems.Add(Completion);
                            ++NumOfCompletionsAdded;
                            if (bWasItemDetailPopulated)
                            {
                                OutItems.Add(ItemDetail);
                                ++NumOfCompletionsAdded;
                            }
                        }
                        break;
                    }
                    case CDefinition::EKind::Enumeration:
                    {
                        const CEnumeration* Enum = &Definition->AsChecked<CEnumeration>();
                        // TODO: (YiLiangSiew) Can enums possibly get caught by the type checking?
                        // Better be safe for now but this might be superfluous.
                        if (IsECompletionItemKindValidForFilters(LSP::ECompletionItemKind::Enum, Filters))
                        {
                            SCompletionItem Completion = {Enum->AsCode(), "", "", LSP::ECompletionItemKind::Enum, Enum, 0};
                            if (!FilterType || SemanticTypeUtils::IsSubtype(FilterType, Completion.Type, Scope.GetPackage()->_UploadedAtFNVersion))
                            {
                                OutItems.Add(Completion);
                                ++NumOfCompletionsAdded;
                            }
                        }
                        break;
                    }
                    case CDefinition::EKind::Enumerator:
                    case CDefinition::EKind::Module:
                    case CDefinition::EKind::ModuleAlias:
                    case CDefinition::EKind::TypeVariable:
                    case CDefinition::EKind::Union:
                    case CDefinition::EKind::UnionVariant:
                        break;
                    default:
                        ULANG_UNREACHABLE();
                }
            }
        }

        // Recurse on inherited scopes.
        if (Scope.GetKind() == CScope::EKind::Class)
        {
            const CClass& Class = *Scope.AsClass();
            if (Class._Superclass)
            {
                NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*Class._Superclass, Filters, FilterType, OutItems, VisitSet);
            }
            for (const CClass* SuperInterface : Class._SuperInterfaces)
            {
                NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*SuperInterface, Filters, FilterType, OutItems, VisitSet);
            }
        }
    }
    return NumOfCompletionsAdded;
}

int AccumulateModuleSCompletionItemsFromCScope(const CScope& Scope, TArray<SCompletionItem>& OutItems, CVisitSet& VisitSet)
{
    int NumOfCompletionsAdded = 0;
    if (!Scope.IsLogicalScope())
    {
        return NumOfCompletionsAdded;
    }
    const CLogicalScope& LogicalScope = Scope.GetLogicalScope();
    if (!LogicalScope.TryMarkVisited(VisitSet))
    {
        return NumOfCompletionsAdded;
    }
    for (const CModule* Module : LogicalScope.GetDefinitionsOfKind<CModule>())
    {
        SCompletionItem Completion = PopulateSCompletionItemFromModule(*Module);
        if (Completion.Kind != LSP::ECompletionItemKind::Invalid)
        {
            OutItems.Add(Completion);
            ++NumOfCompletionsAdded;
        }
    }
    return NumOfCompletionsAdded;
}

int AccumulateDefaultSCompletionItemsForType(const CTypeBase& ParamType, TArray<SCompletionItem>& OutItems)
{
    const CNormalType& ParamNormalType = ParamType.GetNormalType();
    int NumOfCompletionsAdded = 0;
    switch (ParamNormalType.GetKind())
    {
        case ETypeKind::True:
        case ETypeKind::Void:
            // true is the type that only contains the value false.
            // void is a functor that accepts any value and yields false.
            OutItems.Add({"false", "", "", LSP::ECompletionItemKind::Keyword, &ParamNormalType, 0});
            ++NumOfCompletionsAdded;
            break;
        case ETypeKind::Logic:
            OutItems.Add({"false", "", "", LSP::ECompletionItemKind::Keyword, &ParamNormalType, 0});
            ++NumOfCompletionsAdded;
            OutItems.Add({"true", "", "", LSP::ECompletionItemKind::Keyword, &ParamNormalType, 0});
            ++NumOfCompletionsAdded;
            break;
        case ETypeKind::Int:
            for (int Value = 0; Value < 10; ++Value)
            {
                OutItems.Add({CUTF8String("%i", Value), "", "", LSP::ECompletionItemKind::Value, &ParamNormalType, 0});
                ++NumOfCompletionsAdded;
            }
            break;
        case ETypeKind::Float:
            OutItems.Add({"0.0", "", "", LSP::ECompletionItemKind::Value, &ParamNormalType, 0});
            ++NumOfCompletionsAdded;
            OutItems.Add({"1.0", "", "", LSP::ECompletionItemKind::Value, &ParamNormalType, 0});
            ++NumOfCompletionsAdded;
            break;
        case ETypeKind::Char8:
            for (char Char = 'a'; Char <= 'z'; ++Char)
            {
                OutItems.Add({CUTF8StringView(&Char, 1), "", "", LSP::ECompletionItemKind::Value, &ParamNormalType, 0});
                ++NumOfCompletionsAdded;
            }
            break;
        case ETypeKind::False:
        case ETypeKind::Any:
        case ETypeKind::Comparable:
        case ETypeKind::Object:
        case ETypeKind::Persistable:
        case ETypeKind::Castable:
        case ETypeKind::Concrete:
        case ETypeKind::Path:
        case ETypeKind::Range:
        case ETypeKind::Char32:
        case ETypeKind::Type:
        case ETypeKind::Class:
        case ETypeKind::Enumeration:
        case ETypeKind::Array:
        case ETypeKind::Generator:
        case ETypeKind::Map:
        case ETypeKind::Pointer:
        case ETypeKind::Option:
        case ETypeKind::Tuple:
        case ETypeKind::Function:
        case ETypeKind::Unknown:
        case ETypeKind::Rational:
        case ETypeKind::Module:
        case ETypeKind::Reference:
        case ETypeKind::Union:
        case ETypeKind::Variable:
        case ETypeKind::Named:
        default:
            break;
    }
    return NumOfCompletionsAdded;
}

int AccumulateSCompletionItemsFromControlOrFunctionScope(const CScope& Scope, const ESearchFilters Filters, const CTypeBase* FilterType, const CSemanticProgram& SemanticProgram, TArray<SCompletionItem>& OutItems, CVisitSet& VisitSet)
{
    int NumOfCompletionsAdded = 0;
    NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(Scope, Filters, FilterType, OutItems, VisitSet);
    const TSRefArray<CControlScope>& NestedScopes = Scope.GetNestedControlScopes();
    for (const TSRef<CControlScope>& ChildScope : NestedScopes)
    {
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromControlOrFunctionScope(*ChildScope.Get(), Filters, FilterType, SemanticProgram, OutItems, VisitSet);
    }
    return NumOfCompletionsAdded;
}

const CAstNode* FindEnclosingFunctionDefinition(const Verse::Vst::Node& Node)
{
    const CAstNode* ProcDefAstNode = nullptr;
    const Verse::Vst::Node* CurVstNode = &Node;
    while (CurVstNode != nullptr)
    {
        // TODO: (YiLiangSiew) Also should search if we're in the typespec of the assignment.
        if (CurVstNode->IsA<Verse::Vst::Clause>())
        {
            // Check if the previous neighbour is a `TypeSpec` VST node with a `PrePostCall` VST child, which
            // would be the closest function definition AST node. This handles walking up from within a function
            // body itself to the function definition AST node.
            const Verse::Vst::Node* PossibleAssignmentVstNode = CurVstNode->GetParent();
            if (PossibleAssignmentVstNode == nullptr || !PossibleAssignmentVstNode->IsA<Verse::Vst::Assignment>() || PossibleAssignmentVstNode->GetChildCount() < 2)
            {
                CurVstNode = CurVstNode->GetParent();
                continue;
            }
            const Verse::Vst::Node* PossibleTypeSpecVstNode = PossibleAssignmentVstNode->GetChildren()[0];
            ULANG_ASSERTF(PossibleTypeSpecVstNode != nullptr, "Unexpected NULL pointer for child VST node!");
            if (!PossibleTypeSpecVstNode->IsA<Verse::Vst::TypeSpec>() || PossibleTypeSpecVstNode->GetChildCount() == 0)
            {
                CurVstNode = CurVstNode->GetParent();
                continue;
            }
            const Verse::Vst::Node* PossiblePrePostCallVstNode = PossibleTypeSpecVstNode->GetChildren()[0];
            ULANG_ASSERTF(PossiblePrePostCallVstNode != nullptr, "Unexpected NULL pointer for child VST node!");
            if (!PossiblePrePostCallVstNode->IsA<Verse::Vst::PrePostCall>())
            {
                CurVstNode = CurVstNode->GetParent();
                continue;
            }
            const CAstNode* CurAssignmentAstNode = PossibleAssignmentVstNode->GetMappedAstNode();
            if (CurAssignmentAstNode != nullptr && CurAssignmentAstNode->GetNodeType() == EAstNodeType::Definition_Function)
            {
                ProcDefAstNode = CurAssignmentAstNode;
                break;
            }
        }

        // This handles the case of searching within a function parameter list for the function definition AST node.
        const CAstNode* CurParentAstNode = CurVstNode->GetMappedAstNode();
        if (CurParentAstNode != nullptr && CurParentAstNode->GetNodeType() == EAstNodeType::Definition_Function)
        {
            ProcDefAstNode = CurParentAstNode;
            break;
        }
        CurVstNode = CurVstNode->GetParent();
    }
    return ProcDefAstNode;
}

const CModule* FindCModuleFromVstNode(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram)
{
    /*
     * For the code:
     ```
     using { FooModule }
     ```
     We expect the following VST structure:

     Macro
         using
         Clause
             FooModule

    For the code:
    ```
    using {FooModule.BarSubmodule.SinSubmodule}
    ```
    We expect the following VST structure:

    Macro
        using
        Clause
            PrePostCall
                FooModule
                BarSubmodule
                SinSubmodule
     */
    const CModule* TheModule = nullptr;
    if (!VstNode.IsA<Verse::Vst::Identifier>())
    {
        return nullptr;
    }
    const CAstNode* CurAstNode = VstNode.GetMappedAstNode();
    if (CurAstNode == nullptr || CurAstNode->GetNodeType() != EAstNodeType::Identifier_Unresolved)
    {
        return nullptr;
    }
    const CExprIdentifierUnresolved* UnresolvedIdentifier = static_cast<const CExprIdentifierUnresolved*>(CurAstNode);
    const Verse::Vst::Node* ParentVstNode = VstNode.GetParent();
    if (ParentVstNode == nullptr)
    {
        return nullptr;
    }
    const CScope* CurScope = nullptr;
    if (ParentVstNode->IsA<Verse::Vst::Clause>())
    {
        // Sanity check
        const Verse::Vst::Node* PossibleMacroVstNode = ParentVstNode->GetParent();
        if (!PossibleMacroVstNode->IsA<Verse::Vst::Macro>())
        {
            return nullptr;
        }
        // TODO: (YiLiangSiew) We have to do this because there _is_ no CExprModuleDefinition to find.
        // So the next best thing is to find the current module we are in (or closest scope), and keep walking
        // ancestors to find all other possible modules available.
        CurScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
    }
    else if (ParentVstNode->IsA<Verse::Vst::PrePostCall>())
    {
        // Sanity check
        const Verse::Vst::Node* PossibleClauseVstNode = ParentVstNode->GetParent();
        if (!PossibleClauseVstNode->IsA<Verse::Vst::Clause>())
        {
            return nullptr;
        }
        const Verse::Vst::Node* PossibleMacroVstNode = PossibleClauseVstNode->GetParent();
        if (!PossibleMacroVstNode->IsA<Verse::Vst::Macro>())
        {
            return nullptr;
        }

        // Means we are on a submodule line; first we need to find out what child we are on by walking
        // the sibling VST nodes.
        CurScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
        if (CurScope == nullptr)
        {
            return nullptr;
        }
        const int CurChildIndex = ParentVstNode->GetChildren().IndexOfByKey(&VstNode);
        ULANG_ASSERTF(CurChildIndex != -1, "Invalid traversal of using macro!");
        const CModule* CurModule = nullptr;
        const CLogicalScope* CurLogicalScope = &CurScope->GetLogicalScope();
        for (int i = 0; i <= CurChildIndex; ++i)
        {
            const Verse::Vst::Node* CurChildVstNode = ParentVstNode->GetChildren()[i];
            const CAstNode* CurChildAstNode = CurChildVstNode->GetMappedAstNode();
            ULANG_ASSERTF(CurChildAstNode != nullptr && CurChildAstNode->GetNodeType() == EAstNodeType::Identifier_Unresolved, "Expected an unresolved identifier but AST node was not present!");
            const CExprIdentifierUnresolved* CurUnresolvedIdentifier = static_cast<const CExprIdentifierUnresolved*>(CurChildAstNode);
            while (CurScope != nullptr)
            {
                CurLogicalScope = &CurScope->GetLogicalScope();
                CurModule = CurLogicalScope->FindFirstDefinitionOfKind<CModule>(CurUnresolvedIdentifier->_Symbol);
                if (CurModule != nullptr)
                {
                    CurScope = CurModule;
                    break;
                }
                else
                {
                    CurScope = CurScope->GetParentScope();
                }
            }
            if (CurModule == nullptr)    // NOTE: (YiLiangSiew) If the module could not be found in any scope, no completions!
            {
                return nullptr;
            }
            else
            {
                TheModule = CurModule;
            }
        }
    }

    while (TheModule == nullptr && CurScope != nullptr)
    {
        TheModule = CurScope->GetLogicalScope().FindFirstDefinitionOfKind<CModule>(UnresolvedIdentifier->_Symbol);
        if (TheModule != nullptr)
        {
            break;
        }
        CurScope = CurScope->GetParentScope();
    }

    return TheModule;
}

int AccumulateSCompletionItemsFromVstNode(const Verse::Vst::Node& VstNode, const ESearchFilters Filters, const CSemanticProgram& SemanticProgram, TArray<SCompletionItem>& OutItems)
{
    // TODO: (yiliang.siew) Must also create completions for built-in attributes and effects when the VST node is valid to have
    // those appended to it.
    int NumOfCompletionsAdded = 0;
    CVisitSet VisitedStamp;
    const Verse::Vst::Node* VstNodeToSearch = &VstNode;
    const CTypeBase* FilterType = nullptr;
    ESearchFilters BroadFilters = Filters;
    // NOTE: (YiLiangSiew) If we just inserted a completion, the VST/AST doesn't immediately get updated until
    // you save, so there won't be a corresponding CScope to find just yet. CScopes also don't seem to cover
    // getting symbols for individual enumerations. Or some other edge cases. So we do that manually.
    const CAstNode* CurAstNode = VstNode.GetMappedAstNode();
    if (CurAstNode != nullptr)
    {
        const EAstNodeType AstNodeType = CurAstNode->GetNodeType();
        if (CurAstNode->AsExpression())
        {
            switch (AstNodeType)
            {
                /*
                 * For the Verse code:
                     foo := class:
                         x:int = 5
                   `foo`'s AST node is of type `Identifier_Unresolved`. We don't want to provide any completion
                   candidates at that point.
                 */
                case EAstNodeType::Identifier_Unresolved:
                {
                    // TODO: (YiLiangSiew) Currently, `using {Module}` statements do not resolve the `Module` AST node
                    // and thus it enters this case here. We have to manually check here if the identifier is a module and
                    // "resolve" it ourselves until this functionality is added to the semantic analyzer.
                    const CModule* TheModule = FindCModuleFromVstNode(VstNode, SemanticProgram);
                    if (TheModule == nullptr)
                    {
                        return NumOfCompletionsAdded;
                    }
                    NumOfCompletionsAdded += AccumulateModuleSCompletionItemsFromCScope(*TheModule, OutItems, VisitedStamp);
                    return NumOfCompletionsAdded;
                }
                case EAstNodeType::Identifier_Enum:
                {
                    const CExprEnumerationType* EnumTypeAst = static_cast<const CExprEnumerationType*>(CurAstNode);
                    const CEnumeration* Enumeration = EnumTypeAst->GetEnumeration(SemanticProgram);
                    for (const CEnumerator* Enumerator : Enumeration->GetDefinitionsOfKind<CEnumerator>())
                    {
                        if (IsECompletionItemKindValidForFilters(LSP::ECompletionItemKind::EnumMember, Filters))
                        {
                            OutItems.Add({Enumerator->AsNameStringView(), "", "", LSP::ECompletionItemKind::EnumMember, Enumeration, 0});
                            ++NumOfCompletionsAdded;
                        }
                    }
                    break;
                }
                case EAstNodeType::Identifier_Class:
                {
                    const CExprIdentifierClass* ClassIdentifier = static_cast<const CExprIdentifierClass*>(CurAstNode);
                    const CClass* Class = ClassIdentifier->GetClass(SemanticProgram);
                    // NOTE: (YiLiangSiew) For attributes (i.e. `@public`, `@async`), no completions should be available.
                    if (Class != nullptr && Class->_Superclass && Class->IsSubtypeOf(*SemanticProgram._attributeClass))
                    {
                        OutItems.Empty();
                        return 0;
                    }
                    return NumOfCompletionsAdded;
                }
                case EAstNodeType::Flow_Return:
                {
                    // NOTE: (YiLiangSiew) If we have a `return` statement, we must be in a function body.
                    const Verse::Vst::Node* CurVstNode = &VstNode;
                    const CAstNode* ProcAstNode = FindEnclosingFunctionDefinition(VstNode);
                    if (ProcAstNode == nullptr)
                    {
                        break;
                    }
                    const CExprFunctionDefinition* FunctionDefinitionExpr = static_cast<const CExprFunctionDefinition*>(ProcAstNode);
                    const TSRef<CFunction> TheProc = FunctionDefinitionExpr->_Function;
                    const SSignature& TheProcSignature = TheProc->_Signature;
                    const CTypeBase* ReturnType = TheProcSignature.GetReturnType();
                    // There is nothing to return, so no completions are possible.
                    if (ReturnType->GetNormalType().IsA<CVoidType>())
                    {
                        OutItems.Empty();
                        return 0;
                    }
                    FilterType = ReturnType;
                    VstNodeToSearch = CurVstNode;
                    // NOTE: (YiLiangSiew) Need to walk down all the nested scopes within the function
                    // instead of traversing parents.
                    NumOfCompletionsAdded += AccumulateSCompletionItemsFromControlOrFunctionScope(*TheProc.Get(), Filters, FilterType, SemanticProgram, OutItems, VisitedStamp);
                }
                // falls through
                // NOTE: (YiLiangSiew) This should be handled by the `AccumulateSCompletionItemsForReplacingVstNode` function instead.
                case EAstNodeType::Placeholder_:
                    // falls through
                    // NOTE: (YiLiangSiew) We need to look at all of these cases differently; look at the expression
                    // rather than the actual AST node (e.g. what if the enum is typealiased? Then we'd get the wrong
                    // completions potentially. This is adapted from @Andrew.Schneidecker's shelf which he kindly provided as
                    // reference: https://p4-swarm.epicgames.net/changes/18230991)
                case EAstNodeType::Error_:
                case EAstNodeType::Noop_:
                case EAstNodeType::External:
                case EAstNodeType::PathPlusSymbol:
                case EAstNodeType::Literal_Logic:
                case EAstNodeType::Literal_Number:
                case EAstNodeType::Literal_Char:
                case EAstNodeType::Literal_String:
                case EAstNodeType::Literal_Path:
                case EAstNodeType::Literal_Enum:
                case EAstNodeType::Literal_Type:
                case EAstNodeType::Literal_Function:
                case EAstNodeType::Identifier_Module:
                case EAstNodeType::Identifier_ModuleAlias:
                case EAstNodeType::Identifier_Data:
                case EAstNodeType::Identifier_TypeAlias:
                case EAstNodeType::Identifier_TypeVariable:
                case EAstNodeType::Identifier_Function:
                case EAstNodeType::Identifier_OverloadedFunction:
                case EAstNodeType::Identifier_Self:
                case EAstNodeType::Identifier_BuiltInMacro:
                case EAstNodeType::Identifier_Local:
                case EAstNodeType::Definition:
                case EAstNodeType::MacroCall:
                case EAstNodeType::Invoke_Invocation:
                case EAstNodeType::Invoke_UnaryArithmetic:
                case EAstNodeType::Invoke_BinaryArithmetic:
                case EAstNodeType::Invoke_ShortCircuitAnd:
                case EAstNodeType::Invoke_ShortCircuitOr:
                case EAstNodeType::Invoke_LogicalNot:
                case EAstNodeType::Invoke_Comparison:
                case EAstNodeType::Invoke_QueryValue:
                case EAstNodeType::Invoke_MakeOption:
                case EAstNodeType::Invoke_MakeArray:
                case EAstNodeType::Invoke_MakeMap:
                case EAstNodeType::Invoke_MakeTuple:
                case EAstNodeType::Invoke_TupleElement:
                case EAstNodeType::Invoke_MakeRange:
                case EAstNodeType::Invoke_Type:
                case EAstNodeType::Invoke_PointerToReference:
                case EAstNodeType::Invoke_Set:
                case EAstNodeType::Invoke_NewPointer:
                case EAstNodeType::Invoke_ReferenceToValue:
                case EAstNodeType::Assignment:
                case EAstNodeType::Invoke_TypeTypeFormer:
                case EAstNodeType::Invoke_ArrayFormer:
                case EAstNodeType::Invoke_GeneratorFormer:
                case EAstNodeType::Invoke_MapFormer:
                case EAstNodeType::Invoke_OptionFormer:
                case EAstNodeType::Invoke_Subtype:
                case EAstNodeType::Invoke_TupleType:
                case EAstNodeType::Invoke_Arrow:
                case EAstNodeType::Invoke_ArchetypeInstantiation:
                case EAstNodeType::Invoke_MakeNamed:
                case EAstNodeType::Flow_CodeBlock:
                case EAstNodeType::Flow_Let:
                case EAstNodeType::Flow_Defer:
                case EAstNodeType::Flow_First:
                case EAstNodeType::Flow_If:
                case EAstNodeType::Flow_Iteration:
                case EAstNodeType::Flow_Loop:
                case EAstNodeType::Flow_Break:
                case EAstNodeType::Flow_ProfileBlock:
                case EAstNodeType::Ir_AllOne:
                case EAstNodeType::Ir_For:
                case EAstNodeType::Ir_IteratedBody:
                case EAstNodeType::Ir_ArrayAdd:
                case EAstNodeType::Ir_MapAdd:
                case EAstNodeType::Ir_ArrayUnsafeCall:
                case EAstNodeType::Ir_ConvertToDynamic:
                case EAstNodeType::Ir_ConvertFromDynamic:
                case EAstNodeType::Ir_DataOfDynamic:
                case EAstNodeType::Concurrent_Sync:
                case EAstNodeType::Concurrent_Rush:
                case EAstNodeType::Concurrent_Race:
                case EAstNodeType::Concurrent_SyncIterated:
                case EAstNodeType::Concurrent_RushIterated:
                case EAstNodeType::Concurrent_RaceIterated:
                case EAstNodeType::Concurrent_Branch:
                case EAstNodeType::Concurrent_Spawn:
                case EAstNodeType::Concurrent_Await:
                case EAstNodeType::Concurrent_Batch:
                case EAstNodeType::Concurrent_Upon:
                case EAstNodeType::Concurrent_When:
                case EAstNodeType::Definition_ScopedAccessLevel:
                case EAstNodeType::Definition_Module:
                case EAstNodeType::Definition_Enum:
                case EAstNodeType::Definition_Class:
                case EAstNodeType::Definition_Data:
                case EAstNodeType::Definition_IterationPair:
                case EAstNodeType::Definition_Function:
                case EAstNodeType::Definition_TypeAlias:
                case EAstNodeType::Definition_Using:
                case EAstNodeType::Definition_Import:
                case EAstNodeType::Definition_Where:
                case EAstNodeType::Definition_Var:
                case EAstNodeType::Definition_Live:
                case EAstNodeType::Context_Project:
                case EAstNodeType::Context_CompilationUnit:
                case EAstNodeType::Context_Package:
                case EAstNodeType::Context_Snippet:
                case EAstNodeType::Definition_Union:
                case EAstNodeType::Definition_UnionVariant:
                case EAstNodeType::Literal_UnionVariant:
                case EAstNodeType::Identifier_Union:
                case EAstNodeType::Invoke_MakeUnion:
                case EAstNodeType::Invoke_UnionPayload:
                case EAstNodeType::Invoke_UnionTag:
                default:
                {
                    const CExpressionBase* Expression = static_cast<const CExpressionBase*>(CurAstNode);
                    const CTypeBase* ResultType = Expression->GetResultType(SemanticProgram);
                    if (ResultType == nullptr)
                    {
                        break;
                    }
                    const CNormalType& NormalResultType = ResultType->GetNormalType();
                    const CClass* Class = NormalResultType.AsNullable<CClass>();
                    if (Class)
                    {
                        NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*Class, Filters, FilterType, OutItems, VisitedStamp);
                    }
                    else if (const CFunctionType* FunctionType = NormalResultType.AsNullable<CFunctionType>())
                    {
                        // NOTE: (YiLiangSiew) If the result is a function call, we must get what the function returns
                        // and see what results are appropriate from there.
                        const CNormalType& ProcReturnType = FunctionType->GetReturnType().GetNormalType();
                        if (ProcReturnType.IsA<CClass>())
                        {
                            const CClass* ProcReturnTypeClass = &ProcReturnType.AsChecked<CClass>();
                            ULANG_ASSERTF(ProcReturnTypeClass != nullptr, "Could not determine return type class of a function call!");
                            NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*ProcReturnTypeClass, Filters, FilterType, OutItems, VisitedStamp);
                        }
                    }

                    // TODO: (YiLiangSiew) Need to figure out how to get the original type and show the completions
                    // here. But, also need to dereference the pointer first?
                    break;
                }
            }
        }
    }
    if (VstNodeToSearch == nullptr)
    {
        return NumOfCompletionsAdded;
    }
    const CScope* TheScope = FindCScopeFromVstNode(*VstNodeToSearch, SemanticProgram);
    // NOTE: (yiliang.siew) In situations where a child cannot be directly converted into a scope, we ascend the tree until
    // we find a node that can.
    while (TheScope == nullptr && VstNodeToSearch->HasParent())
    {
        VstNodeToSearch = VstNodeToSearch->GetParent();
        TheScope = FindCScopeFromVstNode(*VstNodeToSearch, SemanticProgram);
    }
    if (TheScope != nullptr)
    {
        for (; TheScope; TheScope = TheScope->GetParentScope())
        {
            NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheScope, BroadFilters, FilterType, OutItems, VisitedStamp);
        }
    }
    // NOTE: (YiLiangSiew) We also add "default" completions based on the type.
    if (FilterType != nullptr)
    {
        NumOfCompletionsAdded += AccumulateDefaultSCompletionItemsForType(*FilterType, OutItems);
    }

    return NumOfCompletionsAdded;
}

int AccumulateSCompletionItemsForVstNodeType(const Verse::Vst::Node& Node, const CScope* Scope, CVisitSet& VisitedStamp, TArray<SCompletionItem>& OutItems)
{
    const CSemanticProgram& SemanticProgram = Scope->GetProgram();
    int NumOfCompletionsAdded = 0;
    const CTypeBase* FilterType = nullptr;
    if (Node.IsA<Verse::Vst::IntLiteral>())
    {
        OutItems.Add({SemanticProgram._intType->AsCode(), "Types of whole numbers.", "", LSP::ECompletionItemKind::Keyword, SemanticProgram._typeType, 0});
        ++NumOfCompletionsAdded;
        FilterType = SemanticProgram._intType;
    }
    else if (Node.IsA<Verse::Vst::FloatLiteral>())
    {
        OutItems.Add({SemanticProgram._floatType->AsCode(), "Types of floating-point precision numbers.", "", LSP::ECompletionItemKind::Keyword, SemanticProgram._typeType, 0});
        ++NumOfCompletionsAdded;
        FilterType = SemanticProgram._floatType;
    }
    else if (Node.IsA<Verse::Vst::CharLiteral>())
    {
        const Verse::Vst::CharLiteral& CharLiteralNode = Node.As<Verse::Vst::CharLiteral>();

        switch (CharLiteralNode._Format)
        {
            case Verse::Vst::CharLiteral::EFormat::ASCII:
            case Verse::Vst::CharLiteral::EFormat::UTF8CodeUnit:
            case Verse::Vst::CharLiteral::EFormat::EscapedCode:
            {
                OutItems.Add({SemanticProgram._char8Type.AsCode(), "A type that allows a single UTF8 code unit.", "", LSP::ECompletionItemKind::Keyword, SemanticProgram._typeType, 0});
                ++NumOfCompletionsAdded;
                FilterType = &SemanticProgram._char8Type;
                break;
            }
            case Verse::Vst::CharLiteral::EFormat::UnicodeScalar:
            case Verse::Vst::CharLiteral::EFormat::UnicodeScalarCode:
            {
                OutItems.Add({SemanticProgram._char32Type.AsCode(), "A type that allows a single Unicode scalar.", "", LSP::ECompletionItemKind::Keyword, SemanticProgram._typeType, 0});
                ++NumOfCompletionsAdded;
                FilterType = &SemanticProgram._char32Type;
                break;
            }
            default:
                ULANG_UNREACHABLE();
        }
    }
    else if (Node.IsA<Verse::Vst::Identifier>())
    {
        const CAstNode* ExprAstNode = Node.GetMappedAstNode();
        if (ExprAstNode != nullptr && ExprAstNode->GetNodeType() == EAstNodeType::Literal_Logic)
        {
            OutItems.Add({SemanticProgram._logicType.AsCode(), "A logic true/false value.", "", LSP::ECompletionItemKind::Keyword, SemanticProgram._typeType, 0});
            ++NumOfCompletionsAdded;
            FilterType = &SemanticProgram._logicType;
        }
    }
    const ESearchFilters BroadFilters = ESearchFilters::Types | ESearchFilters::Classes | ESearchFilters::Enums;
    const CScope* TheScope = Scope;
    for (; TheScope != nullptr; TheScope = TheScope->GetParentScope())
    {
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheScope, BroadFilters, FilterType, OutItems, VisitedStamp);
    }
    return NumOfCompletionsAdded;
}

int AccumulateSCompletionItemsForVstMacro(const Verse::Vst::Macro& Macro, const CScope& Scope, CVisitSet& VisitedStamp, TArray<SCompletionItem>& OutItems)
{
    int NumOfCompletionsAdded = 0;
    const CAstNode* AstNode = Macro.GetMappedAstNode();
    if (AstNode != nullptr)
    {
        const EAstNodeType AstNodeType = AstNode->GetNodeType();
        if (AstNodeType == EAstNodeType::Definition_Using)
        {
            const CScope* TheScope = &Scope;
            for (; TheScope; TheScope = TheScope->GetParentScope())
            {
                NumOfCompletionsAdded += AccumulateModuleSCompletionItemsFromCScope(*TheScope, OutItems, VisitedStamp);
                for (const CLogicalScope* TheUsing : TheScope->GetUsingScopes())
                {
                    NumOfCompletionsAdded += AccumulateModuleSCompletionItemsFromCScope(*TheUsing, OutItems, VisitedStamp);
                }
            }
        }
    }
    return NumOfCompletionsAdded;
}

int AccumulateSCompletionItemsForRHSDefinitionVst(const Verse::Vst::Node& Node, const CSemanticProgram& SemanticProgram, TArray<SCompletionItem>& OutItems, CVisitSet& VisitedStamp)
{
    int NumOfCompletionsAdded = 0;
    const Verse::Vst::Node* ClauseVstNode = Node.GetParent();
    ULANG_ASSERTF(ClauseVstNode->IsA<Verse::Vst::Clause>(), "The node passed in was not the RHS literal of a definition!");

    const Verse::Vst::Node* DefinitionVstNode = ClauseVstNode->GetParent();
    ULANG_ASSERTF(DefinitionVstNode->IsA<Verse::Vst::Definition>(), "The node passed is was not the RHS literal of a definition!");

    ESearchFilters BroadFilters = ESearchFilters::All;
    const CTypeBase* TypeFilter = nullptr;
    const CScope* Scope = FindClosestCScopeWithDefinitionsFromVstNode(Node, SemanticProgram);
    if (Scope == nullptr)
    {
        return NumOfCompletionsAdded;
    }

    // Check what the type assignment on the LHS is.
    if (DefinitionVstNode->GetChildCount() != 2)
    {
        // If there is no type assignment, we cannot filter any completions by type, so give everything possible.
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*Scope, BroadFilters, TypeFilter, OutItems, VisitedStamp);
        return NumOfCompletionsAdded;
    }
    const Verse::Vst::Node* PossibleTypeSpecVstNode = DefinitionVstNode->GetChildren()[0];
    if (PossibleTypeSpecVstNode->GetChildCount() != 2)
    {
        // If there is no type assignment, we cannot filter any completions by type, so give everything possible.
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*Scope, BroadFilters, TypeFilter, OutItems, VisitedStamp);
        return NumOfCompletionsAdded;
    }
    const Verse::Vst::Node* PossibleTypeIdentifierVstNode = PossibleTypeSpecVstNode->GetChildren()[1];
    if (PossibleTypeIdentifierVstNode->IsA<Verse::Vst::Identifier>())
    {
        const CAstNode* TypeIdentifierAstNode = PossibleTypeIdentifierVstNode->GetMappedAstNode();
        if (const CExpressionBase* TypeExprAstNode = TypeIdentifierAstNode ? TypeIdentifierAstNode->AsExpression() : nullptr)
        {
            ULANG_ASSERTF(TypeExprAstNode != nullptr, "Invalid cast to an expression!");
            const CTypeBase* TypeExprTypeBase = TypeExprAstNode->GetResultType(SemanticProgram);
            if (TypeExprTypeBase == nullptr)
            {
                // If there is no type assignment, we cannot filter any completions by type, so give everything possible.
                NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*Scope, BroadFilters, TypeFilter, OutItems, VisitedStamp);
                return NumOfCompletionsAdded;
            }
            const CNormalType& TypeExprNormalType = TypeExprTypeBase->GetNormalType();
            if (TypeExprNormalType.IsA<CTypeType>())
            {
                TypeFilter = TypeExprNormalType.AsChecked<CTypeType>().PositiveType();
            }
            else
            {
                TypeFilter = &TypeExprNormalType;
            }
        }
    }
    for (; Scope != nullptr; Scope = Scope->GetParentScope())
    {
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*Scope, BroadFilters, TypeFilter, OutItems, VisitedStamp);
    }
    if (TypeFilter != nullptr)
    {
        NumOfCompletionsAdded += AccumulateDefaultSCompletionItemsForType(*TypeFilter, OutItems);
    }
    return NumOfCompletionsAdded;
}

int AccumulateSCompletionItemsForReplacingVstNode(const Verse::Vst::Node& VstNode, const ESearchFilters Filters, const CSemanticProgram& SemanticProgram, TArray<SCompletionItem>& OutItems)
{
    /*
    Identify if we are in a function parameter list.
    For the code:
    ```
    MyProc(stub{}:vec2):void=
        return
    ```
    For any function parameter in the list, we expect the following VST structure:
    ```
    Assignment
        TypeSpec
            PrePostCall
                MyProc
                Clause
                    TypeSpec
                        Placeholder
                        vec2
    ```
    However, for functions with default parameters, this is a little different.
    For the code:
    ```
    MyProc(stub{}:vec2 = stub{}):void=
        return
    ````
    The following VST structure is expected:
    ```
    Assignment  <- this is the AST Definition_Function node
        TypeSpec
            PrePostCall
                MyProc
                Clause
                    Assignment
                        TypeSpec
                            Placeholder
                            vec2
                        Clause
                            Placeholder
    ```
    The commonality is that the placeholders _will_ have a Clause as their ancestor, directly followed
    by a PrePostCall. This is thus how we infer the current node is in a function parameter list.

    NOTE: (YiLiangSiew) For placeholders, we need to first find out "where we are"
    before we can decide what kind of autocompletions we should bother showing
    in terms of the language rules (i.e. we can't show variables etc. in an `using` statement).
    Thus there is a bit of this hardcoded logic to traverse the tree to figure out our current placeholder
    context rather than just relying on scopes.
    Also remember; we don't care about specifically checking for Verse::Vst::Placeholder type because
    this is about _replacement_.
     */
    int NumOfCompletionsAdded = 0;
    const Verse::Vst::Node* ParentVstNode = VstNode.GetParent();
    if (ParentVstNode == nullptr)
    {
        return NumOfCompletionsAdded;
    }
    CVisitSet VisitedStamp;
    switch (ParentVstNode->GetElementType())
    {
        case Verse::Vst::NodeType::PrePostCall:
        {
            if (IsECompletionItemKindValidForFilters(LSP::ECompletionItemKind::Module, Filters))
            {
                // TODO: (YiLiangSiew) Currently, `using {Module}` statements do not resolve the `Module` AST node
                // and thus it enters this case here. We have to manually check here if the identifier is a module and
                // "resolve" it ourselves until this functionality is added to the semantic analyzer.
                // This block handles identifying submodules, which have a `PrePostCall` node as their parent.
                const CAstNode* AstNode = VstNode.GetMappedAstNode();
                if (AstNode == nullptr || AstNode->GetNodeType() != EAstNodeType::Identifier_Unresolved)
                {
                    break;
                }

                const int CurrentVstNodeChildIndex = ParentVstNode->GetChildren().IndexOfByKey(&VstNode);
                const CScope* TheScope = nullptr;
                if (CurrentVstNodeChildIndex == 0)
                {
                    TheScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
                    const Verse::Vst::Node* PossibleClauseVstNode = ParentVstNode->GetParent();
                    if (PossibleClauseVstNode == nullptr || !PossibleClauseVstNode->IsA<Verse::Vst::Clause>())
                    {
                        break;
                    }
                    const Verse::Vst::Node* PossibleMacroVstNode = PossibleClauseVstNode->GetParent();
                    if (PossibleMacroVstNode == nullptr || !PossibleMacroVstNode->IsA<Verse::Vst::Macro>())
                    {
                        break;
                    }
                    const Verse::Vst::Macro& MacroVstNode = PossibleMacroVstNode->As<Verse::Vst::Macro>();
                    NumOfCompletionsAdded += AccumulateSCompletionItemsForVstMacro(MacroVstNode, *TheScope, VisitedStamp, OutItems);
                }
                else
                {
                    const Verse::Vst::Node* ParentModuleVstNode = ParentVstNode->GetChildren()[CurrentVstNodeChildIndex - 1];
                    ULANG_ASSERTF(ParentModuleVstNode != nullptr, "Expected traversal of submodule children but encountered unexpected hierarchy!");
                    TheScope = FindCModuleFromVstNode(*ParentModuleVstNode, SemanticProgram);
                }
                if (TheScope == nullptr)
                {
                    break;
                }
                NumOfCompletionsAdded += AccumulateModuleSCompletionItemsFromCScope(*TheScope, OutItems, VisitedStamp);
            }

            break;
        }
        // This specific block handles placeholders after return keywords.
        // i.e. `return stub{}`
        case Verse::Vst::NodeType::Control:
        {
            const CAstNode* ProcDefAstNode = FindEnclosingFunctionDefinition(VstNode);
            if (ProcDefAstNode == nullptr)
            {
                break;
            }
            const CExprFunctionDefinition* ProcDef = static_cast<const CExprFunctionDefinition*>(ProcDefAstNode);
            const TSRef<CFunction> Proc = ProcDef->_Function;
            ULANG_ASSERTF(Proc.IsValid() == true, "A function definition encountered did not have a valid function defined!");
            const SSignature& ProcSignature = Proc.Get()->_Signature;
            const CTypeBase* ProcReturnType = ProcSignature.GetReturnType();
            ULANG_ASSERTF(ProcReturnType != nullptr, "A function definition's return type could not be determined!");
            const CScope* TheScope = nullptr;
            TheScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
            if (TheScope == nullptr)
            {
                break;
            }
#ifdef _MSC_VER
#pragma warning(disable : 6294)
#endif
            for (; TheScope; TheScope = TheScope->GetParentScope())
            {
                NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheScope, ESearchFilters::All, ProcReturnType, OutItems, VisitedStamp);
            }
#ifdef _MSC_VER
#pragma warning(default : 6294)
#endif
            NumOfCompletionsAdded += AccumulateDefaultSCompletionItemsForType(*ProcReturnType, OutItems);
            break;
        }
        // This block handles placeholders in function parameter definitions, both for name and type.
        // i.e. `fooProc(stub{}:int, b:stub{})`
        case Verse::Vst::NodeType::TypeSpec:
        {
            const Verse::Vst::Node* PossibleParentVstNode = ParentVstNode->GetParent();
            if (PossibleParentVstNode != nullptr)
            {
                switch (PossibleParentVstNode->GetElementType())
                {
                    // Means we are in a normal function parameter definition or non-default-function parameter definition
                    case Verse::Vst::NodeType::Clause:
                    {
                        const int PlaceholderPositionIndex = ParentVstNode->GetChildren().IndexOfByKey(&VstNode);
                        ULANG_ASSERTF(PlaceholderPositionIndex != -1, "Incorrect traversal of a placeholder's parent children was encountered!");
                        switch (PlaceholderPositionIndex)
                        {
                            case 0:
                            {
                                // TODO: (YiLiangSiew) Double check this logic as well.
                                // NOTE: (YiLiangSiew) If this is the first placeholder (identifier), then we should
                                // filter by the type identifier accompanying it if it exists.
                                if (ParentVstNode->GetChildCount() < 2)
                                {
                                    // NOTE: (YiLiangSiew) If no explicit type is found and we are in a function
                                    // parameter declaration, do not provide any completions since this isn't valid syntax.
                                    break;
                                }
                                break;
                            }
                            case 1:
                            {
                                // TODO: (YiLiangSiew) Do we ever get here now?
                                // If this is the second placeholder, then we should just show all available completions
                                // for types.
                                const CScope* TheScope = nullptr;
                                TheScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
                                if (TheScope == nullptr)
                                {
                                    break;
                                }
#ifdef _MSC_VER
#pragma warning(disable : 6294)
#endif
                                for (; TheScope; TheScope = TheScope->GetParentScope())
                                {
                                    NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheScope, ESearchFilters::Classes | ESearchFilters::Types | ESearchFilters::Enums, nullptr, OutItems, VisitedStamp);
                                }
#ifdef _MSC_VER
#pragma warning(default : 6294)
#endif
                                break;
                            }
                            default:
                                break;
                        }
                        break;
                    }
                    // Means we are in a default function parameter definition
                    // i.e. `fooProc(stub{}:stub{} = 5)`
                    case Verse::Vst::NodeType::Definition:
                    {
                        const int PlaceholderPositionIndex = ParentVstNode->GetChildren().IndexOfByKey(&VstNode);
                        switch (PlaceholderPositionIndex)
                        {
                            case 1:
                            {
                                /*
                                  We also handle auto populating type LHS/RHS info here.
                                  We expect the following VST structure:
                                  For the expression `foo:stub{} = 5`:
                                  ```
                                  Definition
                                      TypeSpec
                                          foo
                                          Placeholder
                                      Clause
                                          5
                                  ```
                                  We also only want to show type completions if the placeholder is the 2nd child of the typespec.
                                 */
                                const Verse::Vst::Node* DefinitionVstNode = PossibleParentVstNode;
                                if (DefinitionVstNode != nullptr && DefinitionVstNode->GetChildCount() == 2)
                                {
                                    const Verse::Vst::Node* PossibleClauseVstNode = DefinitionVstNode->GetChildren()[1];
                                    ULANG_ASSERTF(PossibleClauseVstNode != nullptr, "Invalid traversal to clause VST node encountered!");
                                    if (PossibleClauseVstNode->IsA<Verse::Vst::Clause>() && PossibleClauseVstNode->GetChildCount() == 1)
                                    {
                                        const Verse::Vst::Node* PossibleExprVstNode = PossibleClauseVstNode->GetChildren()[0];
                                        ULANG_ASSERTF(PossibleExprVstNode != nullptr, "Unexpected nullptr was encountered instead of a expression VST node!");
                                        const CScope* TheScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
                                        NumOfCompletionsAdded += AccumulateSCompletionItemsForVstNodeType(*PossibleExprVstNode, TheScope, VisitedStamp, OutItems);
                                    }
                                }
                                break;
                            }
                            // If we are on the LHS (i.e. identifier) no completions should be available.
                            case 0:
                            default:
                                break;
                        }
                    }
                    case Verse::Vst::NodeType::Package:
                    case Verse::Vst::NodeType::Module:
                    case Verse::Vst::NodeType::Snippet:
                    case Verse::Vst::NodeType::Assignment:
                    case Verse::Vst::NodeType::Where:
                    case Verse::Vst::NodeType::Mutation:
                    case Verse::Vst::NodeType::TypeSpec:
                    case Verse::Vst::NodeType::BinaryOpLogicalOr:
                    case Verse::Vst::NodeType::BinaryOpLogicalAnd:
                    case Verse::Vst::NodeType::PrefixOpLogicalNot:
                    case Verse::Vst::NodeType::BinaryOpCompare:
                    case Verse::Vst::NodeType::BinaryOpArrow:
                    case Verse::Vst::NodeType::BinaryOpAddSub:
                    case Verse::Vst::NodeType::BinaryOpMulDivInfix:
                    case Verse::Vst::NodeType::BinaryOpRange:
                    case Verse::Vst::NodeType::PrePostCall:
                    case Verse::Vst::NodeType::Identifier:
                    case Verse::Vst::NodeType::FlowIf:
                    case Verse::Vst::NodeType::Operator:
                    case Verse::Vst::NodeType::IntLiteral:
                    case Verse::Vst::NodeType::FloatLiteral:
                    case Verse::Vst::NodeType::CharLiteral:
                    case Verse::Vst::NodeType::StringLiteral:
                    case Verse::Vst::NodeType::PathLiteral:
                    case Verse::Vst::NodeType::InterpolatedString:
                    case Verse::Vst::NodeType::Interpolant:
                    case Verse::Vst::NodeType::Lambda:
                    case Verse::Vst::NodeType::Control:
                    case Verse::Vst::NodeType::Macro:
                    case Verse::Vst::NodeType::Parens:
                    case Verse::Vst::NodeType::Commas:
                    case Verse::Vst::NodeType::Placeholder:
                    case Verse::Vst::NodeType::ParseError:
                    case Verse::Vst::NodeType::Escape:
                    case Verse::Vst::NodeType::Comment:
                    case Verse::Vst::NodeType::Project:
                    case Verse::Vst::NodeType::Markup:
                    case Verse::Vst::NodeType::MarkupTag:
                    default:
                        break;
                }
            }
            break;
        }
        case Verse::Vst::NodeType::Clause:
        {
            const Verse::Vst::Node* CurParentVstNode = ParentVstNode;
            CurParentVstNode = CurParentVstNode->GetParent();
            if (CurParentVstNode != nullptr)
            {
                switch (CurParentVstNode->GetElementType())
                {
                    // NOTE: (YiLiangSiew) This logic is for finding out if we are in a "placeholder" VST node within
                    // an `using { stub{} }` statement. The reason we don't look for placeholder VST nodes specifically
                    // is that we want this to work too even for "already-filled-in" using statements as well. The only
                    // way I can think of is manually traversing the VST like this and checking the tree hierarchy at each level.
                    case Verse::Vst::NodeType::Macro:
                    {
                        const Verse::Vst::Macro* Macro = static_cast<const Verse::Vst::Macro*>(CurParentVstNode);
                        if (IsECompletionItemKindValidForFilters(LSP::ECompletionItemKind::Module, Filters))
                        {
                            const CScope* TheScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
                            if (TheScope)
                            {
                                NumOfCompletionsAdded += AccumulateSCompletionItemsForVstMacro(*Macro, *TheScope, VisitedStamp, OutItems);
                            }
                        }
                        break;
                    }
                    case Verse::Vst::NodeType::Definition:
                        // If the parent is a clause, we are definitely on the RHS. Only thing left to do is filter by the type on the LHS (if there is
                        // any.) Check to see if there is a type on the LHS.
                        ULANG_ASSERTF(CurParentVstNode->GetChildCount() > 0, "Unexpected leaf node encountered when attempting to walk from an assignment VST node!");
                        NumOfCompletionsAdded += AccumulateSCompletionItemsForRHSDefinitionVst(VstNode, SemanticProgram, OutItems, VisitedStamp);
                        break;
                    case Verse::Vst::NodeType::PrePostCall:
                        // If the parent is a PrePostCall, we are in a function call parameter position.
                        {
                            ULANG_ASSERTF(CurParentVstNode->GetChildCount() > 0, "Invalid VST structure encountered!");
                            const Verse::Vst::Node* PossibleProcIdentifierVstNode = CurParentVstNode->GetChildren()[0];
                            const CAstNode* ProcIdentifierAstNode = PossibleProcIdentifierVstNode->GetMappedAstNode();
                            if (ProcIdentifierAstNode == nullptr || ProcIdentifierAstNode->GetNodeType() != EAstNodeType::Identifier_Function)
                            {
                                break;
                            }
                            const CExprIdentifierFunction* ProcIdentifier = static_cast<const CExprIdentifierFunction*>(ProcIdentifierAstNode);
                            const CFunction& Proc = ProcIdentifier->_Function;
                            const SSignature& Signature = Proc._Signature;
                            const int ParamIndex = ParentVstNode->GetChildren().IndexOfByKey(&VstNode);
                            ULANG_ASSERTF(ParamIndex != -1, "Could not determine the parameter position in a function call!");
                            const CTypeBase* ParamType = Signature.GetParamType(ParamIndex);
                            const CScope* TheScope = nullptr;
                            TheScope = FindClosestCScopeWithDefinitionsFromVstNode(VstNode, SemanticProgram);
                            if (TheScope == nullptr)
                            {
                                break;
                            }
#ifdef _MSC_VER
#pragma warning(disable : 6294)
#endif
                            for (; TheScope; TheScope = TheScope->GetParentScope())
                            {
                                NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheScope, ESearchFilters::All, ParamType, OutItems, VisitedStamp);
                            }
#ifdef _MSC_VER
#pragma warning(default : 6294)
#endif
                            NumOfCompletionsAdded += AccumulateDefaultSCompletionItemsForType(*ParamType, OutItems);
                            break;
                        }
                    case Verse::Vst::NodeType::Package:
                    case Verse::Vst::NodeType::Module:
                    case Verse::Vst::NodeType::Snippet:
                    case Verse::Vst::NodeType::Assignment:
                    case Verse::Vst::NodeType::Where:
                    case Verse::Vst::NodeType::Mutation:
                    case Verse::Vst::NodeType::TypeSpec:
                    case Verse::Vst::NodeType::BinaryOpLogicalOr:
                    case Verse::Vst::NodeType::BinaryOpLogicalAnd:
                    case Verse::Vst::NodeType::PrefixOpLogicalNot:
                    case Verse::Vst::NodeType::BinaryOpCompare:
                    case Verse::Vst::NodeType::BinaryOpArrow:
                    case Verse::Vst::NodeType::BinaryOpAddSub:
                    case Verse::Vst::NodeType::BinaryOpMulDivInfix:
                    case Verse::Vst::NodeType::BinaryOpRange:
                    case Verse::Vst::NodeType::Identifier:
                    case Verse::Vst::NodeType::FlowIf:
                    case Verse::Vst::NodeType::Operator:
                    case Verse::Vst::NodeType::IntLiteral:
                    case Verse::Vst::NodeType::FloatLiteral:
                    case Verse::Vst::NodeType::CharLiteral:
                    case Verse::Vst::NodeType::StringLiteral:
                    case Verse::Vst::NodeType::PathLiteral:
                    case Verse::Vst::NodeType::InterpolatedString:
                    case Verse::Vst::NodeType::Interpolant:
                    case Verse::Vst::NodeType::Lambda:
                    case Verse::Vst::NodeType::Control:
                    case Verse::Vst::NodeType::Clause:
                    case Verse::Vst::NodeType::Parens:
                    case Verse::Vst::NodeType::Commas:
                    case Verse::Vst::NodeType::Placeholder:
                    case Verse::Vst::NodeType::ParseError:
                    case Verse::Vst::NodeType::Escape:
                    case Verse::Vst::NodeType::Comment:
                    case Verse::Vst::NodeType::Project:
                    case Verse::Vst::NodeType::Markup:
                    case Verse::Vst::NodeType::MarkupTag:
                    default:
                        break;
                }
            }
        }
        case Verse::Vst::NodeType::Package:
        case Verse::Vst::NodeType::Module:
        case Verse::Vst::NodeType::Snippet:
        case Verse::Vst::NodeType::Definition:
        case Verse::Vst::NodeType::Assignment:
        case Verse::Vst::NodeType::Where:
        case Verse::Vst::NodeType::Mutation:
        case Verse::Vst::NodeType::BinaryOpLogicalOr:
        case Verse::Vst::NodeType::BinaryOpLogicalAnd:
        case Verse::Vst::NodeType::PrefixOpLogicalNot:
        case Verse::Vst::NodeType::BinaryOpCompare:
        case Verse::Vst::NodeType::BinaryOpArrow:
        case Verse::Vst::NodeType::BinaryOpAddSub:
        case Verse::Vst::NodeType::BinaryOpMulDivInfix:
        case Verse::Vst::NodeType::BinaryOpRange:
        case Verse::Vst::NodeType::Identifier:
        case Verse::Vst::NodeType::FlowIf:
        case Verse::Vst::NodeType::Operator:
        case Verse::Vst::NodeType::IntLiteral:
        case Verse::Vst::NodeType::FloatLiteral:
        case Verse::Vst::NodeType::CharLiteral:
        case Verse::Vst::NodeType::StringLiteral:
        case Verse::Vst::NodeType::PathLiteral:
        case Verse::Vst::NodeType::InterpolatedString:
        case Verse::Vst::NodeType::Interpolant:
        case Verse::Vst::NodeType::Lambda:
        case Verse::Vst::NodeType::Macro:
        case Verse::Vst::NodeType::Parens:
        case Verse::Vst::NodeType::Commas:
        case Verse::Vst::NodeType::Placeholder:
        case Verse::Vst::NodeType::ParseError:
        case Verse::Vst::NodeType::Escape:
        case Verse::Vst::NodeType::Project:
        case Verse::Vst::NodeType::Comment:
        case Verse::Vst::NodeType::Markup:
        case Verse::Vst::NodeType::MarkupTag:
        default:
            break;
    }
    return NumOfCompletionsAdded;
}

bool IsInterlinePlaceholderVstNode(const Verse::Vst::Node& VstNode)
{
    // NOTE: (YiLiangSiew) Cannot just rely on newlines since a user might put "placeholder" interlines on the same line using `;`.
    if (!VstNode.IsA<Verse::Vst::Placeholder>() || VstNode.GetChildCount() != 0)
    {
        return false;
    }
    const Verse::Vst::Node* PossibleParentVstNode = VstNode.GetParent();
    if (PossibleParentVstNode == nullptr)
    {
        return true;
    }
    switch (PossibleParentVstNode->GetElementType())
    {
        case Verse::Vst::NodeType::Snippet:
            return true;
        case Verse::Vst::NodeType::Clause:
        {
            // TODO: (YiLiangSiew) Rather than identify only cases that "match", we just test
            // against known cases that mean "this placeholder is not in an interline context"
            // Maybe the VST placeholder node itself needs to store information about whether it is a
            // "new" statement rather than a continuation of an existing one. The code below, testing
            // for the inverse, misses a lot of cases. However, because the parser currently does not
            // go in a tokenization -> lexical analysis immediately (it can back up), we cannot easily
            // shift to that approach, nor do we want to "backwards parse" on our own from the current
            // placeholder's locus position.
            const Verse::Vst::Node* AncestorVstNode = PossibleParentVstNode->GetParent();
            if (AncestorVstNode == nullptr || AncestorVstNode->IsA<Verse::Vst::PrePostCall>())
            {
                break;
            }
            // TODO: (YiLiangSiew) Only direct assignment clauses will be disallowed for now, this is not
            // a good heuristic.
            if (AncestorVstNode->IsA<Verse::Vst::Assignment>())
            {
                const Verse::Vst::Node* PossibleTypeSpecVstNode = AncestorVstNode->GetChildren()[0];
                if (PossibleTypeSpecVstNode == nullptr || !PossibleTypeSpecVstNode->IsA<Verse::Vst::TypeSpec>() || PossibleTypeSpecVstNode->GetChildCount() == 0)
                {
                    break;
                }
                const Verse::Vst::Node* PossibleIdentifierVstNode = PossibleTypeSpecVstNode->GetChildren()[0];
                if (PossibleIdentifierVstNode != nullptr && PossibleIdentifierVstNode->IsA<Verse::Vst::Identifier>())
                {
                    break;
                }
                return true;
            }
            else if (AncestorVstNode->IsA<Verse::Vst::Macro>())
            {
                const CAstNode* AncestorAstNode = AncestorVstNode->GetMappedAstNode();
                // NOTE: (YiLiangSiew) Means we are a placeholder in a class definition.
                if (AncestorAstNode != nullptr && AncestorAstNode->GetNodeType() == EAstNodeType::Definition_Class)
                {
                    return true;
                }
                // TODO: (YiLiangSiew) Need to properly handle placeholders within macros, but not within this function.
            }
            else if (AncestorVstNode->IsA<Verse::Vst::FlowIf>())
            {
                return true;
            }
            // TODO: (YiLiangSiew) Need to match other nodes as well. But for now we favour "it is a placeholder at an interline"
            // if it is in a clause and hasn't matched any other criteria.
            return true;
        }
        case Verse::Vst::NodeType::Package:
        case Verse::Vst::NodeType::Module:
        case Verse::Vst::NodeType::Definition:
        case Verse::Vst::NodeType::Assignment:
        case Verse::Vst::NodeType::Where:
        case Verse::Vst::NodeType::Mutation:
        case Verse::Vst::NodeType::TypeSpec:
        case Verse::Vst::NodeType::BinaryOpLogicalOr:
        case Verse::Vst::NodeType::BinaryOpLogicalAnd:
        case Verse::Vst::NodeType::PrefixOpLogicalNot:
        case Verse::Vst::NodeType::BinaryOpCompare:
        case Verse::Vst::NodeType::BinaryOpArrow:
        case Verse::Vst::NodeType::BinaryOpAddSub:
        case Verse::Vst::NodeType::BinaryOpMulDivInfix:
        case Verse::Vst::NodeType::BinaryOpRange:
        case Verse::Vst::NodeType::PrePostCall:
        case Verse::Vst::NodeType::Identifier:
        case Verse::Vst::NodeType::FlowIf:
        case Verse::Vst::NodeType::Operator:
        case Verse::Vst::NodeType::IntLiteral:
        case Verse::Vst::NodeType::FloatLiteral:
        case Verse::Vst::NodeType::CharLiteral:
        case Verse::Vst::NodeType::StringLiteral:
        case Verse::Vst::NodeType::PathLiteral:
        case Verse::Vst::NodeType::InterpolatedString:
        case Verse::Vst::NodeType::Interpolant:
        case Verse::Vst::NodeType::Lambda:
        case Verse::Vst::NodeType::Control:
        case Verse::Vst::NodeType::Macro:
        case Verse::Vst::NodeType::Parens:
        case Verse::Vst::NodeType::Commas:
        case Verse::Vst::NodeType::Placeholder:
        case Verse::Vst::NodeType::ParseError:
        case Verse::Vst::NodeType::Escape:
        case Verse::Vst::NodeType::Comment:
        case Verse::Vst::NodeType::Project:
        case Verse::Vst::NodeType::Markup:
        case Verse::Vst::NodeType::MarkupTag:
        default:
            break;
    }
    return false;
}

int AccumulateSCompletionItemsForInterline(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram, const ESearchFilters Filters, TArray<SCompletionItem>& OutItems)
{
    int NumOfCompletionsAdded = 0;
    const CScope* TheScope = nullptr;
    const Verse::Vst::Node* CurVstNode = &VstNode;
    while (!TheScope && CurVstNode)
    {
        TheScope = FindCScopeFromVstNode(*CurVstNode, SemanticProgram);
        if (TheScope)
        {
            break;
        }
        CurVstNode = CurVstNode->GetParent();
    }
    if (TheScope == nullptr)
    {
        return NumOfCompletionsAdded;
    }
    CVisitSet VisitedStamp;
    for (; TheScope; TheScope = TheScope->GetParentScope())
    {
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheScope, Filters, nullptr, OutItems, VisitedStamp);
        for (const CLogicalScope* TheUsing : TheScope->GetUsingScopes())
        {
            NumOfCompletionsAdded += AccumulateSCompletionItemsFromCScope(*TheUsing, Filters, nullptr, OutItems, VisitedStamp);
        }
    }
    return NumOfCompletionsAdded;
}

int AccumulateCompletionSnippets(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram, const EVstNodeEditContext EditContext, TArray<SCompletionItem>& OutItems)
{
    int NumOfCompletionsAdded = 0;
    const Verse::Vst::Node* VstNodeToSearch = &VstNode;

    if (Enum_HasAnyFlags(EditContext, EVstNodeEditContext::InterlinePicked) || IsInterlinePlaceholderVstNode(VstNode))
    {
        // NOTE: (YiLiangSiew) Since interlines mean that we are at the node "above", if we are at an interline, we
        // request completion on the first child below if it is an assignment node.
        if (VstNode.IsA<Verse::Vst::Assignment>() && VstNode.GetChildCount() == 2)
        {
            const Verse::Vst::TNodeRef<Verse::Vst::Node> PossibleClauseVstNode = VstNode.GetChildren()[1];
            if (PossibleClauseVstNode->IsA<Verse::Vst::Clause>())
            {
                VstNodeToSearch = PossibleClauseVstNode;
            }
        }

        // Completions that are relevant only at definition-level. This must also catch placeholders placed at the interline as well.
        const bool bDefinitionsAllowed = true;
        if (bDefinitionsAllowed)
        {
            const TArray<SCompletionItem> DefinitionSnippets = {
                {"var stub{\"unique_pointer\"}:stub{\"type\"} = stub{\"value\"}", VerseAssistStrings::CompletionDetailTextVar, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
                {"set stub{\"unique_pointer\"} = stub{\"value\"}", VerseAssistStrings::CompletionDetailTextAssignVar, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
                {"alias stub{\"I\"} = stub{\"J\"}", VerseAssistStrings::CompletionDetailTextAlias, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
                {"ref stub{\"I\"} = ref stub{\"J\"}", VerseAssistStrings::CompletionDetailTextAlias, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
                {"stub{\"array_name\"} : []stub{\"type\"} = array{stub{}}", VerseAssistStrings::CompletionDetailTextArray, "", LSP::ECompletionItemKind::Snippet, nullptr, 0}};
            OutItems.Append(DefinitionSnippets);
            NumOfCompletionsAdded += DefinitionSnippets.Num();
        }
    }

    const bool bTopLevelDefinitionsAllowed = VstNode.HasParent() && VstNode.GetParent()->IsA<Verse::Vst::Snippet>();
    if (bTopLevelDefinitionsAllowed)
    {
        // TODO: (yiliang.siew) Need to consolidate Verse syntax into one place for getting all the keywords.
        const TArray<SCompletionItem> BlockLevelSnippets = {
            {"using { stub{\"path:string\"} }", VerseAssistStrings::CompletionDetailTextUsing, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
            {"stub{\"class_name\"} := class:\n    stub{}", VerseAssistStrings::CompletionDetailTextClass, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
            {"stub{\"enum_name\"} := enum:\n    stub{}", VerseAssistStrings::CompletionDetailTextEnumeration, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
            {"stub{\"function_name\"}(stub{\"parameter:type\"}):stub{\"return_type\"}=\n    stub{}\n", VerseAssistStrings::CompletionDetailTextFunction, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
            {"stub{\"module_name\"} := module:\n    stub{}", VerseAssistStrings::CompletionDetailTextModule, "", LSP::ECompletionItemKind::Snippet, nullptr, 0},
        };
        OutItems.Append(BlockLevelSnippets);
        NumOfCompletionsAdded += BlockLevelSnippets.Num();
    }

    // NOTE: (YiLiangSiew) The `return` statement only makes sense when we are in a function.
    const CAstNode* ProcDefAstNode = FindEnclosingFunctionDefinition(*VstNodeToSearch);
    if (ProcDefAstNode != nullptr)
    {
        // NOTE: (YiLiangSiew) We generate the `if` keyword if we are in a definition.
        const CUTF8String IfText = CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_if]);
        CUTF8StringBuilder IfStub(IfText);
        IfStub.Append(" (stub{}):\n    stub{}");
        OutItems.Add({IfStub.MoveToString(), VerseAssistStrings::CompletionDetailTextIf, "", LSP::ECompletionItemKind::Snippet, SemanticProgram.GetDefaultUnknownType(), 0});

        // NOTE: (YiLiangSiew) And an `if...else` keyword as well.
        const CUTF8String ElseText = CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_else]);
        CUTF8StringBuilder IfElseStub(IfText);
        IfElseStub.AppendFormat(" (stub{}):\n    stub{}\n%s:\n    stub{}", ElseText.AsCString());
        OutItems.Add({IfElseStub.MoveToString(), VerseAssistStrings::CompletionDetailTextIfElse, "", LSP::ECompletionItemKind::Snippet, SemanticProgram.GetDefaultUnknownType(), 0});

        // NOTE: (YiLiangSiew) We generate either the `return` or `return stub{}` completion depending on the function return type.
        const CUTF8String ReturnText = CUTF8String(vsyntax::scan_reserved_t()[vsyntax::res_t::res_return]);
        const CExprFunctionDefinition* ProcDef = static_cast<const CExprFunctionDefinition*>(ProcDefAstNode);
        const TSRef<CFunction> Proc = ProcDef->_Function;
        ULANG_ASSERTF(Proc.IsValid() == true, "A function definition encountered did not have a valid function defined!");
        const SSignature& ProcSignature = Proc.Get()->_Signature;
        const CTypeBase* ProcReturnType = ProcSignature.GetReturnType();
        ULANG_ASSERTF(ProcReturnType, "Expected non-null return type for function");
        if (!ProcReturnType->GetNormalType().IsA<CVoidType>())
        {
            CUTF8StringBuilder ReturnStub(ReturnText);
            ReturnStub.AppendFormat(" stub{\"type:%s\"}", ProcReturnType->AsCode().AsCString());
            OutItems.Add({ReturnStub.MoveToString(), VerseAssistStrings::CompletionDetailTextReturn, ProcReturnType->AsCode(), LSP::ECompletionItemKind::Keyword, &SemanticProgram._falseType, 0});
        }
        else
        {
            OutItems.Add({ReturnText, VerseAssistStrings::CompletionDetailTextReturn, ProcReturnType->AsCode(), LSP::ECompletionItemKind::Keyword, &SemanticProgram._falseType, 0});
        }
    }

    return NumOfCompletionsAdded;
}

int OnComplete(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram, const EVstNodeEditContext EditContext, const ESearchFilters Filters, TArray<SCompletionItem>& OutItems)
{
    int NumOfCompletionsAdded = 0;
    if ((Enum_HasAnyFlags(EditContext, EVstNodeEditContext::InterlinePicked)) || IsInterlinePlaceholderVstNode(VstNode))
    {
        NumOfCompletionsAdded += AccumulateSCompletionItemsForInterline(VstNode, SemanticProgram, Filters, OutItems);
    }
    else
    {
        if ((Enum_HasAnyFlags(EditContext, EVstNodeEditContext::EditMode)) || VstNode.IsElementType(Verse::Vst::NodeType::Placeholder))
        {
            int NumOfVstNodeReplacementCandidates = AccumulateSCompletionItemsForReplacingVstNode(VstNode, Filters, SemanticProgram, OutItems);
            if (NumOfVstNodeReplacementCandidates >= 0)
            {
                // If we are already in a "special" context (`using` macro, function parameter list etc.)
                // don't bother looking for more completions since they won't be valid in that context.
                return NumOfCompletionsAdded + NumOfVstNodeReplacementCandidates;
            }
        }
        NumOfCompletionsAdded += AccumulateSCompletionItemsFromVstNode(VstNode, Filters, SemanticProgram, OutItems);
    }
    NumOfCompletionsAdded += AccumulateCompletionSnippets(VstNode, SemanticProgram, EditContext, OutItems);
    return NumOfCompletionsAdded;
}

bool FindDefinitionOfNode(const CAstNode* AstNode, const CSemanticProgram& SemanticProgram, SDefinition& OutDefinition)
{
    switch (AstNode->GetNodeType())
    {
        case EAstNodeType::Identifier_Data:
        {
            const CExprIdentifierData* DataId = static_cast<const CExprIdentifierData*>(AstNode);
            const CDataDefinition& DataDefinition = DataId->_DataDefinition;

            // (jcotton) We 'unwrap' pointers and display the type of the container they point at as this is more sensible to Verse users
            //           who do not think of a var as an 'immutable pointer to a mutable container' which is what was being displayed previously.
            //           ie: For 'var myBool:logic' we were displaying 'myBool:^logic'. We now instead display 'var myBool:logic'.
            uLang::CUTF8String DataDefinitionType;
            const uLang::CNormalType& NormalType = DataDefinition.GetType()->GetNormalType();
            if (const uLang::CPointerType* PointerType = NormalType.AsNullable<uLang::CPointerType>())
            {
                DataDefinitionType = PointerType->PositiveValueType()->AsCode();
            }
            else
            {
                DataDefinitionType = DataDefinition.GetType()->AsCode();
            }

            CUTF8StringBuilder ToolTip;
            if (DataDefinition.IsVar())
            {
                ToolTip.Append("var ");
            }

            if (DataId->_DataDefinition._EnclosingScope.IsControlScope())
            {
                ToolTip.AppendFormat("%s:%s", DataDefinition.AsNameCString(), DataDefinitionType.AsCString());
            }
            else
            {
                ToolTip.AppendFormat("%s%s:%s", GetQualifiedNameString(DataDefinition).AsCString(), GetAttributeText(&DataDefinition.GetAttributes(), SemanticProgram).AsCString(), DataDefinitionType.AsCString());
            }
            OutDefinition.Tooltip = ToolTip.MoveToString();
            OutDefinition.AstNode = DataDefinition.GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_TypeAlias:
        {
            const CExprIdentifierTypeAlias* IdentifierAst = static_cast<const CExprIdentifierTypeAlias*>(AstNode);
            const CTypeBase* Type = IdentifierAst->_TypeAlias.GetType();
            OutDefinition.Tooltip = Type->AsCode();
            OutDefinition.AstNode = IdentifierAst->_TypeAlias.GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_TypeVariable:
        {
            const CExprIdentifierTypeVariable* IdentifierAst = static_cast<const CExprIdentifierTypeVariable*>(AstNode);
            OutDefinition.Tooltip = IdentifierAst->_TypeVariable.AsCode();
            OutDefinition.AstNode = IdentifierAst->_TypeVariable.GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_Self:
        {
            const CExprSelf* Self = static_cast<const CExprSelf*>(AstNode);
            const CNormalType& SelfType = Self->GetResultType(SemanticProgram)->GetNormalType();
            const CClass* SelfClass = SelfType.AsNullable<CClass>();
            if (SelfClass)
            {
                OutDefinition.Tooltip = GetQualifiedNameString(*SelfClass);
                OutDefinition.AstNode = SelfClass->GetAstNode();
            }
        }
        break;

        case EAstNodeType::Identifier_Function:
        {
            const CExprIdentifierFunction* IdentifierAst = static_cast<const CExprIdentifierFunction*>(AstNode);
            CUTF8StringBuilder FunctionToolTip;
            FunctionToolTip.AppendFormat(
                "%s%s%s", GetQualifiedNameString(IdentifierAst->_Function).AsCString(), GetAttributeText(&IdentifierAst->_Function.GetAttributes(), SemanticProgram).AsCString(), GetSignatureText(IdentifierAst->_Function._Signature).AsCString());
            OutDefinition.Tooltip = FunctionToolTip.MoveToString();
            OutDefinition.AstNode = IdentifierAst->_Function.GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_Class:
        {
            const CExprIdentifierClass* IdentifierAst = static_cast<const CExprIdentifierClass*>(AstNode);
            const CClass* Class = IdentifierAst->GetClass(SemanticProgram);
            if (Class->IsInterface())
            {
                CUTF8StringBuilder ToolTip("interface ");
                ToolTip.Append(GetQualifiedNameString(*Class));
                OutDefinition.Tooltip = ToolTip.MoveToString();
            }
            else
            {
                OutDefinition.Tooltip = GetClassText(Class, SemanticProgram);
            }
            OutDefinition.AstNode = Class->GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_Module:
        {
            const CExprIdentifierModule* IdentifierAst = static_cast<const CExprIdentifierModule*>(AstNode);
            const CModule* Module = IdentifierAst->GetModule(SemanticProgram);
            OutDefinition.Tooltip = GetModuleText(Module, SemanticProgram);
            OutDefinition.AstNode = Module->GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_ModuleAlias:
        {
            const CExprIdentifierModuleAlias* IdentifierAst = static_cast<const CExprIdentifierModuleAlias*>(AstNode);
            const CModule* Module = IdentifierAst->_ModuleAlias.Module();
            OutDefinition.Tooltip = GetModuleText(Module, SemanticProgram);
            OutDefinition.AstNode = Module->GetAstNode();
        }
        break;

        case EAstNodeType::Identifier_Enum:
        {
            const CExprEnumerationType* EnumTypeAst = static_cast<const CExprEnumerationType*>(AstNode);
            const CEnumeration* Enumeration = EnumTypeAst->GetEnumeration(SemanticProgram);
            CUTF8StringBuilder ToolTip("enum ");
            ToolTip.Append(GetQualifiedNameString(*Enumeration));
            OutDefinition.Tooltip = ToolTip.MoveToString();
            OutDefinition.AstNode = Enumeration->GetAstNode();
        }
        break;

        case EAstNodeType::Literal_Enum:
        {
            const CExprEnumLiteral* EnumLiteral = static_cast<const CExprEnumLiteral*>(AstNode);
            CUTF8StringBuilder ToolTip("enum ");
            ToolTip.AppendFormat("%s.%s", GetQualifiedNameString(*EnumLiteral->_Enumerator->_Enumeration).AsCString(), EnumLiteral->_Enumerator->AsNameCString());
            OutDefinition.Tooltip = ToolTip.MoveToString();

            // Find the member AST node that corresponds to this enumerator.
            for (const CExpressionBase* EnumMemberAst : EnumLiteral->_Enumerator->_Enumeration->GetAstNode()->_Members)
            {
                if (ULANG_ENSUREF(EnumMemberAst->GetNodeType() == EAstNodeType::Literal_Enum, "Expected enum member nodes to be enum literals"))
                {
                    const CExprEnumLiteral* MemberEnumLiteral = static_cast<const CExprEnumLiteral*>(EnumMemberAst);
                    if (EnumLiteral->_Enumerator == MemberEnumLiteral->_Enumerator)
                    {
                        OutDefinition.AstNode = MemberEnumLiteral;
                        break;
                    }
                }
            }
        }
        break;

        case EAstNodeType::Invoke_Type:
        {
            const CExprInvokeType* InvokeTypeAst = static_cast<const CExprInvokeType*>(AstNode);
            const CNormalType& Type = InvokeTypeAst->GetResultType(SemanticProgram)->GetNormalType();
            const CClass* Class = Type.AsNullable<CClass>();
            if (Class)
            {
                OutDefinition.Tooltip = GetClassText(Class, SemanticProgram);
                OutDefinition.AstNode = Class->GetAstNode();
            }
            else if (const CEnumeration* Enumeration = Type.AsNullable<CEnumeration>())
            {
                OutDefinition.AstNode = Enumeration->GetAstNode();
            }
        }
        break;

        case EAstNodeType::Invoke_ArchetypeInstantiation:
        {
            const CExprArchetypeInstantiation* ArchetypeAst = static_cast<const CExprArchetypeInstantiation*>(AstNode);
            if (const CClass* Class = ArchetypeAst->GetClassOrInterface(SemanticProgram))
            {
                OutDefinition.Tooltip = GetClassText(Class, SemanticProgram);
                OutDefinition.AstNode = Class->GetAstNode();
            }
        }
        break;

        case EAstNodeType::Identifier_Unresolved:
        {
            const Verse::Vst::Node* VstNode = AstNode->GetMappedVstNode();
            if (VstNode)
            {
                const CModule* Module = FindCModuleFromVstNode(*VstNode, SemanticProgram);
                if (Module)
                {
                    OutDefinition.AstNode = Module->GetAstNode();
                    OutDefinition.Tooltip = Module->AsNameStringView();
                }
            }
        }
        break;

        case EAstNodeType::Invoke_PointerToReference:
        {
            const CExprPointerToReference* PointerToReference = static_cast<const CExprPointerToReference*>(AstNode);
            return FindDefinitionOfNode(PointerToReference->Operand().Get(), SemanticProgram, OutDefinition);
        }

        case EAstNodeType::Invoke_ReferenceToValue:
        {
            const CExprReferenceToValue* ReferenceToValue = static_cast<const CExprReferenceToValue*>(AstNode);
            return FindDefinitionOfNode(ReferenceToValue->Operand().Get(), SemanticProgram, OutDefinition);
        }

        // We compile with GCC's -Wswitch-enum, which requires specifying all cases _even_ with a `default` fallthrough case.
        case EAstNodeType::Error_:
        case EAstNodeType::Placeholder_:
        case EAstNodeType::Noop_:
        case EAstNodeType::PathPlusSymbol:
        case EAstNodeType::Literal_Logic:
        case EAstNodeType::Literal_Number:
        case EAstNodeType::Literal_Char:
        case EAstNodeType::Literal_String:
        case EAstNodeType::Literal_Type:
        case EAstNodeType::Literal_Function:
        case EAstNodeType::Definition:
        case EAstNodeType::MacroCall:
        case EAstNodeType::Identifier_OverloadedFunction:
        case EAstNodeType::Identifier_BuiltInMacro:
        case EAstNodeType::Identifier_Local:
        case EAstNodeType::Invoke_Invocation:
        case EAstNodeType::Invoke_UnaryArithmetic:
        case EAstNodeType::Invoke_BinaryArithmetic:
        case EAstNodeType::Invoke_ShortCircuitAnd:
        case EAstNodeType::Invoke_ShortCircuitOr:
        case EAstNodeType::Invoke_LogicalNot:
        case EAstNodeType::Invoke_Comparison:
        case EAstNodeType::Invoke_QueryValue:
        case EAstNodeType::Invoke_MakeOption:
        case EAstNodeType::Invoke_MakeArray:
        case EAstNodeType::Invoke_MakeMap:
        case EAstNodeType::Invoke_MakeRange:
        case EAstNodeType::Invoke_Set:
        case EAstNodeType::Invoke_NewPointer:
        case EAstNodeType::Assignment:
        case EAstNodeType::Invoke_TypeTypeFormer:
        case EAstNodeType::Invoke_ArrayFormer:
        case EAstNodeType::Invoke_GeneratorFormer:
        case EAstNodeType::Invoke_MapFormer:
        case EAstNodeType::Invoke_OptionFormer:
        case EAstNodeType::Invoke_Subtype:
        case EAstNodeType::Flow_CodeBlock:
        case EAstNodeType::Flow_Let:
        case EAstNodeType::Flow_Defer:
        case EAstNodeType::Flow_Return:
        case EAstNodeType::Flow_First:
        case EAstNodeType::Flow_If:
        case EAstNodeType::Flow_Iteration:
        case EAstNodeType::Flow_Loop:
        case EAstNodeType::Flow_Break:
        case EAstNodeType::Flow_ProfileBlock:
        case EAstNodeType::Ir_AllOne:
        case EAstNodeType::Ir_For:
        case EAstNodeType::Ir_IteratedBody:
        case EAstNodeType::Ir_ArrayAdd:
        case EAstNodeType::Ir_MapAdd:
        case EAstNodeType::Ir_ArrayUnsafeCall:
        case EAstNodeType::Ir_ConvertToDynamic:
        case EAstNodeType::Ir_ConvertFromDynamic:
        case EAstNodeType::Ir_DataOfDynamic:
        case EAstNodeType::Concurrent_Sync:
        case EAstNodeType::Concurrent_Rush:
        case EAstNodeType::Concurrent_Race:
        case EAstNodeType::Concurrent_SyncIterated:
        case EAstNodeType::Concurrent_RushIterated:
        case EAstNodeType::Concurrent_RaceIterated:
        case EAstNodeType::Concurrent_Branch:
        case EAstNodeType::Concurrent_Spawn:
        case EAstNodeType::Concurrent_Await:
        case EAstNodeType::Concurrent_Batch:
        case EAstNodeType::Concurrent_Upon:
        case EAstNodeType::Concurrent_When:
        case EAstNodeType::Definition_ScopedAccessLevel:
        case EAstNodeType::Definition_Module:
        case EAstNodeType::Definition_Class:
        case EAstNodeType::Definition_Enum:
        case EAstNodeType::Definition_Data:
        case EAstNodeType::Definition_IterationPair:
        case EAstNodeType::Definition_Function:
        case EAstNodeType::Definition_TypeAlias:
        case EAstNodeType::Definition_Using:
        case EAstNodeType::Definition_Where:
        case EAstNodeType::Definition_Var:
        case EAstNodeType::Definition_Live:
        case EAstNodeType::Context_Project:
        case EAstNodeType::Context_CompilationUnit:
        case EAstNodeType::Context_Package:
        case EAstNodeType::Context_Snippet:
        case EAstNodeType::Definition_Union:
        case EAstNodeType::Definition_UnionVariant:
        case EAstNodeType::Literal_UnionVariant:
        case EAstNodeType::Identifier_Union:
        case EAstNodeType::Invoke_MakeUnion:
        case EAstNodeType::Invoke_UnionPayload:
        case EAstNodeType::Invoke_UnionTag:
        case EAstNodeType::External:
        case EAstNodeType::Invoke_MakeTuple:
        case EAstNodeType::Invoke_TupleElement:
        case EAstNodeType::Invoke_TupleType:
        case EAstNodeType::Invoke_Arrow:
        case EAstNodeType::Invoke_MakeNamed:
        case EAstNodeType::Definition_Import:
        case EAstNodeType::Literal_Path:
        default:
            return false;
    }

    return true;
}

bool FindDefinitionOfNode(const Verse::Vst::Node& VstNode, const CSemanticProgram& SemanticProgram, SDefinition& OutDefinition)
{
    const CAstNode* AstNode = VstNode.GetMappedAstNode();
    return AstNode ? FindDefinitionOfNode(AstNode, SemanticProgram, OutDefinition) : false;
}

CUTF8String GetSignatureText(const SSignature& Signature)
{
    CUTF8StringBuilder SignatureText;
    bool bCanFail = Signature.GetEffects()[EEffect::decides];
    SignatureText.Append(bCanFail ? '[' : '(');
    const char* Separator = "";
    for (const CDataDefinition* ParamDefinition : Signature.GetParams())
    {
        SignatureText.AppendFormat("%s%s%s:%s", Separator, ParamDefinition->_bNamed ? "?" : "", ParamDefinition->AsNameCString(), ParamDefinition->GetType()->AsCode().AsCString());
        Separator = ", ";
    }
    const uLang::CFunctionType* SignatureFunctionType = Signature.GetFunctionType();
    ULANG_ASSERTF(SignatureFunctionType != nullptr, "Expected a valid function signature type!");
    SignatureFunctionType->BuildTypeVariableCode(SignatureText);
    SignatureText.Append(bCanFail ? ']' : ')');
    SignatureFunctionType->BuildEffectAttributeCode(SignatureText);
    if (const CTypeBase* RetType = Signature.GetReturnType())
    {
        SignatureText.AppendFormat(":%s", RetType->AsCode().AsCString());
    }
    return SignatureText.MoveToString();
}

bool FindDefinition(const Verse::Vst::TNodeRef<Verse::Vst::Node>& InNode, const CUTF8String& InName, Verse::Vst::TNodeRef<Verse::Vst::Node>& OutNode)
{
    Verse::Vst::Node::NodeArray Stack;
    Stack.Reserve(64);
    Stack.Add(InNode);
    while (Stack.IsFilled())
    {
        const Verse::Vst::TNodeRef<Verse::Vst::Node>& CurNode = Stack.Pop();
        if (CurNode->IsA<Verse::Vst::Definition>())
        {
            const Verse::Vst::Definition& InDefinition = CurNode->As<Verse::Vst::Definition>();
            if (ULANG_ENSUREF(InDefinition.GetChildCount() == 2, "The lookup of %s encountered an invalid definition node!", InName.AsCString()))
            {
                // Because the LHS of a definition doesn't necessarily need to be an identifier (e.g. `F():void= {}` will have an `Invocation` node as the LHS),
                // we must check this here first.
                const Verse::Vst::TNodeRef<Verse::Vst::Node>& LHS = InDefinition.GetOperandLeft();
                if (LHS->IsA<Verse::Vst::Identifier>() && LHS.As<Verse::Vst::Identifier>()->GetSourceText() == InName)
                {
                    OutNode = CurNode;
                    return true;
                }
            }
        }
        else if (
            CurNode->IsA<Verse::Vst::Identifier>() &&
            CurNode.As<Verse::Vst::Identifier>()->GetSourceText() == InName
            // The identifier must be parented to a definition for it to be valid to navigate to
            && CurNode->GetParentOfType<Verse::Vst::Definition>() != nullptr)
        {
            OutNode = CurNode;
            return true;
        }

        for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : CurNode->GetChildren())
        {
            Stack.Add(Child);
        }
    }
    return false;
}

};    // namespace VerseAssist
};    // namespace uLang

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassElementExpression.h"
#include "MassElementExpressionSerializer.h"
#include "UObject/Class.h"

namespace UE::Mass
{

// ---------------------------------------------------------------------------
// FMassDefaultElementBase
// ---------------------------------------------------------------------------

FMassDefaultElementBase::FMassDefaultElementBase(TWeakObjectPtr<const UScriptStruct> InType) : Type(InType)
{
}

// ---------------------------------------------------------------------------
// FMassTypedElement
// ---------------------------------------------------------------------------

FMassTypedElement::FMassTypedElement(TWeakObjectPtr<const UScriptStruct> InType) : FMassDefaultElementBase(InType)
{
}

bool FMassTypedElement::Match(FMassMatchContext& Context) const
{
	for (const TWeakObjectPtr<const UScriptStruct>& Available : Context.AvailableTypes)
	{
		if (Available == Type)
		{
			return true;
		}
	}
	return false;
}

#if WITH_MASS_EXPRESSION_SERIALIZATION
void FMassTypedElement::Export(FMassExpressionStream& Stream) const
{
	const UScriptStruct* Struct = Type.Get();
	if (ensureMsgf(Struct, TEXT("FMassTypedElement::Export: referenced UScriptStruct is not available. "
		"The element will be omitted from the serialized output and will not produce the same result after import.")))
	{
		FString Text = TEXT("TMassElement<");
		Text += Struct->GetStructCPPName();
		Text += TEXT(">()");
		Stream.Append(Text);
	}
}

EImportResult FMassTypedElement::Import(FMassExpressionBuilder& Builder, FTokenIterator& Iterator, const FMassNoCompileArguments& /*Args*/)
{
	// Entry: iterator at "TMassElement" Word.
	// Accept only TMassElement<CppName>() — runtime forms handled by FMassRuntimeElement.
	if (Iterator.Next() != EToken::AngleOpen)
	{
		return EImportResult::MatchFailure;
	}
	if (Iterator.Next() != EToken::Word)
	{
		return EImportResult::ImportFailure;
	}
	const FStringView CppName = Iterator.TokenValue;
	if (CppName == TEXTVIEW("void"))
	{
		return EImportResult::MatchFailure;
	}
	if (Iterator.Next() != EToken::AngleClose)
	{
		return EImportResult::ImportFailure;
	}
	if (Iterator.Next() != EToken::ParenOpen)
	{
		return EImportResult::ImportFailure;
	}
	if (Iterator.Next() != EToken::ParenClose)
	{
		return EImportResult::ImportFailure;
	}
	// UScriptStruct UObject names omit the language prefix (F). Strip it before looking up.
	const FStringView UObjectName = (CppName.Len() > 1 && CppName[0] == TEXT('F')) ? CppName.Mid(1) : CppName;
	const UScriptStruct* Struct = FindFirstObject<UScriptStruct>(*FString(UObjectName), EFindFirstObjectOptions::NativeFirst);
	if (!Struct)
	{
		return EImportResult::ImportFailure;
	}
	// T=FMassTypedElement is the element implementation type (used for sizeof/alignof only).
	// Struct is the actual queried column type stored inside the compiled element.
	Builder = FMassExpressionBuilder(TMassElement<FMassTypedElement>(Struct));
	Iterator.Next(); // advance past ')' to the first token after the element
	return EImportResult::Success;
}
#endif // WITH_MASS_EXPRESSION_SERIALIZATION

// ---------------------------------------------------------------------------
// FMassRuntimeElement
// ---------------------------------------------------------------------------

FMassRuntimeElement::FMassRuntimeElement(TWeakObjectPtr<const UScriptStruct> InType) : FMassDefaultElementBase(InType)
{
}

bool FMassRuntimeElement::Match(FMassMatchContext& Context) const
{
	for (const TWeakObjectPtr<const UScriptStruct>& Available : Context.AvailableTypes)
	{
		if (Available == Type)
		{
			return true;
		}
	}
	return false;
}

#if WITH_MASS_EXPRESSION_SERIALIZATION
void FMassRuntimeElement::Export(FMassExpressionStream& Stream) const
{
	const UScriptStruct* Struct = Type.Get();
	if (ensureMsgf(Struct, TEXT("FMassRuntimeElement::Export: referenced UScriptStruct is not available. "
		"The element will be omitted from the serialized output and will not produce the same result after import.")))
	{
		FString Text = TEXT("TMassElement(\"");
		Struct->GetStructPathName().AppendString(Text);
		Text += TEXT("\")");
		Stream.Append(Text);
	}
}

EImportResult FMassRuntimeElement::Import(FMassExpressionBuilder& Builder, FTokenIterator& Iterator, const FMassNoCompileArguments& /*Args*/)
{
	// Entry: iterator at "TMassElement" Word.
	// Accept TMassElement("path") and TMassElement<void>("path").
	EToken Next = Iterator.Next();

	// Handle optional <void> prefix
	if (Next == EToken::AngleOpen)
	{
		if (Iterator.Next() != EToken::Word || Iterator.TokenValue != TEXTVIEW("void"))
		{
			return EImportResult::ImportFailure;
		}
		if (Iterator.Next() != EToken::AngleClose)
		{
			return EImportResult::ImportFailure;
		}
		Next = Iterator.Next();
	}

	if (Next != EToken::ParenOpen)
	{
		return EImportResult::MatchFailure;
	}
	if (Iterator.Next() != EToken::QuotedString)
	{
		return EImportResult::ImportFailure;
	}
	const FStringView FullPath = Iterator.TokenValue; // tokenizer strips surrounding quotes
	if (Iterator.Next() != EToken::ParenClose)
	{
		return EImportResult::ImportFailure;
	}
	const UScriptStruct* Struct = FindFirstObject<UScriptStruct>(*FString(FullPath), EFindFirstObjectOptions::NativeFirst);
	if (!Struct)
	{
		return EImportResult::ImportFailure;
	}
	Builder = FMassExpressionBuilder(TMassElement<void>(Struct));
	Iterator.Next(); // advance past ')' to the first token after the element
	return EImportResult::Success;
}
#endif // WITH_MASS_EXPRESSION_SERIALIZATION

// ---------------------------------------------------------------------------
// TMassElement builder constructors
// ---------------------------------------------------------------------------

TMassElement<void>::TMassElement(const UScriptStruct* InType)
	: TMassDefaultExpressionDomain::FElement(
		sizeof(FMassRuntimeElement), alignof(FMassRuntimeElement), EPerInstanceNarrowing::Disabled,
		[InType](void* Address, const FMassNoCompileArguments&)
		{
			new(Address) FMassRuntimeElement(InType);
		})
{
	static_assert(sizeof(FMassRuntimeElement) <= TMassDefaultExpressionDomain::MaxElementSize,
		"FMassRuntimeElement exceeds per-element size budget; widen ElementOffsets from uint16.");
}

} // namespace UE::Mass

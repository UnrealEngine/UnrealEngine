// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsObjectPropertyValue.h"

#include "Algo/AllOf.h"
#include "EditConditionEvaluator.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Math/BasicMathExpressionEvaluator.h"
#include "Math/NumericLimits.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "PropertyEditorEditConstPolicy.h"
#include "PropertyHandle.h"
#include "PropertyPermissionList.h"
#include "ScopedTransaction.h"
#include "TedsPropertyRowHandle.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectGlobals.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/InstancedStructContainer.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMInstantiationContext.h"
#include "VerseVM/VVMVerseStruct.h"

#define LOCTEXT_NAMESPACE "TedsObjectPropertyValue"

namespace UE::Editor::DataStorage::ObjectPropertyValue::Private
{
	static const FName ClampMinName(TEXT("ClampMin"));
	static const FName ClampMaxName(TEXT("ClampMax"));

	//
	// FIELD GATES - whether a property or struct field may be edited
	//
	
	bool IsTextEditable(const FProperty* Property)
	{
		return Property && Property->HasAnyPropertyFlags(CPF_Edit) && !Property->HasAnyPropertyFlags(CPF_EditConst)
			&& Property->ArrayDim == 1;
	}
	
	bool IsFieldEditable(const FProperty* Field, const UObject* Object = nullptr)
	{
		if (!Field->HasAnyPropertyFlags(CPF_Edit) || Field->HasAnyPropertyFlags(CPF_EditConst))
		{
			return false;
		}
		const bool bIsArchetype = Object && Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject);
		return !((!bIsArchetype && Field->HasAnyPropertyFlags(CPF_DisableEditOnInstance)) ||
			(bIsArchetype && Field->HasAnyPropertyFlags(CPF_DisableEditOnTemplate)));
	}
	
	bool IsEditConditionMet(const FProperty* Field, const UStruct* Struct, const void* Memory)
	{
		const FString& Condition = Field->GetMetaData(TEXT("EditCondition"));
		if (Condition.IsEmpty())
		{
			return true;
		}
		for (int32 Index = 0; Index < Condition.Len(); ++Index)
		{
			if (Condition[Index] != TEXT('('))
			{
				continue;
			}
			int32 Prev = Index - 1;
			while (Prev >= 0 && FChar::IsWhitespace(Condition[Prev]))
			{
				--Prev;
			}
			if (Prev >= 0 && (FChar::IsAlnum(Condition[Prev]) || Condition[Prev] == TEXT('_')))
			{
				return false;
			}
		}
		FString Token;
		bool bTokenScoped = false;
		auto ReferencesPointer = [&Token, &bTokenScoped, Struct]()
		{
			const bool bCandidate = !Token.IsEmpty() && !FChar::IsDigit(Token[0]) && !bTokenScoped;
			const FProperty* Referenced = bCandidate ? FindFProperty<FProperty>(Struct, FName(*Token)) : nullptr;
			Token.Reset();
			return CastField<FObjectPropertyBase>(Referenced) || CastField<FInterfaceProperty>(Referenced);
		};
		TCHAR PrevChar = 0;
		for (const TCHAR Char : Condition)
		{
			if (FChar::IsAlnum(Char) || Char == TEXT('_'))
			{
				if (Token.IsEmpty())
				{
					bTokenScoped = PrevChar == TEXT(':');
				}
				Token.AppendChar(Char);
			}
			else if (ReferencesPointer())
			{
				return false;
			}
			PrevChar = Char;
		}
		return !ReferencesPointer() && EditConditionEvaluator::IsPropertyEditable(Field, Struct, Memory);
	}

	void BuildEditPropertyChain(FEditPropertyChain& OutChain, const TArray<const FProperty*>& ParentChain, const FProperty* Field)
	{
		for (const FProperty* AncestorField : ParentChain)
		{
			OutChain.AddTail(const_cast<FProperty*>(AncestorField));
		}
		OutChain.AddTail(const_cast<FProperty*>(Field));
		OutChain.SetActivePropertyNode(const_cast<FProperty*>(Field));
		OutChain.SetActiveMemberPropertyNode(const_cast<FProperty*>(ParentChain.IsEmpty() ? Field : ParentChain[0]));
	}

	bool IsFieldDeniedByType(const UObject* Object, const UStruct* Struct, const FProperty* Field,
		const TArray<const FProperty*>& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable)
	{
		return !IsFieldEditable(Field, Object) || (IsFieldWritable && !IsFieldWritable(Object, *Field, ParentChain)) ||
			!FPropertyEditorPermissionList::Get().DoesPropertyPassFilter(Struct, Field->GetFName());
	}

	// Native CanEditChange of every struct enclosing the field being judged; the details panel asks each of them
	struct FEnclosingStructGate
	{
		const UScriptStruct::ICppStructOps* StructOps;
		const void* InstancePtr;
	};

	// Property chain from the edited leaf down to the current field and the enclosing structs' gates along it
	struct FFieldPath
	{
		TArray<const FProperty*> Properties;
		TArray<FEnclosingStructGate> Gates;
	};

	// Every details-panel gate for Field
	bool IsFieldDenied(const UObject* Object, const UStruct* Struct, const UScriptStruct::ICppStructOps* StructOps,
		const FProperty* Field, const FFieldPath& ParentChain, const void* InstancePtr,
		const FTedsIsStructFieldWritable& IsFieldWritable, bool* bOutDeniedByEditCondition = nullptr)
	{
		if (IsFieldDeniedByType(Object, Struct, Field, ParentChain.Properties, IsFieldWritable))
		{
			return true;
		}
		if (!IsEditConditionMet(Field, Struct, InstancePtr))
		{
			if (bOutDeniedByEditCondition)
			{
				*bOutDeniedByEditCondition = true;
			}
			return true;
		}
		if (!StructOps && !Object && ParentChain.Gates.IsEmpty())
		{
			return false;
		}
		FEditPropertyChain FieldChain;
		BuildEditPropertyChain(FieldChain, ParentChain.Properties, Field);
		if ((StructOps && !StructOps->CanEditChange(FieldChain, InstancePtr)) || (Object && !Object->CanEditChange(FieldChain)) ||
			(Object && PropertyEditorPolicy::IsPropertyEditConst(FieldChain, const_cast<UObject*>(Object))))
		{
			return true;
		}
		for (const FEnclosingStructGate& Gate : ParentChain.Gates)
		{
			if (Gate.StructOps && (Gate.StructOps != StructOps || Gate.InstancePtr != InstancePtr) &&
				!Gate.StructOps->CanEditChange(FieldChain, Gate.InstancePtr))
			{
				return true;
			}
		}
		return false;
	}

	//
	// TYPE TRAITS - how a struct round-trips through text and compares
	//

	// Whether a Struct round-trips as a single native-imported/exported value
	bool IsAtomicNativeStruct(const UScriptStruct* Struct)
	{
		return (Struct->StructFlags & (STRUCT_ExportTextItemNative | STRUCT_ImportTextItemNative)) != 0;
	}

	// True for an ordinary non-atomic struct, and for FInstancedStruct/Container
	bool HasInspectableFields(const UScriptStruct* Struct)
	{
		return Struct == FInstancedStruct::StaticStruct() || Struct == FInstancedStructContainer::StaticStruct() || !IsAtomicNativeStruct(Struct);
	}

	bool IsContainerProperty(const FProperty* Field)
	{
		return Field->IsA(FArrayProperty::StaticClass()) || Field->IsA(FMapProperty::StaticClass())
			|| Field->IsA(FSetProperty::StaticClass());
	}

	// Array/set element struct (or map key struct) and map value struct, each null when not a struct
	void GetContainerStructProperties(const FProperty* ContainerField, const FStructProperty*& OutElementOrKey,
		const FStructProperty*& OutMapValue)
	{
		OutElementOrKey = nullptr;
		OutMapValue = nullptr;
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ContainerField))
		{
			OutElementOrKey = CastField<FStructProperty>(ArrayProperty->Inner);
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(ContainerField))
		{
			OutElementOrKey = CastField<FStructProperty>(SetProperty->ElementProp);
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(ContainerField))
		{
			OutElementOrKey = CastField<FStructProperty>(MapProperty->KeyProp);
			OutMapValue = CastField<FStructProperty>(MapProperty->ValueProp);
		}
	}

	bool MayHaveLooseNativeIdentical(const FProperty* Field);

	// Whether Struct or anything nested inside it has a custom native Identical() looser than full field equality.
	bool StructMayHaveLooseNativeIdentical(const UScriptStruct* Struct)
	{
		if ((Struct->StructFlags & STRUCT_IdenticalNative) != 0)
		{
			return true;
		}
		if (!IsAtomicNativeStruct(Struct))
		{
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (MayHaveLooseNativeIdentical(*It))
				{
					return true;
				}
			}
		}
		return false;
	}
	
	// FInstancedStruct/Container gets a per-instance check since its static flag over-distrusts them
	bool ElementIdenticalMayBeLoose(const UScriptStruct* ElementStruct, const FProperty* ElementProperty, const void* EditedPtr,
		const void* OriginalPtr)
	{
		if (ElementStruct == FInstancedStruct::StaticStruct())
		{
			const UScriptStruct* PayloadType = static_cast<const FInstancedStruct*>(EditedPtr)->GetScriptStruct();
			return PayloadType && PayloadType == static_cast<const FInstancedStruct*>(OriginalPtr)->GetScriptStruct() &&
				StructMayHaveLooseNativeIdentical(PayloadType);
		}
		if (ElementStruct == FInstancedStructContainer::StaticStruct())
		{
			const FInstancedStructContainer* EditedContainer = static_cast<const FInstancedStructContainer*>(EditedPtr);
			const FInstancedStructContainer* OriginalContainer = static_cast<const FInstancedStructContainer*>(OriginalPtr);
			if (EditedContainer->Num() != OriginalContainer->Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < EditedContainer->Num(); ++Index)
			{
				const UScriptStruct* PayloadType = (*EditedContainer)[Index].GetScriptStruct();
				if (PayloadType != (*OriginalContainer)[Index].GetScriptStruct())
				{
					return false;
				}
				if (PayloadType && StructMayHaveLooseNativeIdentical(PayloadType))
				{
					return true;
				}
			}
			return false;
		}
		return MayHaveLooseNativeIdentical(ElementProperty);
	}

	// Whether Field->Identical() could be backed by a loose custom native Identical()
	// directly or through a nested struct/array/set/map/optional.
	bool MayHaveLooseNativeIdentical(const FProperty* Field)
	{
		if (const FStructProperty* StructProp = CastField<FStructProperty>(Field))
		{
			return StructMayHaveLooseNativeIdentical(StructProp->Struct);
		}
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Field))
		{
			return MayHaveLooseNativeIdentical(OptionalProperty->GetValueProperty());
		}
		const FStructProperty* ElementOrKey;
		const FStructProperty* MapValue;
		GetContainerStructProperties(Field, ElementOrKey, MapValue);
		return (ElementOrKey && StructMayHaveLooseNativeIdentical(ElementOrKey->Struct)) ||
			(MapValue && StructMayHaveLooseNativeIdentical(MapValue->Struct));
	}

	struct FResolvedPathStep
	{
		FProperty* Property = nullptr;
		void* ContainerPtr = nullptr;
	};
	
	void ResolvePath(UObject* Object, const TArray<FName>& PropertyPath, TArray<FResolvedPathStep>& OutSteps)
	{
		OutSteps.Reset(PropertyPath.Num());
		if (Object && !PropertyPath.IsEmpty())
		{
			void* CurrentContainer = Object;
			if (const UStruct* CurrentStruct = Object->GetClass())
			{
				for (int32 Index = 0; Index < PropertyPath.Num(); ++Index)
				{
					// Falls back to redirectors and CustomFindProperty, so a renamed or 
					// Verse/Blueprint only discoverable property still resolves here
					FProperty* Property = PropertyAccessUtil::FindPropertyByName(PropertyPath[Index], CurrentStruct);
					if (!Property)
					{
						OutSteps.Reset();
						return;
					}
					OutSteps.Add(FResolvedPathStep{ .Property = Property, .ContainerPtr = CurrentContainer });
					
					if (Index == PropertyPath.Num() - 1) // Is the last, can early out here since there is no need to keep stepping through
					{
						break;
					}
					
					const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
					if (!StructProperty || StructProperty->ArrayDim > 1)
					{
						OutSteps.Reset();
						return;
					}
					CurrentContainer = StructProperty->ContainerPtrToValuePtr<void>(CurrentContainer);
					CurrentStruct = StructProperty->Struct;
				}
			}
		}
	}
	
	// Evaluates Text as math (e.g. "10+10") into a numeric property, like SNumericEntryBox does
	bool TryImportNumericExpression(const FProperty* Property, const FString& Text, const void* CurrentPtr, void* OutPtr)
	{
		const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property);
		if (!NumericProperty || NumericProperty->IsEnum() || FCString::IsNumeric(*Text.TrimStartAndEnd()))
		{
			return false;
		}
		const bool bUnsigned = Property->IsA<FByteProperty>() || Property->IsA<FUInt16Property>() ||
			Property->IsA<FUInt32Property>() || Property->IsA<FUInt64Property>();
		const double Existing = NumericProperty->IsFloatingPoint() ? NumericProperty->GetFloatingPointPropertyValue(CurrentPtr)
			: bUnsigned ? double(NumericProperty->GetUnsignedIntPropertyValue(CurrentPtr))
			: double(NumericProperty->GetSignedIntPropertyValue(CurrentPtr));

		static const FBasicMathExpressionEvaluator Evaluator;
		const TValueOrError<double, FExpressionError> Result = Evaluator.Evaluate(*Text, Existing);
		if (!Result.IsValid() || !FMath::IsFinite(Result.GetValue()))
		{
			return false;
		}
		if (NumericProperty->IsFloatingPoint())
		{
			NumericProperty->SetFloatingPointPropertyValue(OutPtr, Result.GetValue());
			return true;
		}

		// Saturate to the property's own range; a plain cast would wrap or be undefined
		const int32 Bits = Property->GetElementSize() * 8;
		const double Value = FMath::TruncToDouble(Result.GetValue());
		if (bUnsigned)
		{
			const uint64 Max = MAX_uint64 >> (64 - Bits);
			NumericProperty->SetIntPropertyValue(OutPtr, Value <= 0.0 ? uint64(0) : Value >= FMath::Pow(2.0, Bits) ? Max : uint64(Value));
		}
		else
		{
			const int64 Max = MAX_int64 >> (64 - Bits);
			const double Limit = FMath::Pow(2.0, Bits - 1);
			NumericProperty->SetIntPropertyValue(OutPtr, Value < -Limit ? -Max - 1 : Value >= Limit ? Max : int64(Value));
		}
		return true;
	}

	void ClampToMetaData(const FProperty* Property, const FProperty* ParentProperty, void* ValuePtr)
	{
		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property); NumericProperty && !NumericProperty->IsEnum())
		{
			FString MinString = Property->GetMetaData(ClampMinName).TrimStartAndEnd();
			FString MaxString = Property->GetMetaData(ClampMaxName).TrimStartAndEnd();
			if (MinString.IsEmpty() && ParentProperty)
			{
				MinString = ParentProperty->GetMetaData(ClampMinName).TrimStartAndEnd();
			}
			if (MaxString.IsEmpty() && ParentProperty)
			{
				MaxString = ParentProperty->GetMetaData(ClampMaxName).TrimStartAndEnd();
			}
			if (MinString.IsEmpty() && MaxString.IsEmpty())
			{
				return;
			}
			
			if (NumericProperty->IsFloatingPoint())
			{
				double Value = NumericProperty->GetFloatingPointPropertyValue(ValuePtr);
				Value = !MinString.IsEmpty() ? FMath::Max(Value, FCString::Atod(*MinString)) : Value;
				Value = !MaxString.IsEmpty() ? FMath::Min(Value, FCString::Atod(*MaxString)) : Value;
				NumericProperty->SetFloatingPointPropertyValue(ValuePtr, Value);
			}
			else if (NumericProperty->IsInteger())
			{
				if (Property->IsA<FUInt16Property>() || Property->IsA<FUInt32Property>() || Property->IsA<FUInt64Property>())
				{
					const uint64 OriginalValue = NumericProperty->GetUnsignedIntPropertyValue(ValuePtr);
					uint64 Value = OriginalValue;
					if (!MinString.IsEmpty())
					{
						Value = FMath::Max(Value, FCString::Strtoui64(*MinString, nullptr, 10));
					}
					if (!MaxString.IsEmpty())
					{
						Value = FMath::Min(Value, FCString::Strtoui64(*MaxString, nullptr, 10));
					}
					if (Value != OriginalValue)
					{
						NumericProperty->SetIntPropertyValue(ValuePtr, Value);
					}
				}
				else
				{
					const int64 OriginalValue = NumericProperty->GetSignedIntPropertyValue(ValuePtr);
					int64 Value = OriginalValue;
					if (!MinString.IsEmpty())
					{
						Value = FMath::Max(Value, FCString::Atoi64(*MinString));
					}
					if (!MaxString.IsEmpty())
					{
						Value = FMath::Min(Value, FCString::Atoi64(*MaxString));
					}
					if (Value != OriginalValue)
					{
						NumericProperty->SetIntPropertyValue(ValuePtr, Value);
					}
				}
			}
		}
	}
	
	//
	// TEXT PARSING - quote and parentheses-aware scanning of exported property text
	//

	// Checks whether we're still inside quotes after this character
	bool CharIsInQuotes(TCHAR Ch, bool& bEscaped)
	{
		if (bEscaped)
		{
			bEscaped = false;
			return true;
		}
		if (Ch == TEXT('\\'))
		{
			bEscaped = true;
			return true;
		}
		return Ch != TEXT('"');
	}

	// Index of the first occurrence of Target that's outside quotes and at paren depth 0
	int32 FindFirstChar(const FString& Text, TCHAR Target, int32 StartIndex = 0)
	{
		int32 Depth = 0;
		bool bInQuotes = false;
		bool bEscaped = false;
		for (int32 Index = StartIndex; Index < Text.Len(); ++Index)
		{
			const TCHAR Ch = Text[Index];
			if (bInQuotes)
			{
				bInQuotes = CharIsInQuotes(Ch, bEscaped);
				continue;
			}
			if (Ch == TEXT('"'))
			{
				bInQuotes = true;
				continue;
			}
			// Checked before depth updates, so searching for '(' or ')' itself can match
			if (Ch == Target && Depth == 0)
			{
				return Index;
			}
			if (Ch == TEXT('('))
			{
				++Depth;
			}
			else if (Ch == TEXT(')'))
			{
				--Depth;
			}
		}
		return INDEX_NONE;
	}

	// Splits Text on Delimiter, ignoring occurrences inside quotes or nested parens
	// Can't use FString::ParseIntoArray because we want it to ignore other characters
	void SplitText(const FString& Text, TCHAR Delimiter, TArray<FString>& OutParts)
	{
		int32 Start = 0;
		while (true)
		{
			const int32 DelimPos = FindFirstChar(Text, Delimiter, Start);
			if (DelimPos == INDEX_NONE)
			{
				OutParts.Add(Text.Mid(Start));
				break;
			}
			OutParts.Add(Text.Mid(Start, DelimPos - Start));
			Start = DelimPos + 1;
		}
	}

	// Trims Text and strips one outer "(...)" pair into OutInner
	bool TrimOuterParentheses(const FString& Text, FString& OutInner)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.Len() < 2 || Trimmed[0] != TEXT('(') || Trimmed[Trimmed.Len() - 1] != TEXT(')'))
		{
			return false;
		}
		OutInner = Trimmed.Mid(1, Trimmed.Len() - 2);
		return true;
	}

	// Counts a container's top-level comma-separated entries (or INDEX_NONE if unrecognizable)
	int32 CountTopLevelContainerEntries(const FString& ExportedText)
	{
		FString Inner;
		if (!TrimOuterParentheses(ExportedText, Inner))
		{
			return INDEX_NONE;
		}
		Inner.TrimStartAndEndInline();
		if (Inner.IsEmpty())
		{
			return 0;
		}
		TArray<FString> Entries;
		SplitText(Inner, TEXT(','), Entries);
		return Entries.Num();
	}

	//
	// REMANGLING - authored field names back to raw FNames before import
	//

	// FInstancedStruct's text is "<PathName>(Field=Value,...)" (or "None"/"()"). Resolves PathName to its
	// runtime payload type and reports where "(...)" begins via OutParenIndex; nullptr if unresolvable.
	UScriptStruct* ResolveInstancedStructPayloadType(const FString& Text, int32 PathNameStart, int32& OutParenIndex)
	{
		OutParenIndex = FindFirstChar(Text, TEXT('('), PathNameStart);
		if (OutParenIndex != INDEX_NONE)
		{
			FString PathName = Text.Mid(PathNameStart, OutParenIndex - PathNameStart).TrimStartAndEnd();
			if (!PathName.IsEmpty())
			{
				// Same core redirect resolution FInstancedStruct::ImportTextItem itself applies, so a submitted path
				// using an old, redirected struct name still resolves to the type the real importer would use
				const FCoreRedirectObjectName OldName(PathName);
				const FCoreRedirectObjectName NewName =
					FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Struct, OldName, ECoreRedirectMatchFlags::AllowPartialMatch);
				if (OldName != NewName)
				{
					PathName = NewName.ToString();
				}
				UScriptStruct* PayloadType = FindObject<UScriptStruct>(nullptr, *PathName);
				if (!PayloadType)
				{
					PayloadType = LoadObject<UScriptStruct>(nullptr, *PathName);
				}
				return PayloadType;
			}
		}
		return nullptr;
	}

	FString RemangleContainerAuthoredKeys(const FString& ExportedText, const FProperty* ContainerField, const UObject* Object);
	FString RemangleInstancedStructContainerEntries(const FString& Text, const UObject* Object);

	// Reverses the authored-name export and rewrites each struct-member key from
	// its authored Verse name back to its raw/reflected FName.
	FString RemangleAuthoredKeys(const FString& ExportedText, const UStruct* Struct, const UObject* Object)
	{
		FString Result;
		Result.Reserve(ExportedText.Len());

		TArray<const UStruct*> ScopeStack;
		const UStruct* PendingNestedStruct = Struct;
		const FProperty* PendingDelegateField = nullptr;

		bool bInQuotes = false;
		bool bEscaped = false;

		int32 Index = 0;
		while (Index < ExportedText.Len())
		{
			const TCHAR Ch = ExportedText[Index];

			if (bInQuotes)
			{
				Result.AppendChar(Ch);
				bInQuotes = CharIsInQuotes(Ch, bEscaped);
				++Index;
				continue;
			}
			if (Ch == TEXT('"'))
			{
				bInQuotes = true;
				Result.AppendChar(Ch);
				++Index;
				continue;
			}
			if (Ch == TEXT(')'))
			{
				if (!ScopeStack.IsEmpty())
				{
					ScopeStack.Pop();
				}
				Result.AppendChar(Ch);
				++Index;
				continue;
			}
			if (Ch == TEXT('(') && PendingDelegateField)
			{
				const int32 CloseParenIndex = FindFirstChar(ExportedText, TEXT(')'), Index + 1);
				const int32 SpanEnd = (CloseParenIndex != INDEX_NONE) ? CloseParenIndex + 1 : ExportedText.Len();
				const FString SubText = ExportedText.Mid(Index, SpanEnd - Index);
				Result += IsContainerProperty(PendingDelegateField)
					? RemangleContainerAuthoredKeys(SubText, PendingDelegateField, Object)
					: RemangleInstancedStructContainerEntries(SubText, Object);
				PendingDelegateField = nullptr;
				Index = SpanEnd;
				continue;
			}
			if (Ch == TEXT('(') || Ch == TEXT(','))
			{
				if (Ch == TEXT('('))
				{
					ScopeStack.Push(PendingNestedStruct);
					PendingNestedStruct = nullptr;
				}
				Result.AppendChar(Ch);

				int32 KeyStart = Index + 1;
				while (KeyStart < ExportedText.Len() && FChar::IsWhitespace(ExportedText[KeyStart]))
				{
					Result.AppendChar(ExportedText[KeyStart]);
					++KeyStart;
				}

				// An authored name can hold any punctuation ("Speed (%)"), so the key is everything up to the next
				// top-level '='. Reaching ',', an unbalanced ')' or a quote first means this is a value, not a key
				int32 EqualsPos = KeyStart;
				int32 KeyDepth = 0;
				while (EqualsPos < ExportedText.Len())
				{
					const TCHAR KeyCh = ExportedText[EqualsPos];
					if (KeyCh == TEXT('"') || (KeyDepth == 0 && (KeyCh == TEXT('=') || KeyCh == TEXT(','))))
					{
						break;
					}
					if (KeyCh == TEXT('('))
					{
						++KeyDepth;
					}
					else if (KeyCh == TEXT(')') && KeyDepth-- == 0)
					{
						break;
					}
					++EqualsPos;
				}
				const auto TrimKeyEnd = [&ExportedText, KeyStart](int32 End)
				{
					while (End > KeyStart && FChar::IsWhitespace(ExportedText[End - 1]))
					{
						--End;
					}
					return End;
				};
				int32 KeyEnd = TrimKeyEnd(EqualsPos);
				// keep a trailing '[Index]' out of the name
				if (KeyEnd > KeyStart && ExportedText[KeyEnd - 1] == TEXT(']'))
				{
					int32 BracketStart = KeyEnd - 2;
					while (BracketStart > KeyStart && FChar::IsDigit(ExportedText[BracketStart]))
					{
						--BracketStart;
					}
					if (BracketStart < KeyEnd - 2 && ExportedText[BracketStart] == TEXT('['))
					{
						KeyEnd = TrimKeyEnd(BracketStart);
					}
				}
				if (KeyEnd > KeyStart && EqualsPos < ExportedText.Len() && ExportedText[EqualsPos] == TEXT('='))
				{
					const FString Key = ExportedText.Mid(KeyStart, KeyEnd - KeyStart);
					const FName RawName = Verse::Names::VersePropToUEFName(Key);
					const UStruct* CurrentStruct = ScopeStack.IsEmpty() ? nullptr : ScopeStack.Top();
					const FProperty* Field = CurrentStruct ? FindFProperty<FProperty>(CurrentStruct, RawName) : nullptr;
					if (!Field && CurrentStruct)
					{
						// GetAuthoredName() can return DisplayName metadata rather than the mangled Verse name
						for (TFieldIterator<FProperty> FieldIt(CurrentStruct); FieldIt; ++FieldIt)
						{
							if (CurrentStruct->GetAuthoredNameForField(*FieldIt) == Key)
							{
								Field = *FieldIt;
								break;
							}
						}
					}
					Result.Append(Field ? Field->GetName() : Key);
					Result.Append(ExportedText.Mid(KeyEnd, EqualsPos - KeyEnd));
					Index = EqualsPos;

					// If this field's value is itself a nested struct, its '(' is next (whitespace allowed) and remember which struct it is
					int32 NestedValueStart = EqualsPos + 1;
					while (NestedValueStart < ExportedText.Len() && FChar::IsWhitespace(ExportedText[NestedValueStart]))
					{
						++NestedValueStart;
					}
					const bool bFieldEditable = Field && IsFieldEditable(Field, Object);
					const bool bNextCharIsParen = NestedValueStart < ExportedText.Len() && ExportedText[NestedValueStart] == TEXT('(');
					if (bFieldEditable && bNextCharIsParen && IsContainerProperty(Field))
					{
						PendingDelegateField = Field;
					}
					else if (const FStructProperty* FieldAsStruct = bFieldEditable ? CastField<FStructProperty>(Field) : nullptr; FieldAsStruct)
					{
						if (FieldAsStruct->Struct == FInstancedStructContainer::StaticStruct() && bNextCharIsParen)
						{
							PendingDelegateField = Field;
						}
						else if (bNextCharIsParen)
						{
							PendingNestedStruct = FieldAsStruct->Struct;
						}
						else if (FieldAsStruct->Struct == FInstancedStruct::StaticStruct())
						{
							int32 ParenIndex;
							if (UScriptStruct* PayloadType = ResolveInstancedStructPayloadType(ExportedText, NestedValueStart, ParenIndex))
							{
								PendingNestedStruct = PayloadType;
							}
						}
					}
					continue;
				}
				Index = KeyStart;
				continue;
			}

			Result.AppendChar(Ch);
			++Index;
		}
		return Result;
	}

	// Remangles one container entry's authored field names
	FString RemangleEntryAuthoredKeys(const FString& EntryText, const UStruct* StructType, const UObject* Object)
	{
		if (StructType == FInstancedStructContainer::StaticStruct())
		{
			return RemangleInstancedStructContainerEntries(EntryText, Object);
		}
		if (StructType == FInstancedStruct::StaticStruct())
		{
			int32 ParenIndex;
			if (UScriptStruct* PayloadType = ResolveInstancedStructPayloadType(EntryText, 0, ParenIndex))
			{
				return EntryText.Left(ParenIndex) + RemangleEntryAuthoredKeys(EntryText.Mid(ParenIndex), PayloadType, Object);
			}
			return EntryText;
		}
		return RemangleAuthoredKeys(EntryText, StructType, Object);
	}

	// FInstancedStructContainer's text is "(PathName1(...),PathName2(...),...)"
	FString RemangleInstancedStructContainerEntries(const FString& Text, const UObject* Object)
	{
		FString Inner;
		if (!TrimOuterParentheses(Text, Inner))
		{
			return Text;
		}
		TArray<FString> Entries;
		SplitText(Inner, TEXT(','), Entries);
		FString Result = TEXT("(");
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			if (Index > 0)
			{
				Result += TEXT(',');
			}
			Result += RemangleEntryAuthoredKeys(Entries[Index], FInstancedStruct::StaticStruct(), Object);
		}
		Result += TEXT(')');
		return Result;
	}

	FString RemangleContainerAuthoredKeys(const FString& ExportedText, const FProperty* ContainerField, const UObject* Object)
	{
		FString Inner;
		if (TrimOuterParentheses(ExportedText, Inner))
		{
			const FStructProperty* ElementOrKey;
			const FStructProperty* ValueStruct;
			GetContainerStructProperties(ContainerField, ElementOrKey, ValueStruct);
			const bool bIsMap = ContainerField->IsA<FMapProperty>();
			const FStructProperty* ElementStruct = bIsMap ? nullptr : ElementOrKey;
			const FStructProperty* KeyStruct = bIsMap ? ElementOrKey : nullptr;

			if (ElementStruct || KeyStruct || ValueStruct)
			{
				TArray<FString> Entries;
				SplitText(Inner, TEXT(','), Entries);
			
				FString Result = TEXT("(");
				for (int32 Index = 0; Index < Entries.Num(); ++Index)
				{
					if (Index > 0)
					{
						Result += TEXT(',');
					}
					if (ElementStruct)
					{
						Result += RemangleEntryAuthoredKeys(Entries[Index], ElementStruct->Struct, Object);
						continue;
					}
					// Map entries are each wrapped in their own (Key,Value) pair, matching FMapProperty's import/export format
					FString PairInner;
					TArray<FString> KeyValue;
					if (TrimOuterParentheses(Entries[Index], PairInner))
					{
						SplitText(PairInner, TEXT(','), KeyValue);
					}
					if (KeyValue.Num() != 2)
					{
						Result += Entries[Index];
						continue;
					}
					Result += TEXT('(');
					Result += KeyStruct ? RemangleEntryAuthoredKeys(KeyValue[0], KeyStruct->Struct, Object) : KeyValue[0];
					Result += TEXT(',');
					Result += ValueStruct ? RemangleEntryAuthoredKeys(KeyValue[1], ValueStruct->Struct, Object) : KeyValue[1];
					Result += TEXT(')');
				}
				Result += TEXT(')');
				return Result;
			}
		}
		return ExportedText;
	}

	//
	// DROPPED ENTRY DETECTION - map/set entries silently merged during import
	//

	bool HasDroppedMapLeafNestedContainerEntries(const FString& ValueToImport, const FMapProperty* MapProperty, const void* Scratch, UObject* Object);
	bool HasDroppedSetLeafNestedContainerEntries(const FString& ValueToImport, const FSetProperty* SetProperty, const void* Scratch, UObject* Object);
	bool ContainerFieldHasDroppedNestedEntries(const FProperty* ContainerField, const FString& ContainerText, const void* ContainerMemory,
		UObject* Object);
	bool PropertyHasDroppedNestedEntries(const FProperty* Property, const FString& Text, const void* Memory, UObject* Object);

	// Recursively checks every map/set field reachable through Struct's reflected layout against what actually
	// landed in StructMemory, catching a dropped entry even buried inside an edited struct.
	bool HasDroppedNestedContainerEntries(const FString& Text, const UStruct* Struct, const void* StructMemory, UObject* Object)
	{
		auto HasDroppedInPayload = [Object](const FString& PayloadText, const UScriptStruct* PayloadType, const void* PayloadMemory)
		{
			int32 ParenIndex;
			return PayloadType && HasInspectableFields(PayloadType) &&
				ResolveInstancedStructPayloadType(PayloadText, 0, ParenIndex) == PayloadType &&
				HasDroppedNestedContainerEntries(PayloadText.Mid(ParenIndex), PayloadType, PayloadMemory, Object);
		};
		if (Struct == FInstancedStruct::StaticStruct())
		{
			const FInstancedStruct* Instanced = static_cast<const FInstancedStruct*>(StructMemory);
			return HasDroppedInPayload(Text, Instanced->GetScriptStruct(), Instanced->GetMemory());
		}
		if (Struct == FInstancedStructContainer::StaticStruct())
		{
			// Positionally stable like an array, so entries zip by index
			const FInstancedStructContainer* Container = static_cast<const FInstancedStructContainer*>(StructMemory);
			FString ContainerInner;
			if (TrimOuterParentheses(Text, ContainerInner))
			{
				TArray<FString> ContainerEntries;
				SplitText(ContainerInner, TEXT(','), ContainerEntries);
				for (int32 Index = 0; Index < ContainerEntries.Num() && Index < Container->Num(); ++Index)
				{
					FConstStructView Item = (*Container)[Index];
					if (HasDroppedInPayload(ContainerEntries[Index], Item.GetScriptStruct(), Item.GetMemory()))
					{
						return true;
					}
				}
			}
			return false;
		}
		FString Inner;
		if (TrimOuterParentheses(Text, Inner))
		{
			TArray<FString> Entries;
			SplitText(Inner, TEXT(','), Entries);
			for (const FString& Entry : Entries)
			{
				const int32 EqualsPos = FindFirstChar(Entry, TEXT('='));
				if (EqualsPos == INDEX_NONE)
				{
					continue;
				}
				FString FieldName = Entry.Left(EqualsPos).TrimStartAndEnd();
				const int32 BracketPos = FieldName.Find(TEXT("["));
				if (BracketPos != INDEX_NONE)
				{
					continue;
				}
				const FProperty* Field = FindFProperty<FProperty>(Struct, FName(*FieldName));
				if (!Field)
				{
					continue;
				}
				if (PropertyHasDroppedNestedEntries(Field, Entry.Mid(EqualsPos + 1), 
					Field->ContainerPtrToValuePtr<void>(StructMemory), Object))
				{
					return true;
				}
			}
		}
		return false;
	}

	// Dispatches a container, struct or (set) optional value to the matching dropped-entry check.
	bool PropertyHasDroppedNestedEntries(const FProperty* Property, const FString& Text, const void* Memory, UObject* Object)
	{
		if (IsContainerProperty(Property))
		{
			return ContainerFieldHasDroppedNestedEntries(Property, Text, Memory, Object);
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			return HasInspectableFields(StructProperty->Struct) &&
				HasDroppedNestedContainerEntries(Text, StructProperty->Struct, Memory, Object);
		}
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			const void* ValuePtr = OptionalProperty->GetValuePointerForReadIfSet(Memory);
			FString Inner;
			return ValuePtr && TrimOuterParentheses(Text, Inner) &&
				PropertyHasDroppedNestedEntries(OptionalProperty->GetValueProperty(), Inner, ValuePtr, Object);
		}
		return false;
	}

	// Checks a Map/Set/Array field's submitted text for dropped entries
	bool ContainerFieldHasDroppedNestedEntries(const FProperty* ContainerField, const FString& ContainerText, 
		const void* ContainerMemory, UObject* Object)
	{
		const FMapProperty* MapProperty = CastField<FMapProperty>(ContainerField);
		const FSetProperty* SetProperty = CastField<FSetProperty>(ContainerField);
		if (MapProperty || SetProperty)
		{
			const int32 SubmittedCount = CountTopLevelContainerEntries(ContainerText);
			const int32 LandedCount = MapProperty ? FScriptMapHelper(MapProperty, ContainerMemory).Num()
				: FScriptSetHelper(SetProperty, ContainerMemory).Num();
			if (SubmittedCount != INDEX_NONE && SubmittedCount != LandedCount)
			{
				return true;
			}
			return MapProperty ? HasDroppedMapLeafNestedContainerEntries(ContainerText, MapProperty, ContainerMemory, Object)
				: HasDroppedSetLeafNestedContainerEntries(ContainerText, SetProperty, ContainerMemory, Object);
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ContainerField))
		{
			// Array entries are positionally stable after import (unlike map/set), so zipping by index is safe
			FString Inner;
			if (const FStructProperty* ArrayElementStruct = CastField<FStructProperty>(ArrayProperty->Inner);
				ArrayElementStruct && HasInspectableFields(ArrayElementStruct->Struct) && TrimOuterParentheses(ContainerText, Inner))
			{
				TArray<FString> SubmittedElements;
				SplitText(Inner, TEXT(','), SubmittedElements);
				FScriptArrayHelper ArrayHelper(ArrayProperty, ContainerMemory);
				for (int32 Index = 0; Index < SubmittedElements.Num() && Index < ArrayHelper.Num(); ++Index)
				{
					if (HasDroppedNestedContainerEntries(SubmittedElements[Index], ArrayElementStruct->Struct, 
						ArrayHelper.GetRawPtr(Index), Object))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	// Imports EntryText and returns its landed index in Scratch, or INDEX_NONE.
	int32 ImportAndFindLandedIndex(const FProperty* EntryProperty, const FString& EntryText, UObject* Object,
		TFunctionRef<int32(const void*)> FindLandedIndex)
	{
		void* TempValue = EntryProperty->AllocateAndInitializeValue();
		const FString TrimmedText = EntryText.TrimStartAndEnd();
		const TCHAR* ImportEnd = EntryProperty->ImportText_Direct(*TrimmedText, TempValue, Object, PPF_Delimited);
		const int32 LandedIndex = (ImportEnd && FString(ImportEnd).TrimStartAndEnd().IsEmpty()) ? FindLandedIndex(TempValue) : INDEX_NONE;
		EntryProperty->DestroyAndFreeValue(TempValue);
		return LandedIndex;
	}

	// Map/set leaves aren't positionally stable, so each entry is hash-matched to its landed counterpart
	bool HasDroppedMapLeafNestedContainerEntries(const FString& ValueToImport, const FMapProperty* MapProperty, 
		const void* Scratch, UObject* Object)
	{
		const FStructProperty* KeyStruct = CastField<FStructProperty>(MapProperty->KeyProp);
		const FStructProperty* ValueStruct = CastField<FStructProperty>(MapProperty->ValueProp);
		const bool bKeyCouldNest = KeyStruct && HasInspectableFields(KeyStruct->Struct);
		const bool bValueCouldNest = ValueStruct && HasInspectableFields(ValueStruct->Struct);
		FString Inner;
		if ((bKeyCouldNest || bValueCouldNest) && TrimOuterParentheses(ValueToImport, Inner))
		{
			TArray<FString> Entries;
			SplitText(Inner, TEXT(','), Entries);
			FScriptMapHelper ScratchHelper(MapProperty, Scratch);
			for (const FString& Entry : Entries)
			{
				FString PairInner;
				if (!TrimOuterParentheses(Entry, PairInner))
				{
					continue;
				}
				TArray<FString> KeyValue;
				SplitText(PairInner, TEXT(','), KeyValue);
				if (KeyValue.Num() != 2)
				{
					continue;
				}
				const int32 LandedIndex = ImportAndFindLandedIndex(MapProperty->KeyProp, KeyValue[0], Object,
					[&ScratchHelper](const void* TempKey) { return ScratchHelper.FindMapPairIndexFromHash(TempKey); });
				if (LandedIndex == INDEX_NONE)
				{
					continue;
				}
				if ((bKeyCouldNest && HasDroppedNestedContainerEntries(KeyValue[0], KeyStruct->Struct, 
					ScratchHelper.GetKeyPtr(LandedIndex), Object)) ||
					(bValueCouldNest && HasDroppedNestedContainerEntries(KeyValue[1], ValueStruct->Struct, 
						ScratchHelper.GetValuePtr(LandedIndex), Object)))
				{
					return true;
				}
			}
		}
		return false;
	}

	bool HasDroppedSetLeafNestedContainerEntries(const FString& ValueToImport, const FSetProperty* SetProperty, 
		const void* Scratch, UObject* Object)
	{
		const FStructProperty* ElementStruct = CastField<FStructProperty>(SetProperty->ElementProp);
		FString Inner;
		if (ElementStruct && HasInspectableFields(ElementStruct->Struct) && TrimOuterParentheses(ValueToImport, Inner))
		{
			TArray<FString> Entries;
			SplitText(Inner, TEXT(','), Entries);
			FScriptSetHelper ScratchHelper(SetProperty, Scratch);
			for (const FString& Entry : Entries)
			{
				const int32 LandedIndex = ImportAndFindLandedIndex(SetProperty->ElementProp, Entry, Object,
					[&ScratchHelper](const void* TempElement) { return ScratchHelper.FindElementIndexFromHash(TempElement); });
				if (LandedIndex != INDEX_NONE && HasDroppedNestedContainerEntries(Entry, ElementStruct->Struct, 
					ScratchHelper.GetElementPtr(LandedIndex), Object))
				{
					return true;
				}
			}
		}
		return false;
	}
	
	// Whether the property's own edit flags or CanEditChange forbid editing, 
	// independent of whether the value is editable as plain text
	bool IsEditingBlockedByFlags(const UObject* Object, TConstArrayView<FResolvedPathStep> Steps)
	{
		if (Steps.IsEmpty())
		{
			return true;
		}

		for (const FResolvedPathStep& Step : Steps)
		{
			const UStruct* FilterStruct = (&Step == &Steps[0] && Object) ? Object->GetClass() : Step.Property->GetOwnerStruct();
			if (!IsFieldEditable(Step.Property, Object) ||
				!FPropertyEditorPermissionList::Get().DoesPropertyPassFilter(FilterStruct, Step.Property->GetFName()))
			{
				return true;
			}
		}
		
		if (!Object)
		{
			return true;
		}

		// Some UObject types only override the chain version, and a nested property's editability can depend on its parent chain.
		FEditPropertyChain PropertyChain;
		for (const FResolvedPathStep& Step : Steps)
		{
			PropertyChain.AddTail(Step.Property);
		}
		PropertyChain.SetActivePropertyNode(Steps.Last().Property);
		PropertyChain.SetActiveMemberPropertyNode(Steps[0].Property);

		return !Object->CanEditChange(PropertyChain) || PropertyEditorPolicy::IsPropertyEditConst(PropertyChain, const_cast<UObject*>(Object));
	}

	bool IsReadOnly(const UObject* Object, TConstArrayView<FResolvedPathStep> Steps)
	{
		return Steps.IsEmpty() || IsEditingBlockedByFlags(Object, Steps) || !IsTextEditable(Steps.Last().Property);
	}

	//
	// EXPORT - property text with denied fields forced so they round-trip
	//

	void ExportStructForcingEditableFields(FString& Out, const UScriptStruct* Struct, const void* ValuePtr, UObject* Object, int32 PortFlags)
	{
		// Structs with their own native text round-trip can't be split into per-field editable/non-editable treatment
		if (IsAtomicNativeStruct(Struct))
		{
			Struct->ExportText(Out, ValuePtr, ValuePtr, Object, PortFlags, nullptr, true);
			return;
		}

		int32 Count = 0;
		FString FieldText;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FProperty* Field = *It;
			if (!Field->ShouldPort(PortFlags))
			{
				continue;
			}
			const bool bEditable = IsFieldEditable(Field, Object) && IsEditConditionMet(Field, Struct, ValuePtr);
			for (int32 Index = 0; Index < Field->ArrayDim; ++Index)
			{
				FieldText.Reset();
				bool bExported = true;
				const FStructProperty* NestedStructProperty = Field->ArrayDim == 1 ? CastField<FStructProperty>(Field) : nullptr;
				if (bEditable && NestedStructProperty)
				{
					ExportStructForcingEditableFields(FieldText, NestedStructProperty->Struct, Field->ContainerPtrToValuePtr<void>(ValuePtr),
						Object, PortFlags | PPF_Delimited);
				}
				else
				{
					bExported = Field->ExportText_InContainer(Index, FieldText, ValuePtr, ValuePtr, Object,
						(PortFlags & ~PPF_ExternalEditor) | PPF_Delimited, nullptr);
				}

				if (bExported)
				{
					Out += Count == 0 ? TEXT("(") : TEXT(",");
					++Count;
					Out += (PortFlags & PPF_ExternalEditor) != 0 ? Field->GetAuthoredName() : Field->GetName();
					if (Field->ArrayDim > 1)
					{
						Out += FString::Printf(TEXT("[%i]"), Index);
					}
					Out += TEXT('=');
					Out += FieldText;
				}
			}
		}
		Out += Count == 0 ? TEXT("()") : TEXT(")");
	}

	void ExportContainerForcingEditableFields(FString& Out, const FProperty* ContainerField, const void* ContainerPtr, 
		UObject* Object, int32 PortFlags)
	{
		const FStructProperty* ElementOrKey;
		const FStructProperty* MapValue;
		GetContainerStructProperties(ContainerField, ElementOrKey, MapValue);
		if (!ElementOrKey && !MapValue)
		{
			// RemangleContainerAuthoredKeys can't map authored names back for non-struct elements so default to raw text
			ContainerField->ExportTextItem_Direct(Out, ContainerPtr, nullptr, Object, PortFlags & ~PPF_ExternalEditor);
			return;
		}
		auto ExportEntry = [Object, PortFlags](const FProperty* EntryProperty, const void* EntryPtr)
		{
			FString EntryText;
			if (const FStructProperty* EntryStruct = CastField<FStructProperty>(EntryProperty))
			{
				ExportStructForcingEditableFields(EntryText, EntryStruct->Struct, EntryPtr, Object, PortFlags | PPF_Delimited);
			}
			else
			{
				EntryProperty->ExportTextItem_Direct(EntryText, EntryPtr, EntryPtr, Object, PPF_Delimited);
			}
			return EntryText;
		};
		TArray<FString> Entries;
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ContainerField))
		{
			FScriptArrayHelper Helper(ArrayProperty, ContainerPtr);
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				Entries.Add(ExportEntry(ArrayProperty->Inner, Helper.GetRawPtr(Index)));
			}
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(ContainerField))
		{
			FScriptSetHelper Helper(SetProperty, ContainerPtr);
			for (FScriptSetHelper::FIterator It = Helper.CreateIterator(); It; ++It)
			{
				Entries.Add(ExportEntry(SetProperty->ElementProp, Helper.GetElementPtr(It)));
			}
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(ContainerField))
		{
			FScriptMapHelper Helper(MapProperty, ContainerPtr);
			for (FScriptMapHelper::FIterator It = Helper.CreateIterator(); It; ++It)
			{
				Entries.Add(FString::Printf(TEXT("(%s,%s)"), *ExportEntry(MapProperty->KeyProp, Helper.GetKeyPtr(It)),
					*ExportEntry(MapProperty->ValueProp, Helper.GetValuePtr(It))));
			}
		}
		Out += TEXT("(") + FString::Join(Entries, TEXT(",")) + TEXT(")");
	}

	//
	// DENIED FIELD CHECKS
	//

	// Whether a container's element/key/value struct has any denied field (the container then matches as one unit)
	bool ContainerHasAnyDeniedElementField(const UObject* Object, const FProperty* Field, FFieldPath& ParentChain,
		const FTedsIsStructFieldWritable& IsFieldWritable);

	// Whether Struct has any denied field at all, at any nesting depth. When it doesn't, there is nothing
	// for a map key/set element match to protect, so the caller can skip matching entirely.
	bool StructHasAnyDeniedField(const UObject* Object, const UStruct* Struct, FFieldPath& ParentChain,
		const FTedsIsStructFieldWritable& IsFieldWritable, const void* InstanceMemory = nullptr)
	{
		const UScriptStruct* ScriptStruct = CastChecked<UScriptStruct>(Struct);
		if (ScriptStruct == FInstancedStruct::StaticStruct())
		{
			if (InstanceMemory)
			{
				// Recurse into the real payload so a nested FInstancedStructContainer isn't mistaken for atomic
				const FInstancedStruct* Instanced = static_cast<const FInstancedStruct*>(InstanceMemory);
				const UScriptStruct* PayloadType = Instanced->GetScriptStruct();
				if (!PayloadType)
				{
					return false;
				}
				return StructHasAnyDeniedField(Object, PayloadType, ParentChain, IsFieldWritable, Instanced->GetMemory());
			}
			return true;
		}
		if (ScriptStruct == FInstancedStructContainer::StaticStruct())
		{
			return true;
		}
		if (IsAtomicNativeStruct(ScriptStruct))
		{
			return false;
		}
		if ((ScriptStruct->StructFlags & STRUCT_CanEditChange) != 0 || !ParentChain.Gates.IsEmpty())
		{
			return true;
		}
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FProperty* Field = *It;
			// No instance memory here, so an EditCondition is assumed possibly unmet (same as STRUCT_CanEditChange above)
			bool bFieldDenied = IsFieldDeniedByType(Object, Struct, Field, ParentChain.Properties, IsFieldWritable) ||
				Field->HasMetaData(TEXT("EditCondition"));
			if (!bFieldDenied && Object)
			{
				FEditPropertyChain FieldChain;
				BuildEditPropertyChain(FieldChain, ParentChain.Properties, Field);
				bFieldDenied = !Object->CanEditChange(FieldChain) ||
					PropertyEditorPolicy::IsPropertyEditConst(FieldChain, const_cast<UObject*>(Object));
			}
			if (bFieldDenied)
			{
				return true;
			}
			// An optional is judged by what it wraps, with the optional itself kept on the chain
			const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Field);
			const FProperty* ValueProperty = OptionalProperty ? OptionalProperty->GetValueProperty() : Field;
			if (const FStructProperty* ValueAsStruct = CastField<FStructProperty>(ValueProperty))
			{
				if (ValueAsStruct->Struct == FInstancedStruct::StaticStruct() || ValueAsStruct->Struct == FInstancedStructContainer::StaticStruct())
				{
					return true;
				}
				if (!IsAtomicNativeStruct(ValueAsStruct->Struct))
				{
					ParentChain.Properties.Add(Field);
					const bool bHasDenied = StructHasAnyDeniedField(Object, ValueAsStruct->Struct, ParentChain, IsFieldWritable);
					ParentChain.Properties.Pop();
					if (bHasDenied)
					{
						return true;
					}
				}
			}
			else if (IsContainerProperty(ValueProperty))
			{
				if (OptionalProperty)
				{
					ParentChain.Properties.Add(Field);
				}
				const bool bHasDenied = ContainerHasAnyDeniedElementField(Object, ValueProperty, ParentChain, IsFieldWritable);
				if (OptionalProperty)
				{
					ParentChain.Properties.Pop();
				}
				if (bHasDenied)
				{
					return true;
				}
			}
		}
		return false;
	}

	bool ContainerHasAnyDeniedElementField(const UObject* Object, const FProperty* Field, FFieldPath& ParentChain,
		const FTedsIsStructFieldWritable& IsFieldWritable)
	{
		ParentChain.Properties.Add(Field);
		ON_SCOPE_EXIT
		{
			ParentChain.Properties.Pop();
		};
		const FStructProperty* ElementOrKey;
		const FStructProperty* MapValue;
		GetContainerStructProperties(Field, ElementOrKey, MapValue);
		return (ElementOrKey && StructHasAnyDeniedField(Object, ElementOrKey->Struct, ParentChain, IsFieldWritable)) ||
			(MapValue && StructHasAnyDeniedField(Object, MapValue->Struct, ParentChain, IsFieldWritable));
	}
	
	bool StructFieldsMatch(const UObject* Object, const UStruct* Struct, const void* A, const void* B,
		FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable, bool bMatchDenied)
	{
		if (Struct == FInstancedStructContainer::StaticStruct())
		{
			const FInstancedStructContainer* ContainerA = static_cast<const FInstancedStructContainer*>(A);
			const FInstancedStructContainer* ContainerB = static_cast<const FInstancedStructContainer*>(B);
			if (ContainerA->Num() != ContainerB->Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < ContainerA->Num(); ++Index)
			{
				FConstStructView ItemA = (*ContainerA)[Index];
				FConstStructView ItemB = (*ContainerB)[Index];
				const UScriptStruct* PayloadType = ItemA.GetScriptStruct();
				if (PayloadType != ItemB.GetScriptStruct())
				{
					return false;
				}
				if (!PayloadType)
				{
					continue;
				}
				if (!HasInspectableFields(PayloadType))
				{
					if (!(bMatchDenied || PayloadType->CompareScriptStruct(ItemA.GetMemory(), ItemB.GetMemory(), 0)))
					{
						return false;
					}
					continue;
				}
				if (!StructFieldsMatch(Object, PayloadType, ItemA.GetMemory(), ItemB.GetMemory(), ParentChain, IsFieldWritable, bMatchDenied))
				{
					return false;
				}
			}
			return true;
		}
		if (Struct == FInstancedStruct::StaticStruct())
		{
			const FInstancedStruct* InstancedA = static_cast<const FInstancedStruct*>(A);
			const FInstancedStruct* InstancedB = static_cast<const FInstancedStruct*>(B);
			const UScriptStruct* PayloadType = InstancedA->GetScriptStruct();
			if (PayloadType != InstancedB->GetScriptStruct())
			{
				return false;
			}
			if (!PayloadType)
			{
				return true;
			}
			if (!HasInspectableFields(PayloadType))
			{
				return PayloadType->CompareScriptStruct(InstancedA->GetMemory(), InstancedB->GetMemory(), 0);
			}
			return StructFieldsMatch(Object, PayloadType, InstancedA->GetMemory(), InstancedB->GetMemory(),
				ParentChain, IsFieldWritable, bMatchDenied);
		}
		const UScriptStruct* MatchScriptStruct = CastChecked<UScriptStruct>(Struct);
		const UScriptStruct::ICppStructOps* MatchStructOps =
			(MatchScriptStruct->StructFlags & STRUCT_CanEditChange) ? MatchScriptStruct->GetCppStructOps() : nullptr;
		if (MatchStructOps)
		{
			ParentChain.Gates.Add({ MatchStructOps, B });
		}
		ON_SCOPE_EXIT
		{
			if (MatchStructOps)
			{
				ParentChain.Gates.Pop();
			}
		};
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FProperty* Field = *It;
			if (!Field->ShouldPort(PPF_None))
			{
				continue;
			}
			const bool bFieldDenied = IsFieldDenied(Object, Struct, MatchStructOps, Field, ParentChain, B, IsFieldWritable);
			const FOptionalProperty* FieldAsOptional = CastField<FOptionalProperty>(Field);
			const FProperty* ContainerField = FieldAsOptional ? FieldAsOptional->GetValueProperty() : Field;
			const bool bEffectivelyDenied = bFieldDenied || (IsContainerProperty(ContainerField) && 
				ContainerHasAnyDeniedElementField(Object, ContainerField, ParentChain, IsFieldWritable));
			for (int32 Index = 0; Index < Field->ArrayDim; ++Index)
			{
				const void* AFieldPtr = Field->ContainerPtrToValuePtr<void>(A, Index);
				const void* BFieldPtr = Field->ContainerPtrToValuePtr<void>(B, Index);
				const FStructProperty* InnerStructProperty = CastField<FStructProperty>(Field);
				const void* AInner = AFieldPtr;
				const void* BInner = BFieldPtr;
				if (FieldAsOptional)
				{
					AInner = FieldAsOptional->GetValuePointerForReadIfSet(AFieldPtr);
					BInner = FieldAsOptional->GetValuePointerForReadIfSet(BFieldPtr);
					InnerStructProperty = AInner && BInner ? CastField<FStructProperty>(FieldAsOptional->GetValueProperty()) : nullptr;
				}
				const UScriptStruct* InnerStruct = !bFieldDenied && InnerStructProperty ? InnerStructProperty->Struct.Get() : nullptr;
				if (InnerStruct == FInstancedStruct::StaticStruct())
				{
					const FInstancedStruct* InstancedA = static_cast<const FInstancedStruct*>(AInner);
					const FInstancedStruct* InstancedB = static_cast<const FInstancedStruct*>(BInner);
					const UScriptStruct* PayloadType = InstancedA->GetScriptStruct();
					bool bMatch;
					if (!PayloadType || PayloadType != InstancedB->GetScriptStruct())
					{
						bMatch = bMatchDenied || Field->Identical(AFieldPtr, BFieldPtr);
					}
					else if (!HasInspectableFields(PayloadType))
					{
						bMatch = bMatchDenied || PayloadType->CompareScriptStruct(InstancedA->GetMemory(), InstancedB->GetMemory(), 0);
					}
					else
					{
						ParentChain.Properties.Add(Field);
						bMatch = StructFieldsMatch(Object, PayloadType, InstancedA->GetMemory(), InstancedB->GetMemory(),
							ParentChain, IsFieldWritable, bMatchDenied);
						ParentChain.Properties.Pop();
					}
					if (!bMatch)
					{
						return false;
					}
				}
				else if (InnerStruct && HasInspectableFields(InnerStruct))
				{
					ParentChain.Properties.Add(Field);
					const bool bMatch = StructFieldsMatch(Object, InnerStruct, AInner, BInner, ParentChain, IsFieldWritable, bMatchDenied);
					ParentChain.Properties.Pop();
					if (!bMatch)
					{
						return false;
					}
				}
				else if (bEffectivelyDenied == bMatchDenied &&
					(MayHaveLooseNativeIdentical(Field) || !Field->Identical(AFieldPtr, BFieldPtr)))
				{
					return false;
				}
			}
		}
		return true;
	}

	// REVERT - restore denied fields in edited values from originals or defaults

	// True if anything was reverted
	bool RevertDisallowedContainerElementFields(const UObject* Object, const FProperty* ContainerField, void* EditedContainerPtr,
		const void* OriginalContainerPtr, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable,
		bool bIsNewEntry, bool* bOutRejected);

	// True if anything was reverted
	bool RevertDisallowedStructFields(const UObject* Object, const UStruct* Struct, void* EditedStructPtr, const void* OriginalStructPtr,
		FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable, bool bIsNewEntry,
		bool* bOutRejected);

	// Resolved: reverted against a match, or defaulted as new
	// Unmatched: protectable but unresolved alone
	// Ambiguous: cannot be resolved, conflicting evidence
	enum class EMatchResult : uint8 { Resolved, Unmatched, Ambiguous };

	// Whether any two valid entries among [0, MaxIndex) are Identical
	bool HasDuplicateEntries(const FProperty* ElementProperty, int32 MaxIndex, TFunctionRef<bool(int32)> IsValidIndex,
		TFunctionRef<const void*(int32)> GetPtr)
	{
		TMultiMap<uint32, int32> SeenByHash;
		SeenByHash.Reserve(MaxIndex);
		for (int32 Index = 0; Index < MaxIndex; ++Index)
		{
			if (!IsValidIndex(Index))
			{
				continue;
			}
			const void* Ptr = GetPtr(Index);
			const uint32 Hash = ElementProperty->GetValueTypeHash(Ptr);
			TArray<int32, TInlineAllocator<4>> ExistingIndices;
			SeenByHash.MultiFind(Hash, ExistingIndices);
			for (int32 ExistingIndex : ExistingIndices)
			{
				if (ElementProperty->Identical(Ptr, GetPtr(ExistingIndex)))
				{
					return true;
				}
			}
			SeenByHash.Add(Hash, Index);
		}
		return false;
	}

	// Rehash() doesn't deduplicate, so check whether reverting/defaulting made two entries collide
	template <typename FHelperType>
	bool RehashHasDuplicates(FHelperType& Helper, const FProperty* EntryProperty, TFunctionRef<const void*(int32)> GetPtr)
	{
		Helper.Rehash();
		return HasDuplicateEntries(EntryProperty, Helper.GetMaxIndex(),
			[&Helper](int32 Index) { return Helper.IsValidIndex(Index); }, GetPtr);
	}

	bool InvokeVerseDefaultFactories(const UStruct& Struct, void* Value)
	{
		for (TFieldIterator<FStructProperty> It(&Struct); It; ++It)
		{
			for (int32 Index = 0; Index < It->ArrayDim; ++Index)
			{
				if (!InvokeVerseDefaultFactories(*It->Struct, It->ContainerPtrToValuePtr<void>(Value, Index)))
				{
					return false;
				}
			}
		}
		const UVerseStruct* VerseStruct = Cast<UVerseStruct>(&Struct);
		return !VerseStruct || VerseStruct->InvokeDefaultFactoryFunction(static_cast<uint8*>(Value));
	}

	// Reverts denied fields in EditedPtr against a fresh default instance of Struct, for when there's no
	// original entry to compare against
	void RevertStructFieldsToDefault(const UObject* Object, const UStruct* Struct, void* EditedPtr,
		FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable, bool* bOutRejected)
	{
		FStructOnScope DefaultInstance(Struct);
		{
			UObject* Outer = const_cast<UObject*>(Object);
			const Verse::FInstantiationScope InstantiationScope(
				{ 
					.Outer = Outer, 
					.Flags = Outer ? Outer->GetMaskedFlags(RF_PropagateToSubObjects) : RF_NoFlags 
				});
			if (!InvokeVerseDefaultFactories(*Struct, DefaultInstance.GetStructMemory()) && bOutRejected)
			{
				*bOutRejected = true;
				return;
			}
		}
		RevertDisallowedStructFields(Object, Struct, EditedPtr, DefaultInstance.GetStructMemory(), 
			ParentChain, IsFieldWritable, /*bIsNewEntry=*/true, bOutRejected);
	}

	void DefaultNewContainerElements(const UObject* Object, const FProperty* ContainerField, void* EditedContainerPtr,
		FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable, bool* bOutRejected)
	{
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ContainerField))
		{
			if (const FStructProperty* ElementStruct = CastField<FStructProperty>(ArrayProperty->Inner))
			{
				FScriptArrayHelper Helper(ArrayProperty, EditedContainerPtr);
				ParentChain.Properties.Add(ContainerField);
				for (int32 Index = 0; Index < Helper.Num(); ++Index)
				{
					RevertStructFieldsToDefault(Object, ElementStruct->Struct, Helper.GetRawPtr(Index), 
						ParentChain, IsFieldWritable, bOutRejected);
				}
				ParentChain.Properties.Pop();
			}
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(ContainerField))
		{
			if (const FStructProperty* ElementStruct = CastField<FStructProperty>(SetProperty->ElementProp))
			{
				FScriptSetHelper Helper(SetProperty, EditedContainerPtr);
				ParentChain.Properties.Add(ContainerField);
				bool bAnyDefaulted = false;
				for (FScriptSetHelper::FIterator It = Helper.CreateIterator(); It; ++It)
				{
					RevertStructFieldsToDefault(Object, ElementStruct->Struct, Helper.GetElementPtr(It), 
						ParentChain, IsFieldWritable, bOutRejected);
					bAnyDefaulted = true;
				}
				ParentChain.Properties.Pop();
				if (bAnyDefaulted && RehashHasDuplicates(Helper, SetProperty->ElementProp,
					[&Helper](int32 Index) { return static_cast<const void*>(Helper.GetElementPtr(Index)); }) && bOutRejected)
				{
					*bOutRejected = true;
				}
			}
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(ContainerField))
		{
			const FStructProperty* KeyStruct = CastField<FStructProperty>(MapProperty->KeyProp);
			const FStructProperty* ValueStruct = CastField<FStructProperty>(MapProperty->ValueProp);
			if (KeyStruct || ValueStruct)
			{
				FScriptMapHelper Helper(MapProperty, EditedContainerPtr);
				ParentChain.Properties.Add(ContainerField);
				bool bAnyDefaulted = false;
				for (FScriptMapHelper::FIterator It = Helper.CreateIterator(); It; ++It)
				{
					if (KeyStruct)
					{
						RevertStructFieldsToDefault(Object, KeyStruct->Struct, Helper.GetKeyPtr(It), 
							ParentChain, IsFieldWritable, bOutRejected);
						bAnyDefaulted = true;
					}
					if (ValueStruct)
					{
						RevertStructFieldsToDefault(Object, ValueStruct->Struct, Helper.GetValuePtr(It), 
							ParentChain, IsFieldWritable, bOutRejected);
					}
				}
				ParentChain.Properties.Pop();
				if (bAnyDefaulted && RehashHasDuplicates(Helper, MapProperty->KeyProp,
					[&Helper](int32 Index) { return static_cast<const void*>(Helper.GetKeyPtr(Index)); }) && bOutRejected)
				{
					*bOutRejected = true;
				}
			}
		}
	}

	// Reverts the protected content of a struct, container or optional value
	bool RevertPropertyValue(const UObject* Object, const FProperty* Property, void* EditedPtr, const void* OriginalPtr,
		FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable, bool bIsNewEntry,
		bool* bOutRejected)
	{
		if (IsContainerProperty(Property))
		{
			return RevertDisallowedContainerElementFields(Object, Property, EditedPtr, OriginalPtr, ParentChain,
				IsFieldWritable, bIsNewEntry, bOutRejected);
		}
		const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property);
		const FProperty* ValueProperty = OptionalProperty ? OptionalProperty->GetValueProperty() : Property;
		const FStructProperty* ValueAsStruct = CastField<FStructProperty>(ValueProperty);
		if (!ValueAsStruct && !(OptionalProperty && IsContainerProperty(ValueProperty)))
		{
			return false;
		}
		void* EditedValuePtr = OptionalProperty ? OptionalProperty->GetValuePointerForReplaceIfSet(EditedPtr) : EditedPtr;
		if (!EditedValuePtr)
		{
			return false;
		}
		const void* OriginalValuePtr = OptionalProperty ? OptionalProperty->GetValuePointerForReadIfSet(OriginalPtr) : OriginalPtr;
		bool bChanged = true;
		ParentChain.Properties.Add(Property);
		if (ValueAsStruct && OriginalValuePtr)
		{
			bChanged = RevertDisallowedStructFields(Object, ValueAsStruct->Struct, EditedValuePtr, OriginalValuePtr, ParentChain, IsFieldWritable,
				bIsNewEntry, bOutRejected);
		}
		else if (ValueAsStruct)
		{
			RevertStructFieldsToDefault(Object, ValueAsStruct->Struct, EditedValuePtr, ParentChain, IsFieldWritable, bOutRejected);
		}
		else if (OriginalValuePtr)
		{
			bChanged = RevertDisallowedContainerElementFields(Object, ValueProperty, EditedValuePtr, OriginalValuePtr, ParentChain,
				IsFieldWritable, bIsNewEntry, bOutRejected);
		}
		else
		{
			DefaultNewContainerElements(Object, ValueProperty, EditedValuePtr, ParentChain, IsFieldWritable, bOutRejected);
		}
		ParentChain.Properties.Pop();
		return bChanged;
	}

	// Matches EditedPtr against every unclaimed original on denied fields and on editable fields independently
	struct FTierMatchInfo
	{
		int32 DeniedMatchIndex = INDEX_NONE;
		bool bDeniedUnique = false;
		int32 EditableMatchIndex = INDEX_NONE;
		bool bEditableUnique = false;
	};

	FTierMatchInfo ComputeTierMatches(const UObject* Object, const UStruct* ElementStruct, const void* EditedPtr,
		int32 OriginalMaxIndex, TFunctionRef<bool(int32)> IsValidOriginalIndex, TFunctionRef<const void*(int32)> GetOriginalPtr,
		const TSet<int32>& OriginalIndices, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable)
	{
		FTierMatchInfo Info;
		bool bDeniedAmbiguous = false;
		bool bEditableAmbiguous = false;
		for (int32 OriginalIndex = 0; OriginalIndex < OriginalMaxIndex; ++OriginalIndex)
		{
			if (!IsValidOriginalIndex(OriginalIndex) || OriginalIndices.Contains(OriginalIndex))
			{
				continue;
			}
			const void* OriginalPtr = GetOriginalPtr(OriginalIndex);
			if (StructFieldsMatch(Object, ElementStruct, EditedPtr, OriginalPtr, ParentChain, IsFieldWritable, true))
			{
				bDeniedAmbiguous |= (Info.DeniedMatchIndex != INDEX_NONE);
				Info.DeniedMatchIndex = OriginalIndex;
			}
			if (StructFieldsMatch(Object, ElementStruct, EditedPtr, OriginalPtr, ParentChain, IsFieldWritable, false))
			{
				bEditableAmbiguous |= (Info.EditableMatchIndex != INDEX_NONE);
				Info.EditableMatchIndex = OriginalIndex;
			}
		}
		Info.bDeniedUnique = Info.DeniedMatchIndex != INDEX_NONE && !bDeniedAmbiguous;
		Info.bEditableUnique = Info.EditableMatchIndex != INDEX_NONE && !bEditableAmbiguous;
		return Info;
	}

	// Claims a candidate both tiers uniquely agree on; run first so a coincidental single-tier match can't pre-empt it
	bool TryResolveStrongMatch(const UObject* Object, const UStruct* ElementStruct, void* EditedPtr,
		int32 OriginalMaxIndex, TFunctionRef<bool(int32)> IsValidOriginalIndex, TFunctionRef<const void*(int32)> GetOriginalPtr,
		TSet<int32>& OriginalIndices, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable,
		int32& OutMatchedIndex, bool bIsNewEntry, bool* bOutRejected)
	{
		OutMatchedIndex = INDEX_NONE;
		if (StructHasAnyDeniedField(Object, ElementStruct, ParentChain, IsFieldWritable, EditedPtr))
		{
			const FTierMatchInfo Info = ComputeTierMatches(Object, ElementStruct, EditedPtr, OriginalMaxIndex, 
				IsValidOriginalIndex, GetOriginalPtr, OriginalIndices, ParentChain, IsFieldWritable);
			if (Info.bDeniedUnique && Info.bEditableUnique && Info.DeniedMatchIndex == Info.EditableMatchIndex)
			{
				OriginalIndices.Add(Info.DeniedMatchIndex);
				RevertDisallowedStructFields(Object, ElementStruct, EditedPtr, GetOriginalPtr(Info.DeniedMatchIndex), 
					ParentChain, IsFieldWritable, bIsNewEntry, bOutRejected);
				OutMatchedIndex = Info.DeniedMatchIndex;
				return true;
			}
		}
		return false;
	}

	// Trusts a unique match from either tier; disagreeing unique matches are Ambiguous
	EMatchResult RevertMatchedElement(const UObject* Object, const UStruct* ElementStruct, void* EditedPtr,
		int32 OriginalMaxIndex, TFunctionRef<bool(int32)> IsValidOriginalIndex, TFunctionRef<const void*(int32)> GetOriginalPtr,
		TSet<int32>& OriginalIndices, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable,
		int32& OutMatchedIndex, bool bIsNewEntry, bool* bOutRejected)
	{
		int32 MatchIndex = INDEX_NONE;
		const bool bHasAnyDeniedField = StructHasAnyDeniedField(Object, ElementStruct, ParentChain, IsFieldWritable, EditedPtr);
		if (bHasAnyDeniedField)
		{
			const FTierMatchInfo Info = ComputeTierMatches(Object, ElementStruct, EditedPtr, OriginalMaxIndex, IsValidOriginalIndex,
				GetOriginalPtr, OriginalIndices, ParentChain, IsFieldWritable);
			if (Info.bEditableUnique && Info.bDeniedUnique && Info.EditableMatchIndex != Info.DeniedMatchIndex && !bIsNewEntry)
			{
				// Each signal uniquely points to a different entry, not safe to guess
				OutMatchedIndex = INDEX_NONE;
				return EMatchResult::Ambiguous;
			}
			if (Info.bEditableUnique)
			{
				MatchIndex = Info.EditableMatchIndex;
			}
			else if (Info.bDeniedUnique)
			{
				MatchIndex = Info.DeniedMatchIndex;
			}
		}
		if (MatchIndex == INDEX_NONE)
		{
			OutMatchedIndex = INDEX_NONE;
			if (bHasAnyDeniedField)
			{
				return EMatchResult::Unmatched;
			}
			RevertStructFieldsToDefault(Object, ElementStruct, EditedPtr, ParentChain, IsFieldWritable, bOutRejected);
			return EMatchResult::Resolved;
		}
		OriginalIndices.Add(MatchIndex);
		RevertDisallowedStructFields(Object, ElementStruct, EditedPtr, GetOriginalPtr(MatchIndex), 
			ParentChain, IsFieldWritable, bIsNewEntry, bOutRejected);
		OutMatchedIndex = MatchIndex;
		return EMatchResult::Resolved;
	}

	// Resolves deferred Unmatched entries against the settled unclaimed count
	bool ResolveUnmatchedElements(const UObject* Object, const UStruct* ElementStruct, const TArray<void*>& UnmatchedPtrs,
		int32 OriginalMaxIndex, TFunctionRef<bool(int32)> IsValidOriginalIndex, TFunctionRef<const void*(int32)> GetOriginalPtr,
		TSet<int32>& OriginalIndices, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable,
		bool& bOutFailedClosed, int32* OutSolePairedIndex, bool bIsNewEntry, bool* bOutRejected)
	{
		if (UnmatchedPtrs.IsEmpty())
		{
			return false;
		}
		TArray<int32> RemainingIndices;
		for (int32 Index = 0; Index < OriginalMaxIndex; ++Index)
		{
			if (IsValidOriginalIndex(Index) && !OriginalIndices.Contains(Index))
			{
				RemainingIndices.Add(Index);
			}
		}
		const bool bPairInOrder = RemainingIndices.Num() == UnmatchedPtrs.Num() && (RemainingIndices.Num() == 1 ||
			(!OutSolePairedIndex && Algo::AllOf(UnmatchedPtrs, [&](const void* EditedPtr)
			{
				return Algo::AllOf(RemainingIndices, [&](int32 OriginalIndex)
				{
					return StructFieldsMatch(Object, ElementStruct, EditedPtr, GetOriginalPtr(OriginalIndex), 
						ParentChain, IsFieldWritable, true);
				});
			})));
		if (!RemainingIndices.IsEmpty() && !bPairInOrder && !bIsNewEntry)
		{
			bOutFailedClosed = true;
			return false;
		}
		if (bPairInOrder)
		{
			for (int32 Index = 0; Index < UnmatchedPtrs.Num(); ++Index)
			{
				OriginalIndices.Add(RemainingIndices[Index]);
				RevertDisallowedStructFields(Object, ElementStruct, UnmatchedPtrs[Index], GetOriginalPtr(RemainingIndices[Index]), 
					ParentChain, IsFieldWritable, bIsNewEntry, bOutRejected);
			}
			if (OutSolePairedIndex)
			{
				*OutSolePairedIndex = RemainingIndices[0];
			}
			return true;
		}
		for (void* Ptr : UnmatchedPtrs)
		{
			RevertStructFieldsToDefault(Object, ElementStruct, Ptr, ParentChain, IsFieldWritable, bOutRejected);
		}
		return true;
	}

	bool ResolveRemainingContainerElements(const UObject* Object, const UStruct* ElementStruct, const TArray<void*>& UnmatchedEditedPtrs,
		int32 OriginalMaxIndex, TFunctionRef<bool(int32)> IsValidOriginalIndex, TFunctionRef<const void*(int32)> GetOriginalPtr,
		TSet<int32>& OriginalIndices, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable,
		bool bIsNewEntry, bool& bFailedClosed)
	{
		bool bChanged = false;
		TArray<void*> StillUnmatchedPtrs;
		for (void* EditedPtr : UnmatchedEditedPtrs)
		{
			int32 StrongMatchIndex = INDEX_NONE;
			if (TryResolveStrongMatch(Object, ElementStruct, EditedPtr, OriginalMaxIndex, IsValidOriginalIndex, GetOriginalPtr,
				OriginalIndices, ParentChain, IsFieldWritable, StrongMatchIndex, bIsNewEntry, &bFailedClosed))
			{
				bChanged = true;
			}
			else
			{
				StillUnmatchedPtrs.Add(EditedPtr);
			}
		}
		TArray<void*> UnmatchedPtrs;
		for (void* EditedPtr : StillUnmatchedPtrs)
		{
			int32 MatchedIndex = INDEX_NONE;
			const EMatchResult Result = RevertMatchedElement(Object, ElementStruct, EditedPtr, OriginalMaxIndex, IsValidOriginalIndex, GetOriginalPtr,
				OriginalIndices, ParentChain, IsFieldWritable, MatchedIndex, bIsNewEntry, &bFailedClosed);
			if (Result == EMatchResult::Ambiguous)
			{
				bFailedClosed = true;
				break;
			}
			if (Result == EMatchResult::Unmatched)
			{
				UnmatchedPtrs.Add(EditedPtr);
				continue;
			}
			bChanged = true;
		}
		if (!bFailedClosed && ResolveUnmatchedElements(Object, ElementStruct, UnmatchedPtrs, OriginalMaxIndex, IsValidOriginalIndex, GetOriginalPtr,
			OriginalIndices, ParentChain, IsFieldWritable, bFailedClosed, nullptr, bIsNewEntry, &bFailedClosed))
		{
			bChanged = true;
		}
		return bChanged;
	}

	bool RevertDisallowedStructFields(const UObject* Object, const UStruct* Struct, void* EditedStructPtr, const void* OriginalStructPtr,
		FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable, bool bIsNewEntry,
		bool* bOutRejected)
	{
		if (!Struct)
		{
			return false;
		}
		const UScriptStruct* ScriptStruct = CastChecked<UScriptStruct>(Struct);
		if (ScriptStruct == FInstancedStruct::StaticStruct())
		{
			// Unlike other natively-imported structs, the payload is real protectable content so recurse into it
			FInstancedStruct* EditedInstancedStruct = static_cast<FInstancedStruct*>(EditedStructPtr);
			const FInstancedStruct* OriginalInstancedStruct = static_cast<const FInstancedStruct*>(OriginalStructPtr);
			const UScriptStruct* PayloadType = EditedInstancedStruct->GetScriptStruct();
			if (!PayloadType)
			{
				return false;
			}
			if (OriginalInstancedStruct->GetScriptStruct() == PayloadType)
			{
				return RevertDisallowedStructFields(Object, PayloadType, EditedInstancedStruct->GetMutableMemory(),
					OriginalInstancedStruct->GetMemory(), ParentChain, IsFieldWritable, bIsNewEntry, bOutRejected);
			}
			// Payload type changed, default it like a new entry
			RevertStructFieldsToDefault(Object, PayloadType, EditedInstancedStruct->GetMutableMemory(), ParentChain, IsFieldWritable, bOutRejected);
			return true;
		}
		if (ScriptStruct == FInstancedStructContainer::StaticStruct())
		{
			FInstancedStructContainer* EditedContainer = static_cast<FInstancedStructContainer*>(EditedStructPtr);
			const FInstancedStructContainer* OriginalContainer = static_cast<const FInstancedStructContainer*>(OriginalStructPtr);
			TSet<int32> OriginalIndices;
			bool bContainerChanged = false;
			bool bFailedClosed = false;
			TMap<const UScriptStruct*, TArray<void*>> UnmatchedPtrsByType;
			for (int32 Index = 0; Index < EditedContainer->Num(); ++Index)
			{
				FStructView EditedItem = (*EditedContainer)[Index];
				const UScriptStruct* PayloadType = EditedItem.GetScriptStruct();
				if (!PayloadType)
				{
					continue;
				}
				if (Index < OriginalContainer->Num())
				{
					FConstStructView OriginalItem = (*OriginalContainer)[Index];
					if (OriginalItem.GetScriptStruct() == PayloadType && !StructMayHaveLooseNativeIdentical(PayloadType) &&
						PayloadType->CompareScriptStruct(EditedItem.GetMemory(), OriginalItem.GetMemory(), 0))
					{
						OriginalIndices.Add(Index);
						if (RevertDisallowedStructFields(Object, PayloadType, EditedItem.GetMemory(), 
							OriginalItem.GetMemory(), ParentChain, IsFieldWritable, bIsNewEntry, &bFailedClosed))
						{
							bContainerChanged = true;
						}
						continue;
					}
				}
				UnmatchedPtrsByType.FindOrAdd(PayloadType).Add(EditedItem.GetMemory());
				bContainerChanged = true;
			}
			for (const TPair<const UScriptStruct*, TArray<void*>>& Pair : UnmatchedPtrsByType)
			{
				const UScriptStruct* PayloadType = Pair.Key;
				ResolveRemainingContainerElements(Object, PayloadType, Pair.Value, OriginalContainer->Num(),
					[OriginalContainer, PayloadType](int32 OriginalIndex)
					{
						return (*OriginalContainer)[OriginalIndex].GetScriptStruct() == PayloadType;
					},
					[OriginalContainer](int32 OriginalIndex)
					{
						return (*OriginalContainer)[OriginalIndex].GetMemory();
					},
					OriginalIndices, ParentChain, IsFieldWritable, bIsNewEntry, bFailedClosed);
				if (bFailedClosed)
				{
					break;
				}
			}
			if (bFailedClosed)
			{
				*EditedContainer = *OriginalContainer;
				if (bOutRejected)
				{
					*bOutRejected = true;
				}
				return true;
			}
			return bContainerChanged;
		}
		if (IsAtomicNativeStruct(ScriptStruct))
		{
			return false;
		}

		const UScriptStruct::ICppStructOps* StructOps =
			(ScriptStruct->StructFlags & STRUCT_CanEditChange) ? ScriptStruct->GetCppStructOps() : nullptr;
		const void* GateInstancePtr = bIsNewEntry ? EditedStructPtr : OriginalStructPtr;
		if (StructOps)
		{
			ParentChain.Gates.Add({ StructOps, GateInstancePtr });
		}
		ON_SCOPE_EXIT
		{
			if (StructOps)
			{
				ParentChain.Gates.Pop();
			}
		};
		bool bChanged = false;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FProperty* Field = *It;
			for (int32 Index = 0; Index < Field->ArrayDim; ++Index)
			{
				void* EditedFieldPtr = Field->ContainerPtrToValuePtr<void>(EditedStructPtr, Index);
				const void* OriginalFieldPtr = Field->ContainerPtrToValuePtr<void>(OriginalStructPtr, Index);
				bool bDeniedByEditCondition = false;
				const bool bDenied = IsFieldDenied(Object, Struct, StructOps, Field, ParentChain, GateInstancePtr, 
					IsFieldWritable, &bDeniedByEditCondition);

				if (bDeniedByEditCondition && bOutRejected && !bIsNewEntry &&
					(MayHaveLooseNativeIdentical(Field) || !Field->Identical(EditedFieldPtr, OriginalFieldPtr)) &&
					IsEditConditionMet(Field, Struct, EditedStructPtr))
				{
					*bOutRejected = true;
				}
				if (bDenied)
				{
					// A loose native Identical() can report "identical" despite a real denied-field difference
					if (MayHaveLooseNativeIdentical(Field) || !Field->Identical(EditedFieldPtr, OriginalFieldPtr))
					{
						Field->CopySingleValue(EditedFieldPtr, OriginalFieldPtr);
						bChanged = true;
					}
					continue;
				}
				bChanged |= RevertPropertyValue(Object, Field, EditedFieldPtr, OriginalFieldPtr, ParentChain, IsFieldWritable,
					bIsNewEntry, bOutRejected);
			}
		}
		return bChanged;
	}

	// Reverts individually-protected fields inside a container's struct elements
	bool RevertDisallowedContainerElementFields(const UObject* Object, const FProperty* ContainerField, void* EditedContainerPtr,
		const void* OriginalContainerPtr, FFieldPath& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable,
		bool bIsNewEntry, bool* bOutRejected)
	{
		bool bChanged = false;
		bool bFailedClosed = false;
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ContainerField))
		{
			if (const FStructProperty* ElementStruct = CastField<FStructProperty>(ArrayProperty->Inner))
			{
				FScriptArrayHelper EditedHelper(ArrayProperty, EditedContainerPtr);
				FScriptArrayHelper OriginalHelper(ArrayProperty, OriginalContainerPtr);
				ParentChain.Properties.Add(ContainerField);
				
				TSet<int32> OriginalIndices;
				TArray<void*> UnmatchedEditedPtrs;
				for (int32 Index = 0; Index < EditedHelper.Num(); ++Index)
				{
					void* EditedElementPtr = EditedHelper.GetRawPtr(Index);
					const bool bMayHaveLooseIdentical = Index < OriginalHelper.Num() &&
						ElementIdenticalMayBeLoose(ElementStruct->Struct, ArrayProperty->Inner, EditedElementPtr, OriginalHelper.GetRawPtr(Index));
					if (Index < OriginalHelper.Num() && !bMayHaveLooseIdentical &&
						ArrayProperty->Inner->Identical(EditedElementPtr, OriginalHelper.GetRawPtr(Index)))
					{
						OriginalIndices.Add(Index);
						bChanged |= RevertDisallowedStructFields(Object, ElementStruct->Struct, EditedElementPtr, 
							OriginalHelper.GetRawPtr(Index), ParentChain, IsFieldWritable, bIsNewEntry, &bFailedClosed);
					}
					else
					{
						UnmatchedEditedPtrs.Add(EditedElementPtr);
					}
				}
				bChanged |= !UnmatchedEditedPtrs.IsEmpty();
				bChanged |= ResolveRemainingContainerElements(Object, ElementStruct->Struct, UnmatchedEditedPtrs, OriginalHelper.Num(),
					[](int32) { return true; },
					[&OriginalHelper](int32 OriginalIndex) { return static_cast<const void*>(OriginalHelper.GetRawPtr(OriginalIndex)); },
					OriginalIndices, ParentChain, IsFieldWritable, bIsNewEntry, bFailedClosed);
				ParentChain.Properties.Pop();
			}
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(ContainerField))
		{
			FScriptMapHelper EditedHelper(MapProperty, EditedContainerPtr);
			FScriptMapHelper OriginalHelper(MapProperty, OriginalContainerPtr);
			const FStructProperty* KeyStruct = CastField<FStructProperty>(MapProperty->KeyProp);
			const FStructProperty* ValueStruct = CastField<FStructProperty>(MapProperty->ValueProp);
			if (KeyStruct || ValueStruct)
			{
				ParentChain.Properties.Add(ContainerField);
				const auto IsValidOriginal = [&OriginalHelper](int32 Index) { return OriginalHelper.IsValidIndex(Index); };
				const auto GetOriginalKey = [&OriginalHelper](int32 Index) { return static_cast<const void*>(OriginalHelper.GetKeyPtr(Index)); };
				const auto GetOriginalValue = [&OriginalHelper](int32 Index) { return static_cast<const void*>(OriginalHelper.GetValuePtr(Index)); };
				const auto RevertValue = [&](void* EditedValuePtr, int32 OriginalIndex)
				{
					return ValueStruct && RevertDisallowedStructFields(Object, ValueStruct->Struct, EditedValuePtr,
						OriginalHelper.GetValuePtr(OriginalIndex), ParentChain, IsFieldWritable, bIsNewEntry, &bFailedClosed);
				};
				TSet<int32> OriginalIndices;
				bool bRehashNeeded = false;
				TArray<void*> DeferredValuePtrs; // entries whose key didn't match an original
				TArray<int32> UnmatchedInternalIndices;
				// Pass 1: claim every exact key match first
				for (int32 InternalIndex = 0; InternalIndex < EditedHelper.GetMaxIndex(); ++InternalIndex)
				{
					if (!EditedHelper.IsValidIndex(InternalIndex))
					{
						continue;
					}
					uint8* EditedKeyPtr = EditedHelper.GetKeyPtr(InternalIndex);
					const int32 OriginalIndex = OriginalHelper.FindMapPairIndexFromHash(EditedKeyPtr);
					if (OriginalIndex == INDEX_NONE)
					{
						UnmatchedInternalIndices.Add(InternalIndex);
						continue;
					}
					OriginalIndices.Add(OriginalIndex);
					// Hash/equality might not cover every field, so a denied field could still differ on exact match
					if (KeyStruct && RevertDisallowedStructFields(Object, KeyStruct->Struct, EditedKeyPtr, 
						OriginalHelper.GetKeyPtr(OriginalIndex), ParentChain, IsFieldWritable, bIsNewEntry, &bFailedClosed))
					{
						bRehashNeeded = true;
						bChanged = true;
					}
					bChanged |= RevertValue(EditedHelper.GetValuePtr(InternalIndex), OriginalIndex);
				}
				// Pass 2: resolve every agreeing strong key match first, pairing its value immediately
				TArray<int32> StillUnmatchedInternalIndices;
				for (int32 InternalIndex : UnmatchedInternalIndices)
				{
					int32 OriginalIndex = INDEX_NONE;
					if (KeyStruct && TryResolveStrongMatch(Object, KeyStruct->Struct, EditedHelper.GetKeyPtr(InternalIndex),
						OriginalHelper.GetMaxIndex(), IsValidOriginal, GetOriginalKey, OriginalIndices, ParentChain, 
						IsFieldWritable, OriginalIndex, bIsNewEntry, &bFailedClosed))
					{
						bRehashNeeded = true;
						bChanged = true;
						bChanged |= RevertValue(EditedHelper.GetValuePtr(InternalIndex), OriginalIndex);
					}
					else
					{
						StillUnmatchedInternalIndices.Add(InternalIndex);
					}
				}
				TArray<void*> UnmatchedKeyPtrs;
				TArray<int32> UnmatchedKeyInternalIndices;
				for (int32 InternalIndex : StillUnmatchedInternalIndices)
				{
					uint8* EditedKeyPtr = EditedHelper.GetKeyPtr(InternalIndex);
					int32 OriginalIndex = INDEX_NONE;
					bool bKeyPending = false;
					if (KeyStruct)
					{
						const EMatchResult Result = RevertMatchedElement(Object, KeyStruct->Struct, EditedKeyPtr,
							OriginalHelper.GetMaxIndex(), IsValidOriginal, GetOriginalKey, OriginalIndices, 
							ParentChain, IsFieldWritable, OriginalIndex, bIsNewEntry, &bFailedClosed);
						if (Result == EMatchResult::Ambiguous)
						{
							bFailedClosed = true;
							break;
						}
						if (Result == EMatchResult::Unmatched)
						{
							bKeyPending = true;
							UnmatchedKeyPtrs.Add(EditedKeyPtr);
							UnmatchedKeyInternalIndices.Add(InternalIndex);
						}
						else
						{
							bRehashNeeded = true;
							bChanged = true;
						}
					}
					if (ValueStruct)
					{
						if (OriginalIndex != INDEX_NONE)
						{
							bChanged |= RevertValue(EditedHelper.GetValuePtr(InternalIndex), OriginalIndex);
						}
						else if (bIsNewEntry && !bKeyPending)
						{
							RevertStructFieldsToDefault(Object, ValueStruct->Struct, EditedHelper.GetValuePtr(InternalIndex), ParentChain,
								IsFieldWritable, &bFailedClosed);
							bChanged = true;
						}
						else
						{
							// Key couldn't be matched. It might still be a rename, so defer until we know which original keys remain unmatched
							DeferredValuePtrs.Add(EditedHelper.GetValuePtr(InternalIndex));
						}
					}
				}
				int32 SolePairedKeyOriginalIndex = INDEX_NONE;
				if (!bFailedClosed && KeyStruct && ResolveUnmatchedElements(Object, KeyStruct->Struct, UnmatchedKeyPtrs, 
					OriginalHelper.GetMaxIndex(), IsValidOriginal, GetOriginalKey, OriginalIndices, ParentChain, 
					IsFieldWritable, bFailedClosed, &SolePairedKeyOriginalIndex, bIsNewEntry, &bFailedClosed))
				{
					bRehashNeeded = true;
					bChanged = true;
					if (SolePairedKeyOriginalIndex != INDEX_NONE && ValueStruct)
					{
						// This key's value is still deferred, pair it now
						void* PairedValuePtr = EditedHelper.GetValuePtr(UnmatchedKeyInternalIndices[0]);
						bChanged |= RevertValue(PairedValuePtr, SolePairedKeyOriginalIndex);
						DeferredValuePtrs.RemoveSingle(PairedValuePtr);
					}
					else if (ValueStruct)
					{
						// The keys were defaulted, so their values are too rather than pairing with another entry's value
						for (int32 InternalIndex : UnmatchedKeyInternalIndices)
						{
							void* ValuePtr = EditedHelper.GetValuePtr(InternalIndex);
							RevertStructFieldsToDefault(Object, ValueStruct->Struct, ValuePtr, ParentChain, IsFieldWritable, &bFailedClosed);
							DeferredValuePtrs.RemoveSingle(ValuePtr);
						}
					}
				}
				if (!bFailedClosed && ValueStruct && !DeferredValuePtrs.IsEmpty())
				{
					bChanged |= ResolveRemainingContainerElements(Object, ValueStruct->Struct, DeferredValuePtrs, OriginalHelper.GetMaxIndex(),
						IsValidOriginal, GetOriginalValue, OriginalIndices, ParentChain, IsFieldWritable, bIsNewEntry, bFailedClosed);
				}
				if (!bFailedClosed && bRehashNeeded && RehashHasDuplicates(EditedHelper, MapProperty->KeyProp,
					[&EditedHelper](int32 Index) { return static_cast<const void*>(EditedHelper.GetKeyPtr(Index)); }))
				{
					bFailedClosed = true;
				}
				ParentChain.Properties.Pop();
			}
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(ContainerField))
		{
			if (const FStructProperty* ElementStruct = CastField<FStructProperty>(SetProperty->ElementProp))
			{
				FScriptSetHelper EditedHelper(SetProperty, EditedContainerPtr);
				FScriptSetHelper OriginalHelper(SetProperty, OriginalContainerPtr);
				ParentChain.Properties.Add(ContainerField);
				TSet<int32> OriginalIndices;
				bool bRehashNeeded = false;
				TArray<void*> UnmatchedEditedPtrs;
				// Exact-hash match first, across every element, before any fuzzy matching runs
				for (int32 InternalIndex = 0; InternalIndex < EditedHelper.GetMaxIndex(); ++InternalIndex)
				{
					if (!EditedHelper.IsValidIndex(InternalIndex))
					{
						continue;
					}
					uint8* EditedElementPtr = EditedHelper.GetElementPtr(InternalIndex);
					const int32 ExactIndex = OriginalHelper.FindElementIndexFromHash(EditedElementPtr);
					if (ExactIndex == INDEX_NONE)
					{
						UnmatchedEditedPtrs.Add(EditedElementPtr);
						continue;
					}
					OriginalIndices.Add(ExactIndex);
					// Hash/equality may not cover every field, so a denied field could still differ on an exact match
					bRehashNeeded |= RevertDisallowedStructFields(Object, ElementStruct->Struct, EditedElementPtr,
						OriginalHelper.GetElementPtr(ExactIndex), ParentChain, IsFieldWritable, bIsNewEntry, &bFailedClosed);
				}
				bRehashNeeded |= ResolveRemainingContainerElements(Object, ElementStruct->Struct, UnmatchedEditedPtrs, OriginalHelper.GetMaxIndex(),
					[&OriginalHelper](int32 Index) { return OriginalHelper.IsValidIndex(Index); },
					[&OriginalHelper](int32 Index) { return static_cast<const void*>(OriginalHelper.GetElementPtr(Index)); },
					OriginalIndices, ParentChain, IsFieldWritable, bIsNewEntry, bFailedClosed);
				bChanged = bRehashNeeded;
				if (!bFailedClosed && bRehashNeeded && RehashHasDuplicates(EditedHelper, SetProperty->ElementProp,
					[&EditedHelper](int32 Index) { return static_cast<const void*>(EditedHelper.GetElementPtr(Index)); }))
				{
					bFailedClosed = true;
				}
				ParentChain.Properties.Pop();
			}
		}
		if (bFailedClosed)
		{
			ContainerField->CopySingleValue(EditedContainerPtr, OriginalContainerPtr);
			if (bOutRejected)
			{
				*bOutRejected = true;
			}
			return true;
		}
		return bChanged;
	}

	FString ExportLeafText(UObject* Object, const TArray<FName>& PropertyPath, int32 ScalarPortFlags)
	{
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		FString Out;
		if (!Steps.IsEmpty() && Steps.Last().Property->ArrayDim == 1)
		{
			const FResolvedPathStep& Leaf = Steps.Last();
			void* ValuePtr = Leaf.Property->ContainerPtrToValuePtr<void>(Leaf.ContainerPtr);
			// For a struct, PPF_ExternalEditor exports member keys by their authored (un-mangled) name
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Leaf.Property))
			{
				ExportStructForcingEditableFields(Out, StructProperty->Struct, ValuePtr, Object, PPF_ExternalEditor);
			}
			else if (IsContainerProperty(Leaf.Property))
			{
				ExportContainerForcingEditableFields(Out, Leaf.Property, ValuePtr, Object, PPF_ExternalEditor);
			}
			else
			{
				Leaf.Property->ExportTextItem_Direct(Out, ValuePtr, nullptr, Object, ScalarPortFlags);
			}
		}
		return Out;
	}
}

namespace UE::Editor::DataStorage
{
	UObject* FTedsObjectPropertyValue::ResolveSourceObject(const FTedsGetPropertySources& GetPropertySources,
		const ICoreProvider& DataStorage, const RowHandle Row, const FName SourceToken)
	{
		TArray<FTedsPropertySource> Sources;
		FTedsPinnedPropertyColumns::ResolvePropertySources(GetPropertySources, DataStorage, Row, Sources);
		
		for (const FTedsPropertySource& Source : Sources)
		{
			if (Source.Token == SourceToken)
			{
				return Source.Object.Get();
			}
		}
		return nullptr;
	}
	
	FString FTedsObjectPropertyValue::GetText(UObject* Object, const TArray<FName>& PropertyPath)
	{
		return ObjectPropertyValue::Private::ExportLeafText(Object, PropertyPath, PPF_None);
	}

	FString FTedsObjectPropertyValue::GetDisplayText(UObject* Object, const TArray<FName>& PropertyPath)
	{
		return ObjectPropertyValue::Private::ExportLeafText(Object, PropertyPath, PPF_ExternalEditor);
	}

	const FProperty* FTedsObjectPropertyValue::GetLeafProperty(UObject* Object, const TArray<FName>& PropertyPath)
	{
		using namespace ObjectPropertyValue::Private;
		
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		return Steps.IsEmpty() ? nullptr : Steps.Last().Property;
	}
	
	void FTedsObjectPropertyValue::GetPropertyChain(UObject* Object, const TArray<FName>& PropertyPath, TArray<const FProperty*>& OutProperties)
	{
		using namespace ObjectPropertyValue::Private;
		
		OutProperties.Reset();
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		OutProperties.Reserve(Steps.Num());
		for (const FResolvedPathStep& Step : Steps)
		{
			OutProperties.Add(Step.Property);
		}
	}
	
	bool FTedsObjectPropertyValue::IsReadOnly(UObject* Object, const TArray<FName>& PropertyPath)
	{
		using namespace ObjectPropertyValue::Private;
		
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		return ObjectPropertyValue::Private::IsReadOnly(Object, Steps);
	}
	
	bool FTedsObjectPropertyValue::IsLeafTextEditable(const FProperty* Property)
	{
		return ObjectPropertyValue::Private::IsTextEditable(Property);
	}
	
	bool FTedsObjectPropertyValue::IsEditingBlocked(UObject* Object, const TArray<FName>& PropertyPath)
	{
		using namespace ObjectPropertyValue::Private;
		
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		return IsEditingBlockedByFlags(Object, Steps);
	}
	
	bool FTedsObjectPropertyValue::SetText(UObject* Object, const TArray<FName>& PropertyPath, const FString& NewValue,
		const FTedsIsStructFieldWritable& IsFieldWritable)
	{
		using namespace ObjectPropertyValue::Private;
		
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		if (!ObjectPropertyValue::Private::IsReadOnly(Object, Steps))
		{
			const FResolvedPathStep& Leaf = Steps.Last();
			FProperty* LeafProperty = Leaf.Property;
			void* ValuePtr = LeafProperty->ContainerPtrToValuePtr<void>(Leaf.ContainerPtr);

			void* Scratch = LeafProperty->AllocateAndInitializeValue();
			ON_SCOPE_EXIT
			{
				LeafProperty->DestroyAndFreeValue(Scratch);
			};

			LeafProperty->CopyCompleteValue(Scratch, ValuePtr);

			const FStructProperty* StructProperty = CastField<FStructProperty>(LeafProperty);
			FString ValueToImport = NewValue;
			if (StructProperty)
			{
				ValueToImport = RemangleEntryAuthoredKeys(NewValue, StructProperty->Struct, Object);
			}
			else if (IsContainerProperty(LeafProperty))
			{
				ValueToImport = RemangleContainerAuthoredKeys(NewValue, LeafProperty, Object);
			}
			else if (const FOptionalProperty* LeafOptionalProperty = CastField<FOptionalProperty>(LeafProperty))
			{
				FProperty* LeafValueProperty = LeafOptionalProperty->GetValueProperty();
				if (FString InnerText; TrimOuterParentheses(NewValue, InnerText))
				{
					FString RemangledInner = InnerText;
					if (const FStructProperty* LeafValueAsStruct = CastField<FStructProperty>(LeafValueProperty))
					{
						RemangledInner = RemangleEntryAuthoredKeys(InnerText, LeafValueAsStruct->Struct, Object);
					}
					else if (IsContainerProperty(LeafValueProperty))
					{
						RemangledInner = RemangleContainerAuthoredKeys(InnerText, LeafValueProperty, Object);
					}
					ValueToImport = FString::Printf(TEXT("(%s)"), *RemangledInner);
				}
			}

			const auto ImportText = [&]()
			{
				const TCHAR* ImportTextEnd = LeafProperty->ImportText_Direct(*ValueToImport, Scratch, Object, PPF_None);
				return ImportTextEnd && FString(ImportTextEnd).TrimStartAndEnd().IsEmpty();
			};
			if (TryImportNumericExpression(LeafProperty, NewValue, ValuePtr, Scratch) || ImportText())
			{
				// Map/set import silently drops a colliding entry before any revert runs, so compare what was submitted
				// against what landed and reject the whole edit on a mismatch
				if (StructProperty ? HasDroppedNestedContainerEntries(ValueToImport, StructProperty->Struct, Scratch, Object)
					: PropertyHasDroppedNestedEntries(LeafProperty, ValueToImport, Scratch, Object))
				{
					return false;
				}

				FFieldPath ParentChain;
				for (int32 StepIndex = 0; StepIndex < Steps.Num() - 1; ++StepIndex)
				{
					ParentChain.Properties.Add(Steps[StepIndex].Property);
				}
				bool bRejected = false;
				RevertPropertyValue(Object, LeafProperty, Scratch, ValuePtr, ParentChain, IsFieldWritable, false, &bRejected);
				if (bRejected)
				{
					return false;
				}

				ClampToMetaData(LeafProperty, Steps.Num() > 1 ? Steps[0].Property : nullptr, Scratch);
				
				if (LeafProperty->Identical(ValuePtr, Scratch))
				{
					return true;
				}
				
				// An archetype edit has to reach the instances that still match the old default, which only the
				// property node write path does (FPropertyNode::PropagatePropertyChange), so route it through an
				// IPropertyHandle. The already clamped value is handed over as text.
				if (Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
				{
					const UE::Editor::PropertyEditor::FTedsPropertyNode PropertyNode =
						UE::Editor::PropertyEditor::BuildTedsPropertyNode(Object, PropertyPath);
					if (const TSharedPtr<IPropertyHandle> PropertyHandle = PropertyNode.Handle)
					{
						FString ClampedText;
						LeafProperty->ExportTextItem_Direct(ClampedText, Scratch, nullptr, Object, PPF_None);
						return PropertyHandle->SetValueFromFormattedString(ClampedText) == FPropertyAccess::Success;
					}
				}

				FScopedTransaction Transaction(LOCTEXT("EditObjectProperty", "Edit Property"));
				Object->Modify();
				
				FEditPropertyChain PropertyChain;
				for (const FResolvedPathStep& Step : Steps)
				{
					PropertyChain.AddTail(Step.Property);
				}
				PropertyChain.SetActivePropertyNode(LeafProperty);
				PropertyChain.SetActiveMemberPropertyNode(Steps[0].Property);
				
				Object->PreEditChange(PropertyChain);
				LeafProperty->CopySingleValue(ValuePtr, Scratch);
				
				FPropertyChangedEvent ChangedEvent(LeafProperty, EPropertyChangeType::ValueSet);
				ChangedEvent.SetActiveMemberProperty(Steps[0].Property);
				
				FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangedEvent);
				Object->PostEditChangeChainProperty(ChainEvent);
				
				return true;
			}
		}
		return false;
	}
	
	FString FTedsObjectPropertyValue::GetTextForRow(const FTedsGetPropertySources& GetPropertySources, const ICoreProvider& DataStorage,
		const RowHandle Row, const FName SourceToken, const TArray<FName>& PropertyPath)
	{
		return GetText(ResolveSourceObject(GetPropertySources, DataStorage, Row, SourceToken), PropertyPath);
	}
	
	bool FTedsObjectPropertyValue::SetTextForRow(const FTedsGetPropertySources& GetPropertySources, ICoreProvider& DataStorage,
		const RowHandle Row, const FName SourceToken, const TArray<FName>& PropertyPath, const FString& NewValue,
		const FTedsIsStructFieldWritable& IsFieldWritable)
	{
		return SetText(ResolveSourceObject(GetPropertySources, DataStorage, Row, SourceToken), PropertyPath, NewValue, IsFieldWritable);
	}
}

#undef LOCTEXT_NAMESPACE

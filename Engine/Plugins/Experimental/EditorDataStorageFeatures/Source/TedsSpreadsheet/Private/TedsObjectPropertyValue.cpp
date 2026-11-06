// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsObjectPropertyValue.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Math/NumericLimits.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "TedsPropertyRowHandle.h"
#include "UObject/Class.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "TedsObjectPropertyValue"

namespace UE::Editor::DataStorage::ObjectPropertyValue::Private
{
	static const FName ClampMinName(TEXT("ClampMin"));
	static const FName ClampMaxName(TEXT("ClampMax"));
	
	bool IsTextEditable(const FProperty* Property)
	{
		return Property && Property->HasAnyPropertyFlags(CPF_Edit) && !Property->HasAnyPropertyFlags(CPF_EditConst)
			&& Property->ArrayDim == 1;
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
	
	// Reverses the authored-name export and rewrites each struct-member key from
	// its authored Verse name back to its raw/reflected FName.
	FString RemangleAuthoredKeys(const FString& ExportedText, const UStruct* Struct)
	{
		FString Result;
		Result.Reserve(ExportedText.Len());

		TArray<const UStruct*> ScopeStack;
		const UStruct* PendingNestedStruct = Struct;

		bool bInQuotes = false;
		bool bEscaped = false;

		int32 Index = 0;
		while (Index < ExportedText.Len())
		{
			const TCHAR Ch = ExportedText[Index];

			if (bInQuotes)
			{
				Result.AppendChar(Ch);
				if (bEscaped)
				{
					bEscaped = false;
				}
				else if (Ch == TEXT('\\'))
				{
					bEscaped = true;
				}
				else if (Ch == TEXT('"'))
				{
					bInQuotes = false;
				}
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

				int32 KeyEnd = KeyStart;
				int32 KeyLastNonSpace = KeyStart - 1;
				while (KeyEnd < ExportedText.Len() &&
					(FChar::IsAlnum(ExportedText[KeyEnd]) || ExportedText[KeyEnd] == TEXT('_') || ExportedText[KeyEnd] == TEXT(' ') ||
						ExportedText[KeyEnd] == TEXT('-')))
				{
					if (ExportedText[KeyEnd] != TEXT(' '))
					{
						KeyLastNonSpace = KeyEnd;
					}
					++KeyEnd;
				}
				KeyEnd = KeyLastNonSpace + 1;
				int32 ValueStart = KeyEnd;
				// include '[Index]=' as a part of the property name
				if (KeyEnd > KeyStart && ValueStart < ExportedText.Len() && ExportedText[ValueStart] == TEXT('['))
				{
					int32 BracketEnd = ValueStart + 1;
					while (BracketEnd < ExportedText.Len() && FChar::IsDigit(ExportedText[BracketEnd]))
					{
						++BracketEnd;
					}
					if (BracketEnd > ValueStart + 1 && BracketEnd < ExportedText.Len() && ExportedText[BracketEnd] == TEXT(']'))
					{
						ValueStart = BracketEnd + 1;
					}
				}
				// allow whitespace between the key (or its '[Index]') and '='
				int32 EqualsPos = ValueStart;
				while (EqualsPos < ExportedText.Len() && FChar::IsWhitespace(ExportedText[EqualsPos]))
				{
					++EqualsPos;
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
					const bool bFieldEditable = Field && Field->HasAnyPropertyFlags(CPF_Edit) && !Field->HasAnyPropertyFlags(CPF_EditConst);
					if (const FStructProperty* FieldAsStruct = bFieldEditable ? CastField<FStructProperty>(Field) : nullptr;
						FieldAsStruct && NestedValueStart < ExportedText.Len() && ExportedText[NestedValueStart] == TEXT('('))
					{
						PendingNestedStruct = FieldAsStruct->Struct;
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
	
	// Whether the property's own edit flags or CanEditChange forbid editing, 
	// independent of whether the value is editable as plain text
	bool IsEditingBlockedByFlags(const UObject* Object, TConstArrayView<FResolvedPathStep> Steps)
	{
		if (Steps.IsEmpty())
		{
			return true;
		}

		const bool bIsArchetype = Object && Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject);
		for (const FResolvedPathStep& Step : Steps)
		{
			if (!Step.Property->HasAnyPropertyFlags(CPF_Edit) || Step.Property->HasAnyPropertyFlags(CPF_EditConst) ||
				(!bIsArchetype && Step.Property->HasAnyPropertyFlags(CPF_DisableEditOnInstance)) ||
				(bIsArchetype && Step.Property->HasAnyPropertyFlags(CPF_DisableEditOnTemplate)))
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

		return !Object->CanEditChange(PropertyChain);
	}

	bool IsReadOnly(const UObject* Object, TConstArrayView<FResolvedPathStep> Steps)
	{
		return Steps.IsEmpty() || IsEditingBlockedByFlags(Object, Steps) || !IsTextEditable(Steps.Last().Property);
	}

	void ExportStructForcingEditableFields(FString& Out, const UScriptStruct* Struct, const void* ValuePtr, UObject* Object, int32 PortFlags)
	{
		// Structs with their own native exporter can't be split into per-field editable/non-editable treatment
		if (Struct->StructFlags & STRUCT_ExportTextItemNative)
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
			const bool bEditable = Field->HasAnyPropertyFlags(CPF_Edit) && !Field->HasAnyPropertyFlags(CPF_EditConst);
			for (int32 Index = 0; Index < Field->ArrayDim; ++Index)
			{
				FieldText.Reset();
				bool bExported = true;
				const FStructProperty* NestedStructProperty = Field->ArrayDim == 1 ? CastField<FStructProperty>(Field) : nullptr;
				if (bEditable && NestedStructProperty)
				{
					ExportStructForcingEditableFields(FieldText, NestedStructProperty->Struct, Field->ContainerPtrToValuePtr<void>(ValuePtr), Object, PortFlags | PPF_Delimited);
				}
				else
				{
					bExported = Field->ExportText_InContainer(Index, FieldText, ValuePtr, bEditable ? ValuePtr : nullptr, Object,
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

	void RevertDisallowedStructFields(const UObject* Object, const UStruct* Struct, void* EditedStructPtr, const void* OriginalStructPtr,
		TArray<const FProperty*>& ParentChain, const FTedsIsStructFieldWritable& IsFieldWritable)
	{
		if (!Struct)
		{
			return;
		}
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FProperty* Field = *It;
			for (int32 Index = 0; Index < Field->ArrayDim; ++Index)
			{
				void* EditedFieldPtr = Field->ContainerPtrToValuePtr<void>(EditedStructPtr, Index);
				const void* OriginalFieldPtr = Field->ContainerPtrToValuePtr<void>(OriginalStructPtr, Index);
				if (Field->HasAnyPropertyFlags(CPF_EditConst) || !IsFieldWritable(Object, *Field, ParentChain))
				{
					Field->CopySingleValue(EditedFieldPtr, OriginalFieldPtr);
					continue;
				}
				if (const FStructProperty* NestedStructProperty = CastField<FStructProperty>(Field))
				{
					ParentChain.Add(Field);
					RevertDisallowedStructFields(Object, NestedStructProperty->Struct, EditedFieldPtr, OriginalFieldPtr, ParentChain, IsFieldWritable);
					ParentChain.Pop();
				}
			}
		}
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
		using namespace ObjectPropertyValue::Private;
		
		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		if (!Steps.IsEmpty() && Steps.Last().Property->ArrayDim == 1)
		{
			const FResolvedPathStep& Leaf = Steps.Last();
			void* ValuePtr = Leaf.Property->ContainerPtrToValuePtr<void>(Leaf.ContainerPtr);
			
			// For a struct, PPF_ExternalEditor exports member keys by their authored (un-mangled) name
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Leaf.Property))
			{
				FString Out;
				ExportStructForcingEditableFields(Out, StructProperty->Struct, ValuePtr, Object, PPF_ExternalEditor);
				return Out;
			}
			
			FString Out;
			Leaf.Property->ExportTextItem_Direct(Out, ValuePtr, nullptr, Object, PPF_None);
			return Out;
		}
		return FString();
	}
	
	FString FTedsObjectPropertyValue::GetDisplayText(UObject* Object, const TArray<FName>& PropertyPath)
	{
		using namespace ObjectPropertyValue::Private;

		TArray<FResolvedPathStep> Steps;
		ResolvePath(Object, PropertyPath, Steps);
		if (!Steps.IsEmpty() && Steps.Last().Property->ArrayDim == 1)
		{
			const FResolvedPathStep& Leaf = Steps.Last();
			void* ValuePtr = Leaf.Property->ContainerPtrToValuePtr<void>(Leaf.ContainerPtr);
			
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Leaf.Property))
			{
				FString Out;
				ExportStructForcingEditableFields(Out, StructProperty->Struct, ValuePtr, Object, PPF_ExternalEditor);
				return Out;
			}

			FString Out;
			Leaf.Property->ExportTextItem_Direct(Out, ValuePtr, nullptr, Object, PPF_ExternalEditor);
			return Out;
		}
		return FString();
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
				ValueToImport = RemangleAuthoredKeys(NewValue, StructProperty->Struct);
			}

			const TCHAR* ImportTextEnd = LeafProperty->ImportText_Direct(*ValueToImport, Scratch, Object, PPF_None);
			if (ImportTextEnd && FString(ImportTextEnd).TrimStartAndEnd().IsEmpty())
			{
				if (StructProperty && IsFieldWritable)
				{
					TArray<const FProperty*> ParentChain;
					for (const FResolvedPathStep& Step : Steps)
					{
						ParentChain.Add(Step.Property);
					}
					RevertDisallowedStructFields(Object, StructProperty->Struct, Scratch, ValuePtr, ParentChain, IsFieldWritable);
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

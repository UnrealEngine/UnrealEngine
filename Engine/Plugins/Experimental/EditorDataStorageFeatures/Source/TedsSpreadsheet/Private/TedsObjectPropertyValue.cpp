// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsObjectPropertyValue.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Math/NumericLimits.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "TedsPropertyRowHandle.h"
#include "UObject/Class.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"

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
	
	bool FTedsObjectPropertyValue::SetText(UObject* Object, const TArray<FName>& PropertyPath, const FString& NewValue)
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

			const TCHAR* ImportTextEnd = LeafProperty->ImportText_Direct(*NewValue, Scratch, Object, PPF_None);
			if (ImportTextEnd && FString(ImportTextEnd).TrimStartAndEnd().IsEmpty())
			{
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
		const RowHandle Row, const FName SourceToken, const TArray<FName>& PropertyPath, const FString& NewValue)
	{
		return SetText(ResolveSourceObject(GetPropertySources, DataStorage, Row, SourceToken), PropertyPath, NewValue);
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"

// Core
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/NotNull.h"
#include "Misc/OutputDeviceNull.h"
#include "Templates/Function.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditTool)

#define LOCTEXT_NAMESPACE "CharacterMaterialEditTool"

namespace UE::CharacterEditTools::MaterialEditTool::Private
{
	/** Copies a property-bag-backed state into a bag, whose fields can be read and set by name. */
	bool CopyToBag(const FInstancedStruct& InState, FInstancedPropertyBag& OutBag)
	{
		const UPropertyBag* BagStruct = Cast<UPropertyBag>(InState.GetScriptStruct());
		if (!BagStruct || !InState.GetMemory())
		{
			return false;
		}
		OutBag.InitializeFromBagStruct(BagStruct);
		BagStruct->CopyScriptStruct(OutBag.GetMutableValue().GetMemory(), InState.GetMemory());
		return true;
	}

	/**
	 * A decimal number: an optional sign and digits, then, unless bInIsInteger, at most one decimal point and an
	 * optional exponent. An integer property's import reads only the leading digits of anything else.
	 */
	bool IsDecimalNumber(const FString& InText, const bool bInIsInteger)
	{
		int32 Index = 0;
		const int32 Length = InText.Len();
		auto SkipSign = [&InText, &Index, Length]()
		{
			if (Index < Length && (InText[Index] == TEXT('+') || InText[Index] == TEXT('-')))
			{
				++Index;
			}
		};
		auto CountDigits = [&InText, &Index, Length]()
		{
			const int32 Start = Index;
			while (Index < Length && FChar::IsDigit(InText[Index]))
			{
				++Index;
			}
			return Index - Start;
		};

		SkipSign();
		int32 MantissaDigits = CountDigits();
		if (bInIsInteger)
		{
			return MantissaDigits > 0 && Index == Length;
		}
		if (Index < Length && InText[Index] == TEXT('.'))
		{
			++Index;
			MantissaDigits += CountDigits();
		}
		if (MantissaDigits == 0)
		{
			return false;
		}
		if (Index < Length && (InText[Index] == TEXT('e') || InText[Index] == TEXT('E')))
		{
			++Index;
			SkipSign();
			if (CountDigits() == 0)
			{
				return false;
			}
		}
		return Index == Length;
	}

	void SkipWhitespace(const TCHAR*& InOutText)
	{
		while (FChar::IsWhitespace(*InOutText))
		{
			++InOutText;
		}
	}

	/** Imports text into a scratch value of the property's type, returning the end of what was read, or null if refused. */
	const TCHAR* ImportIntoScratchValue(TNotNull<const FProperty*> InProperty, const TCHAR* InText, const int32 InPortFlags)
	{
		void* Value = FMemory::Malloc(InProperty->GetSize(), InProperty->GetMinAlignment());
		InProperty->InitializeValue(Value);
		FOutputDeviceNull NullOutput;
		const TCHAR* End = InProperty->ImportText_Direct(InText, Value, nullptr, InPortFlags, &NullOutput);
		InProperty->DestroyValue(Value);
		FMemory::Free(Value);
		return End;
	}

	/** The values a numeric property can hold. */
	void GetNumericRange(TNotNull<const FNumericProperty*> InProperty, double& OutMin, double& OutMax)
	{
		if (!InProperty->IsInteger())
		{
			OutMax = InProperty->IsA<FFloatProperty>() ? static_cast<double>(TNumericLimits<float>::Max()) : TNumericLimits<double>::Max();
			OutMin = -OutMax;
			return;
		}
		const double Bits = InProperty->GetElementSize() * 8.0;
		const bool bIsUnsigned = InProperty->IsA<FByteProperty>() || InProperty->IsA<FUInt16Property>()
			|| InProperty->IsA<FUInt32Property>() || InProperty->IsA<FUInt64Property>();
		OutMin = bIsUnsigned ? 0.0 : -FMath::Pow(2.0, Bits - 1.0);
		OutMax = bIsUnsigned ? FMath::Pow(2.0, Bits) - 1.0 : FMath::Pow(2.0, Bits - 1.0) - 1.0;
	}

	/** Whether the text imports as an object reference that resolves. */
	bool ImportsAsObject(TNotNull<const FObjectPropertyBase*> InProperty, const TCHAR* InText)
	{
		void* Value = FMemory::Malloc(InProperty->GetSize(), InProperty->GetMinAlignment());
		InProperty->InitializeValue(Value);
		FOutputDeviceNull NullOutput;
		const bool bIsImported = InProperty->ImportText_Direct(InText, Value, nullptr, PPF_Delimited, &NullOutput) != nullptr;
		const bool bResolves = bIsImported && InProperty->GetObjectPropertyValue(Value) != nullptr;
		InProperty->DestroyValue(Value);
		FMemory::Free(Value);
		return bResolves;
	}

	/**
	 * Checks one delimited value of a struct or container field, advancing past it. The property importer skips text it
	 * can't read inside a struct and stores an unreadable number as zero, so struct, array and set text is checked here
	 * against its grammar first: '(' Member=Value, ... ')' with known member names, '(' Value, ... ')', and numbers in
	 * full. Other values are checked by importing them.
	 */
	bool ParseStrictValue(TNotNull<const FProperty*> InProperty, const TCHAR*& InOutText)
	{
		SkipWhitespace(InOutText);

		auto ParseList = [&InOutText](TFunctionRef<bool()> InParseElement)
		{
			if (*InOutText != TEXT('('))
			{
				return false;
			}
			++InOutText;
			SkipWhitespace(InOutText);
			if (*InOutText == TEXT(')'))
			{
				++InOutText;
				return true;
			}
			for (;;)
			{
				const bool bIsElementParsed = InParseElement();
				if (!bIsElementParsed)
				{
					return false;
				}
				SkipWhitespace(InOutText);
				if (*InOutText == TEXT(')'))
				{
					++InOutText;
					return true;
				}
				if (*InOutText != TEXT(','))
				{
					return false;
				}
				++InOutText;
				SkipWhitespace(InOutText);
			}
		};

		const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty);
		if (StructProperty && !(StructProperty->Struct->StructFlags & STRUCT_ImportTextItemNative))
		{
			const UScriptStruct* Struct = StructProperty->Struct;
			return ParseList([&InOutText, Struct]()
			{
				const TCHAR* NameStart = InOutText;
				while (FChar::IsAlnum(*InOutText) || *InOutText == TEXT('_'))
				{
					++InOutText;
				}
				const FString MemberName = FString::ConstructFromPtrSize(NameStart, UE_PTRDIFF_TO_INT32(InOutText - NameStart));
				SkipWhitespace(InOutText);
				if (MemberName.IsEmpty() || *InOutText != TEXT('='))
				{
					return false;
				}
				++InOutText;
				for (TFieldIterator<FProperty> It(Struct); It; ++It)
				{
					// A user-defined struct's members export under their internal names, which differ from their authored ones.
					const bool bIsMember = It->GetName().Equals(MemberName, ESearchCase::IgnoreCase)
						|| It->GetAuthoredName().Equals(MemberName, ESearchCase::IgnoreCase);
					if (bIsMember && It->ArrayDim == 1)
					{
						return ParseStrictValue(*It, InOutText);
					}
				}
				return false;
			});
		}
		// An empty container exports as no text at all, so inside a struct it is followed directly by the next delimiter.
		const bool bIsEmptyText = *InOutText == TEXT(',') || *InOutText == TEXT(')');
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InProperty))
		{
			return bIsEmptyText || ParseList([&InOutText, ArrayProperty]() { return ParseStrictValue(ArrayProperty->Inner, InOutText); });
		}
		if (const FSetProperty* SetProperty = CastField<FSetProperty>(InProperty))
		{
			return bIsEmptyText || ParseList([&InOutText, SetProperty]() { return ParseStrictValue(SetProperty->ElementProp, InOutText); });
		}

		const FNumericProperty* NumericProperty = CastField<FNumericProperty>(InProperty);
		if (NumericProperty && !NumericProperty->IsEnum())
		{
			const TCHAR* Start = InOutText;
			while (*InOutText && *InOutText != TEXT(',') && *InOutText != TEXT(')') && !FChar::IsWhitespace(*InOutText))
			{
				++InOutText;
			}
			const FString Number = FString::ConstructFromPtrSize(Start, UE_PTRDIFF_TO_INT32(InOutText - Start));
			// Inside a struct or container the float importer stops at an exponent, so only plain decimals are read in
			// full; and the value must fit the type, or it would be stored as another (infinite, or wrapped around).
			const bool bHasExponent = Number.Contains(TEXT("e"), ESearchCase::IgnoreCase);
			const double Value = FCString::Atod(*Number);
			double Min = 0.0;
			double Max = 0.0;
			GetNumericRange(NumericProperty, Min, Max);
#if WITH_EDITOR
			// A member's authored clamp narrows the type's range; the field's own clamp is checked by its setter.
			const FString ClampMinText = NumericProperty->GetMetaData(TEXT("ClampMin"));
			const FString ClampMaxText = NumericProperty->GetMetaData(TEXT("ClampMax"));
			Min = ClampMinText.IsEmpty() ? Min : FMath::Max(Min, FCString::Atod(*ClampMinText));
			Max = ClampMaxText.IsEmpty() ? Max : FMath::Min(Max, FCString::Atod(*ClampMaxText));
#endif
			return !bHasExponent && IsDecimalNumber(Number, NumericProperty->IsInteger()) && FMath::IsFinite(Value) && Value >= Min && Value <= Max;
		}

		const TCHAR* Start = InOutText;
		const TCHAR* End = ImportIntoScratchValue(InProperty, InOutText, PPF_Delimited);
		if (!End || End == InOutText)
		{
			return false;
		}
		InOutText = End;

		// An object path that doesn't resolve imports as None, which would clear the reference rather than refuse it.
		const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(InProperty);
		const bool bIsHardReference = ObjectProperty && !ObjectProperty->IsA<FSoftObjectProperty>();
		if (bIsHardReference)
		{
			const FString Path = FString::ConstructFromPtrSize(Start, UE_PTRDIFF_TO_INT32(End - Start)).TrimStartAndEnd().TrimQuotes();
			if (!Path.IsEmpty() && Path != TEXT("None"))
			{
				return ImportsAsObject(ObjectProperty, Start);
			}
		}
		return true;
	}

	/** Whether the text is one complete value for a field that isn't a plain number. */
	bool IsCompleteFieldValue(TNotNull<const FProperty*> InProperty, const FString& InText)
	{
		const TCHAR* Text = *InText;
		const bool bIsContainer = InProperty->IsA<FArrayProperty>() || InProperty->IsA<FSetProperty>();
		const bool bIsComposite = bIsContainer || InProperty->IsA<FStructProperty>();
		// An empty container exports as empty text, which reads back as one.
		if (bIsContainer && InText.TrimStartAndEnd().IsEmpty())
		{
			return true;
		}
		if (bIsComposite)
		{
			const bool bIsParsed = ParseStrictValue(InProperty, Text);
			if (!bIsParsed)
			{
				return false;
			}
		}
		else
		{
			// Read as the property bag reads it, which takes, say, a name or a string with spaces whole.
			Text = ImportIntoScratchValue(InProperty, Text, PPF_None);
			if (!Text)
			{
				return false;
			}
		}
		SkipWhitespace(Text);
		return *Text == TEXT('\0');
	}

	/**
	 * A field's value as text. Property export prints floats with six decimals, which would turn a small value into zero
	 * when a script sets back what it read, so a float field gets the fewest decimals that read back as the same value.
	 */
	FString GetFieldValueText(const FInstancedPropertyBag& InState, const FPropertyBagPropertyDesc& InDesc)
	{
		const TValueOrError<double, EPropertyBagResult> Number = InState.GetValueDouble(InDesc.Name);
		if (!InDesc.ContainerTypes.IsEmpty() || !InDesc.IsNumericFloatType() || !Number.HasValue())
		{
			const TValueOrError<FString, EPropertyBagResult> Text = InState.GetValueSerializedString(InDesc.Name);
			return Text.HasValue() ? Text.GetValue() : FString();
		}

		const double Value = Number.GetValue();
		const bool bIsSinglePrecision = InDesc.ValueType == EPropertyBagPropertyType::Float;
		constexpr int32 MaxDecimals = 340;
		FString Text;
		for (int32 Decimals = 0; Decimals <= MaxDecimals; ++Decimals)
		{
			Text = FString::Printf(TEXT("%.*f"), Decimals, Value);
			const double ReadBack = FCString::Atod(*Text);
			if (bIsSinglePrecision ? static_cast<float>(ReadBack) == static_cast<float>(Value) : ReadBack == Value)
			{
				break;
			}
		}
		return Text;
	}

	/** A config-authored metadata value on a field. Metadata is editor-only, so it is empty outside the editor. */
	FString GetMetaDataText(const FPropertyBagPropertyDesc& InDesc, const FName InKey)
	{
#if WITH_EDITOR
		if (InDesc.HasMetaData(InKey))
		{
			return InDesc.GetMetaData(InKey);
		}
#endif
		return FString();
	}

	TOptional<double> GetMetaDataNumber(const FPropertyBagPropertyDesc& InDesc, const FName InKey)
	{
		const FString Text = GetMetaDataText(InDesc, InKey);
		return Text.IsEmpty() ? TOptional<double>() : TOptional<double>(FCString::Atod(*Text));
	}

	const FName ClampMinKey("ClampMin");
	const FName ClampMaxKey("ClampMax");
	const FName UIMinKey("UIMin");
	const FName UIMaxKey("UIMax");
	const FName UnitsKey("Units");
	const FName ToolTipKey("ToolTip");
	const FName CategoryKey("Category");

	/** Whether a number is within the field's authored ClampMin and ClampMax. */
	bool IsWithinClamp(const FPropertyBagPropertyDesc& InDesc, const double InValue)
	{
		const TOptional<double> Min = GetMetaDataNumber(InDesc, ClampMinKey);
		const TOptional<double> Max = GetMetaDataNumber(InDesc, ClampMaxKey);
		return (!Min.IsSet() || InValue >= Min.GetValue()) && (!Max.IsSet() || InValue <= Max.GetValue());
	}

	/** A plain numeric field's value, for range checks; unset for any other field. */
	TOptional<double> GetNumericValue(const FPropertyBagPropertyDesc& InDesc, const void* InValue)
	{
		const FNumericProperty* NumericProperty = CastField<FNumericProperty>(InDesc.CachedProperty);
		if (!NumericProperty || NumericProperty->IsEnum() || !InDesc.ContainerTypes.IsEmpty())
		{
			return TOptional<double>();
		}
		return NumericProperty->IsFloatingPoint()
			? NumericProperty->GetFloatingPointPropertyValue(InValue)
			: static_cast<double>(NumericProperty->GetSignedIntPropertyValue(InValue));
	}

	/**
	 * Sets one field from text. A property bag stores an unparsable number as zero, and a number its type cannot hold,
	 * such as a fraction for an integer, as a different value, so a number is parsed first and read back once set.
	 */
	bool SetFieldValue(FInstancedPropertyBag& InOutState, const FPropertyBagPropertyDesc& InDesc, const FString& InValue)
	{
		const bool bIsNumber = InDesc.ContainerTypes.IsEmpty() && (InDesc.IsNumericFloatType() || InDesc.IsNumericIntegralType());
		const FString Trimmed = InValue.TrimStartAndEnd();
		double Requested = 0.0;
		if (bIsNumber && !IsDecimalNumber(Trimmed, InDesc.IsNumericIntegralType()))
		{
			return false;
		}
		if (!bIsNumber && (!InDesc.CachedProperty || !IsCompleteFieldValue(InDesc.CachedProperty, InValue)))
		{
			return false;
		}
		if (bIsNumber)
		{
			Requested = FCString::Atod(*Trimmed);
		}
		// An out-of-range number parses as infinite, which no field can hold and which would make the read-back tolerance infinite.
		if (bIsNumber && !FMath::IsFinite(Requested))
		{
			return false;
		}
		if (bIsNumber && !IsWithinClamp(InDesc, Requested))
		{
			return false;
		}
		if (bIsNumber && InDesc.IsNumericIntegralType() && Requested != FMath::RoundToDouble(Requested))
		{
			return false;
		}
		const EPropertyBagResult SetResult = InOutState.SetValueSerializedString(InDesc.Name, bIsNumber ? Trimmed : InValue);
		if (SetResult != EPropertyBagResult::Success)
		{
			return false;
		}
		if (!bIsNumber)
		{
			const bool bIsReference = InDesc.ContainerTypes.IsEmpty() && (InDesc.ValueType == EPropertyBagPropertyType::Object
				|| InDesc.ValueType == EPropertyBagPropertyType::SoftObject || InDesc.ValueType == EPropertyBagPropertyType::Class
				|| InDesc.ValueType == EPropertyBagPropertyType::SoftClass);
			if (bIsReference && !Trimmed.IsEmpty() && Trimmed != TEXT("None"))
			{
				const TValueOrError<FString, EPropertyBagResult> Stored = InOutState.GetValueSerializedString(InDesc.Name);
				return Stored.HasValue() && !Stored.GetValue().IsEmpty() && Stored.GetValue() != TEXT("None");
			}
			return true;
		}

		const TValueOrError<double, EPropertyBagResult> Stored = InOutState.GetValueDouble(InDesc.Name);
		const double Tolerance = FMath::Max(1.0e-6, FMath::Abs(Requested) * 1.0e-6);
		// The absolute tolerance would otherwise accept a tiny value that a float can't hold and stores as zero.
		const bool bIsLostToZero = Stored.HasValue() && Stored.GetValue() == 0.0 && Requested != 0.0;
		return Stored.HasValue() && !bIsLostToZero && FMath::IsNearlyEqual(Stored.GetValue(), Requested, Tolerance);
	}
}

void UCharacterMaterialEditTool::Initialize(const FInitParams& InParams)
{
	// Seed committed + working copies and metadata. No broadcast.
	State = InParams.InitialState;
	WorkingState = InParams.InitialState;
	TransactionSessionName = InParams.TransactionSessionName;
	ToolName = InParams.ToolName;
	Config = InParams.Config;
}

void UCharacterMaterialEditTool::PreviewState(const FInstancedStruct& InState)
{
	// Live edit: update WorkingState and repaint; Commit() publishes.
	WorkingState = InState;

	NotifyChanged();
}

void UCharacterMaterialEditTool::SetState(const FInstancedStruct& InState)
{
	// Restore a host-held value: align committed + working state, repaint, no persist.
	State = InState;
	WorkingState = InState;

	NotifyChanged();
}

const FInstancedStruct& UCharacterMaterialEditTool::GetState() const
{
	return WorkingState;
}

const FInstancedStruct& UCharacterMaterialEditTool::GetCommittedState() const
{
	return State;
}

void UCharacterMaterialEditTool::NotifyEdited()
{
	// Live edit: repaint only. Persistence happens on Commit().
	NotifyChanged();
}

void UCharacterMaterialEditTool::Commit()
{
	// No-op if unchanged -- avoids an empty undo transaction.
	if (WorkingState == State)
	{
		return;
	}

#if WITH_EDITOR
	// Modify() snapshots the old State so undo restores the pre-edit value.
	const FText TransactionLabel = TransactionSessionName.IsEmptyOrWhitespace()
		? LOCTEXT("CommitState", "Edit Character Tool State")
		: TransactionSessionName;

	FScopedTransaction Transaction(TransactionLabel);
	Modify();
#endif

	State = WorkingState;

	NotifyCommitted();
}

namespace UE::CharacterEditTools::MaterialEditTool::Private
{
	/** A field as scripts read it: its type, value as text, default and the metadata the config authored for it. */
	FCharacterMaterialEditField MakeField(const FInstancedPropertyBag& InState, const FPropertyBagPropertyDesc& InDesc, const UCharacterMaterialEditConfig* InConfig)
	{
		FCharacterMaterialEditField Field;
		Field.Name = InDesc.Name;
		Field.Type = StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(InDesc.ValueType));
		if (InDesc.ValueTypeObject)
		{
			Field.Type += FString::Printf(TEXT(":%s"), *InDesc.ValueTypeObject->GetName());
		}
		const EPropertyBagContainerType Container = InDesc.ContainerTypes.GetFirstContainerType();
		if (Container != EPropertyBagContainerType::None)
		{
			Field.Type = FString::Printf(TEXT("%s of %s"), *StaticEnum<EPropertyBagContainerType>()->GetNameStringByValue(static_cast<int64>(Container)), *Field.Type);
		}
		Field.Value = GetFieldValueText(InState, InDesc);

		if (InConfig)
		{
			const FInstancedPropertyBag& Defaults = InConfig->CustomPropertiesStruct;
			if (const FPropertyBagPropertyDesc* DefaultDesc = Defaults.FindPropertyDescByName(InDesc.Name))
			{
				Field.DefaultValue = GetFieldValueText(Defaults, *DefaultDesc);
			}
		}
		Field.ClampMin = GetMetaDataNumber(InDesc, ClampMinKey);
		Field.ClampMax = GetMetaDataNumber(InDesc, ClampMaxKey);
		Field.UIMin = GetMetaDataNumber(InDesc, UIMinKey);
		Field.UIMax = GetMetaDataNumber(InDesc, UIMaxKey);
		Field.Units = GetMetaDataText(InDesc, UnitsKey);
		Field.ToolTip = GetMetaDataText(InDesc, ToolTipKey);
		Field.Category = GetMetaDataText(InDesc, CategoryKey);
		return Field;
	}
}

TArray<FCharacterMaterialEditField> UCharacterMaterialEditTool::GetFields() const
{
	using namespace UE::CharacterEditTools::MaterialEditTool::Private;

	TArray<FCharacterMaterialEditField> Fields;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetFields"));
	if (!bIsAttached)
	{
		return Fields;
	}

	FInstancedPropertyBag Bag;
	const bool bIsCopied = CopyToBag(State, Bag);
	if (!bIsCopied)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetFields: tool '%s' has no property-bag fields to read."), *ToolName.ToString()));
		return Fields;
	}

	for (const FPropertyBagPropertyDesc& Desc : Bag.GetPropertyBagStruct()->GetPropertyDescs())
	{
		Fields.Add(MakeField(Bag, Desc, Config));
	}
	return Fields;
}

FInstancedPropertyBag UCharacterMaterialEditTool::GetValues() const
{
	using namespace UE::CharacterEditTools::MaterialEditTool::Private;

	FInstancedPropertyBag Bag;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetValues"));
	if (!bIsAttached)
	{
		return Bag;
	}
	const bool bIsCopied = CopyToBag(State, Bag);
	if (!bIsCopied)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetValues: tool '%s' has no property-bag fields to read."), *ToolName.ToString()));
	}
	return Bag;
}

FInstancedPropertyBag UCharacterMaterialEditTool::GetDefaultValues() const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetDefaultValues"));
	return bIsAttached && Config ? Config->CustomPropertiesStruct : FInstancedPropertyBag();
}

FInstancedPropertyBag UCharacterMaterialEditTool::SetValues(const FInstancedPropertyBag& Values)
{
	using namespace UE::CharacterEditTools::MaterialEditTool::Private;

	FInstancedPropertyBag Committed;
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetValues"));
	if (!Operation.IsAcquired())
	{
		return Committed;
	}

	// Built on the working state, as every edit is, so an edit the user is still previewing is kept.
	FInstancedPropertyBag Bag;
	const bool bIsWorkingCopied = CopyToBag(WorkingState, Bag);
	const bool bIsCommittedCopied = CopyToBag(State, Committed);
	const bool bIsCopied = bIsWorkingCopied && bIsCommittedCopied;
	if (!bIsCopied)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: tool '%s' has no property-bag fields to set."), *ToolName.ToString()));
		return FInstancedPropertyBag();
	}
	const UPropertyBag* SourceStruct = Values.GetPropertyBagStruct();
	if (!SourceStruct)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetValues: pass a property bag, such as the one get_values gives."));
		return FInstancedPropertyBag();
	}

	for (const FPropertyBagPropertyDesc& SourceDesc : SourceStruct->GetPropertyDescs())
	{
		const FPropertyBagPropertyDesc* TargetDesc = Bag.FindPropertyDescByName(SourceDesc.Name);
		const FPropertyBagPropertyDesc* CommittedDesc = Committed.FindPropertyDescByName(SourceDesc.Name);
		if (!TargetDesc || !CommittedDesc)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: tool '%s' has no field named '%s'; get_fields lists them."),
				*ToolName.ToString(), *SourceDesc.Name.ToString()));
			return FInstancedPropertyBag();
		}
		if (!TargetDesc->CompatibleType(SourceDesc))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: '%s' must be a %s value."),
				*SourceDesc.Name.ToString(), *StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(TargetDesc->ValueType))));
			return FInstancedPropertyBag();
		}
		// CompatibleType checks the class of an Object reference only; a soft or class reference must match too.
		const bool bIsClassedReference = TargetDesc->ValueType == EPropertyBagPropertyType::SoftObject
			|| TargetDesc->ValueType == EPropertyBagPropertyType::Class
			|| TargetDesc->ValueType == EPropertyBagPropertyType::SoftClass;
		const UClass* TargetClass = Cast<UClass>(TargetDesc->ValueTypeObject);
		const UClass* SourceClass = Cast<UClass>(SourceDesc.ValueTypeObject);
		if (bIsClassedReference && TargetClass && (!SourceClass || !SourceClass->IsChildOf(TargetClass)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: '%s' must reference a %s."),
				*SourceDesc.Name.ToString(), *TargetClass->GetName()));
			return FInstancedPropertyBag();
		}

		const void* SourceValue = SourceDesc.CachedProperty->ContainerPtrToValuePtr<void>(Values.GetValue().GetMemory());
		const void* CommittedValue = CommittedDesc->CachedProperty->ContainerPtrToValuePtr<void>(Committed.GetValue().GetMemory());
		// A whole bag from get_values repeats the committed values, which would otherwise overwrite a preview with them.
		if (TargetDesc->CachedProperty->Identical(CommittedValue, SourceValue))
		{
			continue;
		}
		const TOptional<double> Number = GetNumericValue(SourceDesc, SourceValue);
		if (Number.IsSet() && !FMath::IsFinite(Number.GetValue()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: '%s' must be a finite number."), *SourceDesc.Name.ToString()));
			return FInstancedPropertyBag();
		}
		if (Number.IsSet() && !IsWithinClamp(*TargetDesc, Number.GetValue()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: %g is outside the range of '%s'; get_fields gives its clamp_min and clamp_max."),
				Number.GetValue(), *SourceDesc.Name.ToString()));
			return FInstancedPropertyBag();
		}
		void* TargetValue = TargetDesc->CachedProperty->ContainerPtrToValuePtr<void>(Bag.GetMutableValue().GetMemory());
		TargetDesc->CachedProperty->CopyCompleteValue(TargetValue, SourceValue);
	}

	FInstancedStruct NewState;
	NewState.InitializeAs(Bag.GetPropertyBagStruct(), Bag.GetValue().GetMemory());
	PreviewState(NewState);
	Commit();

	FInstancedPropertyBag Stored;
	CopyToBag(State, Stored);
	return Stored;
}

TArray<FCharacterMaterialEditField> UCharacterMaterialEditTool::SetFieldValues(const TMap<FName, FString>& Values)
{
	using namespace UE::CharacterEditTools::MaterialEditTool::Private;

	TArray<FCharacterMaterialEditField> SetFields;
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetFieldValues"));
	if (!Operation.IsAcquired())
	{
		return SetFields;
	}

	// Built on the working state, as every edit is, so an edit the user is still previewing, such as an open color
	// picker's, is kept rather than discarded by this commit.
	FInstancedPropertyBag Bag;
	const bool bIsCopied = CopyToBag(WorkingState, Bag);
	if (!bIsCopied)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetFieldValues: tool '%s' has no property-bag fields to set."), *ToolName.ToString()));
		return SetFields;
	}

	for (const TPair<FName, FString>& Value : Values)
	{
		const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(Value.Key);
		if (!Desc)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetFieldValues: tool '%s' has no field named '%s'; get_fields lists them."),
				*ToolName.ToString(), *Value.Key.ToString()));
			return SetFields;
		}
		const bool bIsSet = SetFieldValue(Bag, *Desc, Value.Value);
		if (!bIsSet)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetFieldValues: '%s' is not a valid value for '%s' (%s); get_fields gives its type and range."),
				*Value.Value, *Value.Key.ToString(), *StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(static_cast<int64>(Desc->ValueType))));
			return SetFields;
		}
	}

	FInstancedStruct NewState;
	NewState.InitializeAs(Bag.GetPropertyBagStruct(), Bag.GetValue().GetMemory());
	PreviewState(NewState);
	Commit();

	FInstancedPropertyBag Stored;
	const bool bIsStoredCopied = CopyToBag(State, Stored);
	if (bIsStoredCopied)
	{
		for (const TPair<FName, FString>& Value : Values)
		{
			if (const FPropertyBagPropertyDesc* Desc = Stored.FindPropertyDescByName(Value.Key))
			{
				SetFields.Add(MakeField(Stored, *Desc, Config));
			}
		}
	}
	return SetFields;
}

const UCharacterMaterialEditConfig* UCharacterMaterialEditTool::GetConfig() const
{
	return Config;
}

void UCharacterMaterialEditTool::SetTargetMeshes(const TMap<FName, TObjectPtr<USkeletalMesh>>& InMeshesByName,
	const TArray<FCharacterMaterialSlotRestriction>& InRestrictions)
{
	TArray<FCharacterMaterialEditTarget> Targets;
	for (const TPair<FName, TObjectPtr<USkeletalMesh>>& MeshPair : InMeshesByName)
	{
		if (!IsValid(MeshPair.Value))
		{
			continue;
		}

		for (const FSkeletalMaterial& Slot : MeshPair.Value->GetMaterials())
		{
			FCharacterMaterialEditTarget& Target = Targets.AddDefaulted_GetRef();
			Target.Slot.MeshName = MeshPair.Key;
			Target.Slot.MaterialSlotName = Slot.MaterialSlotName;
			Target.Material = Cast<UMaterialInstanceDynamic>(Slot.MaterialInterface);

			const FCharacterMaterialSlotRestriction* Restriction = InRestrictions.FindByPredicate(
				[&Target](const FCharacterMaterialSlotRestriction& Entry)
				{
					return Entry.Slot.MeshName == Target.Slot.MeshName && Entry.Slot.MaterialSlotName == Target.Slot.MaterialSlotName;
				});
			if (Restriction)
			{
				Target.bAcceptsEdits = Restriction->bAcceptsEdits;
				Target.SkippedParameters = Restriction->SkippedParameters;
			}
		}
	}

	SetTargetMaterials(Targets);
}

void UCharacterMaterialEditTool::SetTargetMaterials(TConstArrayView<FCharacterMaterialEditTarget> InTargets)
{
	TargetMaterials = TArray<FCharacterMaterialEditTarget>(InTargets);
	ApplyToTargets();
}

void UCharacterMaterialEditTool::Shutdown()
{
	TargetMaterials.Reset();
	Super::Shutdown();
}

void UCharacterMaterialEditTool::ApplyToTargets()
{
	if (!Config || TargetMaterials.IsEmpty())
	{
		return;
	}

	const FConstStructView StateView(GetState());
	if (!StateView.GetScriptStruct())
	{
		return;
	}

	// Each mapping reads its source value(s) and writes its target slots' MIDs.
	const FCharacterMaterialEditApplyContext ApplyContext{ StateView, TargetMaterials };
	for (const TObjectPtr<UCharacterMaterialEditMapping>& Mapping : Config->Mappings)
	{
		if (IsValid(Mapping))
		{
			Mapping->Apply(ApplyContext);
		}
	}
}

void UCharacterMaterialEditTool::PostInitProperties()
{
	Super::PostInitProperties();

	// Only bind the self-apply on real instances, not the CDO.
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// Self-apply: OnChanged pushes state onto the materials, so the host needs no wiring.
	OnChanged.AddUObject(this, &UCharacterMaterialEditTool::ApplyToTargets);
}

void UCharacterMaterialEditTool::ReconcileAfterUndo()
{
	// Re-sync the NonTransactional working copy to the undo-restored State and repaint.
	WorkingState = State;

	NotifyChanged();
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"

#include "Algo/Find.h"
#include "CharacterEditToolsLog.h"
#include "Containers/UnrealString.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/Texture.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/Color.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/OutputDeviceNull.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "MaterialBakeAsset.h"
#include "MaterialBakeTool.h"
#include "Materials/MaterialInstanceConstant.h"
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditTool)

#define LOCTEXT_NAMESPACE "CharacterMaterialEditTool"

namespace
{
	/**
	 * Copies InSource's parameter values onto the parameters InTarget's parent also defines: only the values its instance
	 * chain overrides, or every effective value when bInOverriddenOnly is false. Static switches are never copied.
	 */
	void InheritMaterialParameters(const UMaterialInterface& InSource, UMaterialInstanceDynamic& InTarget, const TArray<FName>& InSkippedParameters, bool bInOverriddenOnly = true)
	{
		TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Parameters;
		InTarget.GetAllParametersOfType(EMaterialParameterType::Scalar, Parameters);
		for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
		{
			float Value = 0.0f;
			if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetScalarParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bInOverriddenOnly))
			{
				InTarget.SetScalarParameterValueByInfo(Pair.Key, Value);
			}
		}

		Parameters.Reset();
		InTarget.GetAllParametersOfType(EMaterialParameterType::Vector, Parameters);
		for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
		{
			FLinearColor Value;
			if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetVectorParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bInOverriddenOnly))
			{
				InTarget.SetVectorParameterValueByInfo(Pair.Key, Value);
			}
		}

		// A dynamic instance only sets double vectors by name, so layered parameters aren't distinguished here.
		Parameters.Reset();
		InTarget.GetAllParametersOfType(EMaterialParameterType::DoubleVector, Parameters);
		for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
		{
			FVector4d Value;
			if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetDoubleVectorParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bInOverriddenOnly))
			{
				InTarget.SetDoubleVectorParameterValue(Pair.Key.Name, FVector4(Value));
			}
		}

		Parameters.Reset();
		InTarget.GetAllParametersOfType(EMaterialParameterType::Texture, Parameters);
		for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Pair : Parameters)
		{
			UTexture* Value = nullptr;
			if (!InSkippedParameters.Contains(Pair.Key.Name) && InSource.GetTextureParameterValue(FHashedMaterialParameterInfo(Pair.Key), Value, bInOverriddenOnly))
			{
				InTarget.SetTextureParameterValueByInfo(Pair.Key, Value);
			}
		}
	}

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
			// The importer keeps the first value given for a member, so a repeated member would be silently dropped.
			TArray<const FProperty*, TInlineAllocator<8>> SeenMembers;
			return ParseList([&InOutText, Struct, &SeenMembers]()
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
						if (SeenMembers.Contains(*It))
						{
							return false;
						}
						SeenMembers.Add(*It);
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
		// A float field holds the nearest float to a decimal bound such as 0.1, which as a double lies just outside it,
		// so both sides are compared as the field stores them.
		const bool bIsSinglePrecision = InDesc.ContainerTypes.IsEmpty() && InDesc.ValueType == EPropertyBagPropertyType::Float;
		auto AsStored = [bIsSinglePrecision](const double InNumber)
		{
			return bIsSinglePrecision ? static_cast<double>(static_cast<float>(InNumber)) : InNumber;
		};
		const double Value = AsStored(InValue);
		return (!Min.IsSet() || Value >= AsStored(Min.GetValue())) && (!Max.IsSet() || Value <= AsStored(Max.GetValue()));
	}

	/** A plain numeric field's value, for range checks; unset for any other field. */
	TOptional<double> GetNumericValue(const FPropertyBagPropertyDesc& InDesc, const void* InValue)
	{
		const FNumericProperty* NumericProperty = CastField<FNumericProperty>(InDesc.CachedProperty);
		if (!NumericProperty || NumericProperty->IsEnum() || !InDesc.ContainerTypes.IsEmpty())
		{
			return TOptional<double>();
		}
		if (NumericProperty->IsFloatingPoint())
		{
			return NumericProperty->GetFloatingPointPropertyValue(InValue);
		}
		return NumericProperty->IsA<FUInt64Property>()
			? static_cast<double>(NumericProperty->GetUnsignedIntPropertyValue(InValue))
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

	/**
	 * Whether InState has the layout of InConfigName's state: the config's current one, or the one the tool already holds
	 * (a host may still be seeding an older schema). Any other layout would be read as the config's by field name.
	 */
	bool IsStateLayoutValid(const UCharacterMaterialEditConfig* InConfig, const FInstancedStruct* InCurrentState, const FInstancedStruct& InState)
	{
		const UScriptStruct* StateStruct = InState.GetScriptStruct();
		return StateStruct
			&& ((InConfig && StateStruct == InConfig->GetPropertiesStruct())
				|| (InCurrentState && StateStruct == InCurrentState->GetScriptStruct()));
	}

	/** Copies InConfigName's state from InStates into a bag, raising a script error when the tool edits no such bag-backed config. */
	bool CopyConfigStateToBag(const TCHAR* InOperationName, const TMap<FName, FInstancedStruct>& InStates, FName InConfigName, FInstancedPropertyBag& OutBag)
	{
		const FInstancedStruct* State = InStates.Find(InConfigName);
		if (State && CopyToBag(*State, OutBag))
		{
			return true;
		}

		TArray<FName> ConfigNames;
		InStates.GenerateKeyArray(ConfigNames);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: no material config named '%s' with property-bag fields; valid configs: %s."),
			InOperationName, *InConfigName.ToString(), *FString::JoinBy(ConfigNames, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return false;
	}
}

void UCharacterMaterialEditTool::ApplyMaterialEditMappings(
	TNotNull<const UCharacterMaterialEditConfig*> InConfig,
	FConstStructView InState,
	TConstArrayView<FCharacterMaterialEditTarget> InTargets)
{
	if (!InState.GetScriptStruct() || InTargets.IsEmpty())
	{
		return;
	}

	// Each mapping reads its source value(s) and writes its target slots' MIDs.
	const FCharacterMaterialEditApplyContext ApplyContext{ InState, InTargets };
	for (const TObjectPtr<UCharacterMaterialEditMapping>& Mapping : InConfig->Mappings)
	{
		if (IsValid(Mapping))
		{
			Mapping->Apply(ApplyContext);
		}
	}
}

void UCharacterMaterialEditTool::Initialize(const FInitParams& InParams)
{
	// Seed config set and state; application is deferred until targets are attached. No broadcast.
	ConfigSet = InParams.ConfigSet;
	AppearanceState = InParams.InitialAppearanceState;
	MaterialOverrideState = InParams.InitialMaterialOverrideState;
	WorkingMaterialOverrideState = InParams.InitialMaterialOverrideState;
	ParameterStates = InParams.InitialParameterStates;
	WorkingParameterStates = InParams.InitialParameterStates;
	TransactionSessionName = InParams.TransactionSessionName;
	ToolName = InParams.ToolName;

	// Seed the default appearance so the tool reports a concrete state the host can persist right away.
	if (!AppearanceState.IsValid() && IsValid(ConfigSet))
	{
		AppearanceState.ActiveAppearanceName = ConfigSet->DefaultAppearance;
	}

	if (IsValid(ConfigSet))
	{
		ConfigSet->LogOverlappingConfigs();
	}
}

UCharacterMaterialEditConfigSet* UCharacterMaterialEditTool::GetConfigSet() const
{
	return ConfigSet;
}

void UCharacterMaterialEditTool::SetTargetMeshes(const TMap<FName, USkeletalMesh*>& InMeshesByName)
{
	// Release the old targets' replacements first; they are keyed to the meshes being detached.
	RestoreMaterials();

	TargetMeshesByName.Reset();
	ResolvedSlotsByMesh.Reset();
	bAllTargetMeshesAttached = true;

	// The bake came from the old targets' materials, so there is nothing to keep showing on the new ones.
	BakedSlotMaterials.Reset();
	BakedAppearance = NAME_None;
	for (const TPair<FName, USkeletalMesh*>& MeshPair : InMeshesByName)
	{
		if (!IsValid(MeshPair.Value))
		{
			bAllTargetMeshesAttached = false;
			continue;
		}

		const FCharacterMaterialReferenceMesh* ReferenceMesh = IsValid(ConfigSet) ? ConfigSet->ReferenceMeshes.Find(MeshPair.Key) : nullptr;
		if (!ReferenceMesh)
		{
			// No logical slot can resolve onto a mesh the config set doesn't know (likely a host wiring bug).
			UE_LOGF(LogCharacterEditTools, Warning,
				"Material edit tool: target mesh name '%ls' is not a reference mesh in the config set; ignoring it",
				*MeshPair.Key.ToString());
			bAllTargetMeshesAttached = false;
			continue;
		}

		TMap<FName, FName> ResolvedSlots;
		if (!ReferenceMesh->ResolveMaterialSlots(MeshPair.Value->GetMaterials(), MeshPair.Value->GetPathName(), MeshPair.Key, ResolvedSlots))
		{
			bAllTargetMeshesAttached = false;
			continue;
		}

		TargetMeshesByName.Add(MeshPair.Key, MeshPair.Value);
		ResolvedSlotsByMesh.Add(MeshPair.Key, MoveTemp(ResolvedSlots));
	}

	// Attaching/detaching re-syncs the targets to the current state without committing.
	TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
	ApplyToTargets();
}

bool UCharacterMaterialEditTool::AreAllTargetMeshesAttached() const
{
	return bAllTargetMeshesAttached;
}

void UCharacterMaterialEditTool::Shutdown()
{
	// Restore slots without notifying hosts during registry teardown.
	RestoreMaterials();
	PreviewAppearance = NAME_None;
	ParameterAppearance = NAME_None;
	BakedSlotMaterials.Reset();
	BakedAppearance = NAME_None;
	TargetMeshesByName.Reset();
	ResolvedSlotsByMesh.Reset();
	Super::Shutdown();
}

void UCharacterMaterialEditTool::ApplyToTargets()
{
	RestoreMaterials();
	ApplyAppearance();
	ApplyMaterialOverrides();
	ApplyParameters();
	ApplyBakedMaterials();

	OnMaterialsApplied.Broadcast();
	NotifyChanged();
}

FSkeletalMaterial* UCharacterMaterialEditTool::FindTargetSlot(const FCharacterMaterialMeshSlot& InSlot, USkeletalMesh*& OutMesh) const
{
	OutMesh = nullptr;

	const TWeakObjectPtr<USkeletalMesh>* FoundMesh = TargetMeshesByName.Find(InSlot.MeshName);
	USkeletalMesh* Mesh = FoundMesh ? FoundMesh->Get() : nullptr;
	const TMap<FName, FName>* ResolvedSlots = ResolvedSlotsByMesh.Find(InSlot.MeshName);
	const FName* ActualSlotName = ResolvedSlots ? ResolvedSlots->Find(InSlot.MaterialSlotName) : nullptr;
	if (!IsValid(Mesh) || !ActualSlotName)
	{
		return nullptr;
	}

	OutMesh = Mesh;
	return Algo::FindBy(Mesh->GetMaterials(), *ActualSlotName, &FSkeletalMaterial::MaterialSlotName);
}

void UCharacterMaterialEditTool::ReplaceSlotMaterial(TNotNull<USkeletalMesh*> InMesh, FSkeletalMaterial& InOutSlot, UMaterialInterface* InMaterial)
{
	FCharacterMaterialSlotBackup& Backup = MaterialBackups.AddDefaulted_GetRef();
	Backup.Mesh = InMesh;
	Backup.SlotName = InOutSlot.MaterialSlotName;
	Backup.Material = InOutSlot.MaterialInterface;

	InOutSlot.MaterialInterface = InMaterial;
}

bool UCharacterMaterialEditTool::RestoreMaterials()
{
	// Reverse order, so a slot replaced twice ends on its original material.
	bool bRestored = false;
	for (int32 Index = MaterialBackups.Num() - 1; Index >= 0; --Index)
	{
		const FCharacterMaterialSlotBackup& Backup = MaterialBackups[Index];
		if (USkeletalMesh* Mesh = Backup.Mesh.Get())
		{
			if (FSkeletalMaterial* Slot = Algo::FindBy(Mesh->GetMaterials(), Backup.SlotName, &FSkeletalMaterial::MaterialSlotName))
			{
				Slot->MaterialInterface = Backup.Material;
				bRestored = true;
			}
		}
	}

	MaterialBackups.Reset();
	PreviewMaterialInstances.Reset();
	OverrideRestrictions.Reset();
	return bRestored;
}

void UCharacterMaterialEditTool::ApplyAppearance()
{
	const UCharacterMaterialAppearance* Appearance = GetEffectiveAppearanceConfig();
	if (!IsValid(Appearance))
	{
		return;
	}

	// Every replacement is backed up, so a slot the next appearance doesn't author falls back to its original material.
	const bool bTemporary = !PreviewAppearance.IsNone();
	for (const UCharacterMaterialAppearanceSet* MaterialSet : Appearance->MaterialSets)
	{
		if (!IsValid(MaterialSet))
		{
			continue;
		}

		for (const TPair<FName, TSoftObjectPtr<UMaterialInterface>>& SlotPair : MaterialSet->SlotMaterials)
		{
			FCharacterMaterialMeshSlot Slot;
			Slot.MeshName = MaterialSet->MeshName;
			Slot.MaterialSlotName = SlotPair.Key;

			USkeletalMesh* Mesh = nullptr;
			FSkeletalMaterial* MaterialSlot = FindTargetSlot(Slot, Mesh);
			if (!MaterialSlot)
			{
				continue;
			}

			UMaterialInterface* ParentMaterial = SlotPair.Value.LoadSynchronous();
			if (!ParentMaterial)
			{
				continue;
			}

			// A MID of the authored parent (never of the slot's current MID, so re-applying never nests) lets the
			// parameter mappings drive it. The mesh slot keeps it alive.
			UMaterialInstanceDynamic* DynamicMaterial = UMaterialInstanceDynamic::Create(ParentMaterial, this);
			if (!DynamicMaterial)
			{
				UE_LOGF(LogCharacterEditTools, Warning,
					"Material edit tool: failed to create a dynamic material instance for slot '%ls' (parent '%ls')",
					*SlotPair.Key.ToString(), *ParentMaterial->GetName());
				continue;
			}

			if (bTemporary)
			{
				PreviewMaterialInstances.Add(DynamicMaterial);
				ApplyPreviewParameters(DynamicMaterial);
			}
			ReplaceSlotMaterial(Mesh, *MaterialSlot, DynamicMaterial);
		}
	}
}

void UCharacterMaterialEditTool::ApplyMaterialOverrides()
{
	bMaterialOverridesAppliedSuccessfully = true;
	const FName Appearance = GetEffectiveAppearance();
	for (const FCharacterMaterialOverride& Override : WorkingMaterialOverrideState.Overrides)
	{
		if (!Override.bEnabled || Override.Material.IsNull())
		{
			continue;
		}

		const FCharacterMaterialEditOverride* OverrideConfig = FindMaterialOverrideConfig(Override.Slot);
		if (!OverrideConfig || !OverrideConfig->bAllowOverride)
		{
			continue;
		}

		if (!OverrideConfig->AllowedAppearances.IsEmpty() && !OverrideConfig->AllowedAppearances.Contains(Appearance))
		{
			continue;
		}

		USkeletalMesh* Mesh = nullptr;
		FSkeletalMaterial* MaterialSlot = FindTargetSlot(Override.Slot, Mesh);
		if (!MaterialSlot)
		{
			continue;
		}

		UMaterialInterface* ParentMaterial = Override.Material.LoadSynchronous();
		if (!ParentMaterial)
		{
			UE_LOGF(LogCharacterEditTools, Warning,
				"Material edit tool: skipping override for slot '%ls' of '%ls': material '%ls' could not be loaded",
				*Override.Slot.MaterialSlotName.ToString(), *Override.Slot.MeshName.ToString(), *Override.Material.ToString());
			bMaterialOverridesAppliedSuccessfully = false;
			continue;
		}

		UMaterialInstanceDynamic* DynamicMaterial = UMaterialInstanceDynamic::Create(ParentMaterial, this);
		if (!DynamicMaterial)
		{
			bMaterialOverridesAppliedSuccessfully = false;
			continue;
		}

		if (Override.bInheritParameters && MaterialSlot->MaterialInterface)
		{
			InheritMaterialParameters(*MaterialSlot->MaterialInterface, *DynamicMaterial, OverrideConfig->SkipInheritanceParameters);
		}

		ReplaceSlotMaterial(Mesh, *MaterialSlot, DynamicMaterial);

		// Parameters write the override like any slot MID, unless it opts out of inheriting them. A later entry for the
		// same slot replaced its material, so it also replaces the restriction.
		FCharacterMaterialSlotRestriction* Restriction = Algo::FindBy(OverrideRestrictions, Override.Slot, &FCharacterMaterialSlotRestriction::Slot);
		if (!Restriction)
		{
			Restriction = &OverrideRestrictions.AddDefaulted_GetRef();
			Restriction->Slot = Override.Slot;
		}
		Restriction->bAcceptsEdits = Override.bInheritParameters;
		Restriction->SkippedParameters = OverrideConfig->SkipInheritanceParameters;
	}
}

void UCharacterMaterialEditTool::ApplyParameters(FName InConfigName)
{
	// Parameter mappings must not overwrite a temporary appearance's own parameters (e.g. a matcap's color).
	if (!IsValid(ConfigSet) || !PreviewAppearance.IsNone() || WorkingParameterStates.IsEmpty())
	{
		return;
	}

	// Targets are the current slot MIDs, addressed by logical slot so mappings stay independent of mesh layouts.
	TArray<FCharacterMaterialEditTarget> Targets;
	for (const TPair<FName, TMap<FName, FName>>& MeshSlots : ResolvedSlotsByMesh)
	{
		const TWeakObjectPtr<USkeletalMesh>* FoundMesh = TargetMeshesByName.Find(MeshSlots.Key);
		USkeletalMesh* Mesh = FoundMesh ? FoundMesh->Get() : nullptr;
		if (!IsValid(Mesh))
		{
			continue;
		}

		for (const TPair<FName, FName>& Slot : MeshSlots.Value)
		{
			const FSkeletalMaterial* MaterialSlot = Algo::FindBy(Mesh->GetMaterials(), Slot.Value, &FSkeletalMaterial::MaterialSlotName);
			if (!MaterialSlot)
			{
				continue;
			}

			FCharacterMaterialEditTarget& Target = Targets.AddDefaulted_GetRef();
			Target.Slot.MeshName = MeshSlots.Key;
			Target.Slot.MaterialSlotName = Slot.Key;
			Target.Material = Cast<UMaterialInstanceDynamic>(MaterialSlot->MaterialInterface);

			const FCharacterMaterialSlotRestriction* Restriction = Algo::FindBy(OverrideRestrictions, Target.Slot, &FCharacterMaterialSlotRestriction::Slot);
			if (Restriction)
			{
				Target.bAcceptsEdits = Restriction->bAcceptsEdits;
				Target.SkippedParameters = Restriction->SkippedParameters;
			}
		}
	}

	// Reapplying the other configs on a single-config edit would let an unchanged config that maps the same
	// parameter overwrite the edit, and would rerun their texture loads on every drag.
	for (const TPair<FName, FInstancedStruct>& StatePair : WorkingParameterStates)
	{
		if (!InConfigName.IsNone() && StatePair.Key != InConfigName)
		{
			continue;
		}

		if (const UCharacterMaterialEditConfig* Config = ConfigSet->FindConfig(StatePair.Key))
		{
			ApplyMaterialEditMappings(Config, FConstStructView(StatePair.Value), Targets);
		}
	}
}

void UCharacterMaterialEditTool::SetActiveAppearance(FName InAppearanceName)
{
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetActiveAppearance"));
	if (!Operation.IsAcquired())
	{
		return;
	}

	// An unknown key would be saved as the character's appearance and leave it with no materials. Appearances hidden
	// from the picker stay selectable by key.
	if (InAppearanceName.IsNone() || !HasAppearance(InAppearanceName))
	{
		const TArray<FName> Names = GetAppearanceNames();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetActiveAppearance: no appearance named '%s'; valid appearances: %s."),
			*InAppearanceName.ToString(), *FString::JoinBy(Names, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return;
	}

	// Committed even when the tool already shows it: the asset is the source of truth and may hold another appearance
	// that the tool hasn't been re-seeded with yet, and the commit writes the choice to the asset. It also drops any
	// temporary appearance and its preview parameters.
	CommitAppearance(InAppearanceName);
}

void UCharacterMaterialEditTool::CommitAppearance(FName InAppearanceName)
{
	ParameterAppearance = NAME_None;
	PreviewAppearance = NAME_None;

	// Transact the appearance only; reconcile paths (bSuppressCommit) open no transaction.
	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("SetActiveAppearance", "Set Preview Material"), !bSuppressCommit);
		Modify();
#endif
		AppearanceState.ActiveAppearanceName = InAppearanceName;
	}

	ApplyToTargets();

	if (!bSuppressCommit)
	{
		UE_LOGF(LogCharacterEditTools, Display, "Material edit tool: set active appearance '%ls'", *InAppearanceName.ToString());
		OnCommitted.Broadcast();
	}
}

bool UCharacterMaterialEditTool::SetPreviewAppearance(FName InAppearanceName)
{
	if (InAppearanceName.IsNone() || !HasAppearance(InAppearanceName))
	{
		return false;
	}

	if (ParameterAppearance != InAppearanceName)
	{
		ParameterAppearance = NAME_None;
	}
	PreviewAppearance = InAppearanceName;
	ApplyToTargets();
	return true;
}

void UCharacterMaterialEditTool::ClearPreviewAppearance()
{
	if (!PreviewAppearance.IsNone())
	{
		ParameterAppearance = NAME_None;
		PreviewAppearance = NAME_None;
		ApplyToTargets();
	}
}

FName UCharacterMaterialEditTool::GetPreviewAppearance() const
{
	return PreviewAppearance;
}

FName UCharacterMaterialEditTool::GetEffectiveAppearance() const
{
	return PreviewAppearance.IsNone() ? GetActiveAppearance() : PreviewAppearance;
}

bool UCharacterMaterialEditTool::HasAppearance(FName InAppearanceName) const
{
	return IsValid(ConfigSet) && IsValid(ConfigSet->FindAppearance(InAppearanceName));
}

void UCharacterMaterialEditTool::SetPreviewMaterialParameters(FName InAppearanceName, FLinearColor InColor, float InOpacity)
{
	ParameterAppearance = InAppearanceName;
	PreviewColor = InColor;
	PreviewOpacity = FMath::Clamp(InOpacity, 0.0f, 1.0f);
	if (PreviewAppearance == ParameterAppearance && !PreviewAppearance.IsNone())
	{
		for (const TWeakObjectPtr<UMaterialInstanceDynamic>& Material : PreviewMaterialInstances)
		{
			if (UMaterialInstanceDynamic* MID = Material.Get())
			{
				ApplyPreviewParameters(MID);
			}
		}
	}
}

void UCharacterMaterialEditTool::ApplyPreviewParameters(UMaterialInstanceDynamic* InMaterial)
{
	if (!ParameterAppearance.IsNone() && PreviewAppearance == ParameterAppearance)
	{
		InMaterial->SetVectorParameterValue(TEXT("BaseColor"), PreviewColor);
		InMaterial->SetScalarParameterValue(TEXT("Opacity"), PreviewOpacity);
		InMaterial->SetScalarParameterValue(TEXT("Use BaseColor Map"), 0.0f);
	}
}

FName UCharacterMaterialEditTool::GetActiveAppearance() const
{
	// The persisted selection wins; the config-set default covers a state without one. Not written back.
	if (!AppearanceState.ActiveAppearanceName.IsNone())
	{
		return AppearanceState.ActiveAppearanceName;
	}

	return IsValid(ConfigSet) ? ConfigSet->DefaultAppearance : NAME_None;
}

FName UCharacterMaterialEditTool::ScriptGetActiveAppearance() const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetActiveAppearance"));
	return bIsAttached ? GetActiveAppearance() : NAME_None;
}

TArray<FName> UCharacterMaterialEditTool::GetAppearanceNames() const
{
	TArray<FName> Names;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetAppearanceNames"));
	if (bIsAttached)
	{
		for (const FCharacterMaterialAppearanceEntry& Entry : GetAppearances())
		{
			// None is the unset selection, so an unnamed appearance cannot be selected.
			if (!Entry.Key.IsNone())
			{
				Names.Add(Entry.Key);
			}
		}
	}

	return Names;
}

FText UCharacterMaterialEditTool::GetActiveDisplayName() const
{
	const FName ActiveAppearance = GetActiveAppearance();
	if (const UCharacterMaterialAppearance* Appearance = ConfigSet ? ConfigSet->FindAppearance(ActiveAppearance) : nullptr)
	{
		// Marked while the preview is baked, whether or not a bake has run yet.
		if (bPreviewBaked && !Appearance->DisplayName.IsEmpty() && CanBakeAppearance(ActiveAppearance))
		{
			return FText::Format(LOCTEXT("BakedActiveDisplayName", "{0} (Baked)"), Appearance->DisplayName);
		}

		return Appearance->DisplayName;
	}

	return FText::GetEmpty();
}

TArray<FCharacterMaterialAppearanceEntry> UCharacterMaterialEditTool::GetAppearances(bool bInIncludeHidden) const
{
	TArray<FCharacterMaterialAppearanceEntry> Appearances;
	if (!IsValid(ConfigSet))
	{
		return Appearances;
	}

	Appearances.Reserve(ConfigSet->Appearances.Num());
	for (const TPair<FName, TObjectPtr<UCharacterMaterialAppearance>>& AppearancePair : ConfigSet->Appearances)
	{
		if (IsValid(AppearancePair.Value) && (bInIncludeHidden || AppearancePair.Value->bUserSelectable))
		{
			FCharacterMaterialAppearanceEntry& Entry = Appearances.AddDefaulted_GetRef();
			Entry.Key = AppearancePair.Key;
			Entry.DisplayName = AppearancePair.Value->DisplayName;
		}
	}

	return Appearances;
}

FCharacterPreviewMaterialState UCharacterMaterialEditTool::GetAppearanceState() const
{
	return AppearanceState;
}

void UCharacterMaterialEditTool::SetAppearanceState(const FCharacterPreviewMaterialState& InState)
{
	// Restore a host-held value; undo/redo go through ReconcileAfterUndo() instead.
	AppearanceState = InState;

	TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
	ApplyToTargets();
}

bool UCharacterMaterialEditTool::CanBakeAppearance(FName InAppearanceName) const
{
	const UCharacterMaterialAppearance* Appearance = ConfigSet ? ConfigSet->FindAppearance(InAppearanceName) : nullptr;
	return Appearance && Appearance->CanBake();
}

bool UCharacterMaterialEditTool::IsPreviewBaked() const
{
	return bPreviewBaked;
}

void UCharacterMaterialEditTool::SetPreviewBaked(bool bInPreviewBaked)
{
	if (bPreviewBaked == bInPreviewBaked)
	{
		return;
	}

	// Nothing for the host to persist: the choice isn't saved.
	UE_LOGF(LogCharacterEditTools, Display, "Material edit tool: preview baked %ls", bInPreviewBaked ? TEXT("enabled") : TEXT("disabled"));
	bPreviewBaked = bInPreviewBaked;
	bRebakeRequested = bInPreviewBaked;
	if (!bInPreviewBaked)
	{
		BakedSlotMaterials.Reset();
		BakedAppearance = NAME_None;
	}

	ApplyToTargets();
}

bool UCharacterMaterialEditTool::IsAutoBake() const
{
	return bAutoBake;
}

void UCharacterMaterialEditTool::SetAutoBake(bool bInAutoBake)
{
	if (bAutoBake != bInAutoBake)
	{
		UE_LOGF(LogCharacterEditTools, Display, "Material edit tool: auto bake %ls", bInAutoBake ? TEXT("enabled") : TEXT("disabled"));
	}

	bAutoBake = bInAutoBake;
}

void UCharacterMaterialEditTool::RebakePreview()
{
	if (!bPreviewBaked)
	{
		return;
	}

	UE_LOGF(LogCharacterEditTools, Display, "Material edit tool: rebake requested");
	bRebakeRequested = true;
	ApplyToTargets();
}

void UCharacterMaterialEditTool::ApplyBakedMaterials()
{
#if WITH_EDITOR
	// A temporary appearance shows unbaked; the baked materials return when it ends. An appearance that can't bake
	// shows unbaked too, and keeps the choice for one that can.
	const FName Appearance = GetEffectiveAppearance();
	if (!bPreviewBaked || !PreviewAppearance.IsNone() || !CanBakeAppearance(Appearance))
	{
		if (bPreviewBaked)
		{
			UE_LOGF(LogCharacterEditTools, Verbose, "Material edit tool: showing appearance '%ls' unbaked: %ls", *Appearance.ToString(),
				PreviewAppearance.IsNone() ? TEXT("it has no bake configuration") : TEXT("a temporary appearance is being previewed"));
		}

		return;
	}

	// Parameter edits keep showing the last bake until a rebake is requested.
	if (bRebakeRequested || BakedAppearance != Appearance)
	{
		bRebakeRequested = false;
		BakeAppearance(ConfigSet->FindAppearance(Appearance), Appearance);
	}

	for (const FCharacterBakedSlotMaterial& Baked : BakedSlotMaterials)
	{
		USkeletalMesh* Mesh = nullptr;
		FSkeletalMaterial* MaterialSlot = FindTargetSlot(Baked.Slot, Mesh);
		if (MaterialSlot && Baked.Material)
		{
			ReplaceSlotMaterial(Mesh, *MaterialSlot, Baked.Material);
		}
	}
#endif
}

#if WITH_EDITOR
namespace UE::CharacterMaterialEditTool::Private
{
	/**
	 * Bakes InAppearance's bound slots from the materials InFindSlotMaterial reports for them. The baked materials and
	 * their textures are transient objects outered to InOuter. OutBakedTextures holds the textures baked, keyed by the
	 * name of the bake output that produced each. Returns true only when every bound slot was baked.
	 */
	bool BakeAppearanceSlots(
		TNotNull<const UCharacterMaterialAppearance*> InAppearance,
		FName InAppearanceName,
		TNotNull<UObject*> InOuter,
		TFunctionRef<const UMaterialInterface*(const FCharacterMaterialMeshSlot&)> InFindSlotMaterial,
		TArray<FCharacterBakedSlotMaterial>& OutBakedSlots,
		TMap<FName, UTexture2D*>& OutBakedTextures)
	{
		OutBakedSlots.Reset();
		OutBakedTextures.Reset();
		const double StartTime = FPlatformTime::Seconds();

		FMaterialBakeOptions Options;
		Options.Destination = EMaterialBakeDestination::InMemory;
		Options.Outer = InOuter;

		// Each bound entry bakes a copy of its own material, which carries the bake-mode static switches, with every
		// parameter value the slot currently shows. A dynamic instance can't hold static switches, so the entry's
		// material stays the instance's parent.
		for (const FCharacterMaterialBakeBinding& Binding : InAppearance->BakeBindings)
		{
			const FMaterialBakeEntry* Entry = Algo::FindBy(InAppearance->GetBakeAsset()->Entries, Binding.EntryName, &FMaterialBakeEntry::Name);
			const UMaterialInterface* SlotMaterial = InFindSlotMaterial(Binding.Slot);
			if (!Entry || !Entry->Material || !SlotMaterial)
			{
				UE_LOGF(LogCharacterEditTools, Warning,
					"Material edit tool: skipping bake entry '%ls' of appearance '%ls': it needs a bake entry with a material and an attached slot '%ls' of '%ls'",
					*Binding.EntryName.ToString(), *InAppearanceName.ToString(), *Binding.Slot.MaterialSlotName.ToString(), *Binding.Slot.MeshName.ToString());
				continue;
			}

			// An entry bakes once, from its first bound slot. The baked material goes to every slot bound to the entry.
			if (Options.MaterialOverrides.Contains(Binding.EntryName))
			{
				UE_LOGF(LogCharacterEditTools, Verbose,
					"Material edit tool: bake entry '%ls' of appearance '%ls' is bound to several slots; baking it from the first, so slot '%ls' of '%ls' gets that bake",
					*Binding.EntryName.ToString(), *InAppearanceName.ToString(), *Binding.Slot.MaterialSlotName.ToString(), *Binding.Slot.MeshName.ToString());
				continue;
			}

			// Only a bake input: kept out of InOuter, where an assembly would otherwise find it among its generated objects.
			UMaterialInstanceDynamic* SourceMaterial = UMaterialInstanceDynamic::Create(Entry->Material, GetTransientPackage());
			if (!SourceMaterial)
			{
				continue;
			}

			InheritMaterialParameters(*SlotMaterial, *SourceMaterial, TArray<FName>(), false);
			Options.EntryNames.Add(Binding.EntryName);
			Options.MaterialOverrides.Add(Binding.EntryName, SourceMaterial);
		}

		if (Options.EntryNames.IsEmpty())
		{
			UE_LOGF(LogCharacterEditTools, Warning, "Material edit tool: nothing to bake for appearance '%ls': none of its bake entries could be used", *InAppearanceName.ToString());
			return false;
		}

		const FMaterialBakeResult Result = UE::MaterialBakeTool::BakeAsset(*InAppearance->GetBakeAsset(), Options);
		for (const FString& Warning : Result.Warnings)
		{
			UE_LOGF(LogCharacterEditTools, Warning, "Material edit tool: bake of appearance '%ls': %ls", *InAppearanceName.ToString(), *Warning);
		}

		if (!Result.bSuccess)
		{
			for (const FString& Error : Result.Errors)
			{
				UE_LOGF(LogCharacterEditTools, Error, "Material edit tool: bake of appearance '%ls' failed: %ls", *InAppearanceName.ToString(), *Error);
			}
			return false;
		}

		for (const TPair<FName, TObjectPtr<UTexture2D>>& TexturePair : Result.Textures)
		{
			OutBakedTextures.Add(TexturePair.Key, TexturePair.Value);
		}

		for (const FCharacterMaterialBakeBinding& Binding : InAppearance->BakeBindings)
		{
			const FMaterialBakeEntry* Entry = Algo::FindBy(InAppearance->GetBakeAsset()->Entries, Binding.EntryName, &FMaterialBakeEntry::Name);
			const TObjectPtr<UMaterialInstanceConstant>* BakedMaterial = Entry ? Result.Materials.Find(Entry->TargetMaterial.Name) : nullptr;
			if (BakedMaterial && *BakedMaterial)
			{
				FCharacterBakedSlotMaterial& Baked = OutBakedSlots.AddDefaulted_GetRef();
				Baked.Slot = Binding.Slot;
				Baked.Material = *BakedMaterial;
				Baked.MaterialName = Entry->TargetMaterial.Name;
			}
		}

		UE_LOGF(LogCharacterEditTools, Display, "Material edit tool: baked %d of %d entries of appearance '%ls' in %.0f ms",
			OutBakedSlots.Num(), InAppearance->BakeBindings.Num(), *InAppearanceName.ToString(), (FPlatformTime::Seconds() - StartTime) * 1000.0);

		return OutBakedSlots.Num() == InAppearance->BakeBindings.Num();
	}
}
#endif

void UCharacterMaterialEditTool::BakeAppearance(TNotNull<const UCharacterMaterialAppearance*> InAppearance, FName InAppearanceName)
{
#if WITH_EDITOR
	BakedAppearance = InAppearanceName;

	// The preview shows whatever did bake, so the result is only logged. The baked materials keep their textures alive.
	TMap<FName, UTexture2D*> BakedTextures;
	UE::CharacterMaterialEditTool::Private::BakeAppearanceSlots(InAppearance, InAppearanceName, this,
		[this](const FCharacterMaterialMeshSlot& InSlot) -> const UMaterialInterface*
		{
			USkeletalMesh* Mesh = nullptr;
			const FSkeletalMaterial* MaterialSlot = FindTargetSlot(InSlot, Mesh);
			return MaterialSlot ? MaterialSlot->MaterialInterface.Get() : nullptr;
		},
		BakedSlotMaterials, BakedTextures);
#endif
}

bool UCharacterMaterialEditTool::BakeMeshMaterials(
	TNotNull<const UCharacterMaterialEditConfigSet*> InConfigSet,
	FName InAppearanceName,
	const TMap<FName, USkeletalMesh*>& InMeshesByName,
	TNotNull<UObject*> InOuter,
	TArray<FCharacterBakedSlotMaterial>& OutBakedSlots,
	TMap<FName, UTexture2D*>& OutBakedTextures)
{
	OutBakedSlots.Reset();
	OutBakedTextures.Reset();

#if WITH_EDITOR
	const UCharacterMaterialAppearance* Appearance = InConfigSet->FindAppearance(InAppearanceName);
	if (!Appearance || !Appearance->CanBake())
	{
		UE_LOGF(LogCharacterEditTools, Error, "Material edit tool: appearance '%ls' has no bake configuration", *InAppearanceName.ToString());
		return false;
	}

	// Logical slots resolve onto the meshes the same way they do for an attached tool.
	TMap<FName, TMap<FName, FName>> ResolvedSlotsByMesh;
	for (const TPair<FName, USkeletalMesh*>& MeshPair : InMeshesByName)
	{
		const FCharacterMaterialReferenceMesh* ReferenceMesh = InConfigSet->ReferenceMeshes.Find(MeshPair.Key);
		TMap<FName, FName> ResolvedSlots;
		if (ReferenceMesh && MeshPair.Value
			&& ReferenceMesh->ResolveMaterialSlots(MeshPair.Value->GetMaterials(), MeshPair.Value->GetPathName(), MeshPair.Key, ResolvedSlots))
		{
			ResolvedSlotsByMesh.Add(MeshPair.Key, MoveTemp(ResolvedSlots));
		}
	}

	const auto FindSlot = [&InMeshesByName, &ResolvedSlotsByMesh](const FCharacterMaterialMeshSlot& InSlot) -> FSkeletalMaterial*
	{
		USkeletalMesh* Mesh = InMeshesByName.FindRef(InSlot.MeshName);
		const TMap<FName, FName>* ResolvedSlots = ResolvedSlotsByMesh.Find(InSlot.MeshName);
		const FName* ActualSlotName = ResolvedSlots ? ResolvedSlots->Find(InSlot.MaterialSlotName) : nullptr;
		if (!Mesh || !ActualSlotName)
		{
			return nullptr;
		}

		return Algo::FindBy(Mesh->GetMaterials(), *ActualSlotName, &FSkeletalMaterial::MaterialSlotName);
	};

	const bool bBaked = UE::CharacterMaterialEditTool::Private::BakeAppearanceSlots(Appearance, InAppearanceName, InOuter,
		[&FindSlot](const FCharacterMaterialMeshSlot& InSlot) -> const UMaterialInterface*
		{
			const FSkeletalMaterial* MaterialSlot = FindSlot(InSlot);
			return MaterialSlot ? MaterialSlot->MaterialInterface.Get() : nullptr;
		},
		OutBakedSlots, OutBakedTextures);

	// All or nothing: a partly baked mesh would mix baked and unbaked slots.
	if (!bBaked)
	{
		OutBakedSlots.Reset();
		OutBakedTextures.Reset();
		return false;
	}

	for (const FCharacterBakedSlotMaterial& Baked : OutBakedSlots)
	{
		if (FSkeletalMaterial* MaterialSlot = FindSlot(Baked.Slot))
		{
			MaterialSlot->MaterialInterface = Baked.Material;
		}
	}

	return true;
#else
	return false;
#endif
}

const UCharacterMaterialAppearance* UCharacterMaterialEditTool::GetEffectiveAppearanceConfig() const
{
	return IsValid(ConfigSet) ? ConfigSet->FindAppearance(GetEffectiveAppearance()) : nullptr;
}

TArray<FCharacterMaterialOverrideSlotInfo> UCharacterMaterialEditTool::GetMaterialOverrideSlots() const
{
	TArray<FCharacterMaterialOverrideSlotInfo> Slots;
	if (!IsValid(ConfigSet))
	{
		return Slots;
	}

	for (const TPair<FName, TObjectPtr<UCharacterMaterialEditOverrideConfig>>& OverridePair : ConfigSet->MaterialOverrides)
	{
		const UCharacterMaterialEditOverrideConfig* OverrideConfig = OverridePair.Value;
		if (!IsValid(OverrideConfig) || !ConfigSet->ReferenceMeshes.Contains(OverridePair.Key))
		{
			continue;
		}

		for (const FCharacterMaterialEditOverride& Override : OverrideConfig->Overrides)
		{
			if (!Override.bAllowOverride || Override.MaterialSlot.IsNone())
			{
				continue;
			}

			FCharacterMaterialMeshSlot Slot;
			Slot.MeshName = OverridePair.Key;
			Slot.MaterialSlotName = Override.MaterialSlot;
			if (Algo::FindBy(Slots, Slot, &FCharacterMaterialOverrideSlotInfo::Slot))
			{
				continue;
			}

			FCharacterMaterialOverrideSlotInfo& Info = Slots.AddDefaulted_GetRef();
			Info.Slot = Slot;
			Info.Label = Override.Label.IsEmpty()
				? FText::FromName(Override.MaterialSlot)
				: FText::Format(LOCTEXT("OverrideSlotLabel", "{0} ({1})"), Override.Label, FText::FromName(Override.MaterialSlot));
		}
	}

	return Slots;
}

FCharacterMaterialOverrideState UCharacterMaterialEditTool::GetMaterialOverrideState() const
{
	return WorkingMaterialOverrideState;
}

FCharacterMaterialOverrideState UCharacterMaterialEditTool::GetCommittedMaterialOverrideState() const
{
	return MaterialOverrideState;
}

TArray<FCharacterMaterialSlotRestriction> UCharacterMaterialEditTool::GetOverrideRestrictions() const
{
	return OverrideRestrictions;
}

bool UCharacterMaterialEditTool::DidMaterialOverridesApplySuccessfully() const
{
	return bMaterialOverridesAppliedSuccessfully;
}

void UCharacterMaterialEditTool::PreviewMaterialOverrides(const FCharacterMaterialOverrideState& InState)
{
	WorkingMaterialOverrideState = InState;
	ApplyToTargets();
}

void UCharacterMaterialEditTool::CommitMaterialOverrides()
{
	if (bSuppressCommit || WorkingMaterialOverrideState == MaterialOverrideState)
	{
		return;
	}

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("CommitMaterialOverrides", "Edit Material Overrides"));
	Modify();
#endif

	MaterialOverrideState = WorkingMaterialOverrideState;
	NotifyCommitted();

	if (bAutoBake)
	{
		RebakePreview();
	}
}

void UCharacterMaterialEditTool::SetMaterialOverrideState(const FCharacterMaterialOverrideState& InState)
{
	MaterialOverrideState = InState;
	WorkingMaterialOverrideState = InState;
	ApplyToTargets();
}

bool UCharacterMaterialEditTool::SetMaterialOverride(const FCharacterMaterialMeshSlot& InSlot, TSoftObjectPtr<UMaterialInterface> InMaterial,
	bool bInInheritParameters, bool bInEnabled)
{
	const FCharacterMaterialEditOverride* OverrideConfig = FindMaterialOverrideConfig(InSlot);
	if (!OverrideConfig || !OverrideConfig->bAllowOverride)
	{
		return false;
	}

	FCharacterMaterialOverrideState EditedState = WorkingMaterialOverrideState;
	FCharacterMaterialOverride* Override = Algo::FindBy(EditedState.Overrides, InSlot, &FCharacterMaterialOverride::Slot);
	if (!Override)
	{
		Override = &EditedState.Overrides.AddDefaulted_GetRef();
		Override->Slot = InSlot;
	}

	Override->Material = InMaterial;
	Override->bInheritParameters = bInInheritParameters;
	Override->bEnabled = bInEnabled;
	PreviewMaterialOverrides(EditedState);
	return true;
}

bool UCharacterMaterialEditTool::RemoveMaterialOverride(const FCharacterMaterialMeshSlot& InSlot)
{
	FCharacterMaterialOverrideState EditedState = WorkingMaterialOverrideState;
	const int32 NumRemoved = EditedState.Overrides.RemoveAll([&InSlot](const FCharacterMaterialOverride& InEntry)
		{
			return InEntry.Slot == InSlot;
		});
	if (NumRemoved == 0)
	{
		return false;
	}

	PreviewMaterialOverrides(EditedState);
	return true;
}

const FCharacterMaterialEditOverride* UCharacterMaterialEditTool::FindMaterialOverrideConfig(const FCharacterMaterialMeshSlot& InSlot) const
{
	if (!IsValid(ConfigSet))
	{
		return nullptr;
	}

	const TObjectPtr<UCharacterMaterialEditOverrideConfig>* OverrideConfig = ConfigSet->MaterialOverrides.Find(InSlot.MeshName);
	if (!OverrideConfig || !IsValid(*OverrideConfig))
	{
		return nullptr;
	}

	return Algo::FindBy((*OverrideConfig)->Overrides, InSlot.MaterialSlotName, &FCharacterMaterialEditOverride::MaterialSlot);
}

TArray<FName> UCharacterMaterialEditTool::GetParameterConfigNames() const
{
	TArray<FName> ConfigNames;
	WorkingParameterStates.GenerateKeyArray(ConfigNames);
	return ConfigNames;
}

bool UCharacterMaterialEditTool::HasParameterState(FName InConfigName) const
{
	return WorkingParameterStates.Contains(InConfigName);
}

UCharacterMaterialEditConfig* UCharacterMaterialEditTool::GetConfig(FName InConfigName) const
{
	return IsValid(ConfigSet) ? ConfigSet->FindConfig(InConfigName) : nullptr;
}

void UCharacterMaterialEditTool::PreviewState(FName InConfigName, const FInstancedStruct& InState)
{
	FInstancedStruct* WorkingState = WorkingParameterStates.Find(InConfigName);
	if (!WorkingState)
	{
		return;
	}

	if (!IsStateLayoutValid(GetConfig(InConfigName), WorkingState, InState))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Material edit tool: ignoring a preview of config '%ls' whose state layout does not match the config",
			*InConfigName.ToString());
		return;
	}

	// Live edit: parameters write onto the existing MIDs, so slot materials are not rebuilt.
	*WorkingState = InState;
	ApplyParameters(InConfigName);
	NotifyChanged();
}

void UCharacterMaterialEditTool::SetState(FName InConfigName, const FInstancedStruct& InState)
{
	const FInstancedStruct* WorkingState = WorkingParameterStates.Find(InConfigName);
	if (!WorkingState)
	{
		return;
	}

	if (!IsStateLayoutValid(GetConfig(InConfigName), WorkingState, InState))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Material edit tool: ignoring a new state for config '%ls' whose layout does not match the config",
			*InConfigName.ToString());
		return;
	}

	ParameterStates.Add(InConfigName, InState);
	WorkingParameterStates.Add(InConfigName, InState);
	ApplyParameters(InConfigName);
	NotifyChanged();
}

FInstancedStruct UCharacterMaterialEditTool::GetState(FName InConfigName) const
{
	const FInstancedStruct* WorkingState = WorkingParameterStates.Find(InConfigName);
	return WorkingState ? *WorkingState : FInstancedStruct();
}

FInstancedStruct UCharacterMaterialEditTool::GetCommittedState(FName InConfigName) const
{
	const FInstancedStruct* CommittedState = ParameterStates.Find(InConfigName);
	return CommittedState ? *CommittedState : FInstancedStruct();
}

void UCharacterMaterialEditTool::Commit(FName InConfigName)
{
	const FInstancedStruct* WorkingState = WorkingParameterStates.Find(InConfigName);
	const FInstancedStruct* CommittedState = ParameterStates.Find(InConfigName);
	if (!WorkingState || (CommittedState && *WorkingState == *CommittedState))
	{
		return;
	}

#if WITH_EDITOR
	// Modify() snapshots the committed states so undo restores the pre-edit value.
	const FText TransactionLabel = TransactionSessionName.IsEmptyOrWhitespace()
		? LOCTEXT("CommitState", "Edit Character Tool State")
		: TransactionSessionName;

	FScopedTransaction Transaction(TransactionLabel);
	Modify();
#endif

	ParameterStates.Add(InConfigName, *WorkingState);
	NotifyCommitted();

	if (bAutoBake)
	{
		RebakePreview();
	}
}

TArray<FCharacterMaterialEditField> UCharacterMaterialEditTool::GetFields(FName InConfigName) const
{
	TArray<FCharacterMaterialEditField> Fields;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetFields"));
	if (!bIsAttached)
	{
		return Fields;
	}

	FInstancedPropertyBag Bag;
	const bool bIsCopied = CopyConfigStateToBag(TEXT("GetFields"), ParameterStates, InConfigName, Bag);
	if (!bIsCopied)
	{
		return Fields;
	}

	const UCharacterMaterialEditConfig* Config = GetConfig(InConfigName);
	for (const FPropertyBagPropertyDesc& Desc : Bag.GetPropertyBagStruct()->GetPropertyDescs())
	{
		Fields.Add(MakeField(Bag, Desc, Config));
	}

	return Fields;
}

FInstancedPropertyBag UCharacterMaterialEditTool::GetValues(FName InConfigName) const
{
	FInstancedPropertyBag Bag;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetValues"));
	if (bIsAttached)
	{
		CopyConfigStateToBag(TEXT("GetValues"), ParameterStates, InConfigName, Bag);
	}

	return Bag;
}

FInstancedPropertyBag UCharacterMaterialEditTool::GetDefaultValues(FName InConfigName) const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetDefaultValues"));
	if (!bIsAttached)
	{
		return FInstancedPropertyBag();
	}

	const UCharacterMaterialEditConfig* Config = HasParameterState(InConfigName) ? GetConfig(InConfigName) : nullptr;
	if (!Config)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetDefaultValues: no material config named '%s'; valid configs: %s."),
			*InConfigName.ToString(), *FString::JoinBy(GetParameterConfigNames(), TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return FInstancedPropertyBag();
	}

	return Config->CustomPropertiesStruct;
}

FInstancedPropertyBag UCharacterMaterialEditTool::SetValues(FName InConfigName, const FInstancedPropertyBag& InValues)
{
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetValues"));
	if (!Operation.IsAcquired())
	{
		return FInstancedPropertyBag();
	}

	// Built on the working state, as every edit is, so an edit the user is still previewing is kept.
	FInstancedPropertyBag Bag;
	FInstancedPropertyBag Committed;
	const bool bIsCopied = CopyConfigStateToBag(TEXT("SetValues"), WorkingParameterStates, InConfigName, Bag)
		&& CopyConfigStateToBag(TEXT("SetValues"), ParameterStates, InConfigName, Committed);
	if (!bIsCopied)
	{
		return FInstancedPropertyBag();
	}

	const UPropertyBag* SourceStruct = InValues.GetPropertyBagStruct();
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
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetValues: config '%s' has no field named '%s'; get_fields lists them."),
				*InConfigName.ToString(), *SourceDesc.Name.ToString()));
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

		const void* SourceValue = SourceDesc.CachedProperty->ContainerPtrToValuePtr<void>(InValues.GetValue().GetMemory());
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
	PreviewState(InConfigName, NewState);
	Commit(InConfigName);

	FInstancedPropertyBag Stored;
	CopyToBag(ParameterStates.FindChecked(InConfigName), Stored);
	return Stored;
}

TArray<FCharacterMaterialEditField> UCharacterMaterialEditTool::SetFieldValues(FName InConfigName, const TMap<FName, FString>& InValues)
{
	TArray<FCharacterMaterialEditField> SetFields;
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetFieldValues"));
	if (!Operation.IsAcquired())
	{
		return SetFields;
	}

	// Built on the working state, as every edit is, so an edit the user is still previewing, such as an open color
	// picker's, is kept rather than discarded by this commit.
	FInstancedPropertyBag Bag;
	const bool bIsCopied = CopyConfigStateToBag(TEXT("SetFieldValues"), WorkingParameterStates, InConfigName, Bag);
	if (!bIsCopied)
	{
		return SetFields;
	}

	for (const TPair<FName, FString>& Value : InValues)
	{
		const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(Value.Key);
		if (!Desc)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetFieldValues: config '%s' has no field named '%s'; get_fields lists them."),
				*InConfigName.ToString(), *Value.Key.ToString()));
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
	PreviewState(InConfigName, NewState);
	Commit(InConfigName);

	FInstancedPropertyBag Stored;
	const bool bIsStoredCopied = CopyToBag(ParameterStates.FindChecked(InConfigName), Stored);
	if (bIsStoredCopied)
	{
		const UCharacterMaterialEditConfig* Config = GetConfig(InConfigName);
		for (const TPair<FName, FString>& Value : InValues)
		{
			if (const FPropertyBagPropertyDesc* Desc = Stored.FindPropertyDescByName(Value.Key))
			{
				SetFields.Add(MakeField(Stored, *Desc, Config));
			}
		}
	}

	return SetFields;
}

#if WITH_EDITOR
void UCharacterMaterialEditTool::PreEditUndo()
{
	Super::PreEditUndo();

	PreUndoMaterialOverrideState = MaterialOverrideState;
	PreUndoParameterStates = ParameterStates;
}
#endif

void UCharacterMaterialEditTool::ReconcileAfterUndo()
{
	// The tool shares one transaction object across channels, so only the channels whose committed state changed
	// were restored; the others keep their uncommitted previews.
	if (MaterialOverrideState != PreUndoMaterialOverrideState)
	{
		WorkingMaterialOverrideState = MaterialOverrideState;
	}

	for (const TPair<FName, FInstancedStruct>& StatePair : ParameterStates)
	{
		const FInstancedStruct* PreUndoState = PreUndoParameterStates.Find(StatePair.Key);
		if (!PreUndoState || *PreUndoState != StatePair.Value)
		{
			WorkingParameterStates.Add(StatePair.Key, StatePair.Value);
		}
	}

	PreUndoMaterialOverrideState = FCharacterMaterialOverrideState();
	PreUndoParameterStates.Reset();

	// Undoing a commit changes what the last auto bake was made from, the same as committing it did.
	if (bAutoBake)
	{
		bRebakeRequested = true;
	}

	ApplyToTargets();
}

#undef LOCTEXT_NAMESPACE

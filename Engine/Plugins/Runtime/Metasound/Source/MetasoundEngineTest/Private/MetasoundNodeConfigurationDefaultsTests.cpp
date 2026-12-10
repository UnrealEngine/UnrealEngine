// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundFrontendDocument.h"
#include "UObject/PropertyText.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "MetasoundNodeConfigurationDefaultsTests"

namespace Metasound::Test::NodeConfigurationDefaults
{
	static bool TryGetOptionValues(const FString& InSpec, TArray<FName>& OutValues, FString& OutError)
	{
		// Split from the end. ObjectMacros.h documents the external form as "Module.Class.Function",
		// so the function is the last segment and everything before it names the class - splitting
		// from the start would hand "/Script/Module" to the class lookup.
		FString ClassSpec;
		FString FunctionName;
		if (!InSpec.Split(TEXT("."), &ClassSpec, &FunctionName, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			OutError = FString::Printf(TEXT("GetOptions '%s' is not of the form Class.Function"), *InSpec);
			return false;
		}

		// Whatever qualification the spec carries, the class is the last segment of what is left.
		FString ClassName = ClassSpec;
		int32 ClassNameStart = INDEX_NONE;
		if (ClassSpec.FindLastChar(TEXT('.'), ClassNameStart) || ClassSpec.FindLastChar(TEXT('/'), ClassNameStart))
		{
			ClassName = ClassSpec.RightChop(ClassNameStart + 1);
		}

		UClass* OptionsClass = FindFirstObject<UClass>(*ClassName, EFindFirstObjectOptions::NativeFirst);
		if (!OptionsClass)
		{
			OutError = FString::Printf(TEXT("GetOptions class '%s' (from '%s') was not found"), *ClassName, *InSpec);
			return false;
		}

		UFunction* Function = OptionsClass->FindFunctionByName(*FunctionName);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("GetOptions function '%s' was not found on '%s'"), *FunctionName, *ClassName);
			return false;
		}

		const FArrayProperty* ReturnProperty = CastField<FArrayProperty>(Function->GetReturnProperty());
		if (!ReturnProperty)
		{
			OutError = FString::Printf(TEXT("GetOptions '%s' does not return an array"), *InSpec);
			return false;
		}

		TArray<uint8> Parameters;
		Parameters.SetNumZeroed(Function->ParmsSize);
		for (FProperty* Parameter = Function->PropertyLink; Parameter; Parameter = Parameter->PropertyLinkNext)
		{
			Parameter->InitializeValue_InContainer(Parameters.GetData());
		}

		OptionsClass->GetDefaultObject()->ProcessEvent(Function, Parameters.GetData());

		bool bRead = false;
		const void* ReturnValue = ReturnProperty->ContainerPtrToValuePtr<void>(Parameters.GetData());
		if (const FStructProperty* Inner = CastField<FStructProperty>(ReturnProperty->Inner))
		{
			if (Inner->Struct == FPropertyTextFName::StaticStruct())
			{
				for (const FPropertyTextFName& Option : *static_cast<const TArray<FPropertyTextFName>*>(ReturnValue))
				{
					OutValues.Add(Option.ValueString);
				}
				bRead = true;
			}
		}
		else if (CastField<FNameProperty>(ReturnProperty->Inner))
		{
			OutValues = *static_cast<const TArray<FName>*>(ReturnValue);
			bRead = true;
		}
		else if (CastField<FStrProperty>(ReturnProperty->Inner))
		{
			for (const FString& Option : *static_cast<const TArray<FString>*>(ReturnValue))
			{
				OutValues.Add(FName(*Option));
			}
			bRead = true;
		}

		for (FProperty* Parameter = Function->PropertyLink; Parameter; Parameter = Parameter->PropertyLinkNext)
		{
			Parameter->DestroyValue_InContainer(Parameters.GetData());
		}

		if (!bRead)
		{
			OutError = FString::Printf(TEXT("GetOptions '%s' returns an element type this test does not read"), *InSpec);
		}
		return bRead;
	}

	static bool TryGetDefaultAsName(const FProperty* InProperty, const void* InStructMemory, FName& OutValue)
	{
		if (const FNameProperty* NameProperty = CastField<FNameProperty>(InProperty))
		{
			OutValue = *NameProperty->ContainerPtrToValuePtr<FName>(InStructMemory);
			return true;
		}
		if (const FStrProperty* StrProperty = CastField<FStrProperty>(InProperty))
		{
			OutValue = FName(**StrProperty->ContainerPtrToValuePtr<FString>(InStructMemory));
			return true;
		}
		return false;
	}
}

TEST_CLASS(MetasoundNodeConfigurationDefaultsTests, "Audio.Metasound.NodeConfiguration.Defaults")
{
	TEST_METHOD(EveryConfiguredDefaultIsOneOfTheOfferedOptions)
	{
		using namespace Metasound::Test::NodeConfigurationDefaults;

		// Counts properties found, not defaults compared: without MetasoundExperimental loaded the only
		// configuration carrying GetOptions leaves its default unset, so a "compared something" guard
		// would fail a run in which nothing is wrong. Every offender below comes from one of these.
		int32 PropertiesWithOptions = 0;
		TArray<FString> Offenders;

		for (TObjectIterator<UScriptStruct> StructIt; StructIt; ++StructIt)
		{
			UScriptStruct* Struct = *StructIt;
			if (Struct == FMetaSoundFrontendNodeConfiguration::StaticStruct()
				|| !Struct->IsChildOf(FMetaSoundFrontendNodeConfiguration::StaticStruct()))
			{
				continue;
			}

			void* Memory = FMemory::Malloc(Struct->GetStructureSize(), Struct->GetMinAlignment());
			Struct->InitializeStruct(Memory);

			for (const FProperty* Property : TFieldRange<FProperty>(Struct))
			{
				const FString& Spec = Property->GetMetaData(TEXT("GetOptions"));
				if (Spec.IsEmpty())
				{
					continue;
				}

				++PropertiesWithOptions;

				FName DefaultValue;
				if (!TryGetDefaultAsName(Property, Memory, DefaultValue))
				{
					// Reported rather than skipped: an unreadable type is a property this test silently
					// stops covering, which is how a bad default would slip through unnoticed.
					Offenders.Add(FString::Printf(TEXT("%s::%s carries GetOptions on a %s, which this test cannot read"),
						*Struct->GetName(), *Property->GetName(), *Property->GetClass()->GetName()));
					continue;
				}

				if (DefaultValue.IsNone())
				{
					// Unset is a legitimate default; several configurations read None as "not chosen".
					continue;
				}

				const FString Where = FString::Printf(TEXT("%s::%s default '%s'"),
					*Struct->GetName(), *Property->GetName(), *DefaultValue.ToString());

				// Gathered rather than asserted one at a time, so a single run names every bad
				// default instead of stopping at whichever one the object iterator reached first.
				TArray<FName> Options;
				FString Error;
				if (!TryGetOptionValues(Spec, Options, Error))
				{
					Offenders.Add(FString::Printf(TEXT("%s: %s"), *Where, *Error));
				}
				else if (Options.IsEmpty())
				{
					// An empty list would satisfy nothing, and would let a Contains check pass vacuously.
					Offenders.Add(FString::Printf(TEXT("%s: '%s' offered no options"), *Where, *Spec));
				}
				else if (!Options.Contains(DefaultValue))
				{
					Offenders.Add(FString::Printf(TEXT("%s is not offered by '%s'. Offered: %s"),
						*Where, *Spec, *FString::JoinBy(Options, TEXT(", "), [](const FName Option) { return Option.ToString(); })));
				}
			}

			Struct->DestroyStruct(Memory);
			FMemory::Free(Memory);
		}

		ASSERT_THAT(IsTrue(PropertiesWithOptions > 0, TEXT("Found no node configuration property carrying GetOptions")));
		ASSERT_THAT(IsTrue(Offenders.IsEmpty(), *FString::Printf(TEXT("%d of %d properties carrying GetOptions failed. %s"),
			Offenders.Num(), PropertiesWithOptions, *FString::Join(Offenders, TEXT(" -- ")))));
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS

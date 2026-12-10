// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundNodeConfigurationTestOptions.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Transform.h"
#include "Delegates/Delegate.h"
#include "Misc/AssertionMacros.h"
#include "UObject/Class.h"
#include "UObject/PropertyText.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"

namespace Metasound::Experimental::Test
{
	TArray<FName> GetChooserOptions(const UStruct& InStruct, FName InPropertyName)
	{
		TArray<FName> Options;

		// WITH_EDITOR, not WITH_EDITORONLY_DATA: the metadata survives without the editor, but the
		// function it names often does not - a chooser provider is frequently #if WITH_EDITOR - and a
		// build with the metadata but no function would ensure on every property. Nothing is lost:
		// the automated node tests are EditorContext only.
#if WITH_EDITOR
		const FProperty* OptionProperty = InStruct.FindPropertyByName(InPropertyName);
		if (!ensureMsgf(OptionProperty, TEXT("%s has no property named %s."), *InStruct.GetName(), *InPropertyName.ToString()))
		{
			return Options;
		}

		static const FName GetOptionsName("GetOptions");
		const FString OptionsFunctionPath = OptionProperty->GetMetaData(GetOptionsName);
		if (!ensureMsgf(!OptionsFunctionPath.IsEmpty(), TEXT("%s::%s has no GetOptions metadata to enumerate."), *InStruct.GetName(), *InPropertyName.ToString()))
		{
			return Options;
		}

		// Resolution mirrors PropertyEditorUtils::GetPropertyOptions: the path names a static
		// UFUNCTION, called on its class default object.
		UFunction* OptionsFunction = FindObject<UFunction>(nullptr, *OptionsFunctionPath, EFindObjectFlags::ExactClass);
		if (!ensureMsgf(OptionsFunction && OptionsFunction->HasAnyFunctionFlags(EFunctionFlags::FUNC_Static), TEXT("Invalid GetOptions: %s"), *OptionsFunctionPath))
		{
			return Options;
		}

		const FArrayProperty* ReturnProperty = CastField<FArrayProperty>(OptionsFunction->GetReturnProperty());
		const FStructProperty* ElementProperty = ReturnProperty ? CastField<FStructProperty>(ReturnProperty->Inner) : nullptr;
		if (!ensureMsgf(ElementProperty && ElementProperty->Struct == FPropertyTextFName::StaticStruct(),
			TEXT("GetOptions %s must return TArray<FPropertyTextFName> to be enumerable."), *OptionsFunctionPath))
		{
			return Options;
		}

		DECLARE_DELEGATE_RetVal(TArray<FPropertyTextFName>, FGetChooserOptions);
		FEditorScriptExecutionGuard ScriptExecutionGuard;
		const TArray<FPropertyTextFName> OptionTexts =
			FGetChooserOptions::CreateUFunction(OptionsFunction->GetOuterUClass()->GetDefaultObject(), OptionsFunction->GetFName()).Execute();

		Algo::Transform(OptionTexts, Options, [](const FPropertyTextFName& OptionText) { return OptionText.ValueString; });
#endif // WITH_EDITOR

		return Options;
	}

	TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateChooserOptionConfigurations(const TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InSeed, FName InPropertyName)
	{
		TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> Configurations;

		const UScriptStruct* ConfigurationStruct = InSeed.GetScriptStruct();
		if (!ensure(ConfigurationStruct))
		{
			return Configurations;
		}

		const FNameProperty* OptionProperty = CastField<FNameProperty>(ConfigurationStruct->FindPropertyByName(InPropertyName));
		if (!ensureMsgf(OptionProperty, TEXT("%s::%s is not an FName property."), *ConfigurationStruct->GetName(), *InPropertyName.ToString()))
		{
			return Configurations;
		}

		for (const FName Option : GetChooserOptions(*ConfigurationStruct, InPropertyName))
		{
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& Configuration = Configurations.AddDefaulted_GetRef();
			Configuration.InitializeAsScriptStruct(ConfigurationStruct, InSeed.GetMemory());
			OptionProperty->SetPropertyValue_InContainer(Configuration.GetMutableMemory(), Option);
		}

		return Configurations;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS

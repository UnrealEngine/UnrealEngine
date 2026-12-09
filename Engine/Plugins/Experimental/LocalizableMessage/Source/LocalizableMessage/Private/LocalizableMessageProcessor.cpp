// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizableMessageProcessor.h"

#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "LocalizableMessage.h"
#include "LocalizableMessageBaseParameters.h"
#include "LocalizationContext.h"
#include "LocalizationOverrides.h"

DEFINE_LOG_CATEGORY(LogLocalizableMessageProcessor);

namespace LocalizableMessageProcessor
{

// Disable argument modifier evaluation for text created from a message
bool bAllowTextArgumentModifiers = false;
FAutoConsoleVariableRef CVarAllowTextArgumentModifiers(TEXT("Localization.Message.AllowTextArgumentModifiers"), bAllowTextArgumentModifiers, TEXT("Whether to allow message -> text conversion to use text-style argument modifiers (default: false)"));

ETextFormatFlags GetTextFormatFlags()
{
	return bAllowTextArgumentModifiers
		? ETextFormatFlags::Default
		: (ETextFormatFlags::Default & ~ETextFormatFlags::EvaluateArgumentModifiers);
}

}

FLocalizableMessageProcessor::FLocalizableMessageProcessor()
{

}

FLocalizableMessageProcessor::~FLocalizableMessageProcessor()
{
	ensure(LocalizeValueMapping.IsEmpty());
}

FText FLocalizableMessageProcessor::Localize(const FLocalizableMessage& Message, const FLocalizationContext& Context)
{
	return LocalizeInternal(Message, nullptr, Context);
}

FText FLocalizableMessageProcessor::Relocalize(const FLocalizableMessage& Message, const FText& PreviousText, const FLocalizationContext& Context)
{
	return LocalizeInternal(Message, &PreviousText, Context);
}

FText FLocalizableMessageProcessor::LocalizeInternal(const FLocalizableMessage& Message, const FText* PreviousText, const FLocalizationContext& Context)
{
	// The outermost format is reported last, after the formats nested in its arguments.
	TArray<FHistoricTextFormatData> PreviousFormats;
	if (PreviousText)
	{
		FTextInspector::GetHistoricFormatData(*PreviousText, PreviousFormats);
	}
	const FFormatNamedArguments* PreviousArguments = PreviousFormats.IsEmpty() ? nullptr : &PreviousFormats.Last().Arguments;

	FFormatNamedArguments FormatArguments;
	for (const FLocalizableMessageParameterEntry& Substitution : Message.Substitutions)
	{
		if (ensure(Substitution.Value.IsValid()))
		{
			const FFormatArgumentValue* PreviousArgument = PreviousArguments ? PreviousArguments->Find(Substitution.Key) : nullptr;
			const FText* PreviousArgumentText = PreviousArgument && PreviousArgument->GetType() == EFormatArgumentType::Text ? &PreviousArgument->GetTextValue() : nullptr;

			FLocalizationContext SubstitutionContext = Context;
			SubstitutionContext.PreviousValue = PreviousArgumentText;

			FName TypeName = Substitution.Value.GetScriptStruct()->GetFName();

			const LocalizationOverrides::FOverrideFunction* OverrideFn = LocalizationOverrides::FindOverride(TypeName);
			if (OverrideFn != nullptr)
			{
				TOptional<FFormatArgumentValue> OverrideResult = (*OverrideFn)(Substitution.Value, SubstitutionContext);
				if (OverrideResult.IsSet())
				{
					FormatArguments.Add(Substitution.Key, MoveTemp(OverrideResult.GetValue()));
					continue;
				}
			}

			const FLocalizableMessageParameterMessage* NestedMessage = Substitution.Value.GetPtr<FLocalizableMessageParameterMessage>();
			if (NestedMessage && PreviousArgumentText)
			{
				FormatArguments.Add(Substitution.Key, LocalizeInternal(NestedMessage->Value, PreviousArgumentText, Context));
			}
			else if (const LocalizeValueFnc* Functor = LocalizeValueMapping.Find(TypeName))
			{
				FFormatArgumentValue SubstitutionResult = (*Functor)(Substitution.Value, SubstitutionContext);
				FormatArguments.Add(Substitution.Key, MoveTemp(SubstitutionResult));
			}
			else
			{
				ensureMsgf(false, TEXT("Localization type %s not registered in Localization Processor."), *Substitution.Value.GetScriptStruct()->GetFName().ToString());
			}
		}
		else
		{
			ensureMsgf(false, TEXT("Message contained null substitution."));
		}
	}

	// an unfortunate number of allocations and copies here
	FText LocalizedText;
	if (!Message.IsEmpty())
	{
		FTextId TextId;
		if (UE::LocalizableMessageTextInterop::MessageKeyToTextId(Message.Key, TextId))
		{
			LocalizedText = FText::AsLocalizable_Advanced(TextId.GetNamespace(), TextId.GetKey(), Message.DefaultText);
		}
		else
		{
			LocalizedText = FText::AsCultureInvariant(Message.DefaultText);
		}
	}

	if (FormatArguments.Num() > 0)
	{
		const bool bIsLocalized = !LocalizedText.ToString().Equals(Message.DefaultText);
		FTextFormat LocalizedTextFormat(LocalizedText, LocalizableMessageProcessor::GetTextFormatFlags() | (bIsLocalized ? ETextFormatFlags::EvaluateArgumentModifiers : ETextFormatFlags::None));
		LocalizedText = FText::Format(LocalizedTextFormat, FormatArguments);
	}

	UE_LOGF(LogLocalizableMessageProcessor, VeryVerbose, "Localized Text: [%ls]", *LocalizedText.ToString());

	return LocalizedText;
}

void FLocalizableMessageProcessor::UnregisterLocalizableTypes(FScopedRegistrations& ScopedRegistrations)
{
	for (const FName& Registration : ScopedRegistrations.Registrations)
	{
		LocalizeValueMapping.Remove(Registration);
	}

	ScopedRegistrations.Registrations.Reset();
}

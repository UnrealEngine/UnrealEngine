// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Localization/VerseLocalizationProcessor.h"

#include "LocalizableMessage.h"
#include "Localization/VerseLocalizableValue.h"
#include "Localization/VerseMessage.h"

namespace verse
{
	FLocalizationProcessor::FLocalizationProcessor()
	{

	}

	FLocalizationProcessor::~FLocalizationProcessor()
	{
		ensure(VerseToLocMsgMapping.IsEmpty());
		ensure(LocToVerseMapping.IsEmpty());
	}

	FLocalizableMessage FLocalizationProcessor::ToLocalizableMessage(TNonNullPtr<message> Message, const UObject* WorldContext) const
	{
		FLocalizableMessage Ret;

		Ret.DefaultText = VerseStringToFString(Message->DefaultText);
		Ret.Key = VerseStringToFString(Message->Key);

		for (const TPair<verse::string, TNonNullPtr<verse::localizable_value>>& Substitution : *Message->Substitutions)
		{
			const verse::string& Key = Substitution.Key;
			const TNonNullPtr<verse::localizable_value>& Value = Substitution.Value;
			
			if (const ToReplicatedFnc* Functor = VerseToLocMsgMapping.Find(Value->GetClass()->GetFName()))
			{
				Ret.Substitutions.Emplace(VerseStringToFString(Key), (*Functor)(Value, WorldContext));
			}
			else
			{
				ensureMsgf(false, TEXT("Localization type %s not registered in Localization Processor."), *Value->GetClass()->GetFName().ToString());
			}
		}

		return Ret;
	}

	TNonNullPtr<message> FLocalizationProcessor::ToMessage(const FLocalizableMessage& Message, const UObject* WorldContext) const
	{
		TNonNullPtr<message> Ret = NewObject<message>();

		TMap<verse::string, TNonNullPtr<verse::localizable_value>> Substitutions;

		for (const FLocalizableMessageParameterEntry& Substitution : Message.Substitutions)
		{
			if (const ToMessageFnc* Functor = LocToVerseMapping.Find(Substitution.Value.GetScriptStruct()->GetFName()))
			{
				Substitutions.Emplace(FStringToVerseString(Substitution.Key), (*Functor)(Substitution.Value, WorldContext));
			}
			else
			{
				ensureMsgf(false, TEXT("Localization type %s not registered in Localization Processor."), *Substitution.Value.GetScriptStruct()->GetFName().ToString());
			}
		}

		Ret->DefaultText.Init(FStringToVerseString(Message.DefaultText), Ret.Get());
		Ret->Key.Init(FStringToVerseString(Message.Key), Ret.Get());
		Ret->Substitutions.Init(MoveTemp(Substitutions), Ret.Get());

		return Ret;
	}

	void FLocalizationProcessor::UnregisterLocalizableTypes(FScopedRegistrations& ScopedRegistrations)
	{
		for (const TPair<FName, FName>& Registration : ScopedRegistrations.Registrations)
		{
			VerseToLocMsgMapping.Remove(Registration.Key);
			LocToVerseMapping.Remove(Registration.Value);
		}

		ScopedRegistrations.Registrations.Reset();
	}
}
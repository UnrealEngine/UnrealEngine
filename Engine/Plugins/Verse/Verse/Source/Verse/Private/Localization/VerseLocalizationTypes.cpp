// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Localization/VerseLocalizationTypes.h"

#include "IVerseModule.h"
#include "LocalizableMessageBaseParameters.h"
#include "LocalizableMessageProcessor.h"
#include "Localization/VerseLocalizableFloat.h"
#include "Localization/VerseLocalizableInt.h"
#include "Localization/VerseLocalizableMessage.h"
#include "Localization/VerseLocalizableString.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "VerseString.h"

namespace verse
{
	namespace LocalizationTypes
	{
		verse::FLocalizationProcessor::FScopedRegistrations RegisteredLocalizationTypes;

		void Int_SetToReplicatedValue(FLocalizableMessageParameterInt& Dst, const localizable_int& Src, const UObject* WorldContext)
		{
			Dst.Value = Src.Value;
		}
		void Int_SetToMessageValue(localizable_int& Dst, const FLocalizableMessageParameterInt& Src, const UObject* WorldContext)
		{
			Dst.Value.Init(Src.Value, &Dst);
		}

		void Float_SetToReplicatedValue(FLocalizableMessageParameterFloat& Dst, const localizable_float& Src, const UObject* WorldContext)
		{
			Dst.Value = Src.Value;
		}
		void Float_SetToMessageValue(localizable_float& Dst, const FLocalizableMessageParameterFloat& Src, const UObject* WorldContext)
		{
			Dst.Value.Init(Src.Value, &Dst);
		}

		void String_SetToReplicatedValue(FLocalizableMessageParameterString& Dst, const localizable_string& Src, const UObject* WorldContext)
		{
			Dst.Value = VerseStringToFString(Src.Value);
		}
		void String_SetToMessageValue(localizable_string& Dst, const FLocalizableMessageParameterString& Src, const UObject* WorldContext)
		{
			Dst.Value.Init(FStringToVerseString(Src.Value), &Dst);
		}

		void Message_SetToReplicatedValue(FLocalizableMessageParameterMessage& Dst, const localizable_message& Src, const UObject* WorldContext)
		{
			IVerseModule& VerseModule = IVerseModule::Get();
			Dst.Value = VerseModule.GetLocalizationProcessor().ToLocalizableMessage(Src.Value, WorldContext);
		}
		void Message_SetToMessageValue(localizable_message& Dst, const FLocalizableMessageParameterMessage& Src, const UObject* WorldContext)
		{
			IVerseModule& VerseModule = IVerseModule::Get();
			Dst.Value.Init(VerseModule.GetLocalizationProcessor().ToMessage(Src.Value, WorldContext), &Dst);
		}

		void RegisterTypes()
		{
			IVerseModule& VerseModule = IVerseModule::Get();
			verse::FLocalizationProcessor& Processor = VerseModule.GetLocalizationProcessor();

			Processor.RegisterLocalizableType<localizable_string, FLocalizableMessageParameterString>(&String_SetToReplicatedValue,&String_SetToMessageValue,RegisteredLocalizationTypes);
			Processor.RegisterLocalizableType<localizable_int, FLocalizableMessageParameterInt>(&Int_SetToReplicatedValue,&Int_SetToMessageValue, RegisteredLocalizationTypes);
			Processor.RegisterLocalizableType<localizable_float, FLocalizableMessageParameterFloat>(&Float_SetToReplicatedValue,&Float_SetToMessageValue, RegisteredLocalizationTypes);
			Processor.RegisterLocalizableType<localizable_message, FLocalizableMessageParameterMessage>(&Message_SetToReplicatedValue, &Message_SetToMessageValue, RegisteredLocalizationTypes);
		}

		void UnregisterTypes()
		{
			IVerseModule& VerseModule = IVerseModule::Get();
			verse::FLocalizationProcessor& Processor = VerseModule.GetLocalizationProcessor();

			Processor.UnregisterLocalizableTypes(RegisteredLocalizationTypes);
		}
	}
}
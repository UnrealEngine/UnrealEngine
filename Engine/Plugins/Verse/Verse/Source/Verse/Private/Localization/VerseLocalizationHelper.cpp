// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Localization/VerseLocalizationHelper.h"

#include "ILocalizableMessageModule.h"
#include "IVerseModule.h"
#include "LocalizableMessage.h"
#include "LocalizableMessageProcessor.h"
#include "Localization/VerseMessage.h"
#include "LocalizationContext.h"
#include "Localization/VerseLocalizationProcessor.h"


namespace verse
{
	namespace LocalizationHelper
	{
		TNonNullPtr<verse::message> MakeMessageFromText(const FText& Text, UObject* Owner)
		{
			check(Owner);
			const EObjectFlags ObjectFlags = Owner->GetMaskedFlags(RF_PropagateToSubObjects);

			verse::message* NewMessage = NewObject<verse::message>(Owner, NAME_None, ObjectFlags);
			if (!NewMessage)
			{
				return NewMessage; // This can be null, which will trigger an ensure in TNonNullPtr.  But this is probably OOM or similarly fatal problem.
			}

			if (Text.IsEmpty() || Text.IsCultureInvariant() || Text.IsInitializedFromString())
			{
				// ToString is correct for these, we will fall through to that.
			}
			else
			{
				const FTextId TextId = FTextInspector::GetTextId(Text);
				ensureMsgf(!TextId.IsEmpty(), TEXT("Trying to convert text without a TextId (this cannot be localized): '%s' will be returned."), *Text.ToString());

				FString MessageKey;
				if (UE::LocalizableMessageTextInterop::TextIdToMessageKey(TextId, MessageKey))
				{
					NewMessage->Key.Init(FStringToVerseString(MessageKey), NewMessage);
					const FString& SourceString = FTextInspector::GetSourceStringRef(Text);
					NewMessage->DefaultText.Init(FStringToVerseString(SourceString), NewMessage);
					return NewMessage;
				}
			}

			// ToString is either correct, or the best we can do as a fallback.
			verse::string InvariantString = FStringToVerseString(*Text.ToString());
			NewMessage->DefaultText.Init(InvariantString, NewMessage);
			return NewMessage;
		}

		FText MakeTextFromMessage(TNonNullPtr<verse::message> VerseMessage, const UObject* WorldContext)
		{
			FLocalizableMessage LocalizableMessage = IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(VerseMessage, WorldContext);
			FLocalizationContext LocContext(WorldContext);
			FText NewText = ILocalizableMessageModule::Get().GetLocalizableMessageProcessor().Localize(LocalizableMessage, LocContext);
			return NewText;
		}
	}
}
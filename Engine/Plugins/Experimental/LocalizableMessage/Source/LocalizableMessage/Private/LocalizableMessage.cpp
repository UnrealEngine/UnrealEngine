// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizableMessage.h"
#include "Internationalization/TextNamespaceUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LocalizableMessage)

namespace UE::LocalizableMessageTextInterop
{
	bool TextIdToMessageKey(const FTextId& TextId, FString& OutMessageKey)
	{
		if (TextId.IsEmpty())
		{
			return false;
		}

		FString Namespace = TextId.GetNamespace().ToString();
#if USE_STABLE_LOCALIZATION_KEYS
		// Remove any package ID from the namespace, as we only translate the "clean" version of the namespace
		Namespace = TextNamespaceUtil::StripPackageNamespace(Namespace);
#endif	// USE_STABLE_LOCALIZATION_KEYS

		if (Namespace.IsEmpty())
		{
			// If there is no namespace then we can just use the key directly
			TextId.GetKey().ToString(OutMessageKey);
			return true;
		}

		// If there is a namespace then we need to combine the namespace+key together
		Namespace.ReplaceInline(TEXT(","), TEXT("\\,"));

		FString Key = TextId.GetKey().ToString();
		Key.ReplaceInline(TEXT(","), TEXT("\\,"));

		// Then we use a leading ~ character to denote this combination has happened
		OutMessageKey = FString::Printf(TEXT("~%s,%s"), *Namespace, *Key);
		return true;
	}

	bool MessageKeyToTextId(const FString& MessageKey, FTextId& OutTextId)
	{
		if (MessageKey.IsEmpty())
		{
			return false;
		}

		// This might be a combined namespace+key pair
		if (MessageKey[0] == TEXT('~'))
		{
			// The separator is the first comma that TextIdToMessageKey did not escape
			int32 SeparatorIndex = INDEX_NONE;
			for (int32 Index = 1; Index < MessageKey.Len(); ++Index)
			{
				if (MessageKey[Index] == TEXT(',') && MessageKey[Index - 1] != TEXT('\\'))
				{
					SeparatorIndex = Index;
					break;
				}
			}

			if (SeparatorIndex != INDEX_NONE)
			{
				// Skip the ~ marker denoting that this was a combined namespace+key pair
				FString Namespace = MessageKey.Mid(1, SeparatorIndex - 1);
				FString Key = MessageKey.RightChop(SeparatorIndex + 1);
				Namespace.ReplaceInline(TEXT("\\,"), TEXT(","));
				Key.ReplaceInline(TEXT("\\,"), TEXT(","));
				OutTextId = FTextId(Namespace, Key);
				return true;
			}
			// Note: We don't return false if no separator was found, as it's possible (though unlikely) that this was a non-combined key that happened to start with a ~
		}

		OutTextId = FTextId(FTextKey(), MessageKey);
		return true;
	}
}

FLocalizableMessageParameterEntry::FLocalizableMessageParameterEntry() = default;
FLocalizableMessageParameterEntry::FLocalizableMessageParameterEntry(const FString& InKey, const FInstancedStruct& InValue) : Key(InKey), Value(InValue) {}
FLocalizableMessageParameterEntry::~FLocalizableMessageParameterEntry() = default;

bool FLocalizableMessageParameterEntry::operator==(const FLocalizableMessageParameterEntry& Other) const
{
	return Key == Other.Key &&
		   Value == Other.Value;
}

FLocalizableMessage::FLocalizableMessage() = default;
FLocalizableMessage::~FLocalizableMessage() = default;

bool FLocalizableMessage::operator==(const FLocalizableMessage& Other) const
{
	return Key == Other.Key &&
		DefaultText == Other.DefaultText &&
		Substitutions == Other.Substitutions;
}

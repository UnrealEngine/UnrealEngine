// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "StructUtils/InstancedStruct.h"
#include "Logging/LogMacros.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

class FText;
class FFormatArgumentValue;
struct FLocalizableMessage;
struct FLocalizationContext;

class FLocalizableMessageProcessor
{
public:

	struct FScopedRegistrations
	{
		FScopedRegistrations() = default;
		~FScopedRegistrations() { ensure(Registrations.Num() == 0); }

		TArray<FName> Registrations;
	};

	FLocalizableMessageProcessor();
	~FLocalizableMessageProcessor();

	LOCALIZABLEMESSAGE_API FText Localize(const FLocalizableMessage& Message, const FLocalizationContext& Context);

	/**
	 * Localizes Message again, for text that PreviousText already shows.
	 * Each substitution's localizer gets the argument PreviousText shows for it as FLocalizationContext::PreviousValue.
	 */
	LOCALIZABLEMESSAGE_API FText Relocalize(const FLocalizableMessage& Message, const FText& PreviousText, const FLocalizationContext& Context);

	template <typename UserType>
	void RegisterLocalizableType(const TFunction<FFormatArgumentValue(const UserType&, const FLocalizationContext&)>& LocalizeValueFunctor, FScopedRegistrations& ScopedRegistrations)
	{
		auto FncLocalizeValue = [LocalizeValueFunctor](const FInstancedStruct& Localizable, const FLocalizationContext& LocalizationContext)
		{
			return LocalizeValueFunctor(Localizable.Get<UserType>(), LocalizationContext);
		};

		FName UserId = UserType::StaticStruct()->GetFName();
		LocalizeValueMapping.Add(UserId, FncLocalizeValue);
		ScopedRegistrations.Registrations.Add(UserId);
	}

	LOCALIZABLEMESSAGE_API void UnregisterLocalizableTypes(FScopedRegistrations& ScopedRegistrations);

	/**
	 * Broadcast when state that a registered localizer reads has changed, so text it already produced may be stale.
	 * Holders of localized text should re-localize their messages in response.
	 */
	FSimpleMulticastDelegate& OnLocalizedValuesInvalidated()
	{
		return LocalizedValuesInvalidatedDelegate;
	}

private:
	FText LocalizeInternal(const FLocalizableMessage& Message, const FText* PreviousText, const FLocalizationContext& Context);

	using LocalizeValueFnc = TFunction<FFormatArgumentValue(const FInstancedStruct&, const FLocalizationContext&)>;

	TMap<FName, LocalizeValueFnc> LocalizeValueMapping;

	FSimpleMulticastDelegate LocalizedValuesInvalidatedDelegate;
};

DECLARE_LOG_CATEGORY_EXTERN(LogLocalizableMessageProcessor, Log, All);
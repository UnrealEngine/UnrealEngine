// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "Templates/NonNullPointer.h"
#include "VerseLocalizableValue.h"

class FText;
class FName;
struct FLocalizableMessage;

namespace verse
{
	class message;
	struct locale;

	class FLocalizationProcessor
	{
	public:

		struct FScopedRegistrations
		{
			FScopedRegistrations() {}
			~FScopedRegistrations() { ensure(Registrations.Num()==0); }

			// VerseToLocId, LocToVerseId
			TArray<TPair<FName, FName>> Registrations;
		};

		FLocalizationProcessor();
		~FLocalizationProcessor();

		VERSE_API FLocalizableMessage ToLocalizableMessage(TNonNullPtr<message> message, const UObject* WorldContext) const;
		VERSE_API TNonNullPtr<message> ToMessage(const FLocalizableMessage& Message, const UObject* WorldContext) const;

		template <typename VerseClass, typename LocMsgParamClass>
		void RegisterLocalizableType(const TFunction<void(LocMsgParamClass&, const VerseClass&, const UObject* WorldContext)>& ToReplicatedFunctor, const TFunction<void(VerseClass&, const LocMsgParamClass&, const UObject* WorldContext)>& ToVerseFunctor, FScopedRegistrations& ScopedRegistrations)
		{
			auto FncToReplicate = [ToReplicatedFunctor](TNonNullPtr<verse::localizable_value> Source, const UObject* WorldContext)
			{
				FInstancedStruct Dest = FInstancedStruct::Make<LocMsgParamClass>();
				ToReplicatedFunctor(Dest.GetMutable<LocMsgParamClass>(), *Cast<VerseClass>(Source.Get()), WorldContext);
				return Dest;
			};

			auto FncToVerse = [ToVerseFunctor](const FInstancedStruct& Source, const UObject* WorldContext)
			{
				TNonNullPtr<verse::localizable_value> Dest = NewObject<VerseClass>();
				ToVerseFunctor(*Cast<VerseClass>(Dest.Get()), Source.Get<LocMsgParamClass>(), WorldContext);
				return Dest;
			};

			FName VerseId = VerseClass::StaticClass()->GetFName();
			FName LocId = LocMsgParamClass::StaticStruct()->GetFName();
			VerseToLocMsgMapping.Add(VerseId, FncToReplicate);
			LocToVerseMapping.Add(LocId, FncToVerse);
			ScopedRegistrations.Registrations.Emplace(VerseId, LocId);
		}

		VERSE_API void UnregisterLocalizableTypes(FScopedRegistrations& ScopedRegistrations);

	private:

		using ToReplicatedFnc = TFunction<FInstancedStruct (TNonNullPtr<verse::localizable_value>, const UObject* WorldContext)>;
		using ToMessageFnc = TFunction< TNonNullPtr<verse::localizable_value>(const FInstancedStruct&, const UObject* WorldContext)>;

		TMap<FName, ToReplicatedFnc> VerseToLocMsgMapping;
		TMap<FName, ToMessageFnc> LocToVerseMapping;
	};
}

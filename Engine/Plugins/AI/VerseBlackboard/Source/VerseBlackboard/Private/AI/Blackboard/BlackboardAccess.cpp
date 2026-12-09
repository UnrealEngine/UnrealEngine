// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/Blackboard/BlackboardAccess.h"

#include "BehaviorTree/Blackboard/BlackboardKeyType.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Bool.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Class.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Enum.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Float.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Int.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Name.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_NativeEnum.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Rotator.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_String.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Struct.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"

#include "AI.blackboard_key_type.gen.ipp"

namespace UE::VerseBlackboard
{
	namespace Private
	{
		/** FName fails a check on a name of NAME_SIZE characters or more, so such a name is refused first. */
		bool TryMakeName(verse::string const& Text, EFindName FindType, FName& OutName)
		{
			const FUTF8ToTCHAR ConvertedText(*Text);
			if (ConvertedText.Length() >= NAME_SIZE)
			{
				return false;
			}

			OutName = FName(FStringView(ConvertedText.Get(), ConvertedText.Length()), FindType);
			return true;
		}
	}

	bool TryMakeKeyName(verse::string const& Key, FName& OutName)
	{
		FName KeyName;
		if (!Private::TryMakeName(Key, FNAME_Find, KeyName) || KeyName.IsNone())
		{
			return false;
		}

		OutName = KeyName;
		return true;
	}

	bool IsSameKeyName(verse::string const& A, verse::string const& B)
	{
		const FUTF8ToTCHAR ConvertedA(*A);
		const FUTF8ToTCHAR ConvertedB(*B);
		const FStringView ViewA(ConvertedA.Get(), ConvertedA.Length());
		const FStringView ViewB(ConvertedB.Get(), ConvertedB.Length());
		return !ViewA.IsEmpty() && ViewA.Equals(ViewB, ESearchCase::IgnoreCase);
	}

	bool TryMakeNameValue(verse::string const& Value, FName& OutName)
	{
		return Private::TryMakeName(Value, FNAME_Add, OutName);
	}

	bool IsReady(const UBlackboardComponent& Blackboard)
	{
		const UBlackboardData* Asset = Blackboard.GetBlackboardAsset();
		if (!Asset)
		{
			return false;
		}

		// The component allocates the memory of all keys at once, so the first key tells for all of them
		return Asset->GetNumKeys() == 0 || Blackboard.GetKeyRawData(FBlackboard::FKey(0)) != nullptr;
	}

	Eblackboard_key_type GetVerseKeyType(const UBlackboardKeyType* KeyType)
	{
		if (!KeyType)
		{
			return Eblackboard_key_type::Other;
		}

		// Exact classes, as UBlackboardComponent::GetValue and SetValue require
		const UClass* KeyClass = KeyType->GetClass();
		if (KeyClass == UBlackboardKeyType_Bool::StaticClass())
		{
			return Eblackboard_key_type::Logic;
		}
		if (KeyClass == UBlackboardKeyType_Int::StaticClass())
		{
			return Eblackboard_key_type::Integer;
		}
		if (KeyClass == UBlackboardKeyType_Float::StaticClass())
		{
			return Eblackboard_key_type::Float;
		}
		if (KeyClass == UBlackboardKeyType_String::StaticClass())
		{
			return Eblackboard_key_type::String;
		}
		if (KeyClass == UBlackboardKeyType_Name::StaticClass())
		{
			return Eblackboard_key_type::Name;
		}
		if (KeyClass == UBlackboardKeyType_Vector::StaticClass())
		{
			return Eblackboard_key_type::Vector;
		}
		if (KeyClass == UBlackboardKeyType_Rotator::StaticClass())
		{
			return Eblackboard_key_type::Rotation;
		}
		if (KeyClass == UBlackboardKeyType_Object::StaticClass())
		{
			return Eblackboard_key_type::Object;
		}
		if (KeyClass == UBlackboardKeyType_Class::StaticClass())
		{
			return Eblackboard_key_type::Class;
		}
		// UBlackboardKeyType_NativeEnum is Other: its value size is 0, so its offset points past the value memory
		if (KeyClass == UBlackboardKeyType_Enum::StaticClass())
		{
			return Eblackboard_key_type::Enum;
		}
		if (KeyClass == UBlackboardKeyType_Struct::StaticClass())
		{
			return Eblackboard_key_type::Struct;
		}
		return Eblackboard_key_type::Other;
	}

	const FBlackboardEntry* FindKey(const UBlackboardComponent& Blackboard, FName KeyName, FBlackboard::FKey& OutKeyID)
	{
		const UBlackboardData* Asset = Blackboard.GetBlackboardAsset();
		if (!Asset || KeyName.IsNone())
		{
			return nullptr;
		}

		const FBlackboard::FKey KeyID = Asset->GetKeyID(KeyName);
		if (KeyID == FBlackboard::InvalidKey)
		{
			return nullptr;
		}

		const FBlackboardEntry* Entry = Asset->GetKey(KeyID);
		if (!Entry || !Entry->KeyType || !Blackboard.GetKeyRawData(KeyID))
		{
			return nullptr;
		}

		OutKeyID = KeyID;
		return Entry;
	}

	void ListKeys(const UBlackboardComponent& Blackboard, TArray<TTuple<FName, Eblackboard_key_type>>& OutKeys)
	{
		const UBlackboardData* Asset = Blackboard.GetBlackboardAsset();
		if (!Asset)
		{
			return;
		}

		const int32 NumKeys = Asset->GetNumKeys();
		OutKeys.Reserve(OutKeys.Num() + NumKeys);
		for (int32 KeyIndex = 0; KeyIndex < NumKeys; ++KeyIndex)
		{
			if (const FBlackboardEntry* Entry = Asset->GetKey(FBlackboard::FKey(KeyIndex)))
			{
				OutKeys.Emplace(Entry->EntryName, GetVerseKeyType(Entry->KeyType));
			}
		}
	}

	bool TryGetEnumValue(const UBlackboardComponent& Blackboard, FName KeyName, uint8& OutValue)
	{
		return TryGetValue<UBlackboardKeyType_Enum>(Blackboard, KeyName, OutValue);
	}

	bool TrySetEnumValue(UBlackboardComponent& Blackboard, FName KeyName, int64 Value)
	{
		if (Value < 0 || Value > MAX_uint8)
		{
			return false;
		}

		return TrySetValue<UBlackboardKeyType_Enum>(Blackboard, KeyName, static_cast<uint8>(Value));
	}

	bool TrySetFloatValue(UBlackboardComponent& Blackboard, FName KeyName, double Value)
	{
		if (FMath::IsNaN(Value) || Value < -MAX_flt || Value > MAX_flt)
		{
			return false;
		}

		return TrySetValue<UBlackboardKeyType_Float>(Blackboard, KeyName, static_cast<float>(Value));
	}

	bool TrySetVectorValue(UBlackboardComponent& Blackboard, FName KeyName, const FVector& Value)
	{
		if (Value.ContainsNaN() || Value.GetAbsMax() >= MAX_flt)
		{
			return false;
		}

		return TrySetValue<UBlackboardKeyType_Vector>(Blackboard, KeyName, Value);
	}

	bool TrySetObjectValue(UBlackboardComponent& Blackboard, FName KeyName, UObject* Value)
	{
		FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
		const FBlackboardEntry* Entry = FindKey(Blackboard, KeyName, KeyID);
		if (!Entry || Entry->KeyType->GetClass() != UBlackboardKeyType_Object::StaticClass())
		{
			return false;
		}

		const UClass* BaseClass = CastChecked<UBlackboardKeyType_Object>(Entry->KeyType)->BaseClass;
		if (Value && BaseClass && !Value->IsA(BaseClass))
		{
			return false;
		}

		return Blackboard.SetValue<UBlackboardKeyType_Object>(KeyID, Value);
	}

	bool TrySetClassValue(UBlackboardComponent& Blackboard, FName KeyName, UClass* Value)
	{
		FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
		const FBlackboardEntry* Entry = FindKey(Blackboard, KeyName, KeyID);
		if (!Entry || Entry->KeyType->GetClass() != UBlackboardKeyType_Class::StaticClass())
		{
			return false;
		}

		const UClass* BaseClass = CastChecked<UBlackboardKeyType_Class>(Entry->KeyType)->BaseClass;
		if (Value && BaseClass && !Value->IsChildOf(BaseClass))
		{
			return false;
		}

		return Blackboard.SetValue<UBlackboardKeyType_Class>(KeyID, Value);
	}

	bool TrySetIntValue(UBlackboardComponent& Blackboard, FName KeyName, int64 Value)
	{
		if (Value < MIN_int32 || Value > MAX_int32)
		{
			return false;
		}

		return TrySetValue<UBlackboardKeyType_Int>(Blackboard, KeyName, static_cast<int32>(Value));
	}

	bool IsValueSet(const UBlackboardComponent& Blackboard, FName KeyName)
	{
		FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
		const FBlackboardEntry* Entry = FindKey(Blackboard, KeyName, KeyID);
		return Entry && !Entry->KeyType->WrappedIsEmpty(Blackboard, Blackboard.GetKeyRawData(KeyID));
	}

	bool TryClearValue(UBlackboardComponent& Blackboard, FName KeyName)
	{
		FBlackboard::FKey KeyID = FBlackboard::InvalidKey;
		if (!FindKey(Blackboard, KeyName, KeyID))
		{
			return false;
		}

		Blackboard.ClearValue(KeyID);
		return true;
	}
}

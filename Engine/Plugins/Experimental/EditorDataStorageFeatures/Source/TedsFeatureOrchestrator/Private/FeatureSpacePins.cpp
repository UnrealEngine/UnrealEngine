// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FeatureSpacePins.h"

#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "WritableSignal.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator::SpacePins
{

namespace Private
{
	const TCHAR* const SegmentSlotsKey = TEXT("SegmentSlots");

	const TCHAR* GetLocationName(EFeatureSpaceLocation Location)
	{
		switch (Location)
		{
		case EFeatureSpaceLocation::User:
			return TEXT("user");
		case EFeatureSpaceLocation::ProjectLocal:
			return TEXT("projectLocal");
		case EFeatureSpaceLocation::ProjectShared:
			return TEXT("projectShared");
		default:
			return TEXT("builtIn");
		}
	}

	bool CanUseConfig()
	{
		return GConfig && !GEditorPerProjectIni.IsEmpty();
	}

	void Write(FName Key, const FFeatureSpaceModel::FPins& Pins)
	{
		if (!CanUseConfig())
		{
			return;
		}

		TArray<FString> Values;
		for (const FFeatureSpaceRef& Pin : Pins)
		{
			Values.Add(ToString(Pin));
		}
		GConfig->SetArray(ConfigSection, *Key.ToString(), Values, GEditorPerProjectIni);
		// Kept at once, so a crash doesn't lose them.
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	FFeatureSpaceModel::FPins Read(FName Key)
	{
		FFeatureSpaceModel::FPins Pins;
		TArray<FString> Values;
		if (CanUseConfig())
		{
			GConfig->GetArray(ConfigSection, *Key.ToString(), Values, GEditorPerProjectIni);
		}
		for (const FString& Value : Values)
		{
			const FFeatureSpaceRef Pin = FromString(Value);
			if (Pin.IsSet())
			{
				Pins.AddUnique(Pin);
			}
		}
		return Pins;
	}
}

FString ToString(const FFeatureSpaceRef& Pin)
{
	return FString::Printf(TEXT("%s:%s"), Private::GetLocationName(Pin.Location), *Pin.SpaceId.ToString());
}

FFeatureSpaceRef FromString(const FString& Text)
{
	FString LocationName;
	FString SpaceId;
	if (!Text.TrimStartAndEnd().Split(TEXT(":"), &LocationName, &SpaceId) || SpaceId.IsEmpty())
	{
		return FFeatureSpaceRef();
	}

	for (const EFeatureSpaceLocation Location : { EFeatureSpaceLocation::BuiltIn, EFeatureSpaceLocation::User, EFeatureSpaceLocation::ProjectLocal, EFeatureSpaceLocation::ProjectShared })
	{
		if (LocationName.Equals(Private::GetLocationName(Location), ESearchCase::IgnoreCase))
		{
			return FFeatureSpaceRef{ .SpaceId = FName(*SpaceId), .Location = Location };
		}
	}
	return FFeatureSpaceRef();
}

UE::Signals::TWritableSignal<FFeatureSpaceModel::FPins>::FPtr Get(FName Key)
{
	using FPinsSignal = UE::Signals::TWritableSignal<FFeatureSpaceModel::FPins>;

	if (Key.IsNone())
	{
		return nullptr;
	}

	// For the editor's lifetime, so every pane of a host shares them, whenever it was opened.
	static TMap<FName, FPinsSignal::FPtr> PinsByKey;
	if (const FPinsSignal::FPtr* Found = PinsByKey.Find(Key))
	{
		return *Found;
	}

	const FPinsSignal::FPtr Pins = MakeShared<FPinsSignal>(Private::Read(Key));
	Pins->SubscribeLambda([Key, WeakPins = TWeakPtr<FPinsSignal>(Pins)]()
	{
		if (const FPinsSignal::FPtr Pinned = WeakPins.Pin())
		{
			Private::Write(Key, Pinned->Get());
		}
	});
	PinsByKey.Add(Key, Pins);
	return Pins;
}

UE::Signals::TSignal<int32>::FPtr GetSegmentSlots()
{
	static const UE::Signals::TSignal<int32>::FPtr SegmentSlots = []
	{
		int32 Slots = SpaceSegments::DefaultSlots;
		if (Private::CanUseConfig())
		{
			GConfig->GetInt(ConfigSection, Private::SegmentSlotsKey, Slots, GEditorPerProjectIni);
		}
		return MakeShared<UE::Signals::TWritableSignal<int32>>(FMath::Max(Slots, 1));
	}();
	return SegmentSlots;
}

}

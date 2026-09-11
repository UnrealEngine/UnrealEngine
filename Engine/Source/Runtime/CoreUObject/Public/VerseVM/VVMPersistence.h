// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/SharedString.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"
#include "VerseVM/VVMValue.h"

#include "VVMPersistence.generated.h"

class FJsonValue;
class FJsonObject;

namespace Verse
{
COREUOBJECT_API TOptional<TMap<FJsonObject::FStringType, TSharedPtr<FJsonValue>>> MapFromPersistentJson(const FJsonObject& JsonObject);

template <typename TShortName>
FString ShortNameToFieldName(TShortName&& ShortName)
{
	return "x_" + FString{::Forward<TShortName>(ShortName)};
}

template <typename TPath, typename TShortName>
FString PathAndShortNameToFieldPath(TPath&& Path, TShortName&& ShortName)
{
	return FString{::Forward<TPath>(Path)} + "." + FString{::Forward<TShortName>(ShortName)};
}

template <typename TArg>
TOptional<TArg> NameToShortName(TArg PropertyName)
{
	int32 Index;
	// Remove everything up to and including the 'x' of "__verse_0x".
	if (!PropertyName.FindChar('x', Index))
	{
		return {};
	}
	PropertyName.RightChopInline(Index + 1);
	// Remove the hash followed by '_' that follows "__verse_0x".
	if (!PropertyName.FindChar('_', Index))
	{
		return {};
	}
	return PropertyName.RightChop(Index + 1);
}

struct VPersistentMap;

struct FUpdatedPersistentPairSave
{
	// Verse path of the update persistent `var` `weak_map`
	FString Path;
	// Package-relative Verse path of the update persistent `var` `weak_map`
	FString RelativePath;
	// Key of the updated value in the map.
	void* Key;
	// Updated value in the map.
	TSharedPtr<FJsonValue> Value;

#if WITH_VERSE_BPVM
	// `FProperty` of the related persistent `var` `weak_map`
	const FMapProperty* MapProperty;
	// Updated value in the map. The structure of the value can be found in
	// `MapProperty->ValueProp`.
	void* RawValue;
#else
	VValue RawValue;
#endif
};

// Represents an update to a persistent `var` `weak_map`. A range of
// `FUpdatedPair`s is broadcast by `Updated`.
struct FUpdatedPersistentPairVM
{
	// Verse path of the update persistent `var` `weak_map`
	FString Path;
	// Package-relative verse path of the update persistent `var` `weak_map`
	FString RelativePath;
#if WITH_VERSE_BPVM
	// `FProperty` of the related persistent `var` `weak_map`
	const FMapProperty* MapProperty;
	// Key of the updated value in the map.
	void* Key;
	// Updated value in the map. The structure of the value can be found in
	// `MapProperty->ValueProp`.
	void* Value;
#else
	// Key of the updated value in the map.
	VValue Key;
	// Updated value in the map.
	VValue Value;
#endif

#if WITH_VERSE_BPVM
	FUpdatedPersistentPairVM(FString Path, FString RelativePath, const FMapProperty* MapProperty, void* Key, void* Value)
		: Path(::MoveTemp(Path))
		, RelativePath(::MoveTemp(RelativePath))
		, MapProperty(MapProperty)
		, Key(Key)
		, Value(Value)
	{
	}
#else
	FUpdatedPersistentPairVM(FString Path, FString RelativePath, VValue Key, VValue Value)
		: Path(::MoveTemp(Path))
		, RelativePath(::MoveTemp(RelativePath))
		, Key(Key)
		, Value(Value)
	{
	}
#endif

	friend bool operator==(const FUpdatedPersistentPairVM& Left, const FUpdatedPersistentPairVM& Right)
	{
#if WITH_VERSE_BPVM
		return Left.Key == Right.Key && FCString::Strcmp(*Left.Path, *Right.Path) == 0;
#else
		return Left.Key.GetEncodedBits() == Right.Key.GetEncodedBits() && FCString::Strcmp(*Left.Path, *Right.Path) == 0;
#endif
	}

	friend uint32 GetTypeHash(const FUpdatedPersistentPairVM& Arg)
	{
		return FCrc::StrCrc32(*Arg.Path);
	}

	friend bool operator<(const FUpdatedPersistentPairVM& Left, const FUpdatedPersistentPairVM& Right)
	{
#if WITH_VERSE_BPVM
		if (Left.Key < Right.Key)
#else
		if (Left.Key.GetEncodedBits() < Right.Key.GetEncodedBits())
#endif
		{
			return true;
		}
#if WITH_VERSE_BPVM
		if (Right.Key < Left.Key)
#else
		if (Right.Key.GetEncodedBits() < Left.Key.GetEncodedBits())
#endif
		{
			return false;
		}
		return FCString::Strcmp(*Left.Path, *Right.Path) < 0;
	}
};

// The enumerator values must match `uLang::CDataDefinition::EPersistenceExternalAccess`.
UENUM()
enum class EPersistenceExternalAccess : uint8
{
	Internal = 0,
	Read = 1 << 0,
	Write = 1 << 1,
	ReadWrite = Read | Write
};

inline bool IsExternallyWritable(EPersistenceExternalAccess Arg)
{
	return static_cast<uint8>(Arg) & static_cast<uint8>(EPersistenceExternalAccess::Write);
}

inline bool IsExternallyReadable(EPersistenceExternalAccess Arg)
{
	return static_cast<uint8>(Arg) & static_cast<uint8>(EPersistenceExternalAccess::Read);
}

// Describes the optional `@matchmaking_attribute_rating` data member of a persistent `var`
// `weak_map`'s value class. Unset (empty) when the map carries no rating markup.
struct FVersePersistentRatingField
{
	// JSON field key of the rating inside the persisted pair value.
	FString JsonFieldKey;
	// Full Verse path of the `weak_map` plus the member name; reported as the rating type.
	FString RatingTypePath;

	bool IsSet() const { return !JsonFieldKey.IsEmpty(); }
};

class IVersePersistence
{
protected:
	virtual ~IVersePersistence() = default;

public:
	using TPersistablePredicateSave = TFunction<bool(const TSharedPtr<FJsonValue>&)>;
#if WITH_VERSE_BPVM
	using TPersistablePredicateVM = TFunction<bool(const FProperty*, void*)>;
#else
	using TPersistablePredicateVM = TFunction<bool(VValue)>;
#endif

	/**
	 * Get the predicate used for `FitsInPlayerMap` intrinsic
	 */
	AUTORTFM_DISABLE_IF(WITH_VERSE_VM)
	virtual const TPersistablePredicateVM GetPersistablePredicate() const = 0;

	/**
	 * Set the predicate used for `FitsInPlayerMap` intrinsic
	 */
	virtual void SetPersistablePredicate(TPersistablePredicateSave) = 0;

	using EExternalAccess = EPersistenceExternalAccess;

#if WITH_VERSE_BPVM
	/**
	 * Notify of the construction of a persistent `var` `weak_map`
	 */
	AUTORTFM_DISABLE virtual void AddPersistentMap(const FString& Path, const FString& RelativePath, EExternalAccess, const FVersePersistentRatingField& RatingField, const FMapProperty*, UObject* Container) = 0;
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	/**
	 * Notify of the construction of a persistent `var` `weak_map`
	 */
	AUTORTFM_DISABLE virtual void AddPersistentMap(const FString& Path, const FString& RelativePath, EExternalAccess, const FVersePersistentRatingField& RatingField, const FString& MountPointName, VPersistentMap& Map) = 0;
#endif

	/**
	 * Update a set of key-value pairs in a persistent `var` `weak_map`
	 */
	AUTORTFM_DISABLE virtual void UpdatePersistentPairs(const FUpdatedPersistentPairVM*, const FUpdatedPersistentPairVM*) = 0;

	/**
	 * Event indicating when a persistent `var` is constructed (correlating directly with a call to `AddPersistentMap`)
	 */
	DECLARE_EVENT_FiveParams(IVersePersistence, FOnPersistentMapConstructed, const FString& Path, const FString& RelativePath, EExternalAccess, const FVersePersistentRatingField& RatingField, const FString& MountPointName);
	virtual FOnPersistentMapConstructed& OnPersistentMapConstructed() = 0;

	DECLARE_EVENT_OneParam(IVersePersistence, FOnPersistentPairsUpdated, const TArray<FUpdatedPersistentPairSave>&);
	virtual FOnPersistentPairsUpdated& OnPersistentPairsUpdated() = 0;

	DECLARE_EVENT(IVersePersistence, FOnPersistentMapsReleased);
	virtual FOnPersistentMapsReleased& OnPersistentMapsReleased() = 0;

	/**
	 * Event indicating when a new module has persistent maps ready to pair.
	 */
	DECLARE_EVENT(IVersePersistence, FOnPersistentMapsPairable);
	virtual FOnPersistentMapsPairable& OnPersistentMapsPairable() = 0;

	/**
	 * Player joined event, triggered when a player logs into the server.
	 *
	 * @param Player the player that joined
	 */
	DECLARE_EVENT_OneParam(IVersePersistence, FOnPlayerJoined, void* /*Player*/);
	virtual FOnPlayerJoined& OnPlayerJoined() = 0;

	/**
	 * Player left event, triggered when a player logs out of the server.
	 *
	 * @param Player the player that left
	 */
	DECLARE_EVENT_OneParam(IVersePersistence, FOnPlayerLeft, void* /*Player*/);
	virtual FOnPlayerLeft& OnPlayerLeft() = 0;

	/**
	 * Load a joining player's persisted key and value into the persistent `var` `weak_map`
	 * with Verse path `Path`. `Key` is the joining player.
	 * Returns false if the map is unregistered or the JSON value can't be deserialized.
	 */
	virtual bool TryAddPlayerOnJoin(const FString& Path, const void* Key, const TSharedRef<const FJsonValue>& Value) = 0;

	/**
	 * This method is for testing only. Production join goes through `TryAddPlayerOnJoin`.
	 */
#if WITH_VERSE_BPVM
	virtual void TestOnly_AddPlayerOnJoin(const FString& Path, const void* Key, const void* Data) = 0;
#else
	AUTORTFM_DISABLE virtual void TestOnly_AddPlayerOnJoin(const FString& Path, const void* Key, VValue Value) = 0;
#endif

	/**
	 * Remove a leaving player's key from all persistent `var` `weak_map`s
	 */
	AUTORTFM_DISABLE virtual void RemovePlayerOnLeave(const void* Key) = 0;
};
} // namespace Verse

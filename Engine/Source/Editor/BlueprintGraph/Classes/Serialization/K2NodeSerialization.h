// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/EnumAsByte.h"
#include "EdGraph/Serialization/EdGraphPinType.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectVersion.h"

#include "K2NodeSerialization.generated.h"

class UEdGraphPin;

// This file is also compiled into programs that do not link Engine or BlueprintGraph. It may
// include only Core, CoreUObject and EdGraph/Serialization of Engine.

USTRUCT()
struct FUserPinInfo
{
	GENERATED_USTRUCT_BODY()

	FUserPinInfo()
		: DesiredPinDirection(EGPD_MAX)
	{}

	/** Constructs a FUserPinInfo to match an existing Pin */
	explicit FUserPinInfo(const UEdGraphPin& InPin);

	/** The name of the pin, as defined by the user */
	UPROPERTY()
	FName PinName;

	/** Type info for the pin */
	UPROPERTY()
	struct FEdGraphPinType PinType;

	/** Desired direction for the pin. The direction will be forced to work with the node if necessary */
	UPROPERTY()
	TEnumAsByte<EEdGraphPinDirection> DesiredPinDirection;

	/** The default value of the pin */
	UPROPERTY()
	FString PinDefaultValue;

	friend FArchive& operator <<(FArchive& Ar, FUserPinInfo& Info);

};

inline FArchive& operator<<(FArchive& Ar, FUserPinInfo& Info)
{
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);

	if (Ar.CustomVer(FFrameworkObjectVersion::GUID) >= FFrameworkObjectVersion::PinsStoreFName)
	{
		Ar << Info.PinName;
	}
	else
	{
		FString PinNameStr;
		Ar << PinNameStr;
		Info.PinName = *PinNameStr;
	}

	if (Ar.UEVer() >= VER_UE4_SERIALIZE_PINTYPE_CONST)
	{
		Info.PinType.Serialize(Ar);
		Ar << Info.DesiredPinDirection;
	}
	else
	{
		check(Ar.IsLoading());

		bool bIsArray = (Info.PinType.ContainerType == EPinContainerType::Array);
		Ar << bIsArray;

		bool bIsReference = Info.PinType.bIsReference;
		Ar << bIsReference;

		Info.PinType.ContainerType = (bIsArray ? EPinContainerType::Array : EPinContainerType::None);
		Info.PinType.bIsReference = bIsReference;

		FString PinCategoryStr;
		FString PinSubCategoryStr;

		Ar << PinCategoryStr;
		Ar << PinSubCategoryStr;

		Info.PinType.PinCategory = *PinCategoryStr;
		Info.PinType.PinSubCategory = *PinSubCategoryStr;

		bool bFixupPinCategories =
			((Info.PinType.PinCategory == TEXT("double")) || (Info.PinType.PinCategory == TEXT("float")));

		if (bFixupPinCategories)
		{
			Info.PinType.PinCategory = TEXT("real");
			Info.PinType.PinSubCategory = TEXT("double");
		}

		Ar << Info.PinType.PinSubCategoryObject;
	}

	Ar << Info.PinDefaultValue;

	return Ar;
}

UENUM()
enum class EPureState : uint8
{
	Pure,
	Impure,
	UseDefault
};

namespace UE::K2NodeSerialization
{

/** Serializes the pins a user defined on a node. */
inline void SerializeUserDefinedPins(FArchive& Ar, TArray<FUserPinInfo>& UserDefinedPins)
{
	Ar << UserDefinedPins;
}

/**
 * Serializes whether a cast is pure. Returns false, having read nothing, when loading a
 * package saved before DynamicCastNodesUsePureStateEnum, which does not hold it.
 */
inline bool SerializeDynamicCastPureState(FArchive& Ar, EPureState& PureState)
{
	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::DynamicCastNodesUsePureStateEnum)
	{
		return false;
	}
	Ar << PureState;
	return true;
}

} // UE::K2NodeSerialization

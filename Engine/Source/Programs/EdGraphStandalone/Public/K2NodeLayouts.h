// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EdGraphPinLayouts.h"
#include "Serialization/K2NodeSerialization.h"
#include "UObject/ObjectMacros.h"
#include "K2NodeLayouts.generated.h"

// What the node classes of BlueprintGraph write after the pins of a node, read with the code
// BlueprintGraph reads it with (Serialization/K2NodeSerialization.h).

/** UK2Node_EditablePinBase::Serialize: after the pins, the pins the user defined. */
USTRUCT()
struct FK2NodeEditablePinBaseDataLayout : public FEdGraphNodeDataLayout
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FUserPinInfo> UserDefinedPins;

	EDGRAPHSTANDALONE_API bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FK2NodeEditablePinBaseDataLayout> : public TStructOpsTypeTraitsBase2<FK2NodeEditablePinBaseDataLayout>
{
	enum
	{
		WithSerializer = true,
	};
};

/** UK2Node_DynamicCast::Serialize: after the pins, whether the cast is pure. */
USTRUCT()
struct FK2NodeDynamicCastDataLayout : public FEdGraphNodeDataLayout
{
	GENERATED_BODY()

	UPROPERTY()
	EPureState PureState = EPureState::UseDefault;

	EDGRAPHSTANDALONE_API bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FK2NodeDynamicCastDataLayout> : public TStructOpsTypeTraitsBase2<FK2NodeDynamicCastDataLayout>
{
	enum
	{
		WithSerializer = true,
	};
};

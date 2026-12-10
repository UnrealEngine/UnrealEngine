// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"

namespace SceneData
{

/**
 * Typed id for use with a SceneData::TDataManager.
 * The TagType is used to create an unique type such that ID's from different managers cannot be mistaken.
 * In other words it can be any suitable unique type, for example an empty struct.
 */
template <typename TagType>
struct TId
{
	TId() = default;
	explicit TId(int32 InIndex)
		: Index(InIndex)
	{
	}

	bool IsValid() const { return Index != INDEX_NONE; }
	int32 GetIndex() const { return Index; }

	bool operator==(const TId& Other) const { return Index == Other.Index; }
	bool operator!=(const TId& Other) const { return Index != Other.Index; }

	friend uint32 GetTypeHash(TId Id) { return ::GetTypeHash(Id.Index); }

	int32 Index = INDEX_NONE;
};

}

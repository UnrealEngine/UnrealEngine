// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "K2NodeLayouts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(K2NodeLayouts)

bool FK2NodeEditablePinBaseDataLayout::Serialize(FArchive& Ar)
{
	if (!FEdGraphNodeDataLayout::Serialize(Ar))
	{
		return false;
	}

	// A user defined pin is at least its name, 8 bytes. Checked here because TArray allocates
	// for the count it reads.
	if (Ar.IsLoading())
	{
		const int64 Position = Ar.Tell();
		int32 Num = 0;
		Ar << Num;
		if (Ar.IsError() || Num < 0 || Num > (Ar.TotalSize() - Ar.Tell()) / 8)
		{
			Ar.SetError();
			return false;
		}
		Ar.Seek(Position);
	}

	UE::K2NodeSerialization::SerializeUserDefinedPins(Ar, UserDefinedPins);
	return !Ar.IsError();
}

bool FK2NodeDynamicCastDataLayout::Serialize(FArchive& Ar)
{
	if (!FEdGraphNodeDataLayout::Serialize(Ar))
	{
		return false;
	}

	if (!UE::K2NodeSerialization::SerializeDynamicCastPureState(Ar, PureState) || Ar.IsError() || PureState > EPureState::UseDefault)
	{
		Ar.SetError();
		return false;
	}
	return true;
}

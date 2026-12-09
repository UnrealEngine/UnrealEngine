// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindUE.h"
#include "StateTreeInstanceData.h"

struct FStateTreeInstanceDataSerializer
{
UE_NESS_BEGIN_MEMBERS(FStateTreeInstanceData)
	UE_NESS_SYNTHETIC_MEMBER(Storage, FStateTreeInstanceStorage)
UE_NESS_END_MEMBERS()

	static bool Diff(Storage, FDiffScope& Op)
	{
		return !Op.A.Identical(&Op.B, 0);
	}
	static void Save(Storage, TOut<FStateTreeInstanceStorage> Out, FSaveScope& Op)
	{
		Out.SaveDelta(Op.Src.GetStorage(), Op.Base ? &Op.Base->GetStorage() : nullptr);
	}
	static void Load(Storage, TIn<FStateTreeInstanceStorage> In, FLoadScope& Op)
	{
		In.Load(Op.Dst.GetMutableStorage());
	}
};
UE_NESS_REBIND_DENSE_STRUCT(FStateTreeInstanceDataSerializer);

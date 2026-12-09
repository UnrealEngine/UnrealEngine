// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFRemoteOpCalls.h"

#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Tuple.h"

namespace UE::MTF
{
	FString FMTFOpCallCounts::Describe(const TCHAR* Label, int32 TopCount) const
	{
		TArray<TPair<FName, int32>> Sorted;
		Sorted.Reserve(CallsByName.Num());
		for (const TPair<FName, int32>& Entry : CallsByName)
		{
			Sorted.Emplace(Entry.Key, Entry.Value);
		}
		Sorted.Sort([](const TPair<FName, int32>& A, const TPair<FName, int32>& B) { return A.Value > B.Value; });

		FString Text = FString::Printf(TEXT("%s %d ("), Label, Total);
		const int32 ListedCount = FMath::Min(Sorted.Num(), TopCount);
		for (int32 Index = 0; Index < ListedCount; ++Index)
		{
			Text += FString::Printf(TEXT("%s%s %d"), Index > 0 ? TEXT(", ") : TEXT(""), *Sorted[Index].Key.ToString(), Sorted[Index].Value);
		}
		return Text + TEXT(")");
	}
}

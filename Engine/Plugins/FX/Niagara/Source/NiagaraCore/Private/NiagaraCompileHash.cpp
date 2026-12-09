// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraCompileHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraCompileHash)

void FNiagaraCompileHash::AppendString(FString& Out) const
{
	if (IsValid())
	{
		FXxHash64{Hash}.AppendString(Out);
	}
	else
	{
		Out.Append(TEXTVIEW("Invalid"));
	}
}

FArchive& operator<<(FArchive& Ar, FNiagaraCompileHash& Id)
{
	return Ar << Id.Hash;
}


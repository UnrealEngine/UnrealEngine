// Copyright Epic Games, Inc. All Rights Reserved.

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


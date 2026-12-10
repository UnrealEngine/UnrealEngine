// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditApi/NiagaraEditApiTypes.h"
#include "NiagaraVariant.h"
#include "StructUtils/StructView.h"

#include "NiagaraEditApiLiteral.generated.h"

/**
 * A typed Niagara value. Bytes are copied; UObject and DI payloads retain references.
 * Positions retain their semantic type with double-precision FVector storage.
 */
USTRUCT(meta = (ScriptName = "NiagaraLiteral"))
struct FNiagaraApiLiteral
{
	GENERATED_BODY()

	/** The semantic Niagara type; default-constructed literals have no valid type or value. */
	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraApiTypeDescriptor Type;

	FNiagaraApiLiteral() = default;
	/** Promotes native float positions to double storage without changing coordinate space. */
	FNiagaraApiLiteral(const FNiagaraTypeDefinition& InType, const FNiagaraVariant& InValue);

	/** Returns the semantic type and validated payload; positions retain double-precision authored storage. */
	bool ToNative(FNiagaraTypeDefinition& OutType, FNiagaraVariant& OutValue, FString& OutError) const;

	/** As ToNative, but with a position as the float FNiagaraPosition Niagara stores, so a byte payload matches the type's struct. */
	bool ToStorage(FNiagaraTypeDefinition& OutType, FNiagaraVariant& OutValue, FString& OutError) const;

private:
	UPROPERTY()
	FNiagaraVariant Value;
};

namespace UE::Niagara::EditApi
{
	/** The literal of a value held as Type's struct, as the native operations hand values out. Empty when Value is not of that struct. */
	FNiagaraApiLiteral MakeLiteral(const FNiagaraTypeDefinition& Type, FConstStructView Value);

	/** A byte payload from ToStorage viewed as Type's struct, as the native operations take values. Invalid when the payload is not that struct's size. Value must outlive the view. */
	FConstStructView MakeStructView(const FNiagaraTypeDefinition& Type, const FNiagaraVariant& Value);
}

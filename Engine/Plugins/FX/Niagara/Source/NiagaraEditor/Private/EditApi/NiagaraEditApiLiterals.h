// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditApi/NiagaraEditApiLiteral.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "NiagaraTypes.h"
#include "UObject/Object.h"

#include "NiagaraEditApiLiterals.generated.h"

class UEnum;
class UNiagaraDataInterface;

/** Constructs and reads typed Niagara values. Getters require the exact semantic type; failures raise script errors. */
UCLASS()
class UNiagaraEditApiLiterals : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeInt(int32 Value) const;

	UFUNCTION(meta = (PythonCallable))
	int32 GetInt(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeFloat(float Value) const;

	UFUNCTION(meta = (PythonCallable))
	float GetFloat(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeVector2(FVector2D Value) const;

	UFUNCTION(meta = (PythonCallable))
	FVector2D GetVector2(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeVector(FVector Value) const;

	UFUNCTION(meta = (PythonCallable))
	FVector GetVector(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeVector4(FVector4 Value) const;

	UFUNCTION(meta = (PythonCallable))
	FVector4 GetVector4(const FNiagaraApiLiteral& Literal) const;

	/** Preserves authored double precision, unlike a Niagara vector. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakePosition(FVector Value) const;

	UFUNCTION(meta = (PythonCallable))
	FVector GetPosition(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeColor(FLinearColor Value) const;

	UFUNCTION(meta = (PythonCallable))
	FLinearColor GetColor(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeQuat(FQuat Value) const;

	UFUNCTION(meta = (PythonCallable))
	FQuat GetQuat(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeMatrix(FMatrix Value) const;

	UFUNCTION(meta = (PythonCallable))
	FMatrix GetMatrix(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeBool(bool Value) const;

	UFUNCTION(meta = (PythonCallable))
	bool GetBool(const FNiagaraApiLiteral& Literal) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeID(int32 Index, int32 AcquireTag) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraID GetID(const FNiagaraApiLiteral& Literal) const;

	/** Retains enum identity and rejects values not declared by that enum. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeEnum(UEnum* Enum, int32 Value) const;

	UFUNCTION(meta = (PythonCallable))
	int32 GetEnum(const FNiagaraApiLiteral& Literal) const;

	/** Retains a compatible reference, including null, under its declared Niagara object type. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeObject(const FNiagaraApiTypeDescriptor& Type, UObject* Object) const;

	UFUNCTION(meta = (PythonCallable))
	UObject* GetObject(const FNiagaraApiLiteral& Literal) const;

	/** Packages a non-null DI reference. System Get detaches it; system Set/Create copy it into the destination. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiLiteral MakeDataInterface(UNiagaraDataInterface* DataInterface) const;

	/** Returns the DI held by this literal; it does not make another copy. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraDataInterface* GetDataInterface(const FNiagaraApiLiteral& Literal) const;

	/** The type's display name with the call that makes a literal of it, such as "float (literals.make_float)", for error messages. */
	static FString DescribeType(const FNiagaraTypeDefinition& Type);
};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Hash/xxhash.h"
#include "Memory/MemoryView.h"
#include "Serialization/MemoryLayoutDecl.h"
#include "UObject/ObjectMacros.h"
#include "NiagaraCompileHash.generated.h"

USTRUCT()
struct FNiagaraCompileHash
{
	GENERATED_BODY()

	using FHashBuilder = FXxHash64Builder;

	FNiagaraCompileHash() = default;

	explicit FNiagaraCompileHash(const FXxHash64& InHash) : Hash(InHash.Hash)
	{
	}

	explicit FNiagaraCompileHash(const FHashBuilder& InHashBuilder) : Hash(InHashBuilder.Finalize().Hash)
	{
	}

	[[nodiscard]] static FNiagaraCompileHash HashBuffer(const void* Data, uint64 Size)
	{
		return FNiagaraCompileHash(FXxHash64::HashBuffer(Data, Size));
	}

	[[nodiscard]] static FNiagaraCompileHash HashBuffer(FMemoryView View)
	{
		return FNiagaraCompileHash(FXxHash64::HashBuffer(View));
	}

	bool operator==(const FNiagaraCompileHash& Other) const { return Hash == Other.Hash; }
	bool operator!=(const FNiagaraCompileHash& Other) const { return Hash != Other.Hash; }

	bool IsValid() const { return Hash != 0; }

	uint32 GetTypeHash() const { return uint32(Hash); }

	uint64 GetHash() const { return Hash; }

	NIAGARACORE_API void AppendString(FString& Out) const;

	FString ToString() const
	{
		FString Out;
		AppendString(Out);
		return Out;
	}

	NIAGARACORE_API friend FArchive& operator<<(FArchive& Ar, FNiagaraCompileHash& Id);

	template <typename CharType>
	friend TStringBuilderBase<CharType>& operator<<(TStringBuilderBase<CharType>& Builder, const FNiagaraCompileHash& InHash)
	{
		return Builder << FXxHash64{InHash.Hash};
	}

	friend bool operator<(const FNiagaraCompileHash& Lhs, const FNiagaraCompileHash& Rhs)
	{
		return Lhs.Hash < Rhs.Hash;
	}

private:
	/** Zero is invalid, which is also what data saved with the old 20 byte DataHash property loads as. */
	UPROPERTY()
	uint64 Hash = 0;
};

DECLARE_INTRINSIC_TYPE_LAYOUT(FNiagaraCompileHash);

inline uint32 GetTypeHash(const FNiagaraCompileHash& Hash)
{
	return Hash.GetTypeHash();
}

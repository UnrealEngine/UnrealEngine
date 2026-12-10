// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/TypeHash.h"

#include <type_traits>

/** Define once in the owning module's .cpp. Its address identifies the type; its name is only for diagnostics. */
class FWaterStageType
{
public:
	explicit FWaterStageType(const TCHAR* InName) : Name(InName) {}

	FWaterStageType(const FWaterStageType&) = delete;
	FWaterStageType& operator=(const FWaterStageType&) = delete;

	const TCHAR* GetName() const { return *Name; }

private:
	FString Name;
};

/** Process-local type identity. The descriptor's module must remain loaded while this token is in use. */
class FWaterStageTypeId
{
public:
	FWaterStageTypeId() = default;
	explicit FWaterStageTypeId(const FWaterStageType& InType) : Type(&InType) {}

	bool operator==(const FWaterStageTypeId& Other) const = default;

	const TCHAR* GetName() const { return Type ? Type->GetName() : TEXT("Invalid"); }

	friend uint32 GetTypeHash(FWaterStageTypeId Id) { return PointerHash(Id.Type); }

private:
	const FWaterStageType* Type = nullptr;
};

template <typename StageType>
FWaterStageTypeId GetWaterStageTypeId()
{
	static_assert(std::is_final_v<StageType>, "Water stage types must be final and provide their own StaticType descriptor.");
	return FWaterStageTypeId(StageType::StaticType());
}

/** Stable storage for an input's immutable list of supported stage types. */
template <typename... StageTypes>
TConstArrayView<FWaterStageTypeId> GetWaterStageTypes()
{
	static const FWaterStageTypeId Types[] = { GetWaterStageTypeId<StageTypes>()... };
	return MakeArrayView(Types);
}

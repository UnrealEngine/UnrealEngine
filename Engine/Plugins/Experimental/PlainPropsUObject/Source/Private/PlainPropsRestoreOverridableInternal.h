// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsRead.h"
#include "PlainPropsTypes.h"

struct FOverriddenPropertySet;
class UStruct;

namespace PlainProps
{
	class FSchemaBindings;
	class FCustomBindings;
}

namespace PlainProps::UE
{

struct FRestoreContext
{
	const FSchemaBindings& Schemas;
	FCustomBindings& Customs;
	TConstArrayView<FStructId> RuntimeIds;
};

void RestoreStructOverrides(const UStruct* Struct, FStructView StructView, FOverriddenPropertySet& Overrides, const FRestoreContext& Ctx);

class FScopeRestoreOverrides
{
public:
	FScopeRestoreOverrides(FOverriddenPropertySet* OverriddenProperties);
	~FScopeRestoreOverrides();

private:
	FOverriddenPropertySet* PrevOverrides;
};

FOverriddenPropertySet* GetRestoreOverrides();

} // namespace PlainProps::UE

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessRead.h"
#include "NessTypes.h"

struct FOverriddenPropertySet;
struct FOverriddenPropertyNode;
enum class EOverriddenPropertyOperation : uint8;
class UStruct;

namespace UE::Ness
{
	class FSchemaBindings;
	class FCustomBindings;
}

namespace UE::Ness
{
	struct FMetadataBindings;


struct FRestoreContext
{
	const FSchemaBindings& Schemas;
	FCustomBindings& Customs;
	const FMetadataBindings& Metadatas;
	TConstArrayView<FStructId> RuntimeIds;
};

void RestoreStructOverrides(const UStruct* Struct, FStructView StructView, FOverriddenPropertySet& Overrides, const FRestoreContext& Ctx);

void ResetOverriddenPropertyNode(FOverriddenPropertyNode& Node, EOverriddenPropertyOperation Op, TArray<FOverriddenPropertyNode> SubPropertyNodes = TArray<FOverriddenPropertyNode>());

class FScopeRestoreOverrides
{
public:
	FScopeRestoreOverrides(FOverriddenPropertySet* OverriddenProperties);
	~FScopeRestoreOverrides();

private:
	FOverriddenPropertySet* PrevOverrides;
};

FOverriddenPropertySet* GetRestoreOverrides();

} // namespace UE::Ness

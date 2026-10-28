// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "NessBind.h"

class UStruct;
enum class EOverriddenPropertyOperation : uint8;
struct FOverriddenPropertyNode;
struct FOverriddenPropertySet;

namespace Ness::UE
{

struct FStructMetadata;
} // namespace Ness::UE
namespace Ness
{
struct FStructView;
} // namespace Ness
namespace Ness::UE
{

struct FRestoreContext : FBindContext
{
	const FStructMetadata& Metadata;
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

} // namespace Ness::UE

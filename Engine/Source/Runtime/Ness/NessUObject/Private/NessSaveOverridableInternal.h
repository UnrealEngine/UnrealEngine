// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FName;
class UObject;
struct FOverriddenPropertyNode;
struct FOverriddenPropertyNodeID;
struct FOverriddenPropertySet;

namespace Ness
{
class FBaseline;
struct FBindId;
struct FBuiltStruct;
struct FSaveContext;
} // namespace Ness
namespace Ness::UE
{

FName GetOverrideIdPropertyName(const FOverriddenPropertyNodeID& Id);
const UObject* GetOverrideIdObject(const FOverriddenPropertyNodeID& Id);

FBuiltStruct* SaveStructOverrides(const FOverriddenPropertySet& Overrides, FBaseline Base, FBindId BindId, const FSaveContext& Context);

const FOverriddenPropertySet* GetSaveOverrides();

bool IsExternalizedArray(const FOverriddenPropertyNode* Node);

} // namespace Ness::UE

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FName;
struct FOverriddenPropertyNode;
struct FOverriddenPropertySet;

namespace UE::Ness
{

class FBaseline;
struct FBindId;
struct FBuiltStruct;
struct FSaveContext;

FName GetOverridePropertyName(const FOverriddenPropertyNode& Override);

FBuiltStruct* SaveStructOverrides(const FOverriddenPropertySet& Overrides, FBaseline Base, FBindId BindId, const FSaveContext& Context);

const FOverriddenPropertySet* GetSaveOverrides();

bool IsExternalizedArray(const FOverriddenPropertyNode* Node);

} // namespace UE::Ness

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "NessSave.h"

struct FOverriddenPropertySet;
struct FOverriddenPropertyNode;

namespace UE::Ness
{

FName GetOverridePropertyName(const FOverriddenPropertyNode& Override);

FBuiltStruct* SaveStructOverrides(const FOverriddenPropertySet& Overrides, FBaseline Base, FBindId BindId, const FSaveContext& Context);

const FOverriddenPropertySet* GetSaveOverrides();

bool IsExternalizedArray(const FOverriddenPropertyNode* Node);

} // namespace UE::Ness

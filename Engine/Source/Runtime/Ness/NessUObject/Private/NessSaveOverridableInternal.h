// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


class FName;
namespace UE::Ness { class FBaseline; }
namespace UE::Ness { struct FBindId; }
namespace UE::Ness { struct FBuiltStruct; }
namespace UE::Ness { struct FSaveContext; }

struct FOverriddenPropertySet;
struct FOverriddenPropertyNode;

namespace UE::Ness
{

FName GetOverridePropertyName(const FOverriddenPropertyNode& Override);

FBuiltStruct* SaveStructOverrides(const FOverriddenPropertySet& Overrides, FBaseline Base, FBindId BindId, const FSaveContext& Context);

const FOverriddenPropertySet* GetSaveOverrides();

bool IsExternalizedArray(const FOverriddenPropertyNode* Node);

} // namespace UE::Ness

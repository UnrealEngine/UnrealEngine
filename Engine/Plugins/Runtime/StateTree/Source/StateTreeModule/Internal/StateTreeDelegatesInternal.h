// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

#define UE_API STATETREEMODULE_API

class UStateTree;
class FAssetRegistryTagsContext;

namespace UE::StateTree::Delegates::Private
{

/** A callback for UStateTree::GetAssetRegistryTags. */
DECLARE_DELEGATE_TwoParams(FOnStateTreeRequestAssetRegistryTags, TNotNull<const UStateTree*> /*StateTree*/, FAssetRegistryTagsContext& /*Context*/);
extern UE_API FOnStateTreeRequestAssetRegistryTags OnRequestAssetRegistryTags;

}; // UE::StateTree::Delegates

#undef UE_API

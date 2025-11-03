// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

#define UE_API STATETREEMODULE_API

#if WITH_EDITOR
class UStateTree;
struct FAppendToClassSchemaContext;
class FAssetRegistryTagsContext;
#endif

namespace UE::StateTree::Delegates::Private
{

#if WITH_EDITOR
/** A callback for UStateTree::GetAssetRegistryTags. */
DECLARE_DELEGATE_TwoParams(FOnStateTreeRequestAssetRegistryTags, TNotNull<const UStateTree*> /*StateTree*/, FAssetRegistryTagsContext& /*Context*/);
extern UE_API FOnStateTreeRequestAssetRegistryTags OnRequestAssetRegistryTags;

/** A callback for UStateTree::AppendToClassSchema. */
DECLARE_DELEGATE_OneParam(FOnAppendToClassSchema, FAppendToClassSchemaContext& /*Context*/);
extern UE_API FOnAppendToClassSchema OnAppendToClassSchema;
#endif

}; // UE::StateTree::Delegates

#undef UE_API

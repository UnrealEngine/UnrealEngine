// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

#define UE_API STATETREEMODULE_API

class UStateTree;
#if WITH_EDITOR
struct FAppendToClassSchemaContext;
class FAssetRegistryTagsContext;
#endif

namespace UE::StateTree::Delegates::Private
{
	/** A StateTree asset loads. */
	DECLARE_DELEGATE_OneParam(FOnStateTreeAssetLoaded, TNotNull<UStateTree*> /*StateTree*/);
	extern UE_API FOnStateTreeAssetLoaded OnStateTreeAssetLoaded;

#if WITH_EDITOR
	/** A callback for UStateTree::CompileIfChanged. */
	DECLARE_DELEGATE_OneParam(FOnCompileIfChanged, TNotNull<UStateTree*> /*StateTree*/);
	extern UE_API FOnCompileIfChanged OnCompileIfChanged;

	/** A callback for UStateTree::GetAssetRegistryTags. */
	DECLARE_DELEGATE_TwoParams(FOnStateTreeRequestAssetRegistryTags, TNotNull<const UStateTree*> /*StateTree*/, FAssetRegistryTagsContext& /*Context*/);
	extern UE_API FOnStateTreeRequestAssetRegistryTags OnRequestAssetRegistryTags;

	/** A callback for UStateTree::AppendToClassSchema. */
	DECLARE_DELEGATE_OneParam(FOnAppendToClassSchema, FAppendToClassSchemaContext& /*Context*/);
	extern UE_API FOnAppendToClassSchema OnAppendToClassSchema;

	/** The StateTree asset is going to get cooked. */
	DECLARE_DELEGATE_OneParam(FOnPreCookStateTreeAsset, TNotNull<UStateTree*> /*StateTree*/);
	extern UE_API FOnPreCookStateTreeAsset OnPreCookStateTreeAsset;
#endif
}; // namespace

#undef UE_API

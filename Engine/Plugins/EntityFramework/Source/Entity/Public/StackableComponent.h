// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"

#include "SceneGraph.change_max_stack_size_result.gen.h"
#include "SceneGraph.change_stack_size_result.gen.h"
#include "SceneGraph.stackable_component.gen.h"
#include "SceneGraph.basic_stackable_component.gen.h"

#define UE_API ENTITY_API

namespace verse
{
	class listenable;

	class stackable_component : public component
	{
		STACKABLE_COMPONENT_DEF()

	public:
		/////////////
		// Stack size
		/////////////
		UE_API int64 GetStackSizeNative() const;
		UE_API TOptional<int64> GetMaxStackSizeNative() const;
		// This is the entry point from Verse code. 'NewStackSize' will be rejected if above the current max stack size value.
		UE_API void SetStackSize(int64 NewStackSize);
		// This is the entry point from Verse code. The current stack size will be clamped only if 'ClampStackSize' is true.
		UE_API void SetMaxStackSize(TOptional<int64> const& NewMaxStackSize, TOptional<bool> const& ClampStackSize);
		// This is a native entry point to set the current stack size value. It will fail and return if 'bCheckMaxStackSize' is true and the provided value exceeds 'MaxStackSize'.
		UE_API void SetStackSizeNative(const int64 NewStackSize, const bool bCheckMaxStackSize = false);
		// This is a native entry point to set the maximum stack size value. It will not clamp or alter 'StackSize' unless 'bClampStackSize' is true.
		UE_API void SetMaxStackSizeNative(TOptional<int64> NewMaxStackSize, const bool bClampStackSize = false);

		/////////////
		// Merging
		/////////////
		UE_API static bool CanEntitiesMerge(TNonNullPtr<verse::entity> SourceEntity, TNonNullPtr<verse::entity> TargetEntity);
		UE_API static TOptional<int64> MergeEntities(TNonNullPtr<verse::entity> SourceEntity, TNonNullPtr<verse::entity> TargetEntity, int64 TargetAmount);

	private:
		// epic_internal — Verse VM entry points. Use CanEntitiesMerge / MergeEntities from native code.
		UE_API TOptional<bool> CanMergeIntoInternal(TNonNullPtr<verse::entity> TargetEntity) const;
		UE_API TOptional<int64> MergeIntoInternal(TNonNullPtr<verse::entity> TargetEntity, int64 TargetAmount);

	public:

		/////////////
		// Splitting
		/////////////
		// Native helper version of the Verse split. Splits the specified amount out of 'StackSize', and returns the new entity. If taking the exact (full) amount, the entity itself will be returned.
		UE_API TOptional<TNonNullPtr<entity>> Split(const int64 Amount);

		/////////////
		// Callbacks to allow native code to react to changes.
		/////////////
		UE_API static TDelegate<TOptional<bool>(TNonNullPtr<const stackable_component>, TNonNullPtr<const stackable_component>)> IsStackingAllowedCallback;
		UE_API static TDelegate<void(TNonNullPtr<stackable_component>)> OnConsumedByMergeCallback;
		UE_API static TDelegate<void(TNonNullPtr<stackable_component>)> OnFieldsChangedCallback;
		UE_API static TDelegate<void(TNonNullPtr<stackable_component>, const bool)> OnInitializationChangedCallback;

		bool GetHasChangedFields() const { return HasChangedFields.Get(); }

	protected:
		// component methods
		UE_API virtual void OnInitializedInternal() override;
		UE_API virtual void OnUninitializingInternal() override;

	protected:
		TPtr<int64> StackSize;
		TPtr<TOptional<int64>> MaxStackSize;
		TPtr<bool> HasChangedFields;

		// Detect when to send change events
		int64 PrevStackSize = 0;
		TOptional<int64> PrevMaxStackSize = 0;

	private:
		UE_API void OnRep_StackSize();
		UE_API void OnRep_MaxStackSize();
		void OnStackSizeChanged();
		void OnMaxStackSizeChanged();
		bool IsInGameWorld(const verse::entity* Owner) const;

		TVal<TInterfaceInstance<listenable>> ChangeStackSizeEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> ChangeMaxStackSizeEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	class change_stack_size_result : public UObject
	{
		CHANGE_STACK_SIZE_RESULT_BODY();

	public:
		TVal<TNonNullPtr<verse::stackable_component>> StackableComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<int64> PreviousStackSize;
		TVal<int64> CurrentStackSize;
	};

	class change_max_stack_size_result : public UObject
	{
		CHANGE_MAX_STACK_SIZE_RESULT_BODY();

	public:
		TVal<TNonNullPtr<verse::stackable_component>> StackableComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TOptional<int64>> PreviousMaxStackSize;
		TVal<TOptional<int64>> CurrentMaxStackSize;
	};
	
	class basic_stackable_component : public stackable_component
	{
		BASIC_STACKABLE_COMPONENT_DEF()

	public:
		TVal<verse::castable_concrete_subtype<verse::entity>> split_prefab_type{ EDefaultConstructNativeType::UnsafeDoNotUse };
	};
} // verse

#undef UE_API

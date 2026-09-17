// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextFunctionReference.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"

#include "UAFCallFunctionNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// The update point at which a call function node calls its function
	UENUM()
	enum class EUAFCallFunctionSite : uint8
	{
		// Called once, on the node's first update, before the input updates.
		// A node instance is created when its branch is built, so this fires again when the branch is rebuilt.
		FirstUpdate,

		// Called every update, before the input updates
		PreUpdate,

		// Called every update, after the input updates
		PostUpdate,
	};

	/**
	 * FUAFCallFunctionNodeDesc
	 *
	 * Anim node shared data for calling a RigVM function on a UAF asset.
	 */
	USTRUCT(DisplayName = "Call RigVM Function")
	struct FUAFCallFunctionNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		// The function to call. It must take no arguments; any return value is discarded.
		UPROPERTY(EditAnywhere, Category = Properties, meta = (DisplayName = "Function"))
		FAnimNextFunctionReference FunctionReference;

		// The update point at which the function is called
		UPROPERTY(EditAnywhere, Category = Properties)
		EUAFCallFunctionSite CallSite = EUAFCallFunctionSite::FirstUpdate;

		// FUAFAnimNodeDesc impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	/**
	 * FUAFCallFunctionNode
	 *
	 * Calls a RigVM function at the configured update point. The input passes through untouched,
	 * so the call is the node's only effect. The call is fire and forget: it takes no arguments and
	 * consumes no return value.
	 */
	struct FUAFCallFunctionNode : public FUAFModifierAnimNode
	{
		typedef FUAFCallFunctionNodeDesc DescType;

		UE_API FUAFCallFunctionNode(FUAFAnimGraphUpdateContext& Context, const FUAFCallFunctionNodeDesc& InDesc, const FUAFAnimNodePtr& Child = nullptr);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// Calls the function when the configured call site matches the supplied one
		void CallFunctionForMatchingSite(FUAFAnimGraphUpdateContext& Context, EUAFCallFunctionSite InCallSite);

		// The shared data this node was built from.
		// Held by reference because a desc outlives every node instance it creates, and because copying
		// the function reference would place its TObjectPtr outside reflection and require GC registration.
		const FUAFCallFunctionNodeDesc& Desc;

		// Whether PreUpdate has yet to run once. Drives the FirstUpdate call site.
		bool bIsFirstUpdate = true;

		// Whether the missing script component warning has already been issued for this node instance
		bool bHasWarnedMissingScriptComponent = false;
	};
}

#undef UE_API

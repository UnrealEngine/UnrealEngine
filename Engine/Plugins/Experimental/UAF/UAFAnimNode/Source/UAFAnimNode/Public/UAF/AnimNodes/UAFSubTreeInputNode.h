// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BindableValue/UAFBindableTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAssetParameterOverride.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"

#include "UAFSubTreeInputNode.generated.h"

#define UE_API UAFANIMNODE_API

struct FUAFAssetInstance;

namespace UE::UAF
{
	/** Create a Parameter variable of type UAF Sub Tree Input, and bind it here to make a new input pose pin on this Anim Tree. */
	USTRUCT(DisplayName = "Sub Tree Input")
	struct FUAFSubTreeInputNodeDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

		/**
		 * The node to play.
		 * The anim node reads Input once, when the desc creates the anim node.
		 */
		UPROPERTY(EditAnywhere, Category = Properties, meta = (RequireBinding, ShowOnNode))
		FBindableStruct Input = FBindableStruct(FUAFSubTreeInput::StaticStruct());

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;

#if WITH_EDITORONLY_DATA
		UE_API virtual void Validate(IUAFAnimNodeDescValidationSink& Sink) const override;
#endif
	};

	class FUAFSubTreeInputNode : public FUAFAnimNode
	{
	public:
		// Not exported: only FUAFSubTreeInputNodeDesc::CreateInstance, in this module, makes one.
		FUAFSubTreeInputNode(FUAFAnimGraphUpdateContext& Context, const FUAFSubTreeInputNodeDesc& InDesc);

		static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// Pushes PoseScope as the variables owner for the input pose's subtree, with ParameterOverrideBarrier.
		// PostUpdate pops both.
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
		virtual FString GetDebugName() const override;
		virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// The node to play, shared with the variable it was read from.
		// The nodes built from InputPose reference the node, and InputPose keeps the node alive when the variable is overwritten.
		FUAFSubTreeInput InputPose;

		// The variables owner the input pose was authored against.
		// When the host supplied the bound parameter, PoseScope is the host of the instance that declares it, i.e. the graph that instances this tree.
		// Null leaves the enclosing owner in place, as for the asset's own default.
		FUAFAssetInstance* PoseScope = nullptr;

		// Pushed with PoseScope, because a pose that the host supplied was authored outside this tree.
		// An Asset Parameter Override inside this tree must not reach that pose.
		// An override above the host already applied to the tree that the host plays.
		FAssetParameterOverrideScope ParameterOverrideBarrier;
	};
}

#undef UE_API

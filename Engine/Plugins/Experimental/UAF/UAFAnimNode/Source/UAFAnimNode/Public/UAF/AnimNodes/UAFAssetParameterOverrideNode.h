// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/FunctionFwd.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFAssetParameterOverride.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"

#include "UAFAssetParameterOverrideNode.generated.h"

#define UE_API UAFANIMNODE_API

class UUAFRigVMAsset;

namespace UE::UAF
{
	/**
	 * Overrides the Parameter variables of the asset that a node below it plays.
	 * The player can sit anywhere below, such as an Asset Player whose asset is bound to a variable, a Chooser, or an Anim Tree node.
	 * Only the asset of the nearest node that instances one (Anim Tree, State Tree or Layer Stack) takes the values.
	 * The trees that asset nests keep their own values.
	 * An entry overrides only when the played asset has a Parameter variable of the same name and type.
	 * Every other variable keeps the value that the node playing the asset gives it, or the asset's default.
	 * An override with no entries, such as one with no Signature, passes its input through and hides no override further out.
	 */
	USTRUCT(DisplayName = "Asset Parameter Override")
	struct FUAFAssetParameterOverrideNodeDesc : public FUAFModifierAnimNodeDesc
#if CPP
, public IAnimNodeDescHasParameterBindings
#endif
	{
		GENERATED_BODY()

#if WITH_EDITORONLY_DATA
		/**
		 * The asset whose Parameter variables the parameters mirror.
		 * Assets played below should declare the same parameters.
		 * Editor only, so a cooked build doesn't load it.
		 */
		UPROPERTY(EditAnywhere, Category = Properties)
		TObjectPtr<UUAFRigVMAsset> Signature;
#endif

		/** Values for the Parameter variables of Signature, which override those of the asset played below. */
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FUAFAssetParameterBindings Parameters;

		// FUAFAnimNodeDesc impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack) override;

#if WITH_EDITORONLY_DATA
		/** Warns when there is no Signature, because the node then overrides nothing. */
		UE_API virtual void Validate(IUAFAnimNodeDescValidationSink& Sink) const override;
#endif

		// IAnimNodeDescHasParameterBindings impl
		[[nodiscard]] virtual const FUAFAssetParameterBindings& GetParameterBindings() const override
		{
			return Parameters;
		}

#if WITH_EDITOR
		UE_API virtual const UUAFRigVMAsset* GetParameterBindingsAsset() const override;
		UE_API virtual bool RefreshParameterBindings(TArray<FName>* OutDroppedBindings = nullptr) override;
#endif
	};

	/** Anim node instance that publishes override parameter bindings to the nearest node below it that instances an asset, see FAssetParameterOverrideScope. */
	struct FUAFAssetParameterOverrideNode : public FUAFModifierAnimNode
	{
		typedef FUAFAssetParameterOverrideNodeDesc DescType;

		UE_API FUAFAssetParameterOverrideNode(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterOverrideNodeDesc& InDesc, const FUAFAnimNodePtr& Child = nullptr);

		/**
		 * Builds the child with InBuildChild while the bindings are in scope.
		 * Descs that combine this node with the node they wrap use this constructor.
		 * @param	InBindings		The bindings to publish.
		 *							They must outlive the node, and an empty bag publishes nothing.
		 * @param	InBuildChild	Builds the child.
		 *							A null result installs the null pose node.
		 */
		UE_API FUAFAssetParameterOverrideNode(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterBindings& InBindings,
			TFunctionRef<FUAFAnimNodePtr(FUAFAnimGraphUpdateContext&)> InBuildChild);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		// Points Scope at InBindings when the bag has entries.
		// Otherwise Scope stays a barrier, and this node never pushes it.
		void SetBindings(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterBindings& InBindings);

		// In scope while the child is built and while it updates, so an asset instanced during either reads it.
		// Never pushed while it is a barrier.
		FAssetParameterOverrideScope Scope;
	};
}

#undef UE_API

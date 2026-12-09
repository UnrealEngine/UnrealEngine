// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UAFAssetInstance.h"
#include "AnimNodes/UAFLayerStackScope.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFAssetParameterOverride.h"
#include "UAF/AnimNodeCore/UAFScopedTypeId.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"

#include "UAFLayerStackAnimNode.generated.h"

class UUAFLayerStack;

#define UE_API UAFLAYERING_API

namespace UE::UAF::Layering
{
	struct FUAFDefaultLayerNodeDesc;
}

namespace UE::UAF::Layering
{
	// Placeholder leaf of FUAFLayerConfig::StackModifierChain.
	// Instantiating it builds a FUAFLayerHostNode from the config in the active FLayerStackBuildScope.
	USTRUCT(meta = (Hidden))
	struct FUAFLayerHostDesc : public FUAFAnimNodeDesc
	{
		GENERATED_BODY()

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	USTRUCT(BlueprintType)
	struct FUAFLayerConfig
	{
		GENERATED_BODY()
	
		// Base layer
		UPROPERTY(EditAnywhere, Category = Layering)
		FUAFAnimNodeDescEx BaseNodeDesc;

		// The name of the base layer
		UPROPERTY(EditAnywhere, Category = Layering)
		FName BaseLayerName = NAME_None;

		// All additional layers and their content
		UPROPERTY(EditAnywhere, Category = Layering)
		TArray<TInstancedStruct<FUAFDefaultLayerNodeDesc>> LayerNodeDescs;

		/**
		 * The stack modifiers that wrap the combined pose of the layer stack, built on FUAFLayerHostDesc.
		 * It stays invalid when the stack has no stack modifiers.
		 */
		UPROPERTY(EditAnywhere, Category = Layering)
		FUAFAnimNodeDescEx StackModifierChain;

		/**
		 * Builds StackModifierChain from InModifiers.
		 * Index 0 wraps the layer stack output, and each later index wraps the one before it.
		 * Leaves StackModifierChain invalid when InModifiers has no valid entries.
		 */
		UE_API void BuildStackModifiers(const TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& InModifiers);

		/** Returns true when at least one stack modifier wraps the layer stack output. */
		bool HasStackModifiers() const
		{
			return StackModifierChain.IsValid();
		}
		
#if WITH_EDITORONLY_DATA
		void Reset()
		{
			BaseNodeDesc = FUAFAnimNodeDescEx();
			BaseLayerName = NAME_None;
			LayerNodeDescs.Reset();
			StackModifierChain = FUAFAnimNodeDescEx();
		}
#endif
		
	};
	
	USTRUCT(DisplayName = "Layer Stack")
	struct FUAFLayerStackNodeDesc : public FUAFAnimNodeDesc
#if CPP
		, public IUAFAnimNodeDescHasAsset
		, public IAnimNodeDescHasParameterBindings
#endif
	{
		GENERATED_BODY()

		// The layer stack this node should run
		// Edited via the FUAFAnimNodeDescEx asset selector, which hides this property in-place (see GetAssetPropertyName).
		UPROPERTY(EditAnywhere, Category = Properties)
		TObjectPtr<UUAFLayerStack> LayerStack = nullptr;

		/** Values for the layer stack's Parameter-scope variables, applied to each instance of the layer stack. */
		UPROPERTY(EditAnywhere, Category = Properties, meta = (ShowOnNode))
		FUAFAssetParameterBindings Parameters;

		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;

		// FUAFAnimNodeDesc impl
		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack) override;

		// IUAFAnimNodeDescHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
		UE_API virtual FName GetAssetPropertyName() const override;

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
	
	struct FUAFLayerSlot
	{
		bool bActive = false;
		bool bPendingPrune = false;
		int32 ChildIndex = INDEX_NONE;
	};

	// FUAFLayerHostDesc::CreateInstance reads this scope to find the config to build the layers from.
	// FUAFLayerStackNode pushes it while it builds and while it updates, because a stack modifier can rebuild its input in PreUpdate.
	struct FLayerStackBuildScope
	{
		static constexpr FUAFScopedTypeId TypeId = FUAFScopedTypeId::MakeFromString(TEXT("FLayerStackBuildScope"));

		const FUAFLayerConfig* LayerConfig = nullptr;
	};

	// Holds the base layer and the layers of a layer stack as children.
	// FUAFLayerStackNode is a layer host itself when the stack has no stack modifiers.
	// With stack modifiers, FUAFLayerHostDesc builds a layer host at the bottom of the modifier chain.
	class FUAFLayerHostNode : public FUAFAnimNode
	{
	public:
		UE_API FUAFLayerHostNode(FUAFAnimGraphUpdateContext& Context, const FUAFLayerConfig& InLayerConfig);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		// For FUAFLayerStackNode, which builds its children itself.
		explicit FUAFLayerHostNode(FUAFAnimGraphUpdateContext& Context)
			: FUAFAnimNode(Context)
		{
		}

		// Prunes layers that can be pruned, and rebuilds layers that became enabled.
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;

		// Builds the base layer, and the layers that are enabled, as children.
		// The layers update from InLayerConfig after this, so it must outlive this node or the next ResetLayers.
		void BuildLayerChildren(FUAFAnimGraphUpdateContext& Context, const FUAFLayerConfig& InLayerConfig);

		// Removes the children and forgets the layer config.
		void ResetLayers();

#if DO_CHECK
		UE_API virtual uint32 ValidateAnimOps(uint32 NumAnimOpInputs) override;
#endif

	private:
		// The config the layers were built from, or null when this node holds no layers.
		const FUAFLayerConfig* HostedLayerConfig = nullptr;

		// Keeps track of the state of layers so we can prune or re-add them when needed.
		TArray<FUAFLayerSlot> LayerStateTracker;
	};

	// Layer Stack Anim Node Hierarchy
	// The layer stack builds a flat hierarchy of child nodes that allows to control the lifecycle of each layer branch more easily
	//
	// FUAFLayerStackNode (without stack modifiers)
	// ├── [Child 0] Base
	// ├── [Child 1] Layer 1
	// │               └── Layer 1 Content Node
	// ├── [Child 2] Layer 2
	// │               └── Layer 2 Content Node
	// └── [Child 3] Layer 3
	//                 └── Layer 3 Content Node
	//
	// FUAFLayerStackNode (with stack modifiers)
	// └── [Child 0] StackModifier N -> ... -> StackModifier 1 -> FUAFLayerHostNode
	//                                                              ├── [Child 0] Base
	//                                                              └── [Child 1..M] Layers
	class FUAFLayerStackNode : public FUAFLayerHostNode
	{
	public:
		typedef FUAFLayerStackNodeDesc DescType;

		UE_API FUAFLayerStackNode(FUAFAnimGraphUpdateContext& Context, const FUAFLayerStackNodeDesc& InLayers);

		static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
		
	protected:
		UE_API void Reinitialize(FUAFAnimGraphUpdateContext& Context);
		UE_API void Initialize(FUAFAnimGraphUpdateContext& Context);
		// Pushes AssetInstance as the variables owner for our subtree; PostUpdate pops it
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

	private:
		// Shared data for all layers
		const FUAFLayerStackNodeDesc& NodeDesc;

		// Holds the layer stack asset's own variables, so its bindings resolve against it
		// rather than against the enclosing module or graph
		FUAFAssetInstance AssetInstance;

		// Applies the desc's parameter bindings, and the nearest Asset Parameter Override, to AssetInstance.
		FAssetParameterSource ParameterSource;

		// Pushed while our layers update, see FUAFLayerStackScope
		FUAFLayerStackScope LayerStackScope;

		// Pushed while the stack modifiers build and update, see FLayerStackBuildScope.
		// Its LayerConfig is null when the stack has no stack modifiers.
		FLayerStackBuildScope BuildScope;

#if WITH_EDITOR
		int CompileCounter = 0;
#endif
	};
}

#undef UE_API

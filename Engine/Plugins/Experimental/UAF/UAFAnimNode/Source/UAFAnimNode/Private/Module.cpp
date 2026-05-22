// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"
#include "Asset/UAFAnimGraphAssetData.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "UAF/UAFAssetData.h"

#include "UAF/AnimNodeCore/UAFAnimNodeFactory.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodeCore/UAFGraphFactoryAssetAnimNodeFactory.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"

namespace UE::UAF::AnimNode
{

class FModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		SequencePath = FUAFAnimNodeFactory::RegisterAsset(UAnimSequence::StaticClass(),
			[](UObject* Object, FUAFAnimGraphUpdateContext& Context)
				{
					UAnimSequence* Sequence = CastChecked<UAnimSequence>(Object);
					return MakeAnimNode<FUAFSequencePlayerNode>(Context, Sequence);
				});
		
		SequenceStructPath = FUAFGraphFactoryAssetAnimNodeFactory::RegisterStruct(FUAFGraphFactoryAsset_Animation::StaticStruct() ,
			[](TConstStructView<FUAFGraphFactoryAsset> Struct, FUAFAnimGraphUpdateContext& Context)
				{
					const FUAFGraphFactoryAsset_Animation& Animation = Struct.Get<FUAFGraphFactoryAsset_Animation>();
					return MakeAnimNode<FUAFSequencePlayerNode>(Context, Animation.AnimationSequence, Animation.LoopMode);
				});
		
		UAFAnimTreePath = FUAFAnimNodeFactory::RegisterAsset(UUAFAnimTree::StaticClass(),
			[](UObject* Object, FUAFAnimGraphUpdateContext& Context)
				{
					UUAFAnimTree* Asset = CastChecked<UUAFAnimTree>(Object);
					return MakeAnimNode<FUAFAnimTreeNode>(Context, Asset);
				});
	}

	virtual void ShutdownModule() override
	{
		FUAFAnimNodeFactory::UnregisterAsset(UAFAnimTreePath);
		FUAFAnimNodeFactory::UnregisterAsset(SequencePath);
		FUAFGraphFactoryAssetAnimNodeFactory::UnregisterStruct(SequenceStructPath);
	}

private:
	FTopLevelAssetPath UAFAnimTreePath;
	FTopLevelAssetPath SequencePath;
	FTopLevelAssetPath SequenceStructPath;
	
};

}

IMPLEMENT_MODULE(UE::UAF::AnimNode::FModule, UAFAnimNode)

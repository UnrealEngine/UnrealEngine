// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "UAF/AnimNodeCore/UAFAnimNodeFactory.h"
#include "UAF/AnimNodes/UAFSequencePlayer.h"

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
					return MakeShared<FUAFSequencePlayer>(Sequence);
				});
	}

	virtual void ShutdownModule() override
	{
		FUAFAnimNodeFactory::UnregisterAsset(SequencePath);
	}

private:
	FTopLevelAssetPath SequencePath;
	
};

}

IMPLEMENT_MODULE(UE::UAF::AnimNode::FModule, UAFAnimNode)

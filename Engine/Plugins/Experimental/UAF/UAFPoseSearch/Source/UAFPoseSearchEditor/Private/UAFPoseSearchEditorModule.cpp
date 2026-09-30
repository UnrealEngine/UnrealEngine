// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/MotionMatchingNode.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "UAFAnimNodeDescFactory.h"

namespace UE::UAF::PoseSearchEditor
{

class FModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		DatabaseClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FMotionMatchingNodeDesc, UPoseSearchDatabase>(
			[](UPoseSearchDatabase* Database)
				{
					FMotionMatchingNodeDesc MotionMatching;
					MotionMatching.Databases.SetConstantValue(TArray<TObjectPtr<UObject>>{ Database });
					return MotionMatching;
				});
	}

	virtual void ShutdownModule() override
	{
		FUAFAnimNodeDataFactory::UnregisterAsset(DatabaseClassPath);
	}

private:
	FTopLevelAssetPath DatabaseClassPath;
};

}

IMPLEMENT_MODULE(UE::UAF::PoseSearchEditor::FModule, UAFPoseSearchEditor)

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletalAnimation.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "PoseSearch/PoseSearchAnimContextProvider.h"

namespace UE::EntityFrameworkPoseSearch
{

// Entity skeletal animation modifiers host UAF systems on scene-graph entities and are the anim context
// object PoseSearch sees; answer transform queries with the animating mesh's world transform.
class FEntityAnimContextTransformProvider : public PoseSearch::IPoseSearchAnimContextTransformProvider
{
public:
	virtual const FTransform* GetAnimContextTransform(const UObject* AnimContext) const override
	{
		if (const UEntitySkeletalAnimationBase* SkeletalAnimationModifier = Cast<UEntitySkeletalAnimationBase>(AnimContext))
		{
			return &SkeletalAnimationModifier->GetAnimContextTransform();
		}
		return nullptr;
	}
};

} // namespace UE::EntityFrameworkPoseSearch

class FEntityFrameworkPoseSearchModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(UE::PoseSearch::IPoseSearchAnimContextTransformProvider::FeatureName, &TransformProvider);
	}

	virtual void ShutdownModule() override
	{
		IModularFeatures::Get().UnregisterModularFeature(UE::PoseSearch::IPoseSearchAnimContextTransformProvider::FeatureName, &TransformProvider);
	}

private:
	UE::EntityFrameworkPoseSearch::FEntityAnimContextTransformProvider TransformProvider;
};

IMPLEMENT_MODULE(FEntityFrameworkPoseSearchModule, EntityFrameworkPoseSearch)

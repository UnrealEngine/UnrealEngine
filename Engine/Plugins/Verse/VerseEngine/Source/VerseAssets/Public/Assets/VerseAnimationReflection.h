// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "Assets/VersePropertyReflection.h"

namespace verse::AnimationReflection
{

#if WITH_VERSE_COMPILER

using namespace IPropertyReflection;

struct FAnimationReflection : public IPropertyReflection::InstancedReflection
{
	FAnimationReflection(const FString& AssetTypeName);
	virtual ~FAnimationReflection() = default;

	virtual bool IsReflectionEnabledForAssetClass() const override;
	virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
	virtual const FString& GetPropertyAssetClass() const override;
	virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
	virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;
	virtual bool IsVerseClassConcrete() const override { return true; }

	virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
	virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;
	virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const override;
};

#endif //WITH_VERSE_COMPILER

} // namespace verse::AnimationReflection


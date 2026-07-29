// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "Assets/VersePropertyReflection.h"

namespace verse::UAFSystemReflection
{

#if WITH_VERSE_COMPILER

using namespace IPropertyReflection;

// Reflects UUAFSystem (Verse uaf_system) into the asset digest as a class deriving from skeletal_animation,
// mirroring how animation_sequence is reflected. Iteration 1 exposes no variables.
struct FUAFSystemReflection : public IPropertyReflection::InstancedReflection
{
	FUAFSystemReflection(const FString& AssetTypeName);
	virtual ~FUAFSystemReflection() = default;

	virtual bool IsReflectionEnabledForAssetClass() const override;
	virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
	virtual const FString& GetPropertyAssetClass() const override;
	virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
	virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;
	virtual bool IsVerseClassConcrete() const override { return true; }

	virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
	virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;
};

#endif //WITH_VERSE_COMPILER

} // namespace verse::UAFSystemReflection

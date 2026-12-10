// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "Assets/VersePropertyReflection.h"

#define UE_API VERSEASSETS_API

namespace verse
{

namespace MeshReflection
{

#if WITH_VERSE_COMPILER
UE_API bool IsPropertyNamedMeshFilteredOut();

using namespace IPropertyReflection;
struct MeshInstancedReflection : public IPropertyReflection::InstancedReflection
{
public:
	UE_API MeshInstancedReflection(const FString& AssetTypeName);

	UE_API virtual uint32 GetReflectionConfigHash() const override;

protected:
	UE_API virtual bool BeginAssetQuery(const FInstancedAssetQueryInput& Input) const override;
	UE_API virtual IPropertyReflection::OutputCache::FReflectionCacheController* GetReflectionCache() const override;
	virtual bool IsReflectionEnabledForAssetClass() const override;
	virtual const FString& GetPropertyAssetClass() const override;
	virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
	virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;

	virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
	EReflectionResult GetVersePropertiesUncached(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const;
	/** False when the output is incomplete or reports an error: the asset failed to load, or its mesh parts are invalid. */
	UE_API bool EmitMeshPartProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const;
	virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;
	virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const override;
};
#endif //WITH_VERSE_COMPILER
}// MeshReflection

}//verse

#undef UE_API
// Copyright Epic Games, Inc. All Rights Reserved.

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
using namespace IPropertyReflection;
struct MeshInstancedReflection : public IPropertyReflection::InstancedReflection
{
public:
	UE_API MeshInstancedReflection(const FString& AssetTypeName);

protected:
	virtual bool IsReflectionEnabledForAssetClass() const override;
	virtual const FString& GetPropertyAssetClass() const override;
	virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
	virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;

	virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
	UE_API void EmitMeshPartProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const;
	virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;
	virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const override;
};
#endif //WITH_VERSE_COMPILER
}// MeshReflection

}//verse

#undef UE_API
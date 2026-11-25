// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseMeshReflection.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

namespace verse
{

namespace MeshReflection
{
#if WITH_VERSE_COMPILER
	VERSEASSETS_API bool AreSkeletalMeshDefaultModifiersEnabled();

	using namespace IPropertyReflection;
	struct SkeletalMeshInstancedReflection : public MeshReflection::MeshInstancedReflection
	{
	public:
		SkeletalMeshInstancedReflection(const FString& AssetTypeName);

		virtual uint32 GetReflectionConfigHash() const override;
	protected:
		virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		virtual bool IsReflectionEnabledForAssetClass() const override;
		virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
		virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
		virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;
	};
#endif //WITH_VERSE_COMPILER
}// MeshReflection

}//verse


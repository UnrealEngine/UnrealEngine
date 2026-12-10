// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "Assets/VersePropertyReflection.h"

class UNiagaraSystem;

namespace verse::ParticleReflection
{
#if WITH_VERSE_COMPILER
	using namespace IPropertyReflection;

	class FVerseParticleReflectionUtils;

	// Particle-system reflection on the shared IPropertyReflection path; consumes VCE data with a fallback parameter scan.
	struct FParticleSystemAssetReflection : public IPropertyReflection::InstancedReflection
	{
	public:
		explicit FParticleSystemAssetReflection(const FString& AssetTypeName);
		virtual ~FParticleSystemAssetReflection();

		virtual uint32 GetReflectionConfigHash() const override;

	protected:
		virtual bool BeginAssetQuery(const FInstancedAssetQueryInput& Input) const override;
		virtual IPropertyReflection::OutputCache::FReflectionCacheController* GetReflectionCache() const override;
		virtual bool IsReflectionEnabledForAssetClass() const override;
		virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		virtual const FString& GetPropertyAssetClass() const override;
		virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
		virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const override;

		virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
		virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;
		virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const override;

		virtual bool IsVerseClassFinal() const override { return false; }

	private:
		EReflectionResult GetVersePropertiesUncached(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const;

		// Fallback when no VCE data is present: scan exposed user parameters into Output.ParametersFound.
		void ReflectExposedParameters(UNiagaraSystem* NiagaraSystem, const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const;

		TSharedPtr<FVerseParticleReflectionUtils> VerseParticleReflectionUtils;
	};

	VERSEASSETS_API bool CanReflectParticleSystemWithoutSceneGraph();
#endif //WITH_VERSE_COMPILER
}

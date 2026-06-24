// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "VerseAssetReflection.h"

struct FNiagaraVariableBase;
class FProperty;

namespace verse::ParticleReflection
{
#if WITH_VERSE_COMPILER
	class FVerseParticleReflectionUtils;

	struct FLegacyParticleSystemAssetReflection : public Verse::AssetReflection::FInstancedAssetImpl
	{
		FLegacyParticleSystemAssetReflection(const FString& AssetTypeName);
		virtual ~FLegacyParticleSystemAssetReflection();

		virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		void ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition, const FDefinition& ComponentDefinition) const;

		virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
		virtual ERedirectorType GetRedirectorType() const override;

	private:
		TSharedPtr<FVerseParticleReflectionUtils> VerseParticleReflectionUtils;
	};
#endif
}

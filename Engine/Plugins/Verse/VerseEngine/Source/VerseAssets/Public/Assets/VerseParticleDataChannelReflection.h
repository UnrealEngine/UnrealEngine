// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "ISolarisModule.h"

struct FNiagaraVariableBase;
class FProperty;

namespace verse::ParticleReflection
{
#if WITH_VERSE_COMPILER
	struct FParticleDataChannelReflection : public Verse::AssetReflection::FInstancedAssetImpl
	{
		FParticleDataChannelReflection(const FString& AssetTypeName);
		virtual ~FParticleDataChannelReflection();

		virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		void ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition) const;

		virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
		virtual Verse::AssetReflection::ERedirectorType GetRedirectorType() const override;
	};
#endif
}

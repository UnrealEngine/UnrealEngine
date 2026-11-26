// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "VerseAssetReflection.h"

class FProperty;
class UMetaSoundSource;

namespace verse::SoundReflection
{
#if WITH_VERSE_COMPILER
struct InstancedReflection : public Verse::AssetReflection::FInstancedAssetImpl
{
	enum class ESoundType
	{
		Metasound,
		SoundWave,
	};

	InstancedReflection(const FString& AssetTypeName);
	virtual ~InstancedReflection() = default;
	virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

protected:
	virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
	virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

private:
	ESoundType SoundType;
};
#endif
} // namespace verse::SoundReflection

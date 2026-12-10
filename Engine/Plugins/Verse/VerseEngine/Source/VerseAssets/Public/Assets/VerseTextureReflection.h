// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISolarisModule.h"

namespace verse::TextureReflection
{
#if WITH_VERSE_COMPILER
	struct FTextureReflection : public Verse::AssetReflection::FInstancedAssetImpl
	{
		FTextureReflection(const FString& AssetTypeName);
		virtual ~FTextureReflection() = default;

	protected:
		virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
		virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
	};
#endif
}
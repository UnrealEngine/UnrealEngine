// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "Assets/VersePropertyReflection.h"

namespace verse::ControlRigReflection
{

#if WITH_VERSE_COMPILER

	using namespace IPropertyReflection;

	struct FControlRigBlueprintAssetReflectionOverride : public Verse::AssetReflection::FOverrideImpl
	{
		using Verse::AssetReflection::FOverrideImpl::FOverrideImpl;
		virtual FString GetAssetObjectPath(const FAssetData& AssetData) const override;
		virtual FString GetAssetName(const FAssetData& AssetData) const override;

		static const FTopLevelAssetPath& GetControlRigBlueprintAssetPath();
		static const FTopLevelAssetPath& GetControlRigBlueprintGeneratedClassAssetPath();
		static const FTopLevelAssetPath& GetVerseControlRigClassAssetPath();
	};

	// Handles adding verse asset reflection for UControlRigBlueprint and UControlRigRuntimeAsset
	struct FControlRigReflection : public Verse::AssetReflection::FInstancedAssetImpl
	{
		FControlRigReflection(const FString& AssetTypeName);
		virtual ~FControlRigReflection() override = default;

		virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
		void ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition) const;

		virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
		virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
	};

#endif //WITH_VERSE_COMPILER

} // namespace verse::AnimationReflection

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseUAFSystemReflection.h"

#include "Assets/AssetTypes.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/UnrealType.h"
#include "VerseAssetReflection.h"

namespace verse::UAFSystemReflection
{

// Experimental: defaults off (opt-in). Mirrors the control-rig reflection precedent for a new type.
bool bEnableVerseUAFSystemClassReflection = false;
FAutoConsoleVariableRef CVarEnableVerseUAFSystemClassReflection(
	TEXT("Verse.EnableVerseUAFSystemClassReflection"),
	bEnableVerseUAFSystemClassReflection,
	TEXT("Reflect UAF systems in asset digest as classes deriving from skeletal_animation (true/false)")
);

#if WITH_VERSE_COMPILER

FUAFSystemReflection::FUAFSystemReflection(const FString& AssetTypeName)
	: IPropertyReflection::InstancedReflection(AssetTypeName)
{
}

bool FUAFSystemReflection::IsReflectionEnabledForAssetClass() const
{
	return bEnableVerseUAFSystemClassReflection;
}

bool FUAFSystemReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	static const FString UAFSystemAssetClass = verse::uaf_system::StaticClass()->GetName();

	if (!bEnableVerseUAFSystemClassReflection)
	{
		return false;
	}

	if (!Input.bIsSceneGraphAnimationEnabled)
	{
		return false;
	}

	if (Input.bProjectRequiresInternalAPI)
	{
		return true;
	}

	if (const FVerseAssetConfig* UAFSystemFoundConfig = Input.AssetsConfig.GetAssetConfig(UAFSystemAssetClass))
	{
		if (UAFSystemFoundConfig->IsParameterizedAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion))
		{
			return true;
		}
	}

	return false;
}

const FString& FUAFSystemReflection::GetPropertyAssetClass() const
{
	static const FString UAFSystemString = verse::uaf_system::StaticClass()->GetName();
	return UAFSystemString;
}

void FUAFSystemReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
{
	// Declare converters (as animation_sequence does) so the class still generates: ReflectInstancedAsset early-outs
	// when the conversion list is empty. Iteration 1 exposes no variables and doesn't use these yet.
	static TArray<FPropertyConversion> Conversions;
	if (Conversions.IsEmpty())
	{
		Conversions.Add({ "float", "float", "float" });
		Conversions.Add({ "bool", "logic", "logic" });
	}
	AvailableConversions.Append(Conversions);
}

void FUAFSystemReflection::OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const
{
	OutTypeRemapper.InheritedAssetType = "(/Verse.org/SceneGraph:)skeletal_animation";
}

bool FUAFSystemReflection::GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::UAFSystemReflection::InstancedReflection::ReflectInstancedAsset);

	Output.bRequiresSceneGraphDependencies = true;

	Output.ParametersDependencyPackages.Add("EntityFramework/EntitySkeletalAnimation");
	Output.ParametersDependencyPackages.Add("VerseModifier/VerseModifier");
	Output.ParametersDependencyPackages.Add("Verse/Verse");

	Output.ParametersUsingPaths.Add("/Verse.org/SceneGraph");
	Output.ParametersUsingPaths.Add("/Verse.org/Verse");

	if (Input.AssetData)
	{
		const uLang::CUTF8String ObjectPathString = FULangConversionUtils::FStringToULangStr(Input.AssetData->GetObjectPathString());
		const uLang::CUTF8String AssetProxyAttribute = uLang::CUTF8String("%s@asset_proxy(\"%s\")", *Input.Indent, *ObjectPathString);
		Output.PreFixes.Add(AssetProxyAttribute);
	}

	// The generated class inherits from skeletal_animation, which is @available{:=4100}. Mirror
	// that constraint so the generated class isn't visible to consumers below 4100.
	const uLang::CUTF8String AvailableAttribute = uLang::CUTF8String("%s@available{MinUploadedAtFNVersion := 4100}", *Input.Indent);
	Output.PreFixes.Add(AvailableAttribute);

	// We always want to create the skeletal_animation even with no exposed parameters, so return true.
	return true;
}

uLang::CUTF8String FUAFSystemReflection::GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const
{
	return uLang::CUTF8String("InternalAsset<override>:(/Verse.org/Assets:)animation_asset = MakeAsset((/Verse.org/Assets:)uaf_system, \"%s\")", *ObjectPathString);
}

#endif//WITH_VERSE_COMPILER

} // namespace verse::UAFSystemReflection

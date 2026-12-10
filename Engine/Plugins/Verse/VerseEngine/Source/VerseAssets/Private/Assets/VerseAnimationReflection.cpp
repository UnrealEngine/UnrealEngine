// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseAnimationReflection.h"

#include "Assets/AssetTypes.h"
#include "Materials/MaterialInterface.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/UnrealType.h"
#include "VerseAssetReflection.h"
#include "Animation/AnimSequence.h"

namespace verse::AnimationReflection
{

bool bEnableVerseAnimationSequenceClassReflection = true;
FAutoConsoleVariableRef CVarEnableVerseParameterizedMeshReflection(
	TEXT("Valkyrie.EnableVerseAnimationSequenceClassReflection"),
	bEnableVerseAnimationSequenceClassReflection,
	TEXT("Reflect animations in asset digest as classes (true/false)")
);

#if WITH_VERSE_COMPILER

FAnimationReflection::FAnimationReflection(const FString& AssetTypeName)
	: IPropertyReflection::InstancedReflection(AssetTypeName)
{
}

bool FAnimationReflection::IsReflectionEnabledForAssetClass() const
{
	return bEnableVerseAnimationSequenceClassReflection;
}

bool FAnimationReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	static const FString AnimationSequenceAssetClass = verse::animation_sequence::StaticClass()->GetName();
	
	if (!bEnableVerseAnimationSequenceClassReflection)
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

	if (const FVerseAssetConfig* AnimationSequenceFoundConfig = Input.AssetsConfig.GetAssetConfig(AnimationSequenceAssetClass))
	{
		if (AnimationSequenceFoundConfig->IsParameterizedAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion))
		{
			return true;
		}
	}

	return false;
}

const FString& FAnimationReflection::GetPropertyAssetClass() const
{
	static const FString AnimationSequenceString = verse::animation_sequence::StaticClass()->GetName();
	return AnimationSequenceString;
}

void FAnimationReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
{
	static TArray<FPropertyConversion> Conversions;
	if(Conversions.IsEmpty())
	{
		Conversions.Add(
			{ 
				"float", 
				"float",
				"float",
				"SetProperty"
			});
		Conversions.Add(
			{
				"bool",
				"logic", 
				"logic",
				"SetProperty"
			});
	}
	AvailableConversions.Append(Conversions);
}

void FAnimationReflection::OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const
{
	OutTypeRemapper.InheritedAssetType = "(/Verse.org/SceneGraph:)skeletal_animation";
}

bool FAnimationReflection::GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::AnimationReflection::InstancedReflection::ReflectInstancedAsset);

	FAssetTagValueRef LoopTag = Input.AssetData->TagsAndValues.FindTag("bLoop");
	bool bIsLooping = false;
	if (!LoopTag.IsSet())
	{
		// If not set, load up the asset to discover the flag
		const UAnimSequence* AnimSequence = CastChecked<UAnimSequence>(Input.AssetData->GetAsset());
		bIsLooping = AnimSequence->bLoop;
	}
	else
	{
		bIsLooping = LoopTag.GetValue() == "true";
	}

	FVerseProperty LoopProperty{.Type = "logic", .Name ="IsLooping", .Value = bIsLooping ? "true" : "false"};
	LoopProperty.bIsVar = false;
	LoopProperty.bHasRepNotify = false;
	Output.ParametersFound.Add(LoopProperty);

	FAssetTagValueRef SequenceLengthTag = Input.AssetData->TagsAndValues.FindTag("SequenceLength");
	float SequenceLength = std::numeric_limits<float>::infinity();
	if (!SequenceLengthTag.IsSet())
	{
		// If not set, load up the asset to discover the flag
		const UAnimSequence* AnimSequence = CastChecked<UAnimSequence>(Input.AssetData->GetAsset());
		SequenceLength = AnimSequence->GetPlayLength();
	}
	else
	{
		SequenceLength = FCString::Atof(*SequenceLengthTag.GetValue());
	}

	FVerseProperty EndTimeProperty{.Type ="float", .Name = "EndTime<override>", .Value = uLang::CUTF8String("%f", SequenceLength)};
	EndTimeProperty.bIsVar = false;
	EndTimeProperty.bIsFinal = true;
	EndTimeProperty.bIsReplicated = false;
	EndTimeProperty.bHasRepNotify = false;
	EndTimeProperty.AccessLevel = EAccessLevel::Inherit;
	Output.ParametersFound.Add(EndTimeProperty);

	uLang::CUTF8String GetDurationValue("{ not IsLooping?; EndTime }");
	FVerseProperty GetDurationProperty{.Type = "float", .Name ="GetDuration<override><final>()<reads><decides>", .Value = GetDurationValue};
	GetDurationProperty.bIsVar = false;
	GetDurationProperty.bIsReplicated = false;
	GetDurationProperty.bHasRepNotify = false;
	GetDurationProperty.AccessLevel = EAccessLevel::Inherit;
	Output.ParametersFound.Add(GetDurationProperty);
	
	FVerseProperty GetIsLoopingProperty{.Type ="logic", .Name = "GetIsLooping<override>()<reads>", .Value = "IsLooping"};
	GetIsLoopingProperty.bIsVar = false;
	GetIsLoopingProperty.bIsReplicated = false;
	GetIsLoopingProperty.bHasRepNotify = false;
	GetIsLoopingProperty.AccessLevel = EAccessLevel::Inherit;
	Output.ParametersFound.Add(GetIsLoopingProperty);
	
	Output.bUseGetterSetterReflection = true;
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

	Output.bRequiresAvailableAttributeDependencies = true;

	// We always want to create the skeletal_animation even if parameters are named badly/inaccessible so return true
	return true;
}

uLang::CUTF8String FAnimationReflection::GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const
{
	return uLang::CUTF8String("InternalAsset<override>:(/Verse.org/Assets:)animation_asset = MakeAsset((/Verse.org/Assets:)animation_sequence, \"%s\")", *ObjectPathString);
}

Verse::AssetReflection::EMakeAssetType FAnimationReflection::GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const
{
	return bIsSceneGraphEnabled ? EMakeAssetType::AssetSuffix : EMakeAssetType::OriginalName;
}

#endif//WITH_VERSE_COMPILER

} // namespace verse::AnimationReflection

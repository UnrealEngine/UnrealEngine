// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/Translation/Utility.h"

#if WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialAttributesAggregate.h"
#include "Materials/MaterialExpression.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRValues.h"
#include "Misc/PackageName.h"
#include "RenderUtils.h"
#include "UObject/Package.h"

// Finds the expression input index. Although the implementation has O(n) complexity, it is only used for error reporting.
static int32 SlowFindExpressionInputIndex(UMaterialExpression* Expression, const FExpressionInput* InInput)
{
	for (FExpressionInputIterator It{ Expression }; It; ++It)
	{
		if (It.Input == InInput)
		{
			return It.Index;
		}
	}
	return -1;
}

FName MaterialTranslation::SlowFindInputName(UMaterialExpression* Expression, const FExpressionInput* InInput)
{
	if (!Expression)
	{
		return FName{};
	}
	int32 InputIndex = SlowFindExpressionInputIndex(Expression, InInput);
	return InputIndex != INDEX_NONE ? Expression->GetInputName(InputIndex) : FName{};
}

void MaterialTranslation::AppendMissingPackageDependencies(const UObject* Object, FString& InOutMessage)
{
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!Object || !AssetRegistry)
	{
		return;
	}

	// The asset registry keeps the import table's dependencies even when the import failed to load.
	const FName PackageName = Object->GetPackage()->GetFName();
	TArray<FName> Dependencies;
	AssetRegistry->GetDependencies(PackageName, Dependencies, UE::AssetRegistry::EDependencyCategory::Package);

	TArray<FString> Missing;
	for (FName Dependency : Dependencies)
	{
		FString DependencyName = Dependency.ToString();
		if (!FPackageName::IsScriptPackage(DependencyName) && !FPackageName::IsVersePackage(DependencyName) && !FPackageName::DoesPackageExist(DependencyName))
		{
			Missing.Add(MoveTemp(DependencyName));
		}
	}

	if (!Missing.IsEmpty())
	{
		// The registry's dependency order differs from one process to the next.
		Missing.Sort();
		InOutMessage += FString::Printf(TEXT("\nMissing package dependencies are: %s"), *FString::Join(Missing, TEXT(", ")));
	}
}

void MaterialTranslation::RequestMaterialPropertyPrecision(MIR::FValueRef Value, EMaterialProperty Property)
{
	// Precision must not propagate backwards onto uniforms.
	if (!Value.IsValid() || Value->HasFlags(MIR::EValueFlags::Uniform) || Property >= MP_MaterialAttributes)
	{
		return;
	}

	FMaterialAggregateAttribute const* AttributeInfo = MaterialAttributesAggregate::GetAttribute(Property);
	if (!AttributeInfo)
	{
		return;
	}

	switch (AttributeInfo->Precision)
	{
		case EMaterialAttributePrecision::Half:
			Value->PrecisionFlags |= MIR::EPrecisionFlags::HalfRequested;
			break;
		case EMaterialAttributePrecision::Full:
			Value->PrecisionFlags |= MIR::EPrecisionFlags::FullRequested;
			break;
		default:
			break;
	}
}

MIR::EPrecisionFlags MaterialTranslation::GetPrecisionFlags(EMaterialExpressionPrecision Precision)
{
	switch (Precision)
	{
		case EMaterialExpressionPrecision::Full: return MIR::EPrecisionFlags::FullRequested;
		case EMaterialExpressionPrecision::Half: return MIR::EPrecisionFlags::HalfRequested;
		default: return MIR::EPrecisionFlags::None;
	}
}

ERHIFeatureLevel::Type MaterialTranslation::GetFeatureLevelToCompile(EShaderPlatform ShaderPlatform, ERHIFeatureLevel::Type FeatureLevel)
{
	// Preview platforms use their parent's material logic.
	if (FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(ShaderPlatform))
	{
		return FDataDrivenShaderPlatformInfo::GetMaxFeatureLevel(FDataDrivenShaderPlatformInfo::GetPreviewShaderPlatformParent(ShaderPlatform));
	}
	return FeatureLevel;
}

ERHIShadingPath::Type MaterialTranslation::GetShadingPathToCompile(EShaderPlatform ShaderPlatform, ERHIFeatureLevel::Type FeatureLevel)
{
	// Ignore out of range overrides: the result indexes the Shading Path Switch inputs.
	if (const int32 Override = GetMaterialShadingPathNodeOverride(ShaderPlatform); Override >= 0 && Override < ERHIShadingPath::Num)
	{
		return ERHIShadingPath::Type(Override);
	}
	if (IsForwardShadingEnabled(ShaderPlatform))
	{
		return ERHIShadingPath::Forward;
	}
	return FeatureLevel < ERHIFeatureLevel::SM5 ? ERHIShadingPath::Mobile : ERHIShadingPath::Deferred;
}

#endif // WITH_EDITOR

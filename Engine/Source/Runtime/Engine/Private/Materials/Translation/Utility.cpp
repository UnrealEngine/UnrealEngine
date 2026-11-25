// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/Utility.h"

#if WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialExpression.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRValues.h"
#include "Misc/PackageName.h"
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

FName SlowFindInputName(UMaterialExpression* Expression, const FExpressionInput* InInput)
{
	if (!Expression)
	{
		return FName{};
	}
	int32 InputIndex = SlowFindExpressionInputIndex(Expression, InInput);
	return InputIndex != INDEX_NONE ? Expression->GetInputName(InputIndex) : FName{};
}

void AppendMissingPackageDependencies(const UObject* Object, FString& InOutMessage)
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

void RequestMaterialPropertyPrecision(MIR::FValueRef Value, EMaterialProperty Property)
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

#endif // WITH_EDITOR

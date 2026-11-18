// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/Utility.h"

#if WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "Materials/MaterialExpression.h"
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

	FString Missing;
	for (FName Dependency : Dependencies)
	{
		const FString DependencyName = Dependency.ToString();
		if (!FPackageName::IsScriptPackage(DependencyName) && !FPackageName::IsVersePackage(DependencyName) && !FPackageName::DoesPackageExist(DependencyName))
		{
			Missing += Missing.IsEmpty() ? DependencyName : (TEXT(", ") + DependencyName);
		}
	}

	if (!Missing.IsEmpty())
	{
		InOutMessage += FString::Printf(TEXT("\nMissing package dependencies are: %s"), *Missing);
	}
}

#endif // WITH_EDITOR

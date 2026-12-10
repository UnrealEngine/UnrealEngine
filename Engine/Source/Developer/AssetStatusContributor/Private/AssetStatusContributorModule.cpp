// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetStatusContributorModule.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"

static const FName AssetStatusContributorFeatureName("AssetStatusContributor");

static bool bAssetStatusContributorEnable = true;
static FAutoConsoleVariableRef CVarAssetStatusContributorEnable(
	TEXT("AssetStatusContributor.Enable"),
	bAssetStatusContributorEnable,
	TEXT("Whether asset status contributors decorate assets in the Content Browser."),
	FConsoleVariableDelegate::CreateLambda(
		[](IConsoleVariable*)
		{
			// Status icons come from TAttribute getters, so nothing repaints until something invalidates.
			if (FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().InvalidateAllWidgets(false);
			}
		}));

bool FAssetStatusContributorModule::IsEnabled() const
{
	return bAssetStatusContributorEnable;
}

FAssetStatusContributorModule::FAssetStatusContributorModule()
{
}

void FAssetStatusContributorModule::StartupModule()
{
	IModularFeatures::Get().OnModularFeatureRegistered().AddRaw(this, &FAssetStatusContributorModule::HandleModularFeatureRegistered);
	IModularFeatures::Get().OnModularFeatureUnregistered().AddRaw(this, &FAssetStatusContributorModule::HandleModularFeatureUnregistered);

	IModularFeatures::Get().RegisterModularFeature( AssetStatusContributorFeatureName, &DefaultAssetStatusContributor );

	// Adopt contributors registered before startup.
	for (IAssetStatusContributor* Contributor :
		IModularFeatures::Get().GetModularFeatureImplementations<IAssetStatusContributor>(AssetStatusContributorFeatureName))
	{
		if (Contributor != &DefaultAssetStatusContributor)
		{
			RegisteredContributors.AddUnique(Contributor);
		}
	}
}

void FAssetStatusContributorModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature( AssetStatusContributorFeatureName, &DefaultAssetStatusContributor );

	IModularFeatures::Get().OnModularFeatureRegistered().RemoveAll(this);
	IModularFeatures::Get().OnModularFeatureUnregistered().RemoveAll(this);

	RegisteredContributors.Reset();
}

void FAssetStatusContributorModule::HandleModularFeatureRegistered(const FName& Type, IModularFeature* ModularFeature)
{
	// The default is owned by this module and is the fallback in GetContributor, so it never belongs in the list.
	if (Type == AssetStatusContributorFeatureName && ModularFeature != &DefaultAssetStatusContributor)
	{
		RegisteredContributors.AddUnique(static_cast<IAssetStatusContributor*>(ModularFeature));
	}
}

void FAssetStatusContributorModule::HandleModularFeatureUnregistered(const FName& Type, IModularFeature* ModularFeature)
{
	if (Type == AssetStatusContributorFeatureName)
	{
		RegisteredContributors.Remove(static_cast<IAssetStatusContributor*>(ModularFeature));
	}
}

IAssetStatusContributor& FAssetStatusContributorModule::GetContributor()
{
	// Last registered valid contributor wins.
	for (int32 Index = RegisteredContributors.Num() - 1; Index >= 0; --Index)
	{
		if (RegisteredContributors[Index]->IsValid())
		{
			return *RegisteredContributors[Index];
		}
	}
	return DefaultAssetStatusContributor;
}


IMPLEMENT_MODULE( FAssetStatusContributorModule, AssetStatusContributor);

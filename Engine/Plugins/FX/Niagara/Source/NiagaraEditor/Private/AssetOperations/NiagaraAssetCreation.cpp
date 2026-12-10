// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraAssetCreation.h"

#include "AssetToolsModule.h"
#include "AssetViewUtils.h"
#include "IAssetTools.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraScript.h"
#include "NiagaraScriptFactoryNew.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "NiagaraAssetCreation"

namespace UE::Niagara::AssetOperations::AssetCreationPrivate
{
	template<typename AssetType>
	AssetType* CreateAsset(const FString& AssetName, const FString& PackagePath, UFactory& Factory, FText& OutError)
	{
		if (!ValidateNewAssetDestination(AssetName, PackagePath, OutError))
		{
			return nullptr;
		}

		AssetType* Asset = Cast<AssetType>(IAssetTools::Get().CreateAsset(AssetName, PackagePath, AssetType::StaticClass(), &Factory));
		if (Asset == nullptr)
		{
			OutError = FText::Format(LOCTEXT("CreateFailed", "Could not create Niagara asset '{0}/{1}'."), FText::FromString(PackagePath), FText::FromString(AssetName));
		}
		return Asset;
	}
}

bool UE::Niagara::AssetOperations::ValidateNewAssetDestination(const FString& AssetName, const FString& PackagePath, FText& OutError)
{
	OutError = FText::GetEmpty();
	if (AssetName.IsEmpty() || AssetName.Equals(TEXT("None"), ESearchCase::IgnoreCase))
	{
		OutError = FText::Format(LOCTEXT("InvalidAssetName", "'{0}' is not a valid asset name."), FText::FromString(AssetName));
		return false;
	}

	const FString PackageName = PackagePath + TEXT("/") + AssetName;
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	if (!FPackageName::IsValidLongPackageName(PackageName, false, &OutError) || !AssetViewUtils::IsValidObjectPathForCreate(ObjectPath, OutError))
	{
		return false;
	}

	IAssetTools& AssetTools = IAssetTools::Get();
	if (!AssetTools.IsObjectPathAllowed(ObjectPath, &OutError))
	{
		return false;
	}
	if (!AssetTools.GetWritableFolderPermissionList()->PassesStartsWithFilter(PackagePath))
	{
		OutError = FText::Format(LOCTEXT("FolderNotWritable", "Assets can't be created in '{0}'."), FText::FromString(PackagePath));
		return false;
	}

	// AssetTools can offer to replace a loaded asset. Scripted creation must never enter that path.
	if (FindPackage(nullptr, *PackageName) != nullptr || FPackageName::DoesPackageExist(PackageName))
	{
		OutError = FText::Format(LOCTEXT("PackageExists", "Package '{0}' already exists."), FText::FromString(PackageName));
		return false;
	}
	return true;
}

UNiagaraSystem* UE::Niagara::AssetOperations::CreateSystemAsset(const FString& AssetName, const FString& PackagePath, UNiagaraSystem* Template, FText& OutError)
{
	if (Template != nullptr && !Template->IsAsset())
	{
		OutError = FText::Format(LOCTEXT("SystemTemplateNotAsset", "'{0}' is not a system asset; a template must be one."), FText::FromString(Template->GetPathName()));
		return nullptr;
	}
	UNiagaraSystemFactoryNew* Factory = NewObject<UNiagaraSystemFactoryNew>();
	Factory->SystemToCopy = Template;
	return AssetCreationPrivate::CreateAsset<UNiagaraSystem>(AssetName, PackagePath, *Factory, OutError);
}

UNiagaraEmitter* UE::Niagara::AssetOperations::CreateEmitterAsset(const FString& AssetName, const FString& PackagePath, UNiagaraEmitter* Template, FText& OutError)
{
	// An emitter in a system, or one never saved, is not one the New Emitter dialog offers or an asset can inherit from.
	if (Template != nullptr && !Template->IsAsset())
	{
		OutError = FText::Format(LOCTEXT("EmitterTemplateNotAsset", "'{0}' is not an emitter asset; a template must be one."), FText::FromString(Template->GetPathName()));
		return nullptr;
	}
	UNiagaraEmitterFactoryNew* Factory = NewObject<UNiagaraEmitterFactoryNew>();
	if (Template != nullptr)
	{
		Factory->EmitterToCopy = Template;
		Factory->bUseInheritance = Template->bIsInheritable;
	}
	else
	{
		// Selects the default empty emitter, as the New Emitter dialog starts from.
		static_cast<UFactory*>(Factory)->ConfigureProperties();
	}
	return AssetCreationPrivate::CreateAsset<UNiagaraEmitter>(AssetName, PackagePath, *Factory, OutError);
}

UNiagaraScript* UE::Niagara::AssetOperations::CreateScriptAsset(const FString& AssetName, const FString& PackagePath, ENiagaraScriptUsage Usage, FText& OutError)
{
	UClass* FactoryClass = nullptr;
	switch (Usage)
	{
	case ENiagaraScriptUsage::Module:
		FactoryClass = UNiagaraModuleScriptFactory::StaticClass();
		break;
	case ENiagaraScriptUsage::DynamicInput:
		FactoryClass = UNiagaraDynamicInputScriptFactory::StaticClass();
		break;
	case ENiagaraScriptUsage::Function:
		FactoryClass = UNiagaraFunctionScriptFactory::StaticClass();
		break;
	default:
		OutError = FText::Format(LOCTEXT("ScriptUsageNotAsset", "A script asset is a module, dynamic input or function, not a {0}."), StaticEnum<ENiagaraScriptUsage>()->GetDisplayNameTextByValue(static_cast<int64>(Usage)));
		return nullptr;
	}
	return AssetCreationPrivate::CreateAsset<UNiagaraScript>(AssetName, PackagePath, *NewObject<UFactory>(GetTransientPackage(), FactoryClass), OutError);
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetManifestBaker.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/FieldIterator.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

namespace UE::ToolsetRegistry
{
namespace
{
	// Populates the per-tool entry
	void BakePerToolEntry(UFunction* Function,
		TSharedPtr<FJsonObject>& OutSchemaObject,
		FToolsetToolManifestEntry& OutEntry)
	{
		static const FName WorldContextKey(TEXT("WorldContext"));

		OutSchemaObject = Internal::ToolsetJson::StructToJsonSchema(Function);

		// FName("") doesn't canonicalize to NAME_None in all paths, so an empty value
		// would bypass the consumer's IsNone() fallback in MaybeSetWorldContextProperty.
		// Skip it.
		const FString WorldContextValue = Function->GetMetaData(WorldContextKey);
		if (!WorldContextValue.IsEmpty())
		{
			OutEntry.WorldContextParamName = FName(*WorldContextValue);
		}

		for (TFieldIterator<FProperty> PropIt(Function); PropIt; ++PropIt)
		{
			FProperty* Param = *PropIt;
			if (!Param->HasAnyPropertyFlags(CPF_Parm) ||
				Param->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				continue;
			}
			const FString DefaultKey =
				FString::Printf(TEXT("CPP_Default_%s"), *Param->GetName());
			if (!Function->HasMetaData(*DefaultKey))
			{
				continue;
			}
			const FString Default = Function->GetMetaData(*DefaultKey);
			if (Default.IsEmpty() ||
				Default.Equals(TEXT("None"), ESearchCase::IgnoreCase) ||
				Default.Equals(TEXT("null"), ESearchCase::IgnoreCase))
			{
				OutEntry.NullableParams.Add(Param->GetFName());
			}
		}
	}
}

FToolsetToolManifestEntry BakeEntryForToolFunction(UFunction* Function)
{
	check(Function);

	FToolsetToolManifestEntry Entry;
	TSharedPtr<FJsonObject> SchemaObject;
	BakePerToolEntry(Function, SchemaObject, Entry);
	if (SchemaObject)
	{
		Entry.JsonSchema = Internal::JsonToString(SchemaObject.ToSharedRef());
	}
	return Entry;
}

FToolsetManifestEntry BakeEntryForToolsetClass(UClass* Class)
{
	check(Class);

	FToolsetManifestEntry Entry;
	Entry.ToolsetClass = FSoftClassPath(Class);
	Entry.Description = Class->GetToolTipText().ToString();

	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(Class);

	struct FPerToolBake
	{
		FName FunctionName;
		TSharedPtr<FJsonObject> SchemaObject;
		FToolsetToolManifestEntry ToolEntry;
	};
	TArray<FPerToolBake> PerToolBakes;

	for (TFieldIterator<UFunction> FuncIt(Class, EFieldIterationFlags::None); FuncIt; ++FuncIt)
	{
		UFunction* Function = *FuncIt;
		const TValueOrError<bool, FString> IsCallable =
			UToolsetDefinition::IsFunctionAICallable(Function);
		if (IsCallable.HasError())
		{
			UE_LOG(LogToolsetRegistry, Error,
				TEXT("UFunction '%ls' %ls and will not be added as a Tool."),
				*Function->GetPathName(), *IsCallable.GetError());
			continue;
		}
		if (!IsCallable.GetValue())
		{
			continue;
		}

		FPerToolBake Bake;
		Bake.FunctionName = Function->GetFName();
		BakePerToolEntry(Function, Bake.SchemaObject, Bake.ToolEntry);
		if (Bake.SchemaObject)
		{
			// StructToJsonSchema names the tool "<ClassName>.<FunctionName>"; rebrand to
			// the qualified toolset name so the agent-facing names match the registry key.
			FString OriginalName;
			if (Bake.SchemaObject->TryGetStringField(TEXT("name"), OriginalName))
			{
				int32 LastDot;
				if (OriginalName.FindLastChar(TCHAR('.'), LastDot))
				{
					const FString FunctionShortName = OriginalName.RightChop(LastDot + 1);
					Bake.SchemaObject->SetStringField(TEXT("name"),
						ToolsetName + TEXT(".") + FunctionShortName);
				}
			}
			Bake.ToolEntry.JsonSchema = Internal::JsonToString(Bake.SchemaObject.ToSharedRef());
		}
		PerToolBakes.Add(MoveTemp(Bake));
	}

	if (PerToolBakes.IsEmpty())
	{
		return Entry;
	}

	TSharedPtr<FJsonObject> ToolsetSchema = MakeShared<FJsonObject>();
	ToolsetSchema->SetStringField(TEXT("name"), ToolsetName);
	if (const UToolsetDefinition* CDO = Cast<UToolsetDefinition>(Class->GetDefaultObject()))
	{
		ToolsetSchema->SetStringField(TEXT("version"), CDO->GetToolsetVersion());
	}
	ToolsetSchema->SetStringField(TEXT("description"), Entry.Description);

	TArray<TSharedPtr<FJsonValue>> ToolsArray;
	for (FPerToolBake& Bake : PerToolBakes)
	{
		if (Bake.SchemaObject)
		{
			ToolsArray.Add(MakeShared<FJsonValueObject>(Bake.SchemaObject));
		}
		Entry.Tools.Add(Bake.FunctionName, MoveTemp(Bake.ToolEntry));
	}
	ToolsetSchema->SetArrayField(TEXT("tools"), ToolsArray);
	Entry.JsonSchema = Internal::JsonToString(ToolsetSchema.ToSharedRef());

	return Entry;
}

UToolsetRegistryManifest* BakeManifestForPlugin(FName PluginName, UObject* Outer)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
	if (!Plugin)
	{
		return nullptr;
	}

	if (!UToolsetRegistry::IsAvailable())
	{
		return nullptr;
	}

	TSet<FString> ScriptPackageNames;
	for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
	{
		ScriptPackageNames.Add(FString::Printf(TEXT("/Script/%s"), *Module.Name.ToString()));
	}

	UToolsetRegistryManifest* Manifest =
		NewObject<UToolsetRegistryManifest>(Outer, NAME_None, RF_Public | RF_Standalone);
	Manifest->PluginName = PluginName;

	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		UClass* Class = *ClassIt;
		if (!Class->IsChildOf(UToolsetDefinition::StaticClass()))
		{
			continue;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}
		if (!ScriptPackageNames.Contains(Class->GetOutermost()->GetName()))
		{
			continue;
		}
		if (!UToolsetRegistry::IsToolsetClassRegistered(Class))
		{
			continue;
		}
		
		FToolsetManifestEntry Entry = BakeEntryForToolsetClass(Class);
		if (Entry.Tools.IsEmpty())
		{
			continue;
		}
		
		Manifest->Toolsets.Add(
			FName(*FFunctionLibraryToolset::GetToolsetClassName(Class)),
			MoveTemp(Entry));
	}

	if (Manifest->Toolsets.IsEmpty())
	{
		return nullptr;
	}

	return Manifest;
}

UToolsetRegistryManifest* SaveManifestForPlugin(FName PluginName)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
	if (!Plugin)
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Plugin %ls not found", *PluginName.ToString());
		return nullptr;
	}

	if (!Plugin->CanContainContent())
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Plugin %ls has CanContainContent=false; cannot save manifest under its content path",
			*PluginName.ToString());
		return nullptr;
	}

	const FString PackageName = FString::Printf(
		TEXT("/%s/Generated/ToolsetManifest"), *PluginName.ToString());

	UPackage* Package = CreatePackage(*PackageName);
	if (!Package)
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Failed to create package %ls", *PackageName);
		return nullptr;
	}

	// SavePackage rejects packages that aren't fully loaded so it can't clobber unread on-disk
	// content. We always overwrite from a freshly-baked manifest, so flag the package ready.
	Package->MarkAsFullyLoaded();

	// On repeat invocations the previous manifest is still attached to the package and would
	// collide with our rename. Move it out so the name is free.
	if (UToolsetRegistryManifest* Existing =
			FindObject<UToolsetRegistryManifest>(Package, TEXT("ToolsetManifest")))
	{
		Existing->ClearFlags(RF_Standalone | RF_Public);
		Existing->Rename(nullptr, GetTransientPackage(),
			REN_NonTransactional | REN_DoNotDirty | REN_AllowPackageLinkerMismatch);
	}

	UToolsetRegistryManifest* Manifest = BakeManifestForPlugin(PluginName, Package);
	if (!Manifest)
	{
		return nullptr;
	}

	Manifest->Rename(TEXT("ToolsetManifest"), Package,
		REN_NonTransactional | REN_DoNotDirty);

	FAssetRegistryModule::AssetCreated(Manifest);
	Package->MarkPackageDirty();

	const FString FilePath = FPackageName::LongPackageNameToFilename(
		PackageName, FPackageName::GetAssetPackageExtension());

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;

	if (!UPackage::SavePackage(Package, Manifest, *FilePath, SaveArgs))
	{
		UE_LOGF(LogToolsetRegistry, Error,
			"Failed to save manifest package to %ls (see preceding LogSavePackage / LogPackageName entries for details)",
			*FilePath);
		return nullptr;
	}

	UE_LOGF(LogToolsetRegistry, Display,
		"Saved toolset manifest for plugin %ls to %ls",
		*PluginName.ToString(), *FilePath);
	return Manifest;
}

namespace
{
	FAutoConsoleCommand CommandBakeManifest(
		TEXT("ToolsetRegistry.BakeManifest"),
		TEXT("Bakes and saves a toolset manifest for the named plugin. "
		     "Usage: ToolsetRegistry.BakeManifest <PluginName>"),
		FConsoleCommandWithArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args)
			{
				if (Args.IsEmpty())
				{
					UE_LOGF(LogToolsetRegistry, Warning,
						"Usage: ToolsetRegistry.BakeManifest <PluginName>");
					return;
				}
				SaveManifestForPlugin(FName(*Args[0]));
			}),
		ECVF_Default);
}

} // namespace UE::ToolsetRegistry

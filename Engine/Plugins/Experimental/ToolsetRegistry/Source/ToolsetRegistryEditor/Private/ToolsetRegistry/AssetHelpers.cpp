// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/AssetHelpers.h"

#include "AssetCompilingManager.h"
#include "AssetImportTask.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Factories/Factory.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "InterchangeManager.h"
#include "Kismet/KismetStringLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetHelpers)

namespace UE::ToolsetRegistry
{
	UObject* CreateAsset(
		const FString& FolderPath, const FString& AssetName, UClass* AssetClass, UFactory* Factory)
	{
		if (FolderPath.IsEmpty() || AssetName.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("FolderPath and AssetName must not be empty."));
			return nullptr;
		}

		if (!UToolsetLibrary::ValidateAssetPath(FolderPath))
		{
			return nullptr;
		}

		const FSoftObjectPath ObjectPath(
			FTopLevelAssetPath(FName(*(FolderPath / AssetName)), FName(*AssetName)));

		const FAssetRegistryModule& AssetRegistryModule =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		if (AssetRegistryModule.Get().GetAssetByObjectPath(ObjectPath).IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("An asset already exists at %s."), *ObjectPath.ToString()));
			return nullptr;
		}

		IAssetTools& AssetTools =
			FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		UObject* NewAsset = AssetTools.CreateAsset(AssetName, FolderPath, AssetClass, Factory);
		if (!NewAsset || !NewAsset->IsA(AssetClass))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Failed to create a %s at %s."), *AssetClass->GetName(), *ObjectPath.ToString()));
			return nullptr;
		}
		return NewAsset;
	}

	bool RequireFactorySupports(const FString& SourceFile, const UFactory* Factory)
	{
		const FString Ext = FPaths::GetExtension(SourceFile).ToLower();
		TSet<FString> Allowed;
		// Factory->Formats (the raw declared list), not Factory->GetFormats(): some factories
		// (e.g. UFbxFactory) override GetFormats() to dynamically hide extensions its caller
		// currently defers to Interchange for, even though pinning that factory on the import
		// task (as ImportAsset does below) still imports that extension successfully through
		// the legacy path. This check is "does the factory declare this extension at all", not
		// "would auto-detection currently route here" -- Formats matches that intent.
		for (const FString& Entry : Factory->Formats)
		{
			int32 SemicolonIndex = INDEX_NONE;
			const FString FormatExt = Entry.FindChar(';', SemicolonIndex) ? Entry.Left(SemicolonIndex) : Entry;
			Allowed.Add(FormatExt.ToLower());
		}
		if (!Allowed.Contains(Ext))
		{
			TArray<FString> SortedAllowed = Allowed.Array();
			SortedAllowed.Sort();
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s does not support \".%s\" files. Allowed: %s."),
				*Factory->GetClass()->GetName(), *Ext, *FString::Join(SortedAllowed, TEXT(", "))));
			return false;
		}
		return true;
	}

	namespace
	{
		// The legacy factory-based import path (no async entry point) - only called from
		// ImportAsset's Factory-pinned branch below, which converts its RaiseScriptError calls
		// into the returned UAsyncImportResult's Error via FToolCallExceptionHandler.
		TArray<UObject*> ImportAssetSynchronously(
			const FString& FolderPath, const FString& AssetName, const FString& SourceFile,
			UFactory* Factory, UObject* Options)
		{
			if (!IFileManager::Get().FileExists(*SourceFile))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Source file not found: %s"), *SourceFile));
				return {};
			}
			if (!UToolsetLibrary::ValidateAssetPath(FolderPath, /*bRequireWritable=*/true))
			{
				return {};
			}
			if (Factory && !RequireFactorySupports(SourceFile, Factory))
			{
				return {};
			}

			// Resolved once so the exists-check below and the actual import destination agree.
			const FString ResolvedFolderPath = UToolsetLibrary::ResolveAssetPath(FolderPath);
			const FString DestinationAssetPath = ResolvedFolderPath / AssetName;
			UEditorAssetSubsystem* EditorAssetSubsystem = GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
			const bool bDestinationExists = EditorAssetSubsystem &&
				(EditorAssetSubsystem->DoesDirectoryExist(DestinationAssetPath) ||
					EditorAssetSubsystem->DoesAssetExist(DestinationAssetPath));
			if (bDestinationExists)
			{
				UKismetSystemLibrary::RaiseScriptError(
					FString::Printf(TEXT("ImportAsset: %s at %s already exists."), *AssetName, *FolderPath));
				return {};
			}

			UAssetImportTask* Task = NewObject<UAssetImportTask>();
			Task->Filename = SourceFile;
			Task->DestinationPath = ResolvedFolderPath;
			Task->DestinationName = AssetName;
			Task->bReplaceExisting = false;
			Task->bAutomated = true;
			Task->bSave = false;
			if (Factory)
			{
				Task->Factory = Factory;
			}
			if (Options)
			{
				Task->Options = Options;
			}

			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
			AssetTools.ImportAssetTasks({Task});

			if (Task->ImportedObjectPaths.IsEmpty())
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("Import of \"%s\" produced no assets. The file format may not be supported or the file may be invalid."),
					*SourceFile));
				return {};
			}

			TArray<UObject*> Result;
			Result.Reserve(Task->ImportedObjectPaths.Num());
			for (const FString& ImportedObjectPath : Task->ImportedObjectPaths)
			{
				Result.Add(StaticLoadObject(UObject::StaticClass(), nullptr, *ImportedObjectPath));
			}
			return Result;
		}
	} // anonymous namespace

	UAsyncImportResult* ImportAsset(
		const FString& FolderPath, const FString& AssetName, const FString& SourceFile,
		UFactory* Factory, UObject* Options)
	{
		using namespace UE::AsyncFunctionResult;

		if (Factory)
		{
			UAsyncImportResult* Result = NewObject<UAsyncImportResult>();

			// No async entry point for the legacy factory-based import path; import
			// synchronously and complete the result immediately.
			FToolCallExceptionHandler ExceptionHandler;
			TArray<UObject*> Imported;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				Imported = ImportAssetSynchronously(FolderPath, AssetName, SourceFile, Factory, Options);
			});
			const FString Exception = ExceptionHandler.GetException();
			if (Exception.IsEmpty())
			{
				Result->SetValue(Imported);
			}
			else
			{
				Result->SetError(Exception);
			}
			return Result;
		}

		bool bValid = true;
		FString ResolvedFolderPath;
		FToolCallExceptionHandler ValidationHandler;
		ValidationHandler.CaptureErrorsIn([&]()
		{
			if (!IFileManager::Get().FileExists(*SourceFile))
			{
				UKismetSystemLibrary::RaiseScriptError(
					FString::Printf(TEXT("Source file not found: %s"), *SourceFile));
				bValid = false;
				return;
			}
			if (!UToolsetLibrary::ValidateAssetPath(FolderPath, /*bRequireWritable=*/true))
			{
				bValid = false;
				return;
			}

			// Resolved once so the exists-check below and the actual import destination agree.
			ResolvedFolderPath = UToolsetLibrary::ResolveAssetPath(FolderPath);

			const FString DestinationAssetPath = ResolvedFolderPath / AssetName;
			UEditorAssetSubsystem* EditorAssetSubsystem =
				GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
			const bool bDestinationExists = EditorAssetSubsystem &&
				(EditorAssetSubsystem->DoesDirectoryExist(DestinationAssetPath) ||
					EditorAssetSubsystem->DoesAssetExist(DestinationAssetPath));
			if (bDestinationExists)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("ImportAsset: %s at %s already exists."), *AssetName, *FolderPath));
				bValid = false;
			}
		});
		if (!bValid)
		{
			return MakeErrorResult<UAsyncImportResult>(ValidationHandler.GetException());
		}

		UInterchangeSourceData* SourceData =
			UInterchangeManager::GetInterchangeManager().CreateSourceData(SourceFile);
		FImportAssetParameters Params;
		Params.bIsAutomated = true;
		Params.bReplaceExisting = false;
		Params.DestinationName = AssetName;
		if (const UInterchangePipelineStackOverride* PipelineOverride =
				Cast<UInterchangePipelineStackOverride>(Options))
		{
			Params.OverridePipelines = PipelineOverride->OverridePipelines;
		}

		const UE::Interchange::FAssetImportResultRef ImportResult =
			UInterchangeManager::GetInterchangeManager().ImportAssetAsync(ResolvedFolderPath, SourceData, Params);

		UAsyncImportResult* Result = NewObject<UAsyncImportResult>();
		// Keeps Result alive for the duration of the async import: nothing else references it
		// once this function returns, until the caller's own handling of the returned pointer
		// (e.g. the tool-call dispatcher) takes over - which only happens after OnDone fires.
		const TStrongObjectPtr<UAsyncImportResult> StrongResult(Result);
		ImportResult->OnDone([StrongResult](UE::Interchange::FImportResult& Done)
		{
			const TArray<UObject*>& Imported = Done.GetImportedObjects();
			if (Imported.IsEmpty())
			{
				StrongResult->SetError(TEXT(
					"Import produced no assets. The file format may not be supported or the file may be invalid."));
			}
			else
			{
				// Interchange hands off assets before derived-data compilation (e.g. texture
				// mip/platform-data build) finishes; without this, callers can observe a Texture2D
				// with GetSizeX()/GetSizeY() still at zero.
				FAssetCompilingManager::Get().FinishCompilationForObjects(Imported);
				StrongResult->SetValue(Imported);
			}
		});
		return Result;
	}

	namespace
	{
		// Local helper for AssetExists/AssetIsDirty.

		bool IsOnDisk(const FString& PackagePath)
		{
			IAssetRegistry& Registry = *IAssetRegistry::Get();
			TArray<FAssetData> Found;
			Registry.GetAssetsByPackageName(FName(*PackagePath), Found, /*bIncludeOnlyOnDiskAssets=*/true);
			return !Found.IsEmpty();
		}

		// Local helpers for LoadAssetForDiff/CanonicalProperties/ToCanonicalJsonString.

		// Accept either object paths (/Game/Foo.Foo) or package paths (/Game/Foo). For the
		// latter, synthesize the asset name from the package leaf so downstream APIs that
		// require a complete object path can find the entry.
		FSoftObjectPath NormalizeAssetPath(const FString& InPath)
		{
			FSoftObjectPath Path(InPath);
			if (Path.IsNull() || !Path.GetAssetFName().IsNone())
			{
				return Path;
			}
			const FString AssetName = FPackageName::GetLongPackageAssetName(InPath);
			if (AssetName.IsEmpty())
			{
				return FSoftObjectPath();
			}
			return FSoftObjectPath(InPath + TEXT(".") + AssetName);
		}

		// Rebuilds Value with every JSON object's keys sorted alphabetically, recursively.
		TSharedPtr<FJsonValue> SortKeysRecursive(const TSharedPtr<FJsonValue>& Value)
		{
			if (!Value.IsValid())
			{
				return MakeShared<FJsonValueNull>();
			}
			if (Value->Type == EJson::Object)
			{
				const TSharedPtr<FJsonObject> Src = Value->AsObject();
				TArray<TPair<FString, TSharedPtr<FJsonValue>>> Pairs;
				Pairs.Reserve(Src->Values.Num());
				for (const auto& Pair : Src->Values)
				{
					Pairs.Emplace(FString(Pair.Key.ToView()), Pair.Value);
				}
				Pairs.Sort([](const TPair<FString, TSharedPtr<FJsonValue>>& A,
					const TPair<FString, TSharedPtr<FJsonValue>>& B)
				{
					return A.Key < B.Key;
				});
				const TSharedRef<FJsonObject> Dst = MakeShared<FJsonObject>();
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Pairs)
				{
					Dst->SetField(Pair.Key, SortKeysRecursive(Pair.Value));
				}
				return MakeShared<FJsonValueObject>(Dst);
			}
			if (Value->Type == EJson::Array)
			{
				TArray<TSharedPtr<FJsonValue>> Dst;
				for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
				{
					Dst.Add(SortKeysRecursive(Element));
				}
				return MakeShared<FJsonValueArray>(Dst);
			}
			return Value;
		}
	}

	UEditorAssetSubsystem* GetEditorAssetSubsystem()
	{
		UEditorAssetSubsystem* Assets = GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
		check(Assets);
		return Assets;
	}

	FString ToPackagePath(const FString& Path)
	{
		int32 DotIndex = INDEX_NONE;
		return Path.FindChar(TEXT('.'), DotIndex) ? Path.Left(DotIndex) : Path;
	}

	bool AssetExists(const FString& Path)
	{
		UEditorAssetSubsystem* Assets = GetEditorAssetSubsystem();
		// A trailing slash leaves no asset name for DoesAssetExist to check, which makes it log an
		// engine error rather than just returning false.
		const bool bHasAssetName = !Path.EndsWith(TEXT("/"));
		return (Assets->DoesDirectoryExist(Path) || (bHasAssetName && Assets->DoesAssetExist(Path))) &&
			UToolsetLibrary::IsPathVisible(Path);
	}

	bool AssetIsDirty(const FString& AssetPath)
	{
		if (!AssetExists(AssetPath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Asset does not exist: %s"), *AssetPath));
			return false;
		}
		const FString PackagePath = ToPackagePath(AssetPath);
		UPackage* Package = FindPackage(nullptr, *PackagePath);
		const bool bInMemoryDirty = Package && UEditorLoadingAndSavingUtils::IsPackageDirty(Package);
		return bInMemoryDirty || !IsOnDisk(PackagePath);
	}

	UObject* LoadAssetForDiff(const FString& AssetPath, UClass* ExpectedClass)
	{
		const FSoftObjectPath ObjectPath = NormalizeAssetPath(AssetPath);
		UObject* Asset = ObjectPath.IsValid() ? ObjectPath.TryLoad() : nullptr;
		if (!Asset)
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("Could not load asset: %s"), *AssetPath));
			return nullptr;
		}
		if (ExpectedClass && !Asset->IsA(ExpectedClass))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Not a %s: %s (found %s)"),
				*ExpectedClass->GetName(), *AssetPath, *Asset->GetClass()->GetName()));
			return nullptr;
		}
		return Asset;
	}

	TSharedRef<FJsonObject> CanonicalProperties(UObject* Object)
	{
		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		const FString SchemaJson = UToolsetLibrary::ListStructProperties(Object->GetClass());
		if (SchemaJson.IsEmpty())
		{
			return Result;
		}
		TSharedPtr<FJsonObject> Schema;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(SchemaJson);
		if (!FJsonSerializer::Deserialize(Reader, Schema) || !Schema.IsValid())
		{
			return Result;
		}

		// Subobject paths and asset-name prefixes are normalized so two objects with the same
		// shape produce the same canonical value, mirroring canonical_properties in
		// toolset_registry.helpers.
		const FString SelfPath = Object->GetPathName();
		const FString SelfNamePrefix = FString::Printf(TEXT("<self>:%s"), *Object->GetName());

		for (const auto& Pair : Schema->Values)
		{
			const FString PropertyName(Pair.Key.ToView());

			// PropertyAccessUtil can reject the read (e.g. editor-only properties whose getters
			// return PermissionDenied). Skip those - both sides of a diff hit the same
			// rejections, so omitting the property doesn't mask changes.
			FToolCallExceptionHandler ExceptionHandler;
			FString Value;
			ExceptionHandler.CaptureErrorsIn([&]()
			{
				Value = UToolsetLibrary::GetObjectProperties(Object, {FName(*PropertyName)});
			});
			if (!ExceptionHandler.GetException().IsEmpty())
			{
				continue;
			}

			Value = Value.Replace(*SelfPath, TEXT("<self>"));
			Value = Value.Replace(*SelfNamePrefix, TEXT("<self>:"));
			Result->SetStringField(PropertyName, Value);
		}
		return Result;
	}

	FString ToCanonicalJsonString(const TSharedPtr<FJsonValue>& Value)
	{
		const TSharedPtr<FJsonValue> Sorted = SortKeysRecursive(Value);
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Sorted, FString(), Writer);
		return Out;
	}

	FString DiffCanonicalJson(const TSharedPtr<FJsonValue>& Old, const TSharedPtr<FJsonValue>& New)
	{
		const FString OldText = ToCanonicalJsonString(Old);
		const FString NewText = ToCanonicalJsonString(New);
		if (OldText == NewText)
		{
			return FString();
		}
		return UKismetStringLibrary::DiffString(OldText, NewText);
	}
}

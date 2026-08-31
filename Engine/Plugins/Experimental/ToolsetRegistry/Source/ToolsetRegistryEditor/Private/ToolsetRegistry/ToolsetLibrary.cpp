// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetLibrary.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EditorAssetLibrary.h"
#include "IAssetTools.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Misc/AssertionMacros.h"
#include "PropertyAccessCheck.h"
#include "UObject/PropertyAccessUtil.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UnrealClient.h"

#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Modules/ModuleManager.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Editor/EditorEngine.h"
#include "Editor/AssetReferenceFilter.h"

#include "JsonObjectConverter.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/NamePatternFilter.h"
#include "ToolsetRegistry/ToolsetErrorReporting.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/ToolsetLibraryImpl.h"
#include "ToolsetRegistry/ToolsetRegistrySettings.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetLibrary)

namespace
{
	using namespace UE::ToolsetRegistry::Internal;

	// Property name as it appears as a JSON key (wire casing) — identical to the field name the
	// ToolsetJson serializer emits, which uses GetAuthoredName() + FJsonObjectConverter::StandardizeCase.
	FString ToWireKey(const FProperty* Property)
	{
		return FJsonObjectConverter::StandardizeCase(Property->GetAuthoredName());
	}

	// Bounded, closest-first list of a struct/class's field names in wire casing (the JSON keys
	// callers use), for an error that reports an unknown name. ListHint names the caller's tool for
	// fetching the full set when the list is truncated; empty omits that suffix.
	FString SummarizeWireFieldNames(const UStruct* Container, const FString& BadKey, const FString& ListHint)
	{
		TArray<FString> Names;
		if (Container)
		{
			for (TFieldIterator<FProperty> It(Container); It; ++It)
			{
				Names.Add(ToWireKey(*It));
			}
		}
		return FStringSimilaritySummarizer(BadKey).Summarize(Names, ListHint);
	}

	// Raises the shared script error for an entry point handed an object that has been destroyed.
	void RaiseDestroyedError(const TCHAR* ToolName, const UObject* Object)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: '%s' has been destroyed; query for a current one instead of reusing this reference."),
			ToolName, *Object->GetPathName()));
	}
}

bool UToolsetLibrary::IsClassAllowed(const UClass* Class)
{
	if (!IsValid(Class))
	{
		return false;
	}

	FClassViewerModule* ClassViewerModule = FModuleManager::GetModulePtr<FClassViewerModule>("ClassViewer");
	if (!ClassViewerModule)
	{
		return true;
	}

	// The global filter is registered by hosts that restrict which classes are available. When
	// nothing is registered (a normal editor) there is no filtering and every class is allowed.
	const TSharedPtr<IClassViewerFilter>& GlobalFilter = ClassViewerModule->GetGlobalClassViewerFilter();
	if (!GlobalFilter.IsValid())
	{
		return true;
	}

	return GlobalFilter->IsClassAllowed(
		FClassViewerInitializationOptions(), Class, ClassViewerModule->CreateFilterFuncs());
}

FString UToolsetLibrary::ListStructProperties(
	const UStruct* Struct, bool bUserVisiblePropertiesOnly)
{
	if (!Struct)
	{
		return FString();
	}
	if (!IsValid(Struct))
	{
		RaiseDestroyedError(TEXT("ListStructProperties"), Struct);
		return FString();
	}
	// For the user-visible view, omit whatever the read gate would refuse, so the schema agrees with the
	// per-property check GetObjectProperties applies below. A full-property request lists every property
	// including ones that cannot be read, which also discloses names a permission list would hide.
	TSet<FString> SkipAuthoredNames;
	if (bUserVisiblePropertiesOnly)
	{
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (!UE::PropertyEditor::CheckCanGetProperty(Struct, *It).IsAllowed())
			{
				SkipAuthoredNames.Add(It->GetAuthoredName());
			}
		}
	}

	FString JsonProperties;
	TSharedPtr<FJsonObject> ClassSchema =
		UE::ToolsetRegistry::Internal::ToolsetJson::StructToJsonSchema(
			Struct, bUserVisiblePropertiesOnly, SkipAuthoredNames);
	if (!ClassSchema)
	{
		return JsonProperties;
	}
	const TSharedPtr<FJsonObject>* ClassProperties = nullptr;
	if (ClassSchema->TryGetObjectField(TEXT("properties"), ClassProperties))
	{
		check(ClassProperties);
		JsonProperties = UE::ToolsetRegistry::Internal::JsonToString(
			ClassProperties->ToSharedRef());
	}
	return JsonProperties;
}

FString UToolsetLibrary::GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames)
{
	if (!Object)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Null object provided"));
		return FString();
	}
	if (!IsValid(Object))
	{
		RaiseDestroyedError(TEXT("GetObjectProperties"), Object);
		return FString();
	}
	TSharedPtr<FJsonObject> PropertyData = MakeShared<FJsonObject>();
	TArray<FString> InaccessibleProperties;
	for (const FName& PropertyName : PropertyNames)
	{
		FProperty* Property = PropertyAccessUtil::FindPropertyByName(PropertyName, Object->GetClass());
		if (!Property)
		{
			InaccessibleProperties.Add(PropertyName.ToString());
			continue;
		}
		if (!UE::PropertyEditor::CheckCanGetProperty(Object, Property).IsAllowed())
		{
			InaccessibleProperties.Add(PropertyName.ToString());
			continue;
		}
		PropertyData->SetField(
			PropertyName.ToString(),
			UE::ToolsetRegistry::Internal::ToolsetJson::PropertyToJsonData(
				Property, Property->ContainerPtrToValuePtr<void>(Object)));
	}
	if (!InaccessibleProperties.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetObjectProperties on '%s' (%s): the following properties could not be read: %s"),
			*Object->GetPathName(), *Object->GetClass()->GetName(),
			*FString::Join(InaccessibleProperties, TEXT(", "))));
	}
	return UE::ToolsetRegistry::Internal::JsonToString(PropertyData.ToSharedRef());
}

bool UToolsetLibrary::SetObjectProperties(UObject* Object, const FString& PropertiesJson,
	EBypassContainerCheck BypassContainerCheck, const FString& PropertyListHint)
{
	TArray<FName> Ignored;
	return SetObjectProperties(Object, PropertiesJson, Ignored, BypassContainerCheck, PropertyListHint);
}

bool UToolsetLibrary::SetObjectProperties(UObject* Object, const FString& PropertiesJson,
	TArray<FName>& OutSetPropertyNames, EBypassContainerCheck BypassContainerCheck,
	const FString& PropertyListHint)
{
	using namespace UE::ToolsetRegistry::Internal;

	if (!Object)
	{
		return false;
	}
	if (!IsValid(Object))
	{
		RaiseDestroyedError(TEXT("SetObjectProperties"), Object);
		return false;
	}

	TSharedPtr<FJsonObject> PropertyData =
		JsonStringToJsonObject(PropertiesJson);
	if (!PropertyData.IsValid())
	{
		return false;
	}

	const UClass* ObjectClass = Object->GetClass();

	// Block list: consult UToolsetRegistrySettings before any write. Compile
	// the configured patterns once per call; on an empty list this is a no-op.
	const UToolsetRegistrySettings* BlockListSettings = GetDefault<UToolsetRegistrySettings>();
	const TArray<FRegexPattern> ClassBlockPatterns =
		CompilePatterns(BlockListSettings->SetObjectPropertiesBlockedClasses);
	const TArray<FRegexPattern> PropertyBlockPatterns =
		CompilePatterns(BlockListSettings->SetObjectPropertiesBlockedProperties);

	if (!ClassBlockPatterns.IsEmpty())
	{
		for (const UClass* Class = ObjectClass; Class; Class = Class->GetSuperClass())
		{
			const FString ClassName = Class->GetName();
			for (const FRegexPattern& Pattern : ClassBlockPatterns)
			{
				FRegexMatcher Matcher(Pattern, ClassName);
				if (Matcher.FindNext())
				{
					UKismetSystemLibrary::RaiseScriptError(FString::Printf(
						TEXT("SetObjectProperties on '%s' (%s): class '%s' is on the list "
							"UToolsetRegistrySettings::SetObjectPropertiesBlockedClasses and cannot be set"),
						*Object->GetPathName(), *ObjectClass->GetName(), *ClassName));
					return false;
				}
			}
		}
	}

	// Nested-key coverage carve-out: ImportPropertyWithNotify only surfaces unmatched JSON keys
	// when it recurses into a struct via ImportStructFieldsWithNotify. Paths that fall through
	// to EmitValueSet - FObjectProperty (instanced subobjects), FInstancedStruct,
	// IJsonObjectStructConverter implementors, and structs whose JSON object has no FProperty
	// matches - go straight through FJsonObjectConverter, which silently ignores unknown fields.
	// Misspelled fields under those paths are therefore NOT surfaced as unmatched keys.
	TArray<FString> ErrorLines;
	TArray<FString> UnknownTopLevelKeys;
	for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& Pair : PropertyData->Values)
	{
		const UE::FSharedString& Key = Pair.Key;
		FProperty* Property = PropertyAccessUtil::FindPropertyByName(FName(Key), ObjectClass);
		if (!Property)
		{
			// Collect and report together after the loop: every miss is against the same class, so
			// one line lists them all with a single valid-property list.
			UnknownTopLevelKeys.Add(FString(Key.ToView()));
			continue;
		}

		const TValueOrError<void, FString> AccessCheck = CheckCanSetProperty(Object, Property);
		if (AccessCheck.HasError())
		{
			ErrorLines.Add(FString::Printf(TEXT("'%s' %s"), *FString(Key.ToView()), *AccessCheck.GetError()));
			continue;
		}

		// Block list: test "ClassName.PropertyName" against the configured
		// property block patterns for every class in the inheritance chain.
		if (!PropertyBlockPatterns.IsEmpty())
		{
			bool bBlockedThisKey = false;
			for (const UClass* Class = ObjectClass; Class && !bBlockedThisKey; Class = Class->GetSuperClass())
			{
				const FString Composed = FString::Printf(TEXT("%s.%s"), *Class->GetName(), *Key);
				for (const FRegexPattern& Pattern : PropertyBlockPatterns)
				{
					FRegexMatcher Matcher(Pattern, Composed);
					if (Matcher.FindNext())
					{
						bBlockedThisKey = true;
						break;
					}
				}
			}
			if (bBlockedThisKey)
			{
				ErrorLines.Add(FString::Printf(
					TEXT("'%s' is blocked by UToolsetRegistrySettings::SetObjectPropertiesBlockedProperties"),
					*FString(Key.ToView())));
				continue;
			}
		}

		void* SettingsPropPtr = Property->ContainerPtrToValuePtr<void>(Object);

		TArray<FUnmatchedKey> NestedUnmatchedKeys;
		TArray<FConversionFailure> ConversionFailures;
		FPropertyImportContext Ctx;
		Ctx.Object = Object;
		Ctx.Chain.Add(Property);
		// PropertyPath must be kept parallel to Chain so the path builder includes the
		// top-level property name. Without this seed, nested unmatched-key paths would
		// start one level too shallow (e.g. "doesNotExist" instead of "StructProp.doesNotExist").
		Ctx.PropertyPath = Property->GetName();
		Ctx.bBypassContainerChecking = (BypassContainerCheck == EBypassContainerCheck::Yes);
		Ctx.OutUnmatchedKeys = &NestedUnmatchedKeys;
		Ctx.OutConversionFailures = &ConversionFailures;

		const bool bWriteSucceeded =
			ImportPropertyWithNotify(PropertyData->TryGetField(Key), Property, SettingsPropPtr, Ctx);

		// Group unmatched fields by the struct type they were matched against, so an array of structs
		// that all reject the same field reports that struct's field list and exemplar once — listing
		// every offending path — instead of repeating the struct for each element.
		TArray<const UStruct*> StructOrder;
		TMap<const UStruct*, TArray<FUnmatchedKey>> KeysByStruct;
		for (const FUnmatchedKey& Unmatched : NestedUnmatchedKeys)
		{
			TArray<FUnmatchedKey>& Group = KeysByStruct.FindOrAdd(Unmatched.Struct);
			if (Group.IsEmpty())
			{
				StructOrder.Add(Unmatched.Struct);
			}
			Group.Add(Unmatched);
		}

		for (const UStruct* Struct : StructOrder)
		{
			const TArray<FUnmatchedKey>& Group = KeysByStruct[Struct];

			TArray<FString> BadPaths;
			for (const FUnmatchedKey& Unmatched : Group)
			{
				BadPaths.Add(FString::Printf(TEXT("'%s'"), *Unmatched.Path));
			}

			// The exemplar enumerates the struct's valid fields (as JSON keys), so it stands in for a
			// separate "Fields:" list. No exemplar (non-script struct) → just the offending paths.
			FString Line = FString::Printf(
				TEXT("no such %s on %s: %s"),
				Group.Num() == 1 ? TEXT("field") : TEXT("fields"),
				Struct ? *Struct->GetName() : TEXT("(unknown)"),
				*FString::Join(BadPaths, TEXT(", ")));
			if (TSharedPtr<FJsonValue> Exemplar = BuildStructExemplarJson(Struct))
			{
				Line += FString::Printf(TEXT(". Example: %s"), *JsonToString(Exemplar.ToSharedRef()));
			}
			ErrorLines.Add(Line);
		}

		// Leaf writes that failed to deserialize, grouped by the property whose write failed, so an
		// array whose elements all fail the same way reports the expected shape once and lists every
		// offending path. Reports at whatever depth JsonDataToProperty rejected the value.
		TArray<const FProperty*> FailedPropOrder;
		TMap<const FProperty*, TArray<FString>> FailedPathsByProp;
		TSet<const FProperty*> DefaultedProps;
		for (const FConversionFailure& Failure : ConversionFailures)
		{
			TArray<FString>& Group = FailedPathsByProp.FindOrAdd(Failure.Property);
			if (Group.IsEmpty())
			{
				FailedPropOrder.Add(Failure.Property);
			}
			Group.Add(Failure.Path);
			if (Failure.bValueMayBeDefaulted)
			{
				DefaultedProps.Add(Failure.Property);
			}
		}

		for (const FProperty* FailedProp : FailedPropOrder)
		{
			TArray<FString> BadPaths;
			for (const FString& Path : FailedPathsByProp[FailedProp])
			{
				BadPaths.Add(FString::Printf(TEXT("'%s'"), *Path));
			}
			FString Line = FString::Printf(TEXT("could not set %s"), *FString::Join(BadPaths, TEXT(", ")));
			if (DefaultedProps.Contains(FailedProp))
			{
				Line += TEXT(" (the value may have been set to a default)");
			}
			if (FailedProp)
			{
				if (TSharedPtr<FJsonValue> Exemplar = BuildExemplarJson(FailedProp))
				{
					Line += FString::Printf(TEXT("; expected shape: %s"), *JsonToString(Exemplar.ToSharedRef()));
				}
			}
			ErrorLines.Add(Line);
		}

		if (!bWriteSucceeded)
		{
			// Fall back to a whole-property message only when nothing more specific was recorded —
			// e.g. a null JSON value or an ambiguous container change (which raises its own error),
			// neither of which goes through a leaf JsonDataToProperty call.
			if (NestedUnmatchedKeys.IsEmpty() && ConversionFailures.IsEmpty())
			{
				FString Line = FString::Printf(TEXT("could not set '%s'"), *FString(Key.ToView()));
				if (TSharedPtr<FJsonValue> Exemplar = BuildExemplarJson(Property))
				{
					Line += FString::Printf(TEXT("; expected shape: %s"), *JsonToString(Exemplar.ToSharedRef()));
				}
				ErrorLines.Add(Line);
			}
			// Note: when bWriteSucceeded is false but NestedUnmatchedKeys is non-empty, sibling
			// fields inside the same struct may have been partially applied. We deliberately
			// DO NOT add such keys to OutSetPropertyNames - the function returns false from the
			// error path below, and callers should treat OutSetPropertyNames as authoritative
			// only on overall success. Under-report is the safer side of this contract.
		}
		else if (NestedUnmatchedKeys.IsEmpty() && ConversionFailures.IsEmpty())
		{
			OutSetPropertyNames.Add(FName(*Key));
		}
		// else: ImportPropertyWithNotify reported success, but failures were recorded for
		// nested/element paths under this key and error lines were emitted for them. Keeping
		// the key out honours the under-report contract described above - reporting it as set
		// would over-report on a call that goes on to return false.
	}

	// All top-level misses are against the same class, so report them as one line with a single
	// valid-property list (closest-first to the first miss).
	if (!UnknownTopLevelKeys.IsEmpty())
	{
		TArray<FString> Quoted;
		for (const FString& BadKey : UnknownTopLevelKeys)
		{
			Quoted.Add(FString::Printf(TEXT("'%s'"), *BadKey));
		}
		ErrorLines.Add(FString::Printf(
			TEXT("no such %s on %s: %s. Valid properties: %s"),
			UnknownTopLevelKeys.Num() == 1 ? TEXT("property") : TEXT("properties"),
			*ObjectClass->GetName(),
			*FString::Join(Quoted, TEXT(", ")),
			*SummarizeWireFieldNames(ObjectClass, UnknownTopLevelKeys[0], PropertyListHint)));
	}

	if (!ErrorLines.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetObjectProperties on '%s' (%s): the following properties could not be set:\n  - %s"),
			*Object->GetPathName(), *Object->GetClass()->GetName(),
			*FString::Join(ErrorLines, TEXT("\n  - "))));
		return false;
	}
	return true;
}

TArray<FSoftClassPath> UToolsetLibrary::GetDerivedClasses(UClass* BaseClass)
{
	TArray<FSoftClassPath> DerivedClasses;
	if (!BaseClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Null base class provided"));
		return DerivedClasses;
	}
	if (!IsValid(BaseClass))
	{
		RaiseDestroyedError(TEXT("GetDerivedClasses"), BaseClass);
		return DerivedClasses;
	}

	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	TSet<FTopLevelAssetPath> DerivedNames;
	AssetRegistry.GetDerivedClassNames({ BaseClass->GetClassPathName() }, {}, DerivedNames);

	for (const FTopLevelAssetPath& DerivedName : DerivedNames)
	{
		// We ignore skeleton classes (contained in BPs) but consider all other subclasses.
		if (!DerivedName.GetAssetName().ToString().StartsWith(TEXT("SKEL_")))
		{
			FString PathName = DerivedName.ToString();
			DerivedClasses.Add(FSoftClassPath(PathName));
		}
	}
	return DerivedClasses;
}

TArray<UScriptStruct*> UToolsetLibrary::GetDerivedStructs(UScriptStruct* BaseStruct)
{
	TArray<UScriptStruct*> DerivedStructs;
	if (!BaseStruct)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Null base struct provided"));
		return DerivedStructs;
	}
	if (!IsValid(BaseStruct))
	{
		RaiseDestroyedError(TEXT("GetDerivedStructs"), BaseStruct);
		return DerivedStructs;
	}

	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		UScriptStruct* Struct = *It;
		if (Struct != BaseStruct && Struct->IsChildOf(BaseStruct))
		{
			DerivedStructs.Add(Struct);
		}
	}
	return DerivedStructs;
}

bool UToolsetLibrary::UndoTransaction(bool bCanRedo)
{
	if (!GEditor)
	{
		return false;
	}
	return GEditor->UndoTransaction(bCanRedo, TEXT("ToolsetLibrary"));
}

int32 UToolsetLibrary::GetActiveUndoCount()
{
	if (!GEditor || !GEditor->Trans)
	{
		return 0;
	}
	// Entries above the redo split: total queue length minus the portion
	// that has been undone (and is therefore sitting in the redo half).
	return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
}

TArray<FString> UToolsetLibrary::GetPluginContentPaths(bool bIncludeEngine)
{
	TArray<FString> Paths;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		if (!Plugin->CanContainContent())
		{
			continue;
		}
		// GetLoadedFrom() classifies by origin, not by on-disk location, so plugins pulled in
		// via AdditionalPluginDirectories still classify correctly.
		const bool bUnderProject = Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project;
		const bool bUnderEngine = bIncludeEngine && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine;
		if (!bUnderProject && !bUnderEngine)
		{
			continue;
		}
		const FString Mount = Plugin->GetMountedAssetPath();
		if (!Mount.IsEmpty())
		{
			Paths.Add(Mount);
		}
	}
	return Paths;
}

TArray<FString> UToolsetLibrary::GetAssetContentRoots(bool bRequireVisible)
{
	TArray<FString> Roots;
	Roots.Add(FString::Printf(TEXT("/%s/"), *UEditorAssetLibrary::GetProjectRootAssetDirectory()));
	Roots.Append(GetPluginContentPaths(/*bIncludeEngine=*/true));
	if (bRequireVisible)
	{
		Roots.RemoveAll([](const FString& Root) { return !IsPathVisible(Root); });
	}
	return Roots;
}

bool UToolsetLibrary::ValidateAssetPath(const FString& FolderPath, bool bRequireWritable)
{
	// Collapse ".." segments before any root/prefix check, so a path like "/Game/../Engine/Foo"
	// is judged by where it actually resolves rather than by its unnormalized text.
	FString NormalizedPath = FolderPath;
	if (!FPaths::CollapseRelativeDirectories(NormalizedPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("FolderPath \"%s\" contains an unresolvable \"..\"."), *FolderPath));
		return false;
	}

	// Test fixtures mount their own sandbox paths, which GetAssetContentRoots doesn't know about.
	FString ResolvedDir;
	if (FPackageName::TryConvertLongPackageNameToFilename(NormalizedPath, ResolvedDir) &&
		FPaths::ConvertRelativePathToFull(ResolvedDir).StartsWith(
			FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir())))
	{
		return true;
	}

	const TArray<FString> ValidRoots = GetAssetContentRoots();
	bool bUnderValidRoot = false;
	for (FString Root : ValidRoots)
	{
		if (Root.EndsWith(TEXT("/")))
		{
			Root.LeftChopInline(1);
		}
		if (NormalizedPath.Equals(Root, ESearchCase::IgnoreCase) ||
			NormalizedPath.StartsWith(Root + TEXT("/"), ESearchCase::IgnoreCase))
		{
			bUnderValidRoot = true;
			break;
		}
	}

	if (!bUnderValidRoot)
	{
		// A project can have well over a hundred valid roots (one per content plugin), so listing
		// all of them makes this message unreadable and, in bulk (e.g. many failing test cases in
		// one run), a very large amount of log text. Show a handful and note how many were omitted.
		constexpr int32 MaxRootsToList = 15;
		FString RootsSummary;
		if (ValidRoots.Num() <= MaxRootsToList)
		{
			RootsSummary = FString::Join(ValidRoots, TEXT(", "));
		}
		else
		{
			TArray<FString> ShownRoots;
			ShownRoots.Append(ValidRoots.GetData(), MaxRootsToList);
			RootsSummary = FString::Printf(
				TEXT("%s, and %d more; look up the writable paths for the full list"),
				*FString::Join(ShownRoots, TEXT(", ")), ValidRoots.Num() - MaxRootsToList);
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("FolderPath \"%s\" is outside this project's valid asset roots (%s)."),
			*NormalizedPath, *RootsSummary));
		return false;
	}

	// A UEFN/Valkyrie project narrows writability further than "under some project plugin's
	// root" (e.g. to only the plugins owned by the currently open project(s)); this is a no-op
	// when nothing has populated the list, which is the case for a plain .uproject.
	if (bRequireWritable && !IAssetTools::Get().AllPassWritableFolderFilter({ NormalizedPath }))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("FolderPath \"%s\" is not writable in this project."), *NormalizedPath));
		return false;
	}

	return true;
}

bool UToolsetLibrary::IsPathVisible(const FString& Path)
{
	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	// Path may be a bare package path ("/Game/Foo") or a full object path ("/Game/Foo.Foo");
	// GetAssetsByPackageName only matches the former.
	const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
	TArray<FAssetData> AssetDataList;
	AssetRegistry.GetAssetsByPackageName(FName(*PackageName), AssetDataList);
	if (AssetDataList.Num() > 0)
	{
		return IAssetTools::Get().IsAssetVisible(AssetDataList[0]);
	}
	return IAssetTools::Get().GetFolderPermissionList()->PassesStartsWithFilter(PackageName);
}

bool UToolsetLibrary::IsPathWritable(const FString& Path)
{
	return IAssetTools::Get().AllPassWritableFolderFilter({ Path });
}

bool UToolsetLibrary::CanAssetReferenceAsset(const FString& ReferencingAssetPath, const FString& ReferencedAssetPath)
{
	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	TArray<FAssetData> ReferencingAssetDataList;
	AssetRegistry.GetAssetsByPackageName(
		FName(*FPackageName::ObjectPathToPackageName(ReferencingAssetPath)), ReferencingAssetDataList);
	TArray<FAssetData> ReferencedAssetDataList;
	AssetRegistry.GetAssetsByPackageName(
		FName(*FPackageName::ObjectPathToPackageName(ReferencedAssetPath)), ReferencedAssetDataList);
	if (ReferencingAssetDataList.Num() == 0 || ReferencedAssetDataList.Num() == 0 || !GEditor)
	{
		return false;
	}

	FAssetReferenceFilterContext Context;
	Context.AddReferencingAsset(ReferencingAssetDataList[0]);
	TSharedPtr<IAssetReferenceFilter> Filter = GEditor->MakeAssetReferenceFilter(Context);
	return !Filter.IsValid() || Filter->PassesFilter(ReferencedAssetDataList[0]);
}

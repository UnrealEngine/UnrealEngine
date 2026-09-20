// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetLibrary.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserDataSubsystem.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EditorAssetLibrary.h"
#include "IAssetTools.h"
#include "IContentBrowserDataModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Templates/ValueOrError.h"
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
#include "ToolsetRegistry/ToolsetPropertyListing.h"
#include "ToolsetRegistry/ToolsetPropertyPath.h"
#include "ToolsetRegistry/ToolsetRegistrySettings.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetLibrary)

namespace
{
	using namespace UE::ToolsetRegistry::Internal;

	// Raises the shared script error for an entry point handed an object that has been destroyed.
	void RaiseDestroyedError(const TCHAR* ToolName, const UObject* Object)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: '%s' has been destroyed; query for a current one instead of reusing this reference."),
			ToolName, *Object->GetPathName()));
	}

	// Names the ChildActorTemplate so a refused caller has a supported route to take.
	void RaiseChildActorError(const TCHAR* ToolName, const UObject* Object)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: '%s' belongs to a child actor; per-instance edits are disabled by ")
			TEXT("cac.ExperimentalAllowPerInstanceChildActorProperties and would not persist. Set the ")
			TEXT("property on the owning ChildActorComponent's ChildActorTemplate instead."),
			ToolName, *Object->GetPathName()));
	}

	// For ArrayDim > 1 PropertyToJsonData always yields an array of exactly that many entries, read
	// from the address given, so a leaf element is converted from the array's base and indexed out.
	// LeafStaticArrayIndex carries that index; ElementIndices cannot, being keyed by short name.
	TSharedPtr<FJsonValue> ConvertResolvedLeafToJson(const PropertyPath::FResolved& Resolved)
	{
		FProperty* LeafProperty = Resolved.LeafProperty;
		if (Resolved.LeafStaticArrayIndex != INDEX_NONE)
		{
			const void* BaseAddress = static_cast<const uint8*>(Resolved.LeafAddress)
				- Resolved.LeafStaticArrayIndex * LeafProperty->GetElementSize();
			return ToolsetJson::PropertyToJsonData(LeafProperty, BaseAddress)->AsArray()[Resolved.LeafStaticArrayIndex];
		}
		return ToolsetJson::PropertyToJsonData(LeafProperty, Resolved.LeafAddress);
	}

	// Tests "ClassName.TopLevelName" against every configured property block pattern, walking up
	// the class hierarchy. Shared by the plain-key and subscripted-key loops in
	// SetObjectProperties so a path is never more permissive than the equivalent nested JSON.
	bool IsPropertyBlocked(
		const UClass* ObjectClass, const FString& TopLevelName, const TArray<FRegexPattern>& PropertyBlockPatterns)
	{
		for (const UClass* Class = ObjectClass; Class; Class = Class->GetSuperClass())
		{
			const FString Composed = FString::Printf(TEXT("%s.%s"), *Class->GetName(), *TopLevelName);
			for (const FRegexPattern& Pattern : PropertyBlockPatterns)
			{
				FRegexMatcher Matcher(Pattern, Composed);
				if (Matcher.FindNext())
				{
					return true;
				}
			}
		}
		return false;
	}

	// One ErrorLines entry per struct or property, with every offending path grouped under it, so
	// an array of structs that all reject the same field reports once rather than once per element.
	void AppendNestedFailureLines(
		TArray<FString>& ErrorLines,
		const TArray<FUnmatchedKey>& NestedUnmatchedKeys,
		const TArray<FConversionFailure>& ConversionFailures)
	{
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
			// separate "Fields:" list. No exemplar (non-script struct) means just the offending paths.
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
	}

	// A caller-supplied path may be a Content Browser virtual path or contain "..", neither of
	// which the root/prefix/visibility checks below understand directly.
	bool TryNormalizeVirtualPath(const FString& Path, FString& OutNormalizedPath)
	{
		OutNormalizedPath = Path;
		// A stray "//" left behind by collapsing ".." can dodge a permission list's exact-prefix match.
		FPaths::RemoveDuplicateSlashes(OutNormalizedPath);
		// An uncollapsed ".." can hide a real mount boundary from the virtual path resolver below.
		const bool bCollapsed = FPaths::CollapseRelativeDirectories(OutNormalizedPath);
		if (UContentBrowserDataSubsystem* Subsystem = IContentBrowserDataModule::Get().GetSubsystem())
		{
			FString InternalPath;
			if (Subsystem->TryConvertVirtualPath(OutNormalizedPath, InternalPath) == EContentBrowserPathType::Internal)
			{
				OutNormalizedPath = MoveTemp(InternalPath);
			}
		}
		return bCollapsed;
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
	const UStruct* Struct, bool bUserVisiblePropertiesOnly, const FString& RootPath, int32 MaxDepth)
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
			if (!UE::ToolsetRegistry::Internal::PropertyListing::IsPropertyListable(
					Struct, *It, bUserVisiblePropertiesOnly))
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
		TSharedRef<FJsonObject> ResultProperties = ClassProperties->ToSharedRef();
		if (!RootPath.IsEmpty() || MaxDepth > 0)
		{
			TValueOrError<TSharedPtr<FJsonObject>, FString> Subtree =
				UE::ToolsetRegistry::Internal::PropertyListing::ExtractSchemaSubtree(
					ResultProperties, Struct, RootPath, MaxDepth);
			if (Subtree.HasError())
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("ListStructProperties on '%s' at '%s': %s"),
					*Struct->GetName(), *RootPath, *Subtree.GetError()));
				return FString();
			}
			ResultProperties = Subtree.GetValue().ToSharedRef();
		}
		JsonProperties = UE::ToolsetRegistry::Internal::JsonToString(ResultProperties);
	}
	return JsonProperties;
}

FString UToolsetLibrary::ListObjectPropertyNames(
	const UObject* Object, bool bUserVisiblePropertiesOnly, const FString& RootPath, int32 MaxDepth)
{
	using namespace UE::ToolsetRegistry::Internal;

	if (!Object)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Null object provided"));
		return FString();
	}
	if (!IsValid(Object))
	{
		RaiseDestroyedError(TEXT("ListObjectPropertyNames"), Object);
		return FString();
	}

	// A UStruct argument names a type rather than an instance, so the walk gets no memory and
	// containers report unknown occupancy.
	const UStruct* Struct = Cast<UStruct>(Object);
	const void* Container = Struct ? nullptr : static_cast<const void*>(Object);
	if (!Struct)
	{
		Struct = Object->GetClass();
	}

	TValueOrError<FString, FString> Listing = PropertyListing::RenderInstanceNames(
		Struct, Container, bUserVisiblePropertiesOnly, RootPath, MaxDepth);
	if (Listing.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("ListObjectPropertyNames on '%s' (%s): %s"),
			*Object->GetPathName(), *Object->GetClass()->GetName(), *Listing.GetError()));
		return FString();
	}
	return Listing.GetValue();
}

FString UToolsetLibrary::GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames)
{
	using namespace UE::ToolsetRegistry::Internal;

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
	// Each path failure names its own segment and recovery, so it is reported as its own line
	// rather than folded into the plain-name "could not be read" list.
	TArray<FString> PathErrors;
	for (const FName& PropertyName : PropertyNames)
	{
		const FString NameString = PropertyName.ToString();
		if (!NameString.Contains(TEXT(".")) && !PropertyPath::HasSubscript(NameString))
		{
			FProperty* Property = PropertyAccessUtil::FindPropertyByName(PropertyName, Object->GetClass());
			if (!Property)
			{
				InaccessibleProperties.Add(NameString);
				continue;
			}
			if (!UE::PropertyEditor::CheckCanGetProperty(Object, Property).IsAllowed())
			{
				InaccessibleProperties.Add(NameString);
				continue;
			}
			PropertyData->SetField(
				NameString,
				ToolsetJson::PropertyToJsonData(Property, Property->ContainerPtrToValuePtr<void>(Object)));
			continue;
		}

		// Gated before resolving: the resolve error for "HiddenProperty.X" would otherwise disclose
		// HiddenProperty's existence and C++ type. Only the top-level segment is gated, matching the
		// plain-name path above; per-hop gating is deferred.
		TValueOrError<TArray<PropertyPath::FSegment>, FString> LeadingParse = PropertyPath::Parse(NameString);
		FProperty* LeadingProperty = !LeadingParse.HasError() && !LeadingParse.GetValue().IsEmpty()
			? PropertyAccessUtil::FindPropertyByName(FName(*LeadingParse.GetValue()[0].Name), Object->GetClass())
			: nullptr;
		if (LeadingProperty && !UE::PropertyEditor::CheckCanGetProperty(Object, LeadingProperty).IsAllowed())
		{
			PathErrors.Add(FString::Printf(TEXT("'%s': could not be read"), *NameString));
			continue;
		}

		TValueOrError<PropertyPath::FResolved, FString> Resolved =
			PropertyPath::ResolveOnObject(const_cast<UObject*>(Object), NameString);
		if (Resolved.HasError())
		{
			PathErrors.Add(FString::Printf(TEXT("'%s': %s"), *NameString, *Resolved.GetError()));
			continue;
		}
		PropertyData->SetField(NameString, ConvertResolvedLeafToJson(Resolved.GetValue()));
	}
	if (!InaccessibleProperties.IsEmpty() || !PathErrors.IsEmpty())
	{
		TArray<FString> Messages;
		if (!InaccessibleProperties.IsEmpty())
		{
			Messages.Add(FString::Printf(TEXT("the following properties could not be read: %s"),
				*FString::Join(InaccessibleProperties, TEXT(", "))));
		}
		Messages.Append(PathErrors);
		// Individual messages already use "; " internally (e.g. a map-key-miss's key list), so join
		// with something that cannot be confused for a separator inside one message.
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetObjectProperties on '%s' (%s): %s"),
			*Object->GetPathName(), *Object->GetClass()->GetName(),
			*FString::Join(Messages, TEXT("\n  - "))));
	}
	return JsonToString(PropertyData.ToSharedRef());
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
	// Ahead of any parsing or writing, so a refused call leaves the object untouched.
	if (IsPerInstanceChildActorEditingBlocked(Object))
	{
		RaiseChildActorError(TEXT("SetObjectProperties"), Object);
		return false;
	}

	TSharedPtr<FJsonObject> PropertyData =
		JsonStringToJsonObject(PropertiesJson);
	if (!PropertyData.IsValid())
	{
		return false;
	}

	const UClass* ObjectClass = Object->GetClass();

	// Desugar dotted keys into the nested-JSON shape before anything below inspects PropertyData's
	// keys: the block lists and unmatched-key reporting both key off the JSON object's top-level
	// fields, and a dotted key must be judged exactly as its equivalent nested form would be.
	TArray<FString> SubscriptedKeys;
	TMap<FString, FString> DesugaredTopLevelKeys;
	if (TValueOrError<void, FString> Desugar = PropertyPath::DesugarDottedKeys(
			PropertyData.ToSharedRef(), SubscriptedKeys, DesugaredTopLevelKeys);
		Desugar.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetObjectProperties on '%s' (%s): %s"),
			*Object->GetPathName(), *ObjectClass->GetName(), *Desugar.GetError()));
		return false;
	}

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

	// Unmatched JSON keys surface only where ImportPropertyWithNotify recurses into a struct.
	// Anything reaching EmitValueSet instead - object properties, FInstancedStruct, converter
	// implementors - goes through FJsonObjectConverter, which ignores unknown fields silently.
	TArray<FString> ErrorLines;
	TArray<FString> UnknownTopLevelKeys;
	for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& Pair : PropertyData->Values)
	{
		const UE::FSharedString& Key = Pair.Key;

		// Bracketed keys don't name a top-level FProperty (FindPropertyByName below would just miss),
		// so they are handled in their own pass after this loop, once every plain key has resolved.
		if (SubscriptedKeys.Contains(FString(Key.ToView())))
		{
			continue;
		}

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

		// Block list: test "ClassName.PropertyName" against the configured property block patterns
		// for every class in the inheritance chain. Composed from the resolved property's wire name
		// rather than the caller's spelling, matching the subscripted loop below. A plain block entry
		// compiles to a case-insensitive literal and so was never spelling-dependent, but a
		// "/regex/" entry matches case-sensitively - and since resolution is case-insensitive, the
		// caller could otherwise pick a casing that resolves to the property but misses the pattern.
		if (!PropertyBlockPatterns.IsEmpty() &&
			IsPropertyBlocked(ObjectClass, PropertyListing::ToWireKey(Property), PropertyBlockPatterns))
		{
			ErrorLines.Add(FString::Printf(
				TEXT("'%s' is blocked by UToolsetRegistrySettings::SetObjectPropertiesBlockedProperties"),
				*FString(Key.ToView())));
			continue;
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

		AppendNestedFailureLines(ErrorLines, NestedUnmatchedKeys, ConversionFailures);

		if (!bWriteSucceeded)
		{
			// Fall back to a whole-property message only when nothing more specific was recorded -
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
			// Sibling fields may have been partially applied, but the key stays out of
			// OutSetPropertyNames: see the under-report contract on the header.
		}
		else if (NestedUnmatchedKeys.IsEmpty() && ConversionFailures.IsEmpty())
		{
			OutSetPropertyNames.Add(FName(*Key));
		}
		// else: the leaf write succeeded but failures were recorded beneath it, so the key is
		// withheld rather than over-reported on a call that returns false.
	}

	// Bracketed keys resolve to an element address rather than a top-level FProperty, so they take a
	// separate pass: resolve, then re-enter ImportPropertyWithNotify mid-chain seeded from FResolved.
	for (const FString& Key : SubscriptedKeys)
	{
		// Gated before resolving, as in GetObjectProperties: the resolver's diagnosis would otherwise
		// disclose the property's type, a container's index range, or a map's keys to a caller who
		// may not write it at all. Top-level segment only; per-hop gating is deferred.
		TValueOrError<TArray<PropertyPath::FSegment>, FString> LeadingParse = PropertyPath::Parse(Key);
		FProperty* LeadingProperty = !LeadingParse.HasError() && !LeadingParse.GetValue().IsEmpty()
			? PropertyAccessUtil::FindPropertyByName(FName(*LeadingParse.GetValue()[0].Name), ObjectClass)
			: nullptr;
		if (LeadingProperty)
		{
			const TValueOrError<void, FString> AccessCheck = CheckCanSetProperty(Object, LeadingProperty);
			if (AccessCheck.HasError())
			{
				ErrorLines.Add(FString::Printf(TEXT("'%s' %s"), *Key, *AccessCheck.GetError()));
				continue;
			}

			// Composed as "ClassName.TopLevelName" in wire casing, matching the plain-key loop:
			// GetName() would keep the _N_GUID suffix that GetAuthoredName() strips, leaving the two
			// write routes disagreeing on what a pattern matches.
			if (!PropertyBlockPatterns.IsEmpty() &&
				IsPropertyBlocked(ObjectClass, PropertyListing::ToWireKey(LeadingProperty), PropertyBlockPatterns))
			{
				ErrorLines.Add(FString::Printf(
					TEXT("'%s' is blocked by UToolsetRegistrySettings::SetObjectPropertiesBlockedProperties"),
					*Key));
				continue;
			}
		}

		TValueOrError<PropertyPath::FResolved, FString> Resolved =
			PropertyPath::ResolveOnObject(Object, Key, /*bForWrite=*/true);
		if (Resolved.HasError())
		{
			ErrorLines.Add(FString::Printf(TEXT("'%s' %s"), *Key, *Resolved.GetError()));
			continue;
		}

		const PropertyPath::FResolved& Target = Resolved.GetValue();
		const TSharedPtr<FJsonValue> NewJson = PropertyData->TryGetField(Key);

		// An array value would make JsonDataToProperty write ArrayDim elements starting at
		// LeafAddress, which for a static C-array element is one element in, overrunning the array.
		// A scalar or object value writes exactly that element, so only an array value is refused.
		if (Target.LeafStaticArrayIndex != INDEX_NONE && NewJson.IsValid() && NewJson->Type == EJson::Array)
		{
			ErrorLines.Add(FString::Printf(
				TEXT("'%s' is one element of a fixed-size array; give it a single value, not a JSON "
					"array, or set the whole property to write multiple elements"),
				*Key));
			continue;
		}

		FPropertyImportContext Ctx;
		Ctx.Object = Object;
		Ctx.Chain = Target.Chain;
		Ctx.ElementIndices = Target.ElementIndices;
		Ctx.PropertyPath = Target.Path;
		Ctx.bBypassContainerChecking = (BypassContainerCheck == EBypassContainerCheck::Yes);

		TArray<FUnmatchedKey> NestedUnmatchedKeys;
		TArray<FConversionFailure> ConversionFailures;
		Ctx.OutUnmatchedKeys = &NestedUnmatchedKeys;
		Ctx.OutConversionFailures = &ConversionFailures;

		const bool bWriteSucceeded =
			ImportPropertyWithNotify(NewJson, Target.LeafProperty, Target.LeafAddress, Ctx);

		AppendNestedFailureLines(ErrorLines, NestedUnmatchedKeys, ConversionFailures);

		if (!bWriteSucceeded)
		{
			// Fall back to a whole-property message only when nothing more specific was recorded,
			// matching the plain-key loop's fallback above.
			if (NestedUnmatchedKeys.IsEmpty() && ConversionFailures.IsEmpty())
			{
				ErrorLines.Add(FString::Printf(TEXT("could not set '%s'"), *Key));
			}
		}
		else if (NestedUnmatchedKeys.IsEmpty() && ConversionFailures.IsEmpty())
		{
			OutSetPropertyNames.Add(FName(*Key));
		}
		// else: under-report on purpose, matching the plain-key loop's contract above - a key with
		// nested failures recorded under it is left out of OutSetPropertyNames even though the leaf
		// write itself reported success.
	}

	// All top-level misses are against the same class, so report them as one line with a single
	// valid-property list (closest-first to the first miss).
	if (!UnknownTopLevelKeys.IsEmpty())
	{
		TArray<FString> Quoted;
		for (const FString& BadKey : UnknownTopLevelKeys)
		{
			// A key the desugar pass synthesised is not one the caller can find in their own
			// request, so it is reported alongside a dotted key they did write that produced it.
			if (const FString* DottedKey = DesugaredTopLevelKeys.Find(BadKey))
			{
				Quoted.Add(FString::Printf(TEXT("'%s' (from '%s')"), *BadKey, **DottedKey));
			}
			else
			{
				Quoted.Add(FString::Printf(TEXT("'%s'"), *BadKey));
			}
		}
		ErrorLines.Add(FString::Printf(
			TEXT("no such %s on %s: %s. Valid properties: %s"),
			UnknownTopLevelKeys.Num() == 1 ? TEXT("property") : TEXT("properties"),
			*ObjectClass->GetName(),
			*FString::Join(Quoted, TEXT(", ")),
			*PropertyListing::SummarizeWireFieldNames(ObjectClass, UnknownTopLevelKeys[0], PropertyListHint)));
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
	FString NormalizedPath;
	if (!TryNormalizeVirtualPath(FolderPath, NormalizedPath))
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
	FString NormalizedPath;
	if (!TryNormalizeVirtualPath(Path, NormalizedPath))
	{
		return false;
	}

	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	// Path may be a bare package path ("/Game/Foo") or a full object path ("/Game/Foo.Foo");
	// GetAssetsByPackageName only matches the former.
	const FString PackageName = FPackageName::ObjectPathToPackageName(NormalizedPath);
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
	FString NormalizedPath;
	if (!TryNormalizeVirtualPath(Path, NormalizedPath))
	{
		return false;
	}
	return IAssetTools::Get().AllPassWritableFolderFilter({ NormalizedPath });
}

FString UToolsetLibrary::ResolveAssetPath(const FString& Path)
{
	FString NormalizedPath;
	return TryNormalizeVirtualPath(Path, NormalizedPath) ? NormalizedPath : Path;
}

FString UToolsetLibrary::ConvertToVirtualPath(const FString& Path)
{
	if (UContentBrowserDataSubsystem* Subsystem = IContentBrowserDataModule::Get().GetSubsystem())
	{
		return Subsystem->ConvertInternalPathToVirtual(FName(*Path)).ToString();
	}
	return Path;
}

bool UToolsetLibrary::CanAssetReferenceAsset(const FString& ReferencingAssetPath, const FString& ReferencedAssetPath)
{
	FString NormalizedReferencingAssetPath;
	FString NormalizedReferencedAssetPath;
	if (!TryNormalizeVirtualPath(ReferencingAssetPath, NormalizedReferencingAssetPath) ||
		!TryNormalizeVirtualPath(ReferencedAssetPath, NormalizedReferencedAssetPath))
	{
		return false;
	}

	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	TArray<FAssetData> ReferencingAssetDataList;
	AssetRegistry.GetAssetsByPackageName(
		FName(*FPackageName::ObjectPathToPackageName(NormalizedReferencingAssetPath)), ReferencingAssetDataList);
	TArray<FAssetData> ReferencedAssetDataList;
	AssetRegistry.GetAssetsByPackageName(
		FName(*FPackageName::ObjectPathToPackageName(NormalizedReferencedAssetPath)), ReferencedAssetDataList);
	if (ReferencingAssetDataList.Num() == 0 || ReferencedAssetDataList.Num() == 0 || !GEditor)
	{
		return false;
	}

	FAssetReferenceFilterContext Context;
	Context.AddReferencingAsset(ReferencingAssetDataList[0]);
	TSharedPtr<IAssetReferenceFilter> Filter = GEditor->MakeAssetReferenceFilter(Context);
	return !Filter.IsValid() || Filter->PassesFilter(ReferencedAssetDataList[0]);
}

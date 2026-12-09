// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetReferencingPolicySubsystem.h"

#include "AssetReferencingDomains.h"
#include "AssetReferencingPolicySettings.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/PackageReader.h"
#include "DomainAssetReferenceFilter.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Engine/Level.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetReferencingPolicySubsystem)

#define LOCTEXT_NAMESPACE "AssetReferencingPolicy"

namespace AssetReferencingPolicySubsystem::Private
{
	bool bCheckForIllegalCppRefs = false;
	static FAutoConsoleVariableRef CVarCheckForIllegalCppRefs(
		TEXT("AssetReferencingPolicy.CheckForIllegalCppRefs"),
		bCheckForIllegalCppRefs,
		TEXT("Error on illegal references to C++ modules when validating asset references.")
	);

	bool bCheckForMissingHardRefs = false;
	static FAutoConsoleVariableRef CVarCheckForMissingHardRefs(
		TEXT("AssetReferencingPolicy.CheckForMissingHardRefs"),
		bCheckForMissingHardRefs,
		TEXT("Error on missing hard dependencies when validating asset references.")
	);

	bool bCheckForMissingRefsToExternalActors = false;
	static FAutoConsoleVariableRef CVarCheckForMissingRefsToExternalActors(
		TEXT("AssetReferencingPolicy.CheckForMissingRefsToExternalActors"),
		bCheckForMissingRefsToExternalActors,
		TEXT("Error on missing dependencies to external actors when validating asset references.")
	);

	bool bCheckForMissingSoftRefsToExternalActors = false;
	static FAutoConsoleVariableRef CVarCheckForMissingSoftRefsToExternalActors(
		TEXT("AssetReferencingPolicy.CheckForMissingSoftRefsToExternalActors"),
		bCheckForMissingSoftRefsToExternalActors,
		TEXT("Error on soft references to the external actors deleted by the changes being validated, as set with SetDeletedExternalActorPaths.")
	);

	bool bCheckAllSoftRefsToExternalActors = false;
	static FAutoConsoleVariableRef CVarCheckAllSoftRefsToExternalActors(
		TEXT("AssetReferencingPolicy.CheckAllSoftRefsToExternalActors"),
		bCheckAllSoftRefsToExternalActors,
		TEXT("When no deleted external actors are set, error on soft references to any actor of a level using external actors that has no asset data and isn't saved in the map package. Child actors exist but have no asset data of their own, so references to them are reported too.")
	);

	bool bFixupRedirectedRefs = false;
	static FAutoConsoleVariableRef CVarFixupRedirectedRefs(
		TEXT("AssetReferencingPolicy.FixupRedirectedRefs"),
		bFixupRedirectedRefs,
		TEXT("Fixup redirected dependencies before resolving them.")
	);

	bool bUseEditorOnlyHardReferenceAllowList = true;
	static FAutoConsoleVariableRef CVarUseEditorOnlyHardReferenceAllowList(
		TEXT("AssetReferencingPolicy.UseEditorOnlyHardReferenceAllowList"),
		bUseEditorOnlyHardReferenceAllowList,
		TEXT("Skip the editor-only hard references listed in EditorOnlyHardReferenceAllowListFile. Disable to see every violation.")
	);
}

bool UAssetReferencingPolicySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return GetDefault<UAssetReferencingPolicySettings>()->bUseAssetReferenceRestrictions;
}

void UAssetReferencingPolicySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	check(GEditor);
	GEditor->OnMakeAssetReferenceFilter().BindUObject(this, &ThisClass::HandleMakeAssetReferenceFilter);

	DomainDB = MakeShared<FDomainDatabase>();
	DomainDB->Init();

	FEditorDelegates::OnPreAssetValidation.AddUObject(this, &UAssetReferencingPolicySubsystem::UpdateDBIfNecessary);

	ReloadEditorOnlyHardReferenceAllowList();
}

void UAssetReferencingPolicySubsystem::Deinitialize()
{
	check(GEditor);
	GEditor->OnMakeAssetReferenceFilter().Unbind();
	DomainDB.Reset();
	EditorOnlyHardReferenceAllowList.Empty();
}

void UAssetReferencingPolicySubsystem::ReloadEditorOnlyHardReferenceAllowList()
{
	EditorOnlyHardReferenceAllowList.Empty();

	const UAssetReferencingPolicySettings* Settings = GetDefault<UAssetReferencingPolicySettings>();
	if (Settings->ClassesToValidateEditorOnlyHardReferences.IsEmpty() || Settings->EditorOnlyHardReferenceAllowListFile.IsEmpty())
	{
		return;
	}

	const FString FilePath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Settings->EditorOnlyHardReferenceAllowListFile);
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *FilePath))
	{
		UE_LOGF(LogAssetReferenceRestrictions, Warning, "Could not read editor-only hard reference allow list %ls, every violation will be reported.", *FilePath);
		return;
	}

	int32 NumEntries = 0;
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FStringView Line = FStringView(Lines[LineIndex]).TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(TEXT(';')))
		{
			continue;
		}

		const int32 SeparatorIndex = Line.Find(TEXT("->"));
		const FStringView Referencer = SeparatorIndex != INDEX_NONE ? Line.Left(SeparatorIndex).TrimEnd() : FStringView();
		const FStringView Referenced = SeparatorIndex != INDEX_NONE ? Line.RightChop(SeparatorIndex + 2).TrimStart() : FStringView();
		if (Referencer.IsEmpty() || Referenced.IsEmpty())
		{
			UE_LOGF(LogAssetReferenceRestrictions, Warning, "%ls(%d): expected 'Referencer -> Referenced', ignoring.", *FilePath, LineIndex + 1);
			continue;
		}

		EditorOnlyHardReferenceAllowList.FindOrAdd(FName(Referencer)).Add(FName(Referenced));
		++NumEntries;
	}
	UE_LOGF(LogAssetReferenceRestrictions, Log, "Loaded %d editor-only hard reference allow list entries from %ls", NumEntries, *FilePath);
}

const TSet<FName>* UAssetReferencingPolicySubsystem::FindAllowedEditorOnlyHardReferences(const FName ReferencerPackageName) const
{
	return EditorOnlyHardReferenceAllowList.Find(ReferencerPackageName);
}

void UAssetReferencingPolicySubsystem::SetDeletedExternalActorPaths(TSet<FSoftObjectPath>&& InActorPaths)
{
	DeletedExternalActorPaths = MoveTemp(InActorPaths);
}

bool UAssetReferencingPolicySubsystem::ShouldValidateAssetReferences(const FAssetData& Asset) const
{
	TSharedPtr<FDomainData> DomainData = GetDomainDB()->FindDomainFromAssetData(Asset);

	const bool bIsInUnrestrictedFolder = DomainData && DomainData->IsValid() && DomainData->bCanSeeEverything;
	return !bIsInUnrestrictedFolder;
}

TValueOrError<void, TArray<FAssetReferenceError>> UAssetReferencingPolicySubsystem::ValidateAssetReferences(const FAssetData& InAssetData) const
{
	return ValidateAssetReferences(InAssetData, EAssetReferenceFilterRole::None);
}

TValueOrError<void, TArray<FAssetReferenceError>> UAssetReferencingPolicySubsystem::ValidateAssetReferences(const FAssetData& InAssetData, const EAssetReferenceFilterRole Role) const
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TArray<FAssetReferenceError> Errors;
	static const FName TransientName = GetTransientPackage()->GetFName();

	// Check for missing soft or hard references to cinematic and developers content
	FName PackageFName = InAssetData.PackageName;
	TSet<FAssetData> AllDependencyAssets;

	const UAssetReferencingPolicySettings* Settings = GetDefault<UAssetReferencingPolicySettings>();
	UE::AssetRegistry::EDependencyQuery QueryFlags = UE::AssetRegistry::EDependencyQuery::NoRequirements;
	constexpr bool bIncludeOnlyOnDiskAssets = true;

	if (Settings->bIgnoreEditorOnlyReferences)
	{
		// If the rules allow ignoring editor-only referencers, restrict the dependencies to game references
		QueryFlags = UE::AssetRegistry::EDependencyQuery::Game;
	}

	auto FixupRedirectedRefs = [&AssetRegistry](TArray<FAssetData>& DependencyAssets)
	{
		int32 NumMissingDependencyAssets = 0;
		if (AssetReferencingPolicySubsystem::Private::bFixupRedirectedRefs)
		{
			for (auto It = DependencyAssets.CreateIterator(); It; ++It)
			{
				const FSoftObjectPath OriginalAssetPath = It->GetSoftObjectPath();

				FSoftObjectPath RedirectedAssetPath = OriginalAssetPath;
				UAssetRegistryHelpers::FixupRedirectedAssetPath(RedirectedAssetPath);

				if (OriginalAssetPath != RedirectedAssetPath)
				{
					// GetAssetsByPackageName does not filter bSkipARFilteredAssets for redirector assets but GetAssetByObjectPath does for the redirected asset.
					FAssetData RedirectedAssetData = AssetRegistry.GetAssetByObjectPath(RedirectedAssetPath, bIncludeOnlyOnDiskAssets, /*bSkipARFilteredAssets=*/false);

					if (!RedirectedAssetData.IsValid())
					{
						// When a blueprint gets redirected, its CDO also gets a redirector and the redirector appears as an asset, but the CDO is not an asset (UObject::IsAsset returns false).
						// Such dependencies are not present in the asset registry so we filter them out.
						FNameBuilder AssetName;
						RedirectedAssetPath.GetAssetFName().AppendString(AssetName);
						if (AssetName.ToView().StartsWith(DEFAULT_OBJECT_PREFIX))
						{
							AssetName.RemoveAt(0, FCString::Strlen(DEFAULT_OBJECT_PREFIX));

							const FSoftObjectPath RedirectedNonCDOAssetPath = FSoftObjectPath::ConstructFromAssetPathAndSubpath(FTopLevelAssetPath(RedirectedAssetPath.GetLongPackageFName(), FName(AssetName.ToView())), RedirectedAssetPath.GetSubPathUtf8String());
							if (AssetRegistry.GetAssetByObjectPath(RedirectedNonCDOAssetPath, bIncludeOnlyOnDiskAssets, /*bSkipARFilteredAssets=*/false).IsValid())
							{
								It.RemoveCurrent();
								continue;
							}
						}
					}
					else if (!RedirectedAssetData.IsRedirector())
					{
						// Since the redirector won't get filtered, check if the redirected asset should be filtered.
						if (!AssetRegistry.GetAssetByObjectPath(RedirectedAssetPath, bIncludeOnlyOnDiskAssets, /*bSkipARFilteredAssets=*/true).IsValid())
						{
							It.RemoveCurrent();
							continue;
						}
					}

					if (!RedirectedAssetData.IsValid() || RedirectedAssetData.IsRedirector())
					{
						// This dependency was redirected to a missing asset, or to a redirector to a missing asset.
						// Assume the asset was deleted.
						++NumMissingDependencyAssets;
					}

					if (RedirectedAssetData.IsValid())
					{
						*It = MoveTemp(RedirectedAssetData);
					}
				}
			}
		}
		return NumMissingDependencyAssets;
	};

	const bool bIsUnreferencedRedirector = [&AssetRegistry, &InAssetData]()
		{
			if (!InAssetData.IsRedirector())
			{
				return false;
			}

			const UEditorValidatorSubsystem* const EditorValidationSubsystem = GEditor != nullptr ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>() : nullptr;
			if (EditorValidationSubsystem == nullptr)
			{
				return false;
			}
			
			const FValidateAssetsSettings Settings;
			FDataValidationContext ValidationContext(false, Settings.ValidationUsecase, {});

			TArray<FName> RedirectorReferencerPackageNames;
			AssetRegistry.GetReferencers(InAssetData.PackageName, RedirectorReferencerPackageNames, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
			for (const FName PackageName : RedirectorReferencerPackageNames)
			{
				TArray<FAssetData> PackageAssetsData;
				AssetRegistry.GetAssetsByPackageName(PackageName, PackageAssetsData, bIncludeOnlyOnDiskAssets);

				for (const FAssetData& AssetData : PackageAssetsData)
				{
					if (EditorValidationSubsystem->ShouldValidateAsset(AssetData, Settings, ValidationContext))
					{
						return false;
					}
				}
			}

			return true;
		}();

	auto ShouldSkipError = [&InAssetData, bIsUnreferencedRedirector](const FName PackageDependency, const FNameBuilder& PackageDependencyString)
		{
			if (PackageDependency == TransientName)
			{
				return true;
			}

			if (bIsUnreferencedRedirector)
			{
				return true;
			}

			if (InAssetData.IsRedirector())
			{
				// Skip "does not exist" for redirectors used as external objects, as these do not appear in the outliner so cannot be re-saved/fixed
				if (!InAssetData.GetOptionalOuterPathName().IsNone())
				{
					return true;
				}

				// Skip "does not exist" for redirectors that redirect to not-loaded plugins
				const int32 SecondSlashIdx = PackageDependencyString.ToView().Find(TEXT("/"), 1);
				if (SecondSlashIdx != INDEX_NONE && !FPackageName::MountPointExists(PackageDependencyString.ToView().Left(SecondSlashIdx + 1)))
				{
					return true;
				}
			}

			return false;
		};

	auto ValidateDependencies = 
		[FixupRedirectedRefs, PackageFName, &ShouldSkipError, &AssetRegistry, &AllDependencyAssets, &Errors](const UE::AssetRegistry::EDependencyQuery DependenciesQueryFlags,
			const FText& MissingRefMsg, const FText& MissingRefSuffix, 
			const FText& UnsavedRefMsg, const FText& UnsavedRefSuffix, 
			const bool bReportErrors = true,
			const bool bIncludeScriptPackages = true,
			const TSet<FName>* AllowedPackageDependencies = nullptr)
		{
			TArray<FName> PackageDependencies;
			AssetRegistry.GetDependencies(PackageFName, PackageDependencies, UE::AssetRegistry::EDependencyCategory::Package, DependenciesQueryFlags);
			for (FName PackageDependency : PackageDependencies)
			{
				if (AllowedPackageDependencies && AllowedPackageDependencies->Contains(PackageDependency))
				{
					continue;
				}

				FNameBuilder PackageDependencyStr(PackageDependency);
				if (FPackageName::IsScriptPackage(PackageDependencyStr))
				{
					if (bIncludeScriptPackages && AssetReferencingPolicySubsystem::Private::bCheckForIllegalCppRefs)
					{
						AllDependencyAssets.Add(FAssetData(PackageDependencyStr, PackageDependencyStr, UPackage::StaticClass()->GetClassPathName()));
					}
				}
				else if (FPackageName::IsVersePackage(PackageDependencyStr))
				{
					// Verse packages can be skipped for now. They will not exist on disk in some cases where the validator is run
				}
				else
				{
					TArray<FAssetData> DependencyAssets;
					AssetRegistry.GetAssetsByPackageName(PackageDependency, DependencyAssets, bIncludeOnlyOnDiskAssets);

					const int32 NumMissingDependencyAssets = FixupRedirectedRefs(DependencyAssets);
					if (DependencyAssets.Num() == NumMissingDependencyAssets)
					{
						const UPackage* ExistingPackage = FindObjectFast<UPackage>(nullptr, PackageDependency);
						if (ExistingPackage && ExistingPackage->HasAllPackagesFlags(PKG_CompiledIn | PKG_RuntimeGenerated))
						{
							// Script packages generated in memory at runtime (eg, of the types a Python file declares) are skipped too: like a Verse package, they never exist on disk
							continue;
						}

						if (bReportErrors && !ShouldSkipError(PackageDependency, PackageDependencyStr))
						{
							FText ErrorMsg = MissingRefMsg;
							FText SuffixMsg = MissingRefSuffix;
							if (ExistingPackage && ExistingPackage->HasAnyPackageFlags(PKG_NewlyCreated))
							{
								ErrorMsg = UnsavedRefMsg;
								SuffixMsg = UnsavedRefSuffix;
							}
							
							Errors.Add(FAssetReferenceError{
								.Type = EAssetReferenceErrorType::DoesNotExist,
								.ReferencedAsset = FAssetData(PackageDependency, FName(FPathViews::GetPath(PackageDependencyStr)), FName(FPackageName::GetLongPackageAssetName(PackageDependencyStr.ToString())), UObject::StaticClass()->GetClassPathName()),
								.Message = MoveTemp(ErrorMsg),
								.Suffix = MoveTemp(SuffixMsg),
								});

							// If we are reporting that the referenced asset is missing, skip checking if it is allowed
							continue;
						}
					}

					AllDependencyAssets.Append(MoveTemp(DependencyAssets));
				}
			}
		};

	ValidateDependencies(
		UE::AssetRegistry::EDependencyQuery::Soft | QueryFlags, 
		LOCTEXT("IllegalReference_MissingSoftRef", "soft references a missing package:"), FText(),
		LOCTEXT("IllegalReference_UnsavedSoftRef", "soft references an unsaved package:"), FText()
		);
	ValidateDependencies(
		UE::AssetRegistry::EDependencyQuery::Hard | QueryFlags, 
		LOCTEXT("IllegalReference_MissingHardRef", "hard references a missing package:"), LOCTEXT("IllegalReference_MissingHardRefSuffix", "(resave to clear this reference)"),
		LOCTEXT("IllegalReference_UnsavedHardRef", "hard references an unsaved package:"), FText(), 
		AssetReferencingPolicySubsystem::Private::bCheckForMissingHardRefs
		);

	if (Settings->ShouldValidateEditorOnlyHardReferences(InAssetData))
	{
		// Editor-only script imports come from import metadata (e.g. Interchange asset import data) and never reach the cook
		constexpr bool bIncludeScriptPackages = false;
		const TSet<FName>* AllowedPackageDependencies = AssetReferencingPolicySubsystem::Private::bUseEditorOnlyHardReferenceAllowList ? FindAllowedEditorOnlyHardReferences(PackageFName) : nullptr;
		ValidateDependencies(
			UE::AssetRegistry::EDependencyQuery::Hard | UE::AssetRegistry::EDependencyQuery::EditorOnly,
			LOCTEXT("IllegalReference_MissingHardRef", "hard references a missing package:"), LOCTEXT("IllegalReference_MissingHardRefSuffix", "(resave to clear this reference)"),
			LOCTEXT("IllegalReference_UnsavedHardRef", "hard references an unsaved package:"), FText(),
			AssetReferencingPolicySubsystem::Private::bCheckForMissingHardRefs,
			bIncludeScriptPackages,
			AllowedPackageDependencies
			);
	}

	// Check for missing external actor references which can manifest as LoadErrors and show as either Hard/Soft/Game/EditorOnly.
	if (AssetReferencingPolicySubsystem::Private::bCheckForMissingRefsToExternalActors)
	{
		TArray<FName> PkgDependencies;
		AssetRegistry.GetDependencies(PackageFName, PkgDependencies, UE::AssetRegistry::EDependencyCategory::Package);
		for (FName Dependency : PkgDependencies)
		{
			FNameBuilder DependencyStr(Dependency);
			const bool bIsExternalActorPackage = DependencyStr.ToView().Contains(FPackagePath::GetExternalActorsFolderName());
			if (bIsExternalActorPackage)
			{
				TArray<FAssetData> DependencyAssets;
				AssetRegistry.GetAssetsByPackageName(Dependency, DependencyAssets, bIncludeOnlyOnDiskAssets);

				const int32 NumMissingDependencyAssets = FixupRedirectedRefs(DependencyAssets);
				if (DependencyAssets.Num() == NumMissingDependencyAssets)
				{
					Errors.Add(FAssetReferenceError{
						.Type = EAssetReferenceErrorType::DoesNotExist,
						.ReferencedAsset = FAssetData(Dependency, FName(FPathViews::GetPath(DependencyStr)), FName(), UObject::StaticClass()->GetClassPathName()),
						.Message = LOCTEXT("IllegalReference_MissingRefToExternalActor", "references a missing external actor package:"),
						});
				}
			}
		}
	}

	// A soft reference to an external actor names the actor's map package, not the actor's own package, so the dependency checks above
	// only see a dependency on a map that exists. Read the soft object paths from the package header and check the actors they name.
	// A missing actor can't be told apart from a child actor, which is saved in its parent's package and has no asset data of its own.
	// So when the deleted actors are set, only references to them are reported. Otherwise nothing is checked unless
	// CheckAllSoftRefsToExternalActors is on, which reports every actor without asset data, child actors included.
	const bool bCheckDeletedActors = AssetReferencingPolicySubsystem::Private::bCheckForMissingSoftRefsToExternalActors && !DeletedExternalActorPaths.IsEmpty();
	const bool bCheckAllActors = AssetReferencingPolicySubsystem::Private::bCheckAllSoftRefsToExternalActors && DeletedExternalActorPaths.IsEmpty();
	FString PackageFilename;
	if ((bCheckDeletedActors || bCheckAllActors) && FPackageName::DoesPackageExist(PackageFName.ToString(), &PackageFilename))
	{
		// The soft object path table holds every soft path the package serializes, including untracked ones (e.g. NeverCollect),
		// which are left out of the soft package reference list and so aren't dependencies
		TArray<FSoftObjectPath> SoftObjectPaths;
		TArray<FName> SoftPackageReferences;
		FPackageReader PackageReader;
		if (PackageReader.OpenPackageFile(PackageFilename))
		{
			PackageReader.GetSoftObjectPaths(SoftObjectPaths);
			PackageReader.GetSoftPackageReferenceList(SoftPackageReferences);
		}
		const TSet<FName> TrackedSoftPackages(SoftPackageReferences);

		struct FMapInfo
		{
			bool bCanCheckActors = false;
			TSet<FSoftObjectPath> Exports;
		};
		TMap<FName, FMapInfo> Maps;
		TSet<FSoftObjectPath> ReportedActorPaths;
		for (const FSoftObjectPath& SoftObjectPath : SoftObjectPaths)
		{
			if (!TrackedSoftPackages.Contains(SoftObjectPath.GetLongPackageFName()))
			{
				continue;
			}

			// An actor is a direct child of its level, e.g. Map.Map:PersistentLevel.Actor, and a reference to one of its components names the actor too
			FString ActorSubPath(UTF8_TO_TCHAR(*SoftObjectPath.GetSubPathUtf8String()));
			const int32 LevelEnd = ActorSubPath.Find(TEXT("."));
			if (LevelEnd == INDEX_NONE)
			{
				continue;
			}
			const int32 ActorEnd = ActorSubPath.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, LevelEnd + 1);
			if (ActorEnd != INDEX_NONE)
			{
				ActorSubPath.LeftInline(ActorEnd);
			}

			const FSoftObjectPath ActorPath(SoftObjectPath.GetAssetPath(), ActorSubPath);
			if (ReportedActorPaths.Contains(ActorPath) || (bCheckDeletedActors && !DeletedExternalActorPaths.Contains(ActorPath)))
			{
				continue;
			}

			// An actor with asset data exists, e.g. a deleted actor re-added by another change
			FAssetData ActorData;
			if (AssetRegistry.TryGetAssetByObjectPath(ActorPath, ActorData) != UE::AssetRegistry::EExists::DoesNotExist)
			{
				continue;
			}

			// Objects saved in the map package, such as its level script blueprint or an actor converted from an external one, have no asset data,
			// so they are found in the map's exports. A level that doesn't use external actors saves all of them in the map, so it is skipped
			// without reading its exports. A map that doesn't exist is reported by the package checks above, and one in an unmounted plugin
			// can't be checked.
			const FName MapPackageName = SoftObjectPath.GetLongPackageFName();
			FMapInfo* Map = Maps.Find(MapPackageName);
			if (!Map)
			{
				Map = &Maps.Add(MapPackageName);
				FString MapFilename;
				FPackageReader MapReader;
				if (FPackageName::DoesPackageExist(MapPackageName.ToString(), &MapFilename)
					&& (bCheckDeletedActors || ULevel::GetIsLevelUsingExternalActorsFromPackage(MapPackageName))
					&& MapReader.OpenPackageFile(MapFilename))
				{
					TMap<FSoftObjectPath, FPackageReader::FObjectData> MapExports;
					TMap<FSoftObjectPath, FPackageReader::FObjectData> MapImports;
					TMap<FName, bool> MapSoftPackageReferences;
					Map->bCanCheckActors = MapReader.ReadLinkerObjects(MapExports, MapImports, MapSoftPackageReferences);
					MapExports.GetKeys(Map->Exports);
				}
			}
			if (!Map->bCanCheckActors || Map->Exports.Contains(ActorPath))
			{
				continue;
			}

			ReportedActorPaths.Add(ActorPath);
			Errors.Add(FAssetReferenceError{
				.Type = EAssetReferenceErrorType::DoesNotExist,
				.ReferencedAsset = FAssetData(MapPackageName.ToString(), ActorPath.ToString(), UObject::StaticClass()->GetClassPathName()),
				.Message = bCheckDeletedActors
					? LOCTEXT("IllegalReference_DeletedSoftRefToExternalActor", "soft references a deleted external actor:")
					: LOCTEXT("IllegalReference_MissingSoftRefToExternalActor", "soft references a missing external actor:"),
				});
		}
	}

	if (AllDependencyAssets.Num() > 0)
	{
		FAssetReferenceFilterContext AssetReferenceFilterContext;
		AssetReferenceFilterContext.AddRole(Role);
		AssetReferenceFilterContext.AddReferencingAsset(InAssetData);
		TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = GEditor ? GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext) : nullptr;
		if (ensure(AssetReferenceFilter.IsValid()))
		{
			IPluginManager& PluginManager = IPluginManager::Get();
			const bool bReferenceErrorsAsWarnings = AssetReferenceFilter->DoesAssetDowngradeReferenceErrorsToWarnings(InAssetData);
			for (const FAssetData& Dependency : AllDependencyAssets)
			{
				FText FailureReason;
				if (!AssetReferenceFilter->PassesFilter(Dependency, &FailureReason))
				{
					FText ErrorMsg;

					FNameBuilder DependencyStr(Dependency.PackageName);
					if (FPackageName::IsScriptPackage(DependencyStr))
					{
						const FName ReferencedModuleName(DependencyStr.ToView().RightChop(8));
						if (TSharedPtr<IPlugin> ReferencedPlugin = PluginManager.GetModuleOwnerPlugin(ReferencedModuleName))
						{
							ErrorMsg = FText::Format(
								LOCTEXT("IllegalReference_AssetFilterFailCpp", "illegally references C++ code in plugin '{0}' (module package: '{1}') via:"),
								FText::FromString(ReferencedPlugin->GetName()), FText::FromStringView(DependencyStr)
							);
						}
					}

					if (ErrorMsg.IsEmpty())
					{
						ErrorMsg = LOCTEXT("IllegalReference_AssetFilterFail", "illegally references:");
					}

					FText SuffixMsg;
					if (!FailureReason.IsEmpty())
					{
						SuffixMsg = FText::Format(LOCTEXT("IllegalReference_SuffixFmt", "- {0}"), FailureReason);
					}

					Errors.Add(FAssetReferenceError{
						.bTreatErrorAsWarning = bReferenceErrorsAsWarnings,
						.Type = EAssetReferenceErrorType::Illegal,
						.ReferencedAsset = Dependency,
						.Message = MoveTemp(ErrorMsg),
						.Suffix = MoveTemp(SuffixMsg),
					});
				}
			}
		}
	}
	
	if (Errors.Num())
	{
		return MakeError(MoveTemp(Errors));
	}
	else
	{
		return MakeValue();
	}
}

TSharedPtr<IAssetReferenceFilter> UAssetReferencingPolicySubsystem::HandleMakeAssetReferenceFilter(const FAssetReferenceFilterContext& Context)
{
	return MakeShareable(new FDomainAssetReferenceFilter(Context, GetDomainDB()));
}

void UAssetReferencingPolicySubsystem::UpdateDBIfNecessary() const
{
	DomainDB->UpdateIfNecessary();
}

TSharedPtr<FDomainDatabase> UAssetReferencingPolicySubsystem::GetDomainDB() const
{
	DomainDB->UpdateIfNecessary();
	return DomainDB;
}

FAutoConsoleCommandWithWorldAndArgs GListDomainDatabaseCmd(
	TEXT("Editor.AssetReferenceRestrictions.ListDomainDatabase"),
	TEXT("Lists all of the asset reference domains the AssetReferenceRestrictions plugin knows about"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(
		[](const TArray<FString>& Params, UWorld* World)
		{
			if (UAssetReferencingPolicySubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetReferencingPolicySubsystem>())
			{
				Subsystem->GetDomainDB()->DebugPrintAllDomains();
			}
		}));

#undef LOCTEXT_NAMESPACE

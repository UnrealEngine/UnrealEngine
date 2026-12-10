// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookDiagnostics.h"

#include "Algo/AnyOf.h"
#include "Algo/Sort.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/RingBuffer.h"
#include "Cooker/CookDirector.h"
#include "Cooker/CookEvents.h"
#include "Cooker/CookGenerationHelper.h"
#include "Cooker/CookPackageArtifacts.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookRequestCluster.h"
#include "Cooker/CookSavePackage.h"
#include "Cooker/CookTypes.h"
#include "CookOnTheSide/CookLog.h"
#include "CoreGlobals.h"
#include "Interfaces/ITargetPlatform.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Cook
{

using FPropertyChain = TArray<FProperty*, TInlineAllocator<1>>;

struct FPackageReferenceAndPropertyChain
{
	FName PackageName;
	FPropertyChain Properties;
};
/**
 * From a passed in export, collects referenced exports and imports, and stores the property chain
 * that references each import.
 */
class FWhyImportedCollector : public FArchiveUObject
{
public:
	explicit FWhyImportedCollector(UPackage* InRootPackage)
		: RootPackage(InRootPackage)
	{
		ArNoDelta = true;
		ArIsObjectReferenceCollector = true;
		SetIsSaving(true);
		SetIsPersistent(true);
	}

	void Reset() override
	{
		Exports.Reset();
		Imports.Reset();
	}
	virtual FArchive& operator<<(UObject*& Obj) override
	{
		if (Obj)
		{
			UPackage* Package = Obj->GetPackage();
			if (Package == RootPackage)
			{
				Exports.Add(Obj);
			}
			else
			{
				Imports.Add(FPackageReferenceAndPropertyChain{ Package->GetFName(), ConvertSerializedPropertyChain() });
			}
		}
		return *this;
	}
	virtual FArchive& operator<<(FSoftObjectPath& Value) override
	{
		FName Package = Value.GetLongPackageFName();
		if (Package != RootPackage->GetFName() && !Package.IsNone())
		{
			Imports.Add(FPackageReferenceAndPropertyChain{ Package, ConvertSerializedPropertyChain() });
		}
		return *this;
	}

	FPropertyChain ConvertSerializedPropertyChain()
	{
		FPropertyChain Result;
		const FArchiveSerializedPropertyChain* Chain = GetSerializedPropertyChain();
		if (Chain && Chain->GetNumProperties())
		{
			Result.Reserve(Chain->GetNumProperties());
			for (int32 Index = 0; Index < Chain->GetNumProperties(); ++Index)
			{
				Result.Add(Chain->GetPropertyFromRoot(Index));
			}
		}
		return Result;
	}

public:
	UPackage* RootPackage;
	TArray<UObject*> Exports;
	TArray<FPackageReferenceAndPropertyChain> Imports;
};

static TOptional<FAssetData> GetPackageAsset(IAssetRegistry& AssetRegistry, FName PackageName)
{
	TArray<FAssetData> Assets;
	AssetRegistry.GetAssetsByPackageName(PackageName, Assets, true /* bIncludeOnlyOnDiskAssets */);
	TArray<FAssetData*> AssetPtrs;
	AssetPtrs.Reserve(Assets.Num());
	for (FAssetData& Asset : Assets)
	{
		AssetPtrs.Add(&Asset);
	}
	const FAssetData* Asset = UE::AssetRegistry::GetMostImportantAsset(AssetPtrs);
	return Asset ? TOptional<FAssetData>(*Asset) : TOptional<FAssetData>();
}

/**
 * Return UObject::GetFullName with the class package included, for the asset. If the asset is not loaded, construct
 * the same "ClassPath ObjectPath" string from the AssetRegistry data.
 */
static FString GetAssetFullName(const FAssetData& AssetData)
{
	if (UObject* Object = AssetData.FastGetAsset(false /* bLoad */))
	{
		return Object->GetFullName(nullptr, EObjectFullNameFlags::IncludeClassPackage);
	}
	TStringBuilder<256> FullName;
	FullName << AssetData.AssetClassPath << TEXT(' ') << AssetData.GetObjectPathString();
	return FString(FullName.ToView());
}

static TMap<FName, TMap<UObject*, TArray<FPropertyChain>>> FindExportsUsingPackageName(UPackage* Package)
{
	// Serialize all referenced exports in the source package and record all the packages each one
	// references. Store those references in a reverse map from referenced package to Object+PropertyChains.
	TMap<FName, TMap<UObject*, TArray<FPropertyChain>>> ExportsUsingPackageName;

	TSet<UObject*> Exports;
	TRingBuffer<UObject*> ExportsQueue;
	ForEachObjectWithPackage(Package, [&Exports, &ExportsQueue](UObject* Object)
		{
			if (Object->HasAnyFlags(RF_Public))
			{
				bool bAlreadyExists;
				Exports.Add(Object, &bAlreadyExists);
				if (!bAlreadyExists)
				{
					ExportsQueue.Add(Object);
				}
			}
			return true;
		});
	FWhyImportedCollector Collector(Package);
	while (!ExportsQueue.IsEmpty())
	{
		UObject* Export = ExportsQueue.PopFrontValue();

		// Gather all references from the object. Gather the generic ones for all objects, and then call
		// Serialize to get the class-specific references.
		{
			UObject* Outer = Export->GetOuter();
			UObject* Class = Export->GetClass();
			UObject* Archetype = Export->GetArchetype();
			Collector << Outer << Class << Archetype;

			Export->Serialize(Collector);
		}
		for (UObject* Dependency : Collector.Exports)
		{
			bool bAlreadyExists;
			Exports.Add(Dependency, &bAlreadyExists);
			if (!bAlreadyExists)
			{
				ExportsQueue.Add(Dependency);
			}
		}
		for (FPackageReferenceAndPropertyChain& ImportChain : Collector.Imports)
		{
			ExportsUsingPackageName.FindOrAdd(ImportChain.PackageName).FindOrAdd(Export)
				.AddUnique(MoveTemp(ImportChain.Properties));
		}
		Collector.Reset();
	}
	return ExportsUsingPackageName;
}

/**
 * Return why SavePackage does not cook Object for TargetPlatform, or an empty string if it does, using the helper
 * function provided by SavePackage. An object is not cooked if ComputeNeedsCookBaseCase returns ENeedsCook=No, or
 * if its outer, class, superstruct, or archetype is not cooked. The reason names the object or dependency that
 * has ENeedsCook=No.
 */
static FString GetNotCookedReason(UObject* Object, const ITargetPlatform* TargetPlatform,
	TMap<UObject*, FString>& InOutCache)
{
	// Like GetSaveableStatusForRealm, treat everything in /Script/CoreUObject as cooked.
	if (!Object || Object->GetOutermost()->GetFName() == GLongCoreUObjectPackageName)
	{
		return FString();
	}
	if (const FString* Existing = InOutCache.Find(Object))
	{
		return *Existing;
	}
	// Add a placeholder to end recursion through cycles, such as an archetype whose class is the object's outer.
	InOutCache.Add(Object, FString());

	FString Reason;
	if (Private::ComputeNeedsCookBaseCase(Object, TargetPlatform) == ENeedsCook::No)
	{
		// The NeedsCook decision can also come from ECookEvent::NeedsCook handlers; these values show which of the
		// default inputs to that decision are false.
		Reason = FString::Printf(TEXT("has NeedsCook=No for %s (IsEditorOnly=%u, NeedsLoadForClient=%u, ")
			TEXT("NeedsLoadForServer=%u, NeedsLoadForTargetPlatform=%u"),
			*TargetPlatform->PlatformName(), (uint32)Object->IsEditorOnly(), (uint32)Object->NeedsLoadForClient(),
			(uint32)Object->NeedsLoadForServer(), (uint32)Object->NeedsLoadForTargetPlatform(TargetPlatform));
#if WITH_ENGINE
		Reason.Appendf(TEXT(", TargetPlatform->AllowObjectsOfClass=%u"), (uint32)TargetPlatform->AllowObjectsOfClass(Object->GetClass()));
#endif
		Reason.AppendChar(TEXT(')'));
	}
	else
	{
		UStruct* ObjectAsStruct = Cast<UStruct>(Object);
		const TPair<UObject*, const TCHAR*> Dependencies[] = {
			{ Object->GetOuter(), TEXT("outer") },
			{ Object->GetClass(), TEXT("class") },
			{ ObjectAsStruct ? ObjectAsStruct->GetSuperStruct() : nullptr, TEXT("superclass") },
			{ Object->GetArchetype(), TEXT("archetype") },
		};
		for (const TPair<UObject*, const TCHAR*>& Dependency : Dependencies)
		{
			FString DependencyReason = GetNotCookedReason(Dependency.Key, TargetPlatform, InOutCache);
			if (!DependencyReason.IsEmpty())
			{
				Reason = FString::Printf(TEXT("has %s %s which %s"), Dependency.Value, *Dependency.Key->GetPathName(),
					*DependencyReason);
				break;
			}
		}
	}
	InOutCache.Add(Object, Reason);
	return Reason;
}

static TArray<UClass*> GetClassesInPackageSortedByImportance(UPackage* Package)
{
	enum class EClassPriority
	{
		PrimaryUAsset,
		Asset,
		Public,
		Private,
		Count,
	};
	TMap<UClass*, EClassPriority> ObjectClasses;
	FName PackageLeafName = FName(*FPaths::GetBaseFilename(Package->GetName(), true /* bRemovePath */));
	ForEachObjectWithPackage(Package, [&ObjectClasses, PackageLeafName](UObject* Object)
		{
			UClass* Class = Object->GetClass();
			EClassPriority NewPriority = EClassPriority::Private;
			if (Object->IsAsset())
			{
				NewPriority = Object->GetFName() == PackageLeafName ? EClassPriority::PrimaryUAsset : EClassPriority::Asset;
			}
			else
			{
				NewPriority = Object->HasAnyFlags(RF_Public) ? EClassPriority::Public : EClassPriority::Private;
			}
			EClassPriority& OldPriority = ObjectClasses.FindOrAdd(Class, NewPriority);
			OldPriority = static_cast<EClassPriority>(FMath::Min(static_cast<int32>(OldPriority), static_cast<int32>(NewPriority)));
			return true;
		});
	struct FSortableClass
	{
		UClass* Class;
		FString PathName;
		EClassPriority Priority;
	};
	TArray<FSortableClass> SortedClasses;
	SortedClasses.Reserve(ObjectClasses.Num());
	for (const TPair<UClass*, EClassPriority>& Pair : ObjectClasses)
	{
		SortedClasses.Add(FSortableClass{ Pair.Key, Pair.Key->GetPathName(), Pair.Value });
	}
	Algo::Sort(SortedClasses, [](const FSortableClass& A, const FSortableClass& B)
		{
			if (A.Priority != B.Priority)
			{
				return (int32)A.Priority < (int32)B.Priority;
			}
			// Break ties by path name to get a fully-defined sort order; we want deterministic diagnostics.
			return A.PathName < B.PathName;
		});
	TArray<UClass*> ClassArray;
	ClassArray.Reserve(SortedClasses.Num());
	for (const FSortableClass& SortableClass : SortedClasses)
	{
		ClassArray.Add(SortableClass.Class);
	}
	return ClassArray;
}

void FSaveCookedPackageContext::DebugAnalyzeDependencies()
{
	if (!Cooker.bRuntimeDependenciesDebug)
	{
		return;
	}

	FName PackageFName = PackageData.GetPackageName();
	TArray<FName> InDiscoveredRuntimeDependencies;
	Cooker.PackageDatas->FindDebugPackageData(PackageFName,
		[&InDiscoveredRuntimeDependencies](FDebugPackageData& DebugData)
		{
			InDiscoveredRuntimeDependencies = MoveTemp(DebugData.DiscoveredRuntimeDependencies);
			DebugData.bMaybeWillFirstTimeSave = false;
		});
	if (!DebugTargetPlatform)
	{
		// No platform saved successfully, so there are no TargetPlatform references to compare against.
		return;
	}

	// Add all of the unique UsedInGame dependencies into ExtraDependenciesForUsedInGame.
	// InDiscoveredRuntimeDependencies covers unsolicited loads and other dependencies, AssetRegistry covers
	// the declared dependencies added by RequestCluster.
	// Unsolicited loads are attributed only to the first referencer to load the dependency in this process
	// so which source packages report them is load-order dependent; compare runs by the reported target packages
	// rather than by source package.
	TSet<FName> ExtraDependenciesForUsedInGame;
	TArray<FName> AssetRegistryDependencies;
	TArray<FName> OtherExternalDependencies;
	Cooker.AssetRegistry->GetDependencies(PackageFName, AssetRegistryDependencies,
		UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
	// Localization and AssetManager references are UsedInGame soft dependencies that are not declared in the
	// AssetRegistry; RequestCluster appends them to the declared dependencies, so account for them here as well.
	for (FName LocalizedPackageName : FRequestCluster::GetLocalizationReferences(PackageFName, Cooker))
	{
		OtherExternalDependencies.Add(LocalizedPackageName);
	}
	for (FName AMPackageName : FRequestCluster::GetAssetManagerReferences(PackageFName, Cooker))
	{
		OtherExternalDependencies.Add(AMPackageName);
	}
	ExtraDependenciesForUsedInGame.Append(InDiscoveredRuntimeDependencies);
	ExtraDependenciesForUsedInGame.Append(AssetRegistryDependencies);
	ExtraDependenciesForUsedInGame.Append(OtherExternalDependencies);
	// TODO: Do we need to consider GRedirectCollector.RemoveAndCopySoftObjectPathExclusions that CookRequestCluster
	// does? Those only apply to Startup packages.

	// Remove all of the TargetReferenced dependencies from ExtraDependenciesForUsedInGame; these were captured from
	// the first platform that saved successfully and are what we report to the coordinator and store in the oplog.
	for (FName Dependency : DebugTargetPlatformDependencies)
	{
		ExtraDependenciesForUsedInGame.Remove(Dependency);
	}

	// Remove the dependencies that RequestCluster would not cook in UsedInGame mode either, so that we only report
	// differences caused by the reachability mode: packages that do not exist (e.g. broken AssetRegistry
	// references), and packages that RequestCluster rejects, such as /Script packages, NeverCook packages, and
	// packages outside the current plugin in DLC cooks.
	for (TSet<FName>::TIterator Iter(ExtraDependenciesForUsedInGame); Iter; ++Iter)
	{
		FPackageData* DependencyData = Cooker.PackageDatas->TryAddPackageDataByPackageName(*Iter);
		bool bCookable = false;
		if (DependencyData)
		{
			ESuppressCookReason SuppressCookReason;
			bool bExplorable;
			FRequestCluster::IsRequestCookable(DebugTargetPlatform, *DependencyData, Cooker, SuppressCookReason,
				bCookable, bExplorable);
		}
		if (!bCookable)
		{
			Iter.RemoveCurrent();
		}
	}

	if (ExtraDependenciesForUsedInGame.IsEmpty())
	{
		return;
	}

	constexpr bool bAllowResaveDiagnostics = false;
	if (bAllowResaveDiagnostics)
	{
		// Check whether any of the dependencies came only from the AssetRegistry
		TSet<FName> ARDependencySet;
		ARDependencySet.Append(AssetRegistryDependencies);
		TSet<FName> OtherSourcesSet;
		OtherSourcesSet.Append(InDiscoveredRuntimeDependencies);
		OtherSourcesSet.Append(OtherExternalDependencies);
		bool bAnyExtraDependencyComesFromAssetRegistry =
			Algo::AnyOf(ExtraDependenciesForUsedInGame, [&ARDependencySet, &OtherSourcesSet](FName PackageName)
				{
					return ARDependencySet.Contains(PackageName) && !OtherSourcesSet.Contains(PackageName);
				});
		if (bAnyExtraDependencyComesFromAssetRegistry)
		{
			// Maybe the unused dependency package was used by a previous version the source package, but postload
			// steps removed it. Try resaving the source package, and if the unsolicited package was a UsedInGame
			// dependency but is no longer, remove it from the list
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Standalone;
			SaveArgs.SaveFlags = SAVE_NoError // Do not crash the SaveServer on an error
				| SAVE_BulkDataByReference	// EditorDomain saves reference bulkdata from the WorkspaceDomain rather than duplicating it
				| SAVE_Async				// SavePackage support for PackageWriter is only implemented with SAVE_Async
				;
			SaveArgs.bSlowTask = false;
			FMultiPackageReaderResults Resave = GetSaveExportsAndImports(Cooker.Host, Package, nullptr, SaveArgs);

			TSet<FName> NewDependencies;
			if (Resave.Realms[0].bValid)
			{
				FPackageReaderResults& Realm = Resave.Realms[0];
				FSoftObjectPath PackageClassPath(UPackage::StaticClass());
				for (TPair<FSoftObjectPath, FPackageReader::FObjectData>& Pair : Realm.Imports)
				{
					if (Pair.Value.ClassPath == PackageClassPath && Pair.Value.bUsedInGame)
					{
						NewDependencies.Add(Pair.Key.GetLongPackageFName());
					}
				}
				for (TPair<FName, bool>& Pair : Realm.SoftPackageReferences)
				{
					if (Pair.Value) // Value is bUsedInGame
					{
						NewDependencies.Add(Pair.Key);
					}
				}
			}
			for (FName OldDependency : ARDependencySet)
			{
				if (!NewDependencies.Contains(OldDependency) && !OtherSourcesSet.Contains(OldDependency))
				{
					ExtraDependenciesForUsedInGame.Remove(OldDependency);
				}
			}
		}
	}

	if (ExtraDependenciesForUsedInGame.IsEmpty())
	{
		return;
	}

	// No more filtering, we're going to log the dependencies.
	TOptional<FAssetData> SourceAsset = GetPackageAsset(*Cooker.AssetRegistry, PackageFName);

	TStringBuilder<1024> Message;
	Message << "TargetReferencedOnly: References removed from package " << PackageName;
	Message << "\n\t" << "SourceAssetClass: " << (SourceAsset ? SourceAsset->AssetClassPath : FTopLevelAssetPath());

	// Key is the display name of the target, Value is its PackageName.
	TArray<TPair<FString, FName>> TargetAssets;
	TargetAssets.Reserve(ExtraDependenciesForUsedInGame.Num());
	for (FName TargetPackageName : ExtraDependenciesForUsedInGame)
	{
		TOptional<FAssetData> TargetAsset = GetPackageAsset(*Cooker.AssetRegistry, TargetPackageName);
		TargetAssets.Emplace(TargetAsset ? GetAssetFullName(*TargetAsset) :
			FString::Printf(TEXT("/Script/CoreUObject.Package'%s'"), *TargetPackageName.ToString()),
			TargetPackageName);
	}
	TargetAssets.Sort([](const TPair<FString, FName>& A, const TPair<FString, FName>& B)
		{
			return A.Key < B.Key;
		});

	// Under each target, show an export in the source package that refers to it, to show which object and code
	// would need to change to stage the reference. Serializing every export is expensive, but we only get here for
	// the packages that have a difference to report.
	constexpr bool bShowReferencingExports = true;
	TMap<FName, TMap<UObject*, TArray<FPropertyChain>>> ExportsUsingEachPackageName;
	if (bShowReferencingExports)
	{
		ExportsUsingEachPackageName = FindExportsUsingPackageName(Package);
	}
	bool bAnyTargetWithoutReferencingExport = false;
	TMap<UObject*, FString> NotCookedReasonCache;

	Message << "\n\t" << "TargetAssets:";
	constexpr int32 MaxTargetAssets = 100;
	for (int32 TargetIndex = 0; TargetIndex < TargetAssets.Num(); ++TargetIndex)
	{
		if (TargetIndex >= MaxTargetAssets)
		{
			Message << "\n\t\t" << "...";
			break;
		}
		Message << "\n\t\t" << TargetAssets[TargetIndex].Key;
		if (!bShowReferencingExports)
		{
			continue;
		}

		TMap<UObject*, TArray<FPropertyChain>>* ExportsUsingPackageName =
			ExportsUsingEachPackageName.Find(TargetAssets[TargetIndex].Value);
		if (!ExportsUsingPackageName || ExportsUsingPackageName->IsEmpty())
		{
			// The reference was not found by serializing the exports, e.g. it was an unsolicited load from native
			// code, or it was declared only in the AssetRegistry. Report which of the UsedInGame sources had it.
			FName TargetPackageName = TargetAssets[TargetIndex].Value;
			const bool bFromAssetRegistry = AssetRegistryDependencies.Contains(TargetPackageName);
			const bool bFromExternal = OtherExternalDependencies.Contains(TargetPackageName);
			const bool bFromDiscoveredPackage = InDiscoveredRuntimeDependencies.Contains(TargetPackageName);
			Message << "\n\t\t\t" << "<NoReferencingExportFound:Source=";
			const TCHAR* Separator = TEXT("");
			for (const TPair<bool, const TCHAR*>& Source : {
				TPair<bool, const TCHAR*>(bFromAssetRegistry, TEXT("AssetRegistry")),
				TPair<bool, const TCHAR*>(bFromExternal, TEXT("External")),
				TPair<bool, const TCHAR*>(bFromDiscoveredPackage, TEXT("DiscoveredPackage")) })
			{
				if (Source.Key)
				{
					Message << Separator << Source.Value;
					Separator = TEXT(",");
				}
			}
			Message << ">";
			if (bFromAssetRegistry && !bFromExternal && !bFromDiscoveredPackage)
			{
				// The AssetRegistry reads dependencies from the package header on disk. If it is the only source and no
				// export refers to the target after load, the most likely cause is that load or PostLoad removed the
				// reference, and the on-disk package is out of date.
				Message << "\n\t\t\t" << "<StaleOnDiskReference>: No export in the loaded package refers to it; "
					"resave the package to remove it from the AssetRegistry dependencies.";
			}
			bAnyTargetWithoutReferencingExport = true;
			continue;
		}
		// Many exports often refer to the same target through the same property, e.g. every macro node in a blueprint
		// graph; for each distinct (export class, property chain) pair, report only the alphabetically first export,
		// to reduce noise and keep the output deterministic.
		TMap<TPair<UClass*, FString>, TPair<FString, UObject*>> FirstExportPerHolder;
		for (const TPair<UObject*, TArray<FPropertyChain>>& ExportPair : *ExportsUsingPackageName)
		{
			FString ExportName = ExportPair.Key->GetFullName(nullptr, EObjectFullNameFlags::IncludeClassPackage);
			for (const FPropertyChain& Chain : ExportPair.Value)
			{
				TStringBuilder<256> ChainString;
				if (Chain.IsEmpty())
				{
					// The reference was serialized by native Serialize code rather than by a tagged property.
					ChainString << "<NoPropertyChain>";
				}
				else
				{
					const TCHAR* Separator = TEXT("");
					for (FProperty* Property : Chain)
					{
						ChainString << Separator << Property->GetOwnerVariant().GetName() << "::" << Property->GetName();
						Separator = TEXT(" -> ");
					}
				}
				TPair<FString, UObject*>& FirstExport = FirstExportPerHolder.FindOrAdd(
					TPair<UClass*, FString>(ExportPair.Key->GetClass(), FString(ChainString.ToView())));
				if (FirstExport.Key.IsEmpty() || ExportName < FirstExport.Key)
				{
					FirstExport = TPair<FString, UObject*>(ExportName, ExportPair.Key);
				}
			}
		}
		struct FHolder
		{
			FString ExportName;
			FString PropertyChain;
			UObject* Export;
		};
		TArray<FHolder> Holders;
		Holders.Reserve(FirstExportPerHolder.Num());
		for (TPair<TPair<UClass*, FString>, TPair<FString, UObject*>>& Pair : FirstExportPerHolder)
		{
			Holders.Add(FHolder{ MoveTemp(Pair.Value.Key), Pair.Key.Value, Pair.Value.Value });
		}
		Holders.Sort([](const FHolder& A, const FHolder& B)
			{
				return A.ExportName != B.ExportName ? A.ExportName < B.ExportName : A.PropertyChain < B.PropertyChain;
			});
		for (const FHolder& Holder : Holders)
		{
			Message << "\n\t\t\t" << Holder.ExportName;
			Message << "\n\t\t\t\t" << "PropertyChain: " << Holder.PropertyChain;
			// A holder that is not cooked for the platform explains why the cooked package does not have the reference.
			FString NotCookedReason = GetNotCookedReason(Holder.Export, DebugTargetPlatform, NotCookedReasonCache);
			if (!NotCookedReason.IsEmpty())
			{
				Message << "\n\t\t\t\t" << "NotCookedReason: The export " << NotCookedReason;
			}
		}
	}

	if (bAnyTargetWithoutReferencingExport)
	{
		// Without a referencing export, the classes in the source package are the best hint for which code to
		// investigate.
		Message << "\n\t" << "SourceClasses:";
		TArray<UClass*> ClassesInPackage = GetClassesInPackageSortedByImportance(Package);
		constexpr int32 MaxSourceClasses = 10;
		for (int32 ClassIndex = 0; ClassIndex < ClassesInPackage.Num(); ++ClassIndex)
		{
			if (ClassIndex >= MaxSourceClasses)
			{
				Message << "\n\t\t" << "...";
				break;
			}
			Message << "\n\t\t" << ClassesInPackage[ClassIndex]->GetPathName();
		}
	}

	UE_LOGF(LogCook, Display, "%ls", *Message);
}

const TCHAR* LexToString(EIncrementallyModifiedReason Reason)
{
	static_assert(static_cast<int>(EIncrementallyModifiedReason::Count) == 8);
	switch (Reason)
	{
	case EIncrementallyModifiedReason::None: return TEXT("None");
	case EIncrementallyModifiedReason::NotPreviouslyCooked: return TEXT("NotPreviouslyCooked");
	case EIncrementallyModifiedReason::TargetDomainKey:  return TEXT("TargetDomainKey");
	case EIncrementallyModifiedReason::TransitiveBuildDependency:  return TEXT("TransitiveBuildDependency");
	case EIncrementallyModifiedReason::IncrementalCookDisabled:  return TEXT("IncrementalCookDisabled");
	case EIncrementallyModifiedReason::ForceRecook:  return TEXT("ForceRecook");
	case EIncrementallyModifiedReason::NoGenerator:  return TEXT("NoGenerator");
	case EIncrementallyModifiedReason::GeneratorOtherPlatform: return TEXT("GeneratorOtherPlatform");
	default: return TEXT("Invalid");
	}
}

FIncrementallyModifiedDiagnostics::FIncrementallyModifiedDiagnostics()
{
	const TCHAR* CommandLine = FCommandLine::Get();

	bool bCommandLineOptionSet = false;

	if (FParse::Param(CommandLine, TEXT("WriteCookIncrementallyModifiedDiagnosticsToLogs"))
		|| FParse::Param(CommandLine, TEXT("Cook.Diagnostic.Modified.FinalLog")))
	{
		bWriteFinalLog = true;
		bCommandLineOptionSet = true;
	}
	bCommandLineOptionSet |= FParse::Bool(CommandLine, TEXT("-Cook.Diagnostic.Modified.FinalLog="), bWriteFinalLog);
	if (FParse::Param(CommandLine, TEXT("Cook.Diagnostic.Modified.FinalFiles")))
	{
		bWriteFinalFiles = true;
		bCommandLineOptionSet = true;
	}
	bCommandLineOptionSet |= FParse::Bool(CommandLine, TEXT("-Cook.Diagnostic.Modified.FinalFiles="), bWriteFinalFiles);
	if (FParse::Param(CommandLine, TEXT("Cook.Diagnostic.Modified.Immediate")))
	{
		bWriteImmediateLog = true;
		bCommandLineOptionSet = true;
	}
	bCommandLineOptionSet |= FParse::Bool(CommandLine, TEXT("-Cook.Diagnostic.Modified.Immediate="), bWriteImmediateLog);

	if (!bCommandLineOptionSet)
	{
		bWriteFinalFiles = true;
	}
}

bool FIncrementallyModifiedDiagnostics::IsWriteFinalLog() const
{
	return bWriteFinalLog;
}

bool FIncrementallyModifiedDiagnostics::IsWriteFinalFiles() const
{
	return bWriteFinalFiles;
}

bool FIncrementallyModifiedDiagnostics::IsWriteImmediateLog() const
{
	return bWriteImmediateLog;
}

void FIncrementallyModifiedDiagnostics::AddPackage(FIncrementallyModifiedContext& Context)
{
	check(Context.PackageData);
	check(Context.Artifacts);

	FPackageData& PackageData = PackageDatas.Emplace_GetRef();
	PackageData.AssetClass = Context.AssetClass;
	PackageData.PackageName = Context.PackageData->GetPackageName();
	PackageData.bSelfModified = Context.Artifacts->GetIsPackageModified().Get(false /* DefaultValue */);
	PackageData.Reason = Context.Reason;

	switch (Context.Reason)
	{
	case EIncrementallyModifiedReason::TargetDomainKey:
	{
		TArray<FString>& Lines = PackageData.ReasonLines;
		TArray<FString> ModifiedDependencies;
		Context.Artifacts->TryGetModifiedDependencies(Context.TargetPlatform, Context.GenerationHelper,
			ModifiedDependencies);

		const int32 MaxDependencyCount = 3;
		for (int32 Index = 0; Index < ModifiedDependencies.Num(); ++Index)
		{
			if (Index == MaxDependencyCount)
			{
				Lines.Add(TEXT("..."));
				break;
			}
			Lines.Add(ModifiedDependencies[Index]);
		}
		if (Lines.Num() == 0)
		{
			Lines.Add(TEXT("<UnknownModifiedDependency>"));
		}
		break;
	}
	case EIncrementallyModifiedReason::TransitiveBuildDependency:
		PackageData.ReasonLines.Add(Context.TransitiveBuildDependencyName.ToString());
		break;
	default:
		break;
	}

	if (IsWriteImmediateLog())
	{
		if (PackageData.ReasonLines.Num() == 0)
		{
			UE_LOGFMT(LogCook, Display, "Modified: {Package}, {Reason}",
				PackageData.PackageName, LexToString(PackageData.Reason));
		}
		else if (PackageData.ReasonLines.Num() == 1)
		{
			UE_LOGFMT(LogCook, Display, "Modified: {Package}, {Reason}: {ReasonDetail}",
				PackageData.PackageName, LexToString(PackageData.Reason), *PackageData.ReasonLines[0]);
		}
		else
		{
			UE_LOGFMT(LogCook, Display, "Modified: {Package}, {Reason}:",
				PackageData.PackageName, LexToString(PackageData.Reason));
			for (const FString& ReasonLine : PackageData.ReasonLines)
			{
				UE_LOGFMT(LogCook, Display, "    {ReasonDetail}", ReasonLine);
			}
		}

		if (!IsWriteFinalFiles() && !IsWriteFinalLog())
		{
			PackageData.ReasonLines.Empty();
		}
	}
}

void FIncrementallyModifiedDiagnostics::WriteFinal(FStringView OutputDirectory) const
{
	if (IsWriteFinalLog())
	{
		WriteToLog();
	}
	if (IsWriteFinalFiles())
	{
		WriteToFiles(OutputDirectory);
	}
}

void FIncrementallyModifiedDiagnostics::WriteToFiles(FStringView OutputDirectory) const
{
	TMap<FTopLevelAssetPath, TArray<const FPackageData*>> PackagesPerClass;
	SortPackageData(PackagesPerClass);

	{
		TArray<FString> Lines;
		CreateModifiedCookedPackageContent(PackagesPerClass, Lines);

		FString FilePath = FPaths::Combine(OutputDirectory, TEXT("ModifiedCookedPackages.txt"));
		FFileHelper::SaveStringArrayToFile(Lines, *FilePath);
	}

	{
		TArray<FString> Lines;
		CreateModifiedEditorPackageContent(PackagesPerClass, Lines);

		FString FilePath = FPaths::Combine(OutputDirectory, TEXT("ModifiedEditorPackages.txt"));
		FFileHelper::SaveStringArrayToFile(Lines, *FilePath);
	}
}

void FIncrementallyModifiedDiagnostics::WriteToLog() const
{
	TMap<FTopLevelAssetPath, TArray<const FPackageData*>> PackagesPerClass;
	SortPackageData(PackagesPerClass);

	{
		TArray<FString> Lines;
		CreateModifiedCookedPackageContent(PackagesPerClass, Lines);

		UE_LOGF(LogCook, Display, "Start ModifiedCookedPackages.txt");
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogCook, Display, "%ls", *Line);
		}
		UE_LOGF(LogCook, Display, "End ModifiedCookedPackages.txt");
	}

	{
		TArray<FString> Lines;
		CreateModifiedEditorPackageContent(PackagesPerClass, Lines);

		UE_LOGF(LogCook, Display, "Start ModifiedEditorPackages.txt");
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogCook, Display, "%ls", *Line);
		}
		UE_LOGF(LogCook, Display, "End ModifiedEditorPackages.txt");
	}
}

void FIncrementallyModifiedDiagnostics::SortPackageData(TMap<FTopLevelAssetPath, TArray<const FPackageData*>>& OutPackagesPerClass) const
{
	for (const FPackageData& PackageData : PackageDatas)
	{
		OutPackagesPerClass.FindOrAdd(PackageData.AssetClass).Add(&PackageData);
	}

	OutPackagesPerClass.KeySort([](const FTopLevelAssetPath& A, const FTopLevelAssetPath& B)
		{
			return A.Compare(B) < 0;
		});
	for (TPair<FTopLevelAssetPath, TArray<const FPackageData*>>& Pair : OutPackagesPerClass)
	{
		Algo::Sort(Pair.Value, [](const FPackageData* A, const FPackageData* B)
			{
				return A->PackageName.LexicalLess(B->PackageName);
			});
	}
}

void FIncrementallyModifiedDiagnostics::CreateModifiedCookedPackageContent(const TMap<FTopLevelAssetPath, TArray<const FPackageData*>>& PackagesPerClass, TArray<FString>& OutLines) const
{
	OutLines.Reserve(PackageDatas.Num() + PackagesPerClass.Num());
	const TCHAR* Indent = TEXT("    ");

	// Reserve leading line for the total
	OutLines.Emplace();
	int32 NumTotalModified = 0;

	for (const TPair<FTopLevelAssetPath, TArray<const FPackageData*>>& Pair : PackagesPerClass)
	{
		OutLines.Add(FString::Printf(TEXT("%s, %d"), *Pair.Key.ToString(), Pair.Value.Num()));
		NumTotalModified += Pair.Value.Num();
		for (const FPackageData* PackageData : Pair.Value)
		{
			if (PackageData->ReasonLines.Num() == 0)
			{
				OutLines.Add(FString::Printf(TEXT("%s%s, %s"), Indent, *PackageData->PackageName.ToString(),
					LexToString(PackageData->Reason)));
			}
			else if (PackageData->ReasonLines.Num() == 1)
			{
				OutLines.Add(FString::Printf(TEXT("%s%s, %s: %s"), Indent, *PackageData->PackageName.ToString(),
					LexToString(PackageData->Reason), *PackageData->ReasonLines[0]));
			}
			else
			{
				OutLines.Add(FString::Printf(TEXT("%s%s, %s:"), Indent, *PackageData->PackageName.ToString(),
					LexToString(PackageData->Reason)));
				for (const FString& ReasonLine : PackageData->ReasonLines)
				{
					OutLines.Add(FString::Printf(TEXT("%s%s%s"), Indent, Indent, *ReasonLine));
				}
			}
		}
	}

	OutLines[0] = FString::Printf(TEXT("Total, %d"), NumTotalModified);
}

void FIncrementallyModifiedDiagnostics::CreateModifiedEditorPackageContent(const TMap<FTopLevelAssetPath, TArray<const FPackageData*>>& PackagesPerClass, TArray<FString>& OutLines) const
{
	int32 NumTotalModified = 0;

	OutLines.Reserve(PackageDatas.Num() + PackagesPerClass.Num() + 1);
	const TCHAR* Indent = TEXT("    ");

	// Reserve leading line for the total
	OutLines.Emplace();

	for (const TPair<FTopLevelAssetPath, TArray<const FPackageData*>>& Pair : PackagesPerClass)
	{
		int NumClassModified = 0;
		int32 ClassModifiedIndex = -1;
		for (const FPackageData* PackageData : Pair.Value)
		{
			if (PackageData->bSelfModified)
			{
				if (ClassModifiedIndex == -1)
				{
					ClassModifiedIndex = OutLines.Num();
					OutLines.Emplace();
				}
				OutLines.Add(FString::Printf(TEXT("%s%s"), Indent, *PackageData->PackageName.ToString()));
				++NumClassModified;
			}
		}
		if (ClassModifiedIndex != -1)
		{
			OutLines[ClassModifiedIndex] = FString::Printf(TEXT("%s, %d"), *Pair.Key.ToString(), NumClassModified);
			NumTotalModified += NumClassModified;
		}
	}

	OutLines[0] = FString::Printf(TEXT("Total, %d"), NumTotalModified);
}

} // namespace UE::Cook

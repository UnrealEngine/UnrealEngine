// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityClassMetaData.h"
#include "EntityMetaDataTestHooksPrivate.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/PackageReader.h"

#include "Editor.h"
#include "EntityMetaDataDump.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataCommandUtils.h"
#include "Read/EntityMetaDataResolve.h"
#include "LoadingRules/EntityMetaDataScanLoadingRules.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "Compose/EntityMetaDataCompose.h"
#include "Compose/EntityMetaDataComposePrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityClassMetaData)

namespace UE::EntityMetaData::Private
{
	static void DumpClass(const FEntityClassMetaData& ClassMetaData, FStringBuilderBase& Out)
	{
		Out << TEXT("## Class: ") << ClassMetaData.ClassPath.ToString() << TEXT('\n');
		Out << TEXT("## Parent class: ") << (ClassMetaData.ParentClassPath.IsNull() ? FString(TEXT("none")) : ClassMetaData.ParentClassPath.ToString())
			<< TEXT('\n');
		Out << TEXT("## Package: ") << ClassMetaData.PackageName << TEXT('\n');
		DumpStore(ClassMetaData.Templates, ClassMetaData.ClassPath.ToString(), Out);
		Out << TEXT('\n');
	}

	static void DumpClassMetaData(const TArray<FString>& Args)
	{
		UEntityClassMetaData* MetaData = UEntityClassMetaData::Get();
		if (!MetaData || Args.IsEmpty())
		{
			UE_LOGF(LogEntityMetaData, Display,
				"Usage: SceneGraph.EntityMetaData.DumpClass <ClassPath>|all [-log], e.g. /Game/Prefabs/MyPrefab.MyPrefab_C");
			return;
		}

		// The classes dumped are held across the dump: what would drop them waits
		const FMetaDataUseScope UseScope;
		TArray<const FEntityClassMetaData*> ClassesToDump;
		FString DumpName;
		if (Args[0] == TEXT("all"))
		{
			MetaData->ForEachCachedClass([&ClassesToDump](const FEntityClassMetaData& ClassMetaData)
			{
				ClassesToDump.Add(&ClassMetaData);
			});
			ClassesToDump.Sort([](const FEntityClassMetaData& A, const FEntityClassMetaData& B)
			{
				return A.ClassPath.ToString().Compare(B.ClassPath.ToString(), ESearchCase::CaseSensitive) < 0;
			});
			DumpName = TEXT("Classes");
		}
		else
		{
			const FTopLevelAssetPath ClassPath(Args[0]);
			if (const FEntityClassMetaData* ClassMetaData = MetaData->FindOrLoad(ClassPath))
			{
				ClassesToDump.Add(ClassMetaData);
			}
			else
			{
				UE_LOGF(LogEntityMetaData, Display, "No prefab metadata for class %ls", *ClassPath.ToString());
				return;
			}
			DumpName = ClassPath.GetAssetName().ToString();
		}

		TStringBuilder<4096> Text;
		Text.Appendf(TEXT("# Entity class metadata: %d classes\n\n"), ClassesToDump.Num());
		for (const FEntityClassMetaData* ClassMetaData : ClassesToDump)
		{
			DumpClass(*ClassMetaData, Text);
		}
		const FString Filename = WriteDumpFile(DumpName, Text);
		UE_LOGF(LogEntityMetaData, Display, "Entity class metadata of %d classes dumped to '%ls'",
			ClassesToDump.Num(), Filename.IsEmpty() ? TEXT("<failed to write>") : *UE::EntityMetaData::Private::MakePlatformFullPath(Filename));

		if (Args.Contains(TEXT("-log")))
		{
			for (const FEntityClassMetaData* ClassMetaData : ClassesToDump)
			{
				UE_LOGF(LogEntityMetaData, Display, "Class %ls in %ls, parent %ls",
					*ClassMetaData->ClassPath.ToString(), *ClassMetaData->PackageName.ToString(), *ClassMetaData->ParentClassPath.ToString());
				LogStore(ClassMetaData->Templates, TEXT("Templates"));
			}
		}
	}

	static FAutoConsoleCommand CmdDumpClassMetaData(
		TEXT("SceneGraph.EntityMetaData.DumpClass"),
		TEXT("Writes the metadata UEntityClassMetaData holds for a prefab class (read on demand), or for every class read so far with")
		TEXT(" 'all', to Saved/EntityMetaData: parent class, package, and the template entities with their metadata. -log also logs the trees."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&DumpClassMetaData)
	);
}

UEntityClassMetaData* UEntityClassMetaData::Get()
{
	if (GEditor)
	{
		return GEditor->GetEditorSubsystem<UEntityClassMetaData>();
	}

	return nullptr;
}

bool UEntityClassMetaData::ShouldCreateSubsystem(UObject* Outer) const
{
	return UE::EntityMetaData::IsEnabled() && Super::ShouldCreateSubsystem(Outer);
}

void UEntityClassMetaData::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// A saved or deleted prefab package is a changed file: forget what was read from the package. So is a package saved or deleted in a
	// prefab's folder, which holds the prefab's template entities saved in their own packages and the prefab's removal placeholders: the
	// prefab's scan read those packages too. The changes notified together are invalidated together (the deletions confirmed at a tick or a flush, or a save with the changes pending before
	// it); each package's save ends on its own, so a prefab saved with several of its packages is dropped once per package
	PackageWatcher.Start(
		[this](FName PackageName)
		{
			TArray<FName, TInlineAllocator<2>> Affected;
			FindCachedPackagesAffectedBy(PackageName, Affected);
			return !Affected.IsEmpty();
		},
		[this](const UE::EntityMetaData::FPackageChange& Change)
		{
			TArray<FName, TInlineAllocator<2>> Affected;
			FindCachedPackagesAffectedBy(Change.PackageName, Affected);
			PackagesToInvalidateAtEndOfChanges.Append(Affected);
		},
		[this]()
		{
			const TArray<FName> Packages = PackagesToInvalidateAtEndOfChanges.Array();
			PackagesToInvalidateAtEndOfChanges.Reset();
			InvalidatePackages(Packages);
		});

	// Replaced objects (Blueprint reinstancing, asset reload) are patched into the template records, and the classes whose records they
	// changed are dropped
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UEntityClassMetaData::OnObjectsReplaced);
	// Called once the caches of the Entity module made from the generated structs are reset: the worlds composing again on
	// OnClassesInvalidated, and their listeners, read none of those caches
	UE::EntityMetaData::Generated::SetGeneratedStructsInvalidatedHandler([WeakThis = TWeakObjectPtr<UEntityClassMetaData>(this)]()
	{
		if (UEntityClassMetaData* This = WeakThis.Get())
		{
			This->DropAllClasses();
		}
	});

	// The template metadata does not keep the objects it references alive: the ones about to be destroyed become unresolved paths, and the
	// classes whose composed values lost one are read again on the next tick
	PostReachabilityAnalysisHandle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddUObject(this, &UEntityClassMetaData::OnPostReachabilityAnalysis);

	UE_LOGF(LogEntityMetaData, Verbose, "UEntityClassMetaData initialized");
}

void UEntityClassMetaData::Deinitialize()
{
	UE_LOGF(LogEntityMetaData, Verbose, "UEntityClassMetaData deinitialized");

	PackageWatcher.Stop();
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	ObjectsReplacedHandle.Reset();
	UE::EntityMetaData::Generated::SetGeneratedStructsInvalidatedHandler(nullptr);
	FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(PostReachabilityAnalysisHandle);
	PostReachabilityAnalysisHandle.Reset();
	FTSTicker::RemoveTicker(InvalidateTickHandle);
	InvalidateTickHandle.Reset();
	Reset();

	Super::Deinitialize();
}

void UEntityClassMetaData::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UEntityClassMetaData* This = static_cast<UEntityClassMetaData*>(InThis);
	for (TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : This->Classes)
	{
		if (Pair.Value)
		{
			Pair.Value->Templates.AddReferencedObjects(Collector, InThis);
		}
	}
}

void UEntityClassMetaData::FindCachedPackagesAffectedBy(FName InChangedPackageName, TArray<FName, TInlineAllocator<2>>& OutCachedPackages) const
{
	OutCachedPackages.Reset();
	if (InChangedPackageName.IsNone())
	{
		return;
	}
	if (CachedPackages.Contains(InChangedPackageName))
	{
		OutCachedPackages.Add(InChangedPackageName);
	}
	// A package below a prefab's folder: <Prefab>/<Entity>/<Child>, each folder level named after the package or entity that owns it. Every
	// cached package on the way up: another prefab can be saved at the path of one of these folders, and the nearest is then not the owner
	FString Folder = InChangedPackageName.ToString();
	int32 Separator = INDEX_NONE;
	while (Folder.FindLastChar(TEXT('/'), Separator) && Separator > 0)
	{
		Folder.LeftInline(Separator);
		const FName Owner(Folder);
		if (CachedPackages.Contains(Owner))
		{
			OutCachedPackages.Add(Owner);
		}
	}
}

bool UEntityClassMetaData::LeadsBackToClassBeingRead(const FTopLevelAssetPath& InClassPath, const FTopLevelAssetPath& InParentClassPath) const
{
	FTopLevelAssetPath Current = InParentClassPath;
	TSet<FTopLevelAssetPath, DefaultKeyFuncs<FTopLevelAssetPath>, TInlineSetAllocator<4>> Followed;
	while (!Current.IsNull())
	{
		if (Current == InClassPath || ClassesBeingRead.Contains(Current))
		{
			return true;
		}
		bool bAlreadyFollowed = false;
		Followed.Add(Current, &bAlreadyFollowed);
		const FTopLevelAssetPath* Redirected = RedirectedClasses.Find(Current);
		if (bAlreadyFollowed || Redirected == nullptr)
		{
			return false;
		}
		Current = *Redirected;
	}
	return false;
}

const UE::EntityMetaData::FEntityClassMetaData* UEntityClassMetaData::FindOrLoad(const FTopLevelAssetPath& ClassPath)
{
	// The cache and the classes being read are the game thread's, as every reader of entity metadata
	check(IsInGameThread());
	// The chain being read is held across the scan and the compose: what would drop classes waits
	const UE::EntityMetaData::FMetaDataUseScope UseScope;
	if (const FTopLevelAssetPath* Redirected = RedirectedClasses.Find(ClassPath))
	{
		// A cycle found once is answered from the cache, so it is warned about once
		if (RedirectCycleClasses.Contains(ClassPath))
		{
			return nullptr;
		}
		if (ClassesBeingRead.Contains(ClassPath))
		{
			UE_LOGF(LogEntityMetaData, Warning, "Class %ls is redirected to itself through a chain of redirectors", *ClassPath.ToString());
			RedirectCycleClasses.Add(ClassPath);
			return nullptr;
		}
		const FTopLevelAssetPath Destination = *Redirected;
		ClassesBeingRead.Add(ClassPath);
		const UE::EntityMetaData::FEntityClassMetaData* Found = FindOrLoad(Destination);
		ClassesBeingRead.Remove(ClassPath);
		return Found;
	}
	if (const TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>* Cached = Classes.Find(ClassPath))
	{
		return Cached->Get();
	}

	if (ClassesBeingRead.Contains(ClassPath))
	{
		// A prefab whose template tree instantiates the prefab itself (directly or through another prefab), or whose parent chain leads
		// back to the prefab; the chain is already being read. The warning is logged once the class's own read ends, which tells the two
		// cases apart
		ClassesRequestedWhileRead.Add(ClassPath);
		return nullptr;
	}

	// Cache hits are not traced: only reads, negatives included
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityClassMetaData::FindOrLoad);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(ClassPath.GetAssetName());

	const FName PackageName = ClassPath.GetPackageName();
	const FString PackageNameString = PackageName.ToString();
	FString Filename;
	if (ClassPath.IsNull() || FPackageName::IsScriptPackage(PackageNameString) || !FPackageName::DoesPackageExist(PackageNameString, &Filename))
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Class %ls has no prefab package on disk", *ClassPath.ToString());
		Classes.Add(ClassPath, nullptr);
		PackageStates.Add(ClassPath, UE::EntityMetaData::EEntityClassPackageState::NoPackageFile);
		CachedPackages.Add(PackageName);
		return nullptr;
	}

	TUniquePtr<UE::EntityMetaData::FEntityClassMetaData> ClassMetaData = MakeUnique<UE::EntityMetaData::FEntityClassMetaData>();
	ClassMetaData->ClassPath = ClassPath;
	ClassMetaData->PackageName = PackageName;
	// The scan reads the parent classes of this class through this cache: classes dropped meanwhile would leave this class composed against
	// freed classes (the use scope defers every drop; the generation check catches a drop that comes some other way)
	const uint32 GenerationAtRead = Generation;

	// The scan asks this provider for the parent class before reading the class default object, and for the class of every
	// nested prefab instance before reading that instance, so the whole chain is present when each entity's metadata is read
	ClassesBeingRead.Add(ClassPath);
	UE::EntityMetaData::FScanOptions Options;
	Options.bRootAtClassDefaultObjects = true;
	Options.ClassProvider = this;
	UE::EntityMetaData::FScanResult Result;
	const bool bScanned = UE::EntityMetaData::ScanPackageMetaData(Filename, PackageName, Options, ClassMetaData->Templates, &Result);
	const bool bHoldsClass = bScanned && ClassMetaData->Templates.NumRoots() > 0;

	// The parent class the package names, after the class redirects, as the linker follows them for the super import. The scan asked
	// for the path as saved; the redirected one is read now, before the class's own templates are composed, as the reading order requires
	FTopLevelAssetPath ParentClassPath = Result.ParentClassPath;
	bool bRedirectParentClass = bHoldsClass && !ParentClassPath.IsNull();
	if (bRedirectParentClass)
	{
		FTopLevelAssetPath RedirectedParentClassPath;
		UE::EntityMetaData::Generated::FindClassFollowingRedirects(ParentClassPath, RedirectedParentClassPath);
		if (!RedirectedParentClassPath.IsNull() && RedirectedParentClassPath != ParentClassPath)
		{
			ParentClassPath = RedirectedParentClassPath;
			FindOrLoad(ParentClassPath);
		}
	}
	ClassesBeingRead.Remove(ClassPath);

	// The class was requested again while being read: through its parent chain when the parent leads back to the class, otherwise through
	// its template tree
	const bool bRequestedWhileRead = ClassesRequestedWhileRead.Remove(ClassPath) > 0;
	bool bParentClassCycle = bHoldsClass && LeadsBackToClassBeingRead(ClassPath, ParentClassPath);
	if (bRequestedWhileRead && !bParentClassCycle)
	{
		UE_LOGF(LogEntityMetaData, Warning, "Class %ls references itself through its template tree or parent chain", *ClassPath.ToString());
	}

	// A prefab renamed or moved leaves a redirector under the old name, which loading follows to the class's new path
	// (HierarchyLoadingRules::FindPrefabRedirectorDestination)
	FTopLevelAssetPath Destination;
	if (UE::EntityMetaData::HierarchyLoadingRules::FindPrefabRedirectorDestination(Filename, ClassPath, bScanned && ClassMetaData->Templates.NumRoots() == 0, Destination))
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Class %ls was renamed or moved to %ls", *ClassPath.ToString(), *Destination.ToString());
		RedirectedClasses.Add(ClassPath, Destination);
		CachedPackages.Add(PackageName);
		return FindOrLoad(ClassPath);
	}

	if (!bScanned || ClassMetaData->Templates.NumRoots() == 0)
	{
		// Logged once per class: the null answer is cached until the class is forgotten
		if (bScanned)
		{
			UE_LOGF(LogEntityMetaData, Verbose, "Package '%ls' holds no class default object, %ls is not a prefab class",
				*PackageNameString, *ClassPath.ToString());
		}
		else
		{
			UE_LOGF(LogEntityMetaData, Warning, "Package '%ls' could not be read; the readers return Unavailable for the instances of %ls.", *PackageNameString, *ClassPath.ToString());
		}
		Classes.Add(ClassPath, nullptr);
		PackageStates.Add(ClassPath, bScanned ? UE::EntityMetaData::EEntityClassPackageState::NoClassDefaultObject : UE::EntityMetaData::EEntityClassPackageState::Unreadable);
		CachedPackages.Add(PackageName);
		return nullptr;
	}
	if (UE::EntityMetaData::HierarchyLoadingRules::IsLoadedWithoutCompileOnLoad(Result.RootPackageFlags))
	{
		UE_LOGF(LogEntityMetaData, Warning, "Prefab package '%ls' is cooked for editor: its class loads without the compile on load the metadata's prefab rules follow, so the readers return Unavailable for the instances of %ls.", *PackageNameString, *ClassPath.ToString());
		Classes.Add(ClassPath, nullptr);
		PackageStates.Add(ClassPath, UE::EntityMetaData::EEntityClassPackageState::CookedForEditor);
		CachedPackages.Add(PackageName);
		// Loading still needs its parent class, as for any class (HierarchyLoadingRules::DecideClassLoadResult walks it): kept, and the class
		// read again when the parent's package changes
		if (!ParentClassPath.IsNull())
		{
			CookedForEditorParentClasses.Add(ClassPath, ParentClassPath);
			DerivedClasses.Add(ParentClassPath, ClassPath);
		}
		return nullptr;
	}
	if (bParentClassCycle)
	{
		// The consolidation of a parent prefab into the class saved without the class (a redirector left in the parent's package that leads
		// back here), or files that name each other as parent: no chain can be built, and loading crashes on such a package
		UE_LOGF(LogEntityMetaData, Warning, "Class %ls derives from itself through %ls; the readers return Unavailable for its instances.", *ClassPath.ToString(), *ParentClassPath.ToString());
		Classes.Add(ClassPath, nullptr);
		PackageStates.Add(ClassPath, UE::EntityMetaData::EEntityClassPackageState::ParentChainCycle);
		CachedPackages.Add(PackageName);
		// Read again when the parent's package changes: a save of it may break the cycle
		DerivedClasses.Add(ParentClassPath, ClassPath);
		return nullptr;
	}
	ClassMetaData->ParentClassPath = ParentClassPath;
	ClassMetaData->PackageState = Result.bRootPackageHasEntityMetaData ? UE::EntityMetaData::EEntityClassPackageState::WithMetaData : UE::EntityMetaData::EEntityClassPackageState::WithoutMetaData;
	if (ClassMetaData->PackageState == UE::EntityMetaData::EEntityClassPackageState::WithoutMetaData)
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Prefab package '%ls' was saved without entity metadata; until it is saved again, instances of %ls cannot be read without loading them.", *PackageNameString, *ClassPath.ToString());
	}

	if (!IsGenerationUnchanged(GenerationAtRead, ClassPath, TEXT("read")))
	{
		// Not cached: read again on the next request
		return nullptr;
	}
	UE::EntityMetaData::FEntityClassMetaData* Stored = ClassMetaData.Get();
	Classes.Add(ClassPath, MoveTemp(ClassMetaData));
	ClassesByPackage.Add(PackageName, ClassPath);
	CachedPackages.Add(PackageName);
	// The templates may also come from external entity packages: saving or deleting one of them invalidates the class too
	Stored->Templates.ForEachEntity([this, Stored, &ClassPath](UE::EntityMetaData::FEntityMetaDataId Id)
	{
		const FName TemplatePackageName = Stored->Templates.GetPackageName(Id);
		ClassesByPackage.AddUnique(TemplatePackageName, ClassPath);
		CachedPackages.Add(TemplatePackageName);
	});
	if (!Stored->ParentClassPath.IsNull())
	{
		DerivedClasses.Add(Stored->ParentClassPath, ClassPath);
	}
	Stored->Templates.ForEachEntity([this, Stored, &ClassPath](UE::EntityMetaData::FEntityMetaDataId Id)
	{
		const FTopLevelAssetPath& EntityClass = Stored->Templates.GetClassPath(Id);
		if (!EntityClass.IsNull() && EntityClass != ClassPath)
		{
			ContainingClasses.AddUnique(EntityClass, ClassPath);
		}
	});

	// A derived prefab saves only what it changed, so the derived prefab's own entries hold overrides against its parent prefabs -- which
	// the reading order has already made present, composed (see FindOrLoad's declaration: what it returns has a composed template store).
	// Composed after the entry is in Classes, because composing asks for this class by path and would otherwise rescan the class.
	Stored->Templates.SetHoldsPrefabLevels(true);
	UE::EntityMetaData::Compose::ComposeDirtyEntities(this, Stored->Templates);
	if (!IsGenerationUnchanged(GenerationAtRead, ClassPath, TEXT("composed")))
	{
		// The entry may be gone with the drop
		return nullptr;
	}

	return Stored;
}

bool UEntityClassMetaData::IsGenerationUnchanged(uint32 InGenerationAtRead, const FTopLevelAssetPath& InClassPath, const TCHAR* InStep) const
{
	return ensureMsgf(Generation == InGenerationAtRead, TEXT("Class metadata dropped while %s was %s; it is read again on the next request"), *InClassPath.ToString(), InStep);
}

void UEntityClassMetaData::WalkClassChain(const FTopLevelAssetPath& InClassPath, TFunctionRef<bool(const FTopLevelAssetPath& Path, const UE::EntityMetaData::FEntityClassMetaData* Class)> InVisitor)
{
	check(IsInGameThread());
	// The visited classes are held across the visitor: what would drop classes waits
	const UE::EntityMetaData::FMetaDataUseScope UseScope;
	TSet<const UE::EntityMetaData::FEntityClassMetaData*, DefaultKeyFuncs<const UE::EntityMetaData::FEntityClassMetaData*>, TInlineSetAllocator<8>> Visited;
	FTopLevelAssetPath Current = InClassPath;
	while (!Current.IsNull())
	{
		const UE::EntityMetaData::FEntityClassMetaData* Class = FindOrLoad(Current);
		if (Class != nullptr)
		{
			bool bAlreadyVisited = false;
			Visited.Add(Class, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				UE_LOGF(LogEntityMetaData, Warning, "The class chain of %ls comes back to %ls; it is not followed further.", *InClassPath.ToString(), *Class->ClassPath.ToString());
				return;
			}
		}
		if (!InVisitor(Current, Class) || Class == nullptr)
		{
			return;
		}
		Current = Class->ParentClassPath;
	}
}

UE::EntityMetaData::EEntityClassPackageState UEntityClassMetaData::GetPackageState(const FTopLevelAssetPath& InClassPath)
{
	FindOrLoad(InClassPath);

	// Follows the redirectors FindOrLoad read to the class they end at. A chain of redirectors that comes back on itself ends at no class,
	// which FindOrLoad reports; the first package of such a chain holds a redirector and no class, so the class import fails as for any such
	// package.
	bool bRedirectCycle = false;
	const FTopLevelAssetPath Current = FollowReadRedirects(InClassPath, bRedirectCycle);
	if (bRedirectCycle)
	{
		return UE::EntityMetaData::EEntityClassPackageState::NoClassDefaultObject;
	}
	if (const TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>* Stored = Classes.Find(Current); Stored != nullptr && Stored->IsValid())
	{
		return (*Stored)->PackageState;
	}
	if (const UE::EntityMetaData::EEntityClassPackageState* State = PackageStates.Find(Current))
	{
		return *State;
	}

	// Only a class whose package is being read right now has no state yet: a prefab, by being read as one
	return UE::EntityMetaData::EEntityClassPackageState::WithMetaData;
}

FTopLevelAssetPath UEntityClassMetaData::GetCookedForEditorParentClass(const FTopLevelAssetPath& InClassPath) const
{
	bool bRedirectCycle = false;
	const FTopLevelAssetPath Resolved = FollowReadRedirects(InClassPath, bRedirectCycle);
	const FTopLevelAssetPath* Parent = bRedirectCycle ? nullptr : CookedForEditorParentClasses.Find(Resolved);
	return Parent != nullptr ? *Parent : FTopLevelAssetPath();
}

FTopLevelAssetPath UEntityClassMetaData::FollowReadRedirects(const FTopLevelAssetPath& InClassPath, bool& bOutCycle) const
{
	bOutCycle = false;
	FTopLevelAssetPath Current = InClassPath;
	TSet<FTopLevelAssetPath, DefaultKeyFuncs<FTopLevelAssetPath>, TInlineSetAllocator<4>> Followed;
	while (const FTopLevelAssetPath* Redirected = RedirectedClasses.Find(Current))
	{
		bool bAlreadyFollowed = false;
		Followed.Add(Current, &bAlreadyFollowed);
		if (bAlreadyFollowed)
		{
			bOutCycle = true;
			return InClassPath;
		}
		Current = *Redirected;
	}
	return Current;
}

void UEntityClassMetaData::EnsureClassMetaData(const FTopLevelAssetPath& ClassPath)
{
#if WITH_DEV_AUTOMATION_TESTS
	UE::EntityMetaData::Tests::Hooks::CallDuringClassRead(ClassPath);
#endif
	FindOrLoad(ClassPath);
}

const UE::EntityMetaData::FEntityClassMetaData* UEntityClassMetaData::Find(const FTopLevelAssetPath& ClassPath) const
{
	const TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>* Found = Classes.Find(ClassPath);
	return Found ? Found->Get() : nullptr;
}

void UEntityClassMetaData::ForEachCachedClass(TFunctionRef<void(const UE::EntityMetaData::FEntityClassMetaData& ClassMetaData)> Visitor) const
{
	for (const TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
	{
		if (Pair.Value)
		{
			Visitor(*Pair.Value);
		}
	}
}

void UEntityClassMetaData::InvalidatePackage(FName PackageName)
{
	InvalidatePackages(MakeArrayView(&PackageName, 1));
}

void UEntityClassMetaData::InvalidatePackages(TConstArrayView<FName> InPackageNames)
{
	check(IsInGameThread());
	if (InPackageNames.IsEmpty())
	{
		return;
	}
	if (UE::EntityMetaData::Generated::IsMetaDataInUse())
	{
		// Entity metadata is in use, so a read may still need the classes of these packages. They are dropped when the outermost use scope ends, together with every package invalidated until then.
		const bool bFirst = PackagesToInvalidateAtEndOfUseScope.IsEmpty();
		PackagesToInvalidateAtEndOfUseScope.Append(InPackageNames);
		if (bFirst)
		{
			UE_LOGF(LogEntityMetaData, Verbose, "Class metadata: invalidation of %d packages deferred until the metadata in use is released.", InPackageNames.Num());
			UE::EntityMetaData::Generated::DeferWhileMetaDataInUse([WeakThis = TWeakObjectPtr<UEntityClassMetaData>(this)]()
			{
				if (UEntityClassMetaData* This = WeakThis.Get())
				{
					const TArray<FName> Packages = This->PackagesToInvalidateAtEndOfUseScope.Array();
					This->PackagesToInvalidateAtEndOfUseScope.Reset();
					This->InvalidatePackages(Packages);
				}
			});
		}
		return;
	}

	// The classes dropped, in the order they are found, walked by index below to add their dependents; the set tells a class already listed.
	// What is read again follows the redirects of the next world compose or read, which syncs them first (SyncComposeInputs)
	TArray<FTopLevelAssetPath> Invalidated;
	TSet<FTopLevelAssetPath> InvalidatedSet;
	auto AddInvalidated = [&Invalidated, &InvalidatedSet](const FTopLevelAssetPath& InClassPath)
	{
		bool bAlreadyListed = false;
		InvalidatedSet.Add(InClassPath, &bAlreadyListed);
		if (!bAlreadyListed)
		{
			Invalidated.Add(InClassPath);
		}
	};
	for (const FName PackageName : InPackageNames)
	{
		TArray<FTopLevelAssetPath> OfPackage;
		ClassesByPackage.MultiFind(PackageName, OfPackage);
		for (const FTopLevelAssetPath& ClassPath : OfPackage)
		{
			AddInvalidated(ClassPath);
		}

		// RedirectedClasses: old path of a renamed or moved prefab -> its current path. A redirect read from this package (its old path is in
		// it) is forgotten: the changed file may hold another redirector, or a class again
		for (const TPair<FTopLevelAssetPath, FTopLevelAssetPath>& Pair : RedirectedClasses)
		{
			if (Pair.Key.GetPackageName() == PackageName)
			{
				AddInvalidated(Pair.Key);
			}
		}

		// Negatives cached for classes of this package (the package may have become a prefab package) go too
		for (const TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
		{
			if (!Pair.Value && Pair.Key.GetPackageName() == PackageName)
			{
				AddInvalidated(Pair.Key);
			}
		}
	}

	// A derived class's metadata builds on its parent's, and a containing class's on the classes its templates instance: the
	// whole cached subtree of each dropped class goes with the dropped class, through both links
	for (int32 Index = 0; Index < Invalidated.Num(); ++Index)
	{
		TArray<FTopLevelAssetPath> Dependents;
		DerivedClasses.MultiFind(Invalidated[Index], Dependents);
		ContainingClasses.MultiFind(Invalidated[Index], Dependents);
		// The redirects leading to the dropped class go too, by their old path: a class that still names the old path (a derived prefab
		// whose package names it as parent) is registered under it
		for (const TPair<FTopLevelAssetPath, FTopLevelAssetPath>& Pair : RedirectedClasses)
		{
			if (Pair.Value == Invalidated[Index])
			{
				Dependents.Add(Pair.Key);
			}
		}
		for (const FTopLevelAssetPath& Dependent : Dependents)
		{
			AddInvalidated(Dependent);
		}
	}

	if (!Invalidated.IsEmpty())
	{
		++Generation;
	}
	for (const FTopLevelAssetPath& ClassPath : Invalidated)
	{
		if (const TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>* Found = Classes.Find(ClassPath); Found && *Found)
		{
			DerivedClasses.RemoveSingle((*Found)->ParentClassPath, ClassPath);
			// Listed under its own package and under each package its templates were read from (FindOrLoad)
			const UE::EntityMetaData::FEntityClassMetaData& Class = **Found;
			ClassesByPackage.RemoveSingle(Class.PackageName, ClassPath);
			Class.Templates.ForEachEntity([this, &Class, &ClassPath](UE::EntityMetaData::FEntityMetaDataId Id)
			{
				ClassesByPackage.RemoveSingle(Class.Templates.GetPackageName(Id), ClassPath);
			});
		}
		else if (const FTopLevelAssetPath* CookedParent = CookedForEditorParentClasses.Find(ClassPath))
		{
			// A class cooked for editor is registered in DerivedClasses under its parent class (FindOrLoad)
			DerivedClasses.RemoveSingle(*CookedParent, ClassPath);
		}
		else if (const UE::EntityMetaData::EEntityClassPackageState* State = PackageStates.Find(ClassPath); State && *State == UE::EntityMetaData::EEntityClassPackageState::ParentChainCycle)
		{
			// A class in a parent cycle is registered in DerivedClasses under its parent class, to be read again when the parent's package changes
			for (auto It = DerivedClasses.CreateIterator(); It; ++It)
			{
				if (It.Value() == ClassPath)
				{
					It.RemoveCurrent();
				}
			}
		}
		DerivedClasses.Remove(ClassPath);
		// Remove takes the pairs keyed by the dropped class (the classes containing it); the loop takes the pairs whose value is the dropped
		// class (the classes it contains), which no key finds
		ContainingClasses.Remove(ClassPath);
		for (auto It = ContainingClasses.CreateIterator(); It; ++It)
		{
			if (It.Value() == ClassPath)
			{
				It.RemoveCurrent();
			}
		}
		Classes.Remove(ClassPath);
		PackageStates.Remove(ClassPath);
		CookedForEditorParentClasses.Remove(ClassPath);
		RedirectedClasses.Remove(ClassPath);
		RedirectCycleClasses.Remove(ClassPath);
	}
	for (const FName PackageName : InPackageNames)
	{
		CachedPackages.Remove(PackageName);
	}

	if (!Invalidated.IsEmpty())
	{
		ClassesInvalidatedEvent.Broadcast(Invalidated);
	}
}

void UEntityClassMetaData::OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap)
{
	// Patched at once, as the replaced objects may go at the next collection. A cached template store is composed once, when its class is
	// read, so the classes whose records the replacement changed are dropped (InvalidatePackages, deferred while the metadata is in use):
	// read again on the next request, and their instances composed again through OnClassesInvalidated
	TSet<FName> Packages;
	for (TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
	{
		if (Pair.Value)
		{
			UE::EntityMetaData::FEntityMetaDataChanges Changes;
			Pair.Value->Templates.ReplaceObjectReferences(ReplacementMap, &Changes);
			if (!Changes.IsEmpty())
			{
				Packages.Add(Pair.Value->PackageName);
			}
		}
	}
	InvalidatePackages(Packages.Array());
}

void UEntityClassMetaData::DropAllClasses()
{
	TArray<FTopLevelAssetPath> Dropped;
	Classes.GetKeys(Dropped);
	// The old paths of renamed or moved prefabs are listed too, as InvalidatePackages lists them: an instance whose package still names an
	// old path is found by that path only (Read::FindInstancesOfClasses), and composing it again reads the redirect again, so that a later
	// save of the prefab reaches it. A redirected path is never a key of Classes (FindOrLoad follows the redirect before caching anything
	// under it), so nothing is listed twice
	for (const TPair<FTopLevelAssetPath, FTopLevelAssetPath>& Pair : RedirectedClasses)
	{
		Dropped.Add(Pair.Key);
	}
	Reset();
	ClassesInvalidatedEvent.Broadcast(Dropped);
}

void UEntityClassMetaData::OnPostReachabilityAnalysis()
{
	// Cleared now, as the objects are about to be destroyed. A class whose composed values lost an object is dropped and read again, on the
	// next tick only: this runs inside the garbage collection, where the drop's broadcast would make the worlds compose and read files
	TArray<FName> Stale;
	for (TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
	{
		if (Pair.Value)
		{
			TArray<UE::EntityMetaData::FEntityMetaDataId> ComposeStale;
			Pair.Value->Templates.ReleaseUnreachableReferences(&ComposeStale);
			if (!ComposeStale.IsEmpty())
			{
				Stale.Add(Pair.Value->PackageName);
			}
		}
	}
	InvalidatePackagesOnNextTick(Stale);
}

void UEntityClassMetaData::InvalidatePackagesOnNextTick(TConstArrayView<FName> InPackageNames)
{
	PackagesToInvalidateOnNextTick.Append(InPackageNames);
	if (PackagesToInvalidateOnNextTick.IsEmpty() || InvalidateTickHandle.IsValid())
	{
		return;
	}
	// Only adds a core ticker, which the garbage collector allows: no object is made, no file read, nothing broadcast
	InvalidateTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis = TWeakObjectPtr<UEntityClassMetaData>(this)](float InDeltaTime)
	{
		if (UEntityClassMetaData* This = WeakThis.Get())
		{
			// The handle is dropped first: returning false removes the ticker, and what is asked for again adds a new one
			This->InvalidateTickHandle.Reset();
			const TArray<FName> Packages = This->PackagesToInvalidateOnNextTick.Array();
			This->PackagesToInvalidateOnNextTick.Reset();
			This->InvalidatePackages(Packages);
		}
		return false;
	}));
}

uint32 UEntityClassMetaData::SyncComposeInputs()
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityClassMetaData::SyncComposeInputs);
	// @todo_sg_metadata skip the refresh when no redirect changed, with a revision counter in FCoreRedirects that counts the property and
	// class redirects only (a failed load adds known-missing entries through the same AddRedirectList); decide with the measured cost
#if WITH_DEV_AUTOMATION_TESTS
	++UE::EntityMetaData::Tests::Hooks::GetWorkCounts().NumComposeInputsRefreshes;
#endif
	// Refreshed by hand: the engine sends no notification when a redirect is added or removed (e.g. by a plugin mounted while editing)
	UE::EntityMetaData::Generated::RefreshMirroredPropertyRedirects();
	const uint32 CurrentHash = UE::EntityMetaData::Compose::Private::GetComposeInputsHash();
	// Each template store keeps the hash it was composed under, compared on every sync, even when the hash is the one of the last sync: a
	// class read outside a sync is composed under the inputs of that moment, which can change back before the next sync. A class read under
	// the current inputs is kept
	const bool bComposedUnderOtherInputs = Algo::AnyOf(Classes, [CurrentHash](const TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair) { return Pair.Value && Pair.Value->Templates.GetComposeInputsHash() != CurrentHash; });
	if (!bComposedUnderOtherInputs)
	{
		return CurrentHash;
	}
	// Dropping the classes frees what a reader may hold: kept when synced from inside a read, and dropped by the next sync outside it
	if (!ensureMsgf(!UE::EntityMetaData::Generated::IsMetaDataInUse(), TEXT("UEntityClassMetaData::SyncComposeInputs while entity metadata is in use: the cached classes are kept until the next sync")))
	{
		return CurrentHash;
	}
	UE_LOGF(LogEntityMetaData, Verbose, "Class metadata: what composing reads outside the stores changed: %d cached classes dropped", Classes.Num());
	DropAllClasses();
	return CurrentHash;
}

void UEntityClassMetaData::Reset()
{
	// Called by the generated-structs handler, which runs deferred (InvalidateGeneratedStructs), by SyncComposeInputs and on Deinitialize:
	// never while classes are read
	ensureMsgf(!UE::EntityMetaData::Generated::IsMetaDataInUse(), TEXT("UEntityClassMetaData::Reset while entity metadata is in use"));
	++Generation;
	Classes.Reset();
	PackageStates.Reset();
	CookedForEditorParentClasses.Reset();
	ClassesByPackage.Reset();
	RedirectedClasses.Reset();
	RedirectCycleClasses.Reset();
	DerivedClasses.Reset();
	ContainingClasses.Reset();
	CachedPackages.Reset();
	ClassesRequestedWhileRead.Reset();
	PackagesToInvalidateAtEndOfChanges.Reset();
	PackagesToInvalidateAtEndOfUseScope.Reset();
	PackagesToInvalidateOnNextTick.Reset();
}

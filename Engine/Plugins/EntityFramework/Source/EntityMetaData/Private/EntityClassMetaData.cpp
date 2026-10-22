// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityClassMetaData.h"

#include "Editor.h"
#include "EntityMetaDataDump.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageScan.h"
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
			ClassesToDump.Num(), Filename.IsEmpty() ? TEXT("<failed to write>") : *Filename);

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

	// A saved or deleted prefab package is a changed file: forget what was read from it
	PackageWatcher.Start(
		[this](FName PackageName)
		{
			return CachedPackages.Contains(PackageName);
		},
		[this](TConstArrayView<UE::EntityMetaData::FPackageChange> Changes)
		{
			for (const UE::EntityMetaData::FPackageChange& Change : Changes)
			{
				InvalidatePackage(Change.PackageName);
			}
		});

	// Replaced objects (Blueprint reinstancing, asset reload) must not be left referenced by the template metadata
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UEntityClassMetaData::OnObjectsReplaced);

	// The template metadata does not keep the objects it references alive: the ones about to be destroyed become unresolved paths
	PostReachabilityAnalysisHandle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddUObject(this, &UEntityClassMetaData::OnPostReachabilityAnalysis);

	UE_LOGF(LogEntityMetaData, Verbose, "UEntityClassMetaData initialized");
}

void UEntityClassMetaData::Deinitialize()
{
	UE_LOGF(LogEntityMetaData, Verbose, "UEntityClassMetaData deinitialized");

	PackageWatcher.Stop();
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	ObjectsReplacedHandle.Reset();
	FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(PostReachabilityAnalysisHandle);
	PostReachabilityAnalysisHandle.Reset();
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

const UE::EntityMetaData::FEntityClassMetaData* UEntityClassMetaData::FindOrLoad(const FTopLevelAssetPath& ClassPath)
{
	if (const TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>* Cached = Classes.Find(ClassPath))
	{
		return Cached->Get();
	}

	if (ClassesBeingRead.Contains(ClassPath))
	{
		// A prefab whose template tree instantiates itself (directly or through another prefab); the chain is already being read
		UE_LOGF(LogEntityMetaData, Warning, "Class %ls references itself through its template tree or parent chain", *ClassPath.ToString());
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
		CachedPackages.Add(PackageName);
		return nullptr;
	}

	TUniquePtr<UE::EntityMetaData::FEntityClassMetaData> ClassMetaData = MakeUnique<UE::EntityMetaData::FEntityClassMetaData>();
	ClassMetaData->ClassPath = ClassPath;
	ClassMetaData->PackageName = PackageName;

	// The scan asks this provider for the parent class before reading the class default object, and for the class of every
	// nested prefab instance before reading that instance, so the whole chain is present when each entity's metadata is read
	ClassesBeingRead.Add(ClassPath);
	UE::EntityMetaData::FScanOptions Options;
	Options.bRootAtClassDefaultObjects = true;
	Options.ClassProvider = this;
	UE::EntityMetaData::FScanResult Result;
	const bool bScanned = UE::EntityMetaData::ScanPackageMetaData(Filename, PackageName, Options, ClassMetaData->Templates, &Result);
	ClassesBeingRead.Remove(ClassPath);

	if (!bScanned || ClassMetaData->Templates.NumRoots() == 0)
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Package '%ls' holds no class default object, %ls is not a prefab class",
			*PackageNameString, *ClassPath.ToString());
		Classes.Add(ClassPath, nullptr);
		CachedPackages.Add(PackageName);
		return nullptr;
	}
	ClassMetaData->ParentClassPath = Result.ParentClassPath;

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
	return Stored;
}

void UEntityClassMetaData::EnsureClassMetaData(const FTopLevelAssetPath& ClassPath)
{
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
	TArray<FTopLevelAssetPath> Invalidated;
	ClassesByPackage.MultiFind(PackageName, Invalidated);

	// Negatives cached for classes of this package (it may have become a prefab package) go too
	for (const TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
	{
		if (!Pair.Value && Pair.Key.GetPackageName() == PackageName)
		{
			Invalidated.AddUnique(Pair.Key);
		}
	}

	// A derived class's metadata builds on its parent's: the whole cached subtree of each dropped class goes with it
	for (int32 Index = 0; Index < Invalidated.Num(); ++Index)
	{
		TArray<FTopLevelAssetPath> Derived;
		DerivedClasses.MultiFind(Invalidated[Index], Derived);
		for (const FTopLevelAssetPath& DerivedClass : Derived)
		{
			Invalidated.AddUnique(DerivedClass);
		}
	}

	for (const FTopLevelAssetPath& ClassPath : Invalidated)
	{
		if (const TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>* Found = Classes.Find(ClassPath); Found && *Found)
		{
			DerivedClasses.RemoveSingle((*Found)->ParentClassPath, ClassPath);
			for (auto It = ClassesByPackage.CreateIterator(); It; ++It)
			{
				if (It.Value() == ClassPath)
				{
					It.RemoveCurrent();
				}
			}
		}
		DerivedClasses.Remove(ClassPath);
		Classes.Remove(ClassPath);
	}
	CachedPackages.Remove(PackageName);

	if (!Invalidated.IsEmpty())
	{
		ClassesInvalidatedEvent.Broadcast(Invalidated);
	}
}

void UEntityClassMetaData::OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap)
{
	for (TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
	{
		if (Pair.Value)
		{
			Pair.Value->Templates.ReplaceObjectReferences(ReplacementMap);
		}
	}
}

void UEntityClassMetaData::OnPostReachabilityAnalysis()
{
	for (TPair<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>>& Pair : Classes)
	{
		if (Pair.Value)
		{
			Pair.Value->Templates.ReleaseUnreachableReferences();
		}
	}
}

void UEntityClassMetaData::Reset()
{
	Classes.Reset();
	ClassesByPackage.Reset();
	DerivedClasses.Reset();
	CachedPackages.Reset();
}
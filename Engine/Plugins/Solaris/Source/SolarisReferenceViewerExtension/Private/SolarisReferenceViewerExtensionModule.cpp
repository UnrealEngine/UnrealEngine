// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetManagerEditorModule.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetIdentifier.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/VersePath.h"
#include "Engine/Blueprint.h"
#include "Templates/Function.h"
#include "HAL/IConsoleManager.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "ULangUEUtils.h"
#include "uLang/Semantics/VersePathUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"
#include "Logging/LogMacros.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogSolarisReferenceViewerExtension, Log, All);

namespace UE::SolarisReferenceViewerExtension::Private
{
	static bool bEnableSolarisReferenceViewerExtension = false;
	static FAutoConsoleVariableRef CVarEnableSolarisReferenceViewerExtension(
		TEXT("SolarisReferenceViewerExtension.enable"),
		bEnableSolarisReferenceViewerExtension,
		TEXT("When true, the Solaris Reference Viewer extension contributes Verse component ")
		TEXT("dependencies (component nodes + their Solaris-resolved assets). Default off."),
		ECVF_Default);

	static const UE::AssetRegistry::EDependencyProperty HardGameProperties =
		UE::AssetRegistry::EDependencyProperty::Hard |
		UE::AssetRegistry::EDependencyProperty::Game;

	// Duck-types a UVerseAssetPtr holder by its `AssetForEditor` / `AssetPathName` properties rather than
	// linking VerseAssets.
	static void ReadHeldAssetPackages(const UObject* Owner, const UClass* OwnerClass, TArray<FName>& OutPackages)
	{
		for (TFieldIterator<FObjectProperty> It(OwnerClass); It; ++It)
		{
			const FObjectProperty* ObjProp = *It;
			const UObject* Value = ObjProp->GetObjectPropertyValue(ObjProp->ContainerPtrToValuePtr<void>(Owner));
			if (!Value)
			{
				continue;
			}
			const UClass* ValueClass = Value->GetClass();

			FSoftObjectPath AssetPath;
			if (const FSoftObjectProperty* SoftProp = FindFProperty<FSoftObjectProperty>(ValueClass, TEXT("AssetForEditor")))
			{
				AssetPath = SoftProp->GetPropertyValue_InContainer(Value).ToSoftObjectPath();
			}
			if (AssetPath.IsNull())
			{
				if (const FNameProperty* NameProp = FindFProperty<FNameProperty>(ValueClass, TEXT("AssetPathName")))
				{
					AssetPath = FSoftObjectPath(NameProp->GetPropertyValue_InContainer(Value).ToString());
				}
			}
			if (AssetPath.IsNull())
			{
				continue;
			}

			const FName PackageName = AssetPath.GetLongPackageFName();
			if (!PackageName.IsNone())
			{
				OutPackages.AddUnique(PackageName);
			}
		}
	}

	// Duck-types the `Components` array by name to avoid coupling to EntityFramework's UBaseEntity.
	static void ForEachPrefabComponentClass(UPackage* Package, TFunctionRef<void(const UClass*)> Visitor)
	{
		UBlueprint* Blueprint = nullptr;
		ForEachObjectWithOuter(Package,
			[&Blueprint](UObject* Obj)
			{
				if (!Blueprint)
				{
					Blueprint = Cast<UBlueprint>(Obj);
				}
			},
			EGetObjectsFlags::None);

		if (!Blueprint || !Blueprint->GeneratedClass)
		{
			return;
		}

		UObject* CDO = Blueprint->GeneratedClass->GetDefaultObject(/*bCreateIfNeeded=*/false);
		if (!CDO)
		{
			return;
		}

		FArrayProperty* CompsProp = FindFProperty<FArrayProperty>(CDO->GetClass(), TEXT("Components"));
		if (!CompsProp)
		{
			return;
		}
		FObjectPropertyBase* InnerObjProp = CastField<FObjectPropertyBase>(CompsProp->Inner);
		if (!InnerObjProp)
		{
			return;
		}

		FScriptArrayHelper Helper(CompsProp, CompsProp->ContainerPtrToValuePtr<void>(CDO));
		TSet<const UClass*> Seen;
		for (int32 i = 0; i < Helper.Num(); ++i)
		{
			UObject* CompInstance = InnerObjProp->GetObjectPropertyValue(Helper.GetRawPtr(i));
			if (!CompInstance)
			{
				continue;
			}
			const UClass* CompClass = CompInstance->GetClass();
			if (!CompClass)
			{
				continue;
			}
			bool bAlreadySeen = false;
			Seen.Add(CompClass, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				Visitor(CompClass);
			}
		}
	}

	static void EmitPrefabComponentClasses(
		UPackage* Package,
		TArray<FAssetDependency>& InOutDeps)
	{
		const int32 NumDepsBefore = InOutDeps.Num();
		ForEachPrefabComponentClass(Package,
			[&InOutDeps](const UClass* CompClass)
			{
				const UPackage* CompPkg = CompClass->GetOutermost();
				if (!CompPkg)
				{
					return;
				}

				FAssetIdentifier ClassId;
				ClassId.PackageName = CompPkg->GetFName();
				ClassId.ObjectName = CompClass->GetFName();

				FAssetDependency& Out = InOutDeps.AddDefaulted_GetRef();
				Out.AssetId = ClassId;
				Out.Category = UE::AssetRegistry::EDependencyCategory::Package;
				Out.Properties = HardGameProperties;

				UE_LOGF(LogSolarisReferenceViewerExtension, Verbose,
					"  + component class dep: %ls (class=%ls)",
					*ClassId.ToString(), *CompClass->GetPathName());
			});

		// The class nodes replace the AR's package nodes of the Verse packages the prefab imports from. A prefab that
		// gave no class node keeps them, so that it still shows something.
		if (InOutDeps.Num() > NumDepsBefore)
		{
			InOutDeps.RemoveAll([](const FAssetDependency& Dep)
				{
					return Dep.AssetId.ObjectName.IsNone() && !Dep.AssetId.IsValue()
						&& FPackageName::IsVersePackage(Dep.AssetId.PackageName.ToString());
				});
		}
	}

	static void EmitVerseClassAssetRefs(
		const FResolveExtraDependenciesArgs& Args,
		TArray<FAssetDependency>& InOutDeps)
	{
		const FString FullPath = Args.AssetId.PackageName.ToString() + TEXT(".") + Args.AssetId.ObjectName.ToString();
		const UClass* VerseClass = FindObject<UClass>(nullptr, *FullPath);
		if (!VerseClass)
		{
			return;
		}

		// Union two complementary sources so nothing is missed: the CDO's held assets (UVerseAssetPtr fields --
		// catches auto-generated asset-wrapper components whose mesh/material the DAG doesn't record, including
		// /_Verse/VNI wrappers) and the compiled DAG.
		TSet<FName> AssetPackages;
		if (const UObject* CDO = VerseClass->GetDefaultObject(/*bCreateIfNeeded=*/false))
		{
			TArray<FName> Held;
			ReadHeldAssetPackages(CDO, VerseClass, Held);
			AssetPackages.Append(Held);
		}
		TSet<FName> DagPackages;
		ISolarisModule::Get().GetRuntime()->GetVerseClassAssetDependencies(VerseClass, DagPackages);
		AssetPackages.Append(DagPackages);

		for (const FName AssetPackage : AssetPackages)
		{
			if (AssetPackage.IsNone() || AssetPackage == Args.AssetId.PackageName)
			{
				continue;
			}
			FAssetIdentifier Id;
			Id.PackageName = AssetPackage;

			FAssetDependency& Out = InOutDeps.AddDefaulted_GetRef();
			Out.AssetId = Id;
			Out.Category = UE::AssetRegistry::EDependencyCategory::Package;
			Out.Properties = HardGameProperties;
		}
	}

	static void EmitVerseReferencersOfAsset(
		const FResolveExtraDependenciesArgs& Args,
		TArray<FAssetDependency>& InOutDeps)
	{
		TArray<TPair<FName, uLang::CUTF8String>> Referencers;
		if (!ISolarisModule::Get().GetRuntime()->GetVerseClassesReferencingAsset(Args.AssetId.PackageName, Referencers))
		{
			return;
		}

		TSet<const UClass*> Seen;
		for (const TPair<FName, uLang::CUTF8String>& Ref : Referencers)
		{
			const FString AstPackageName = Ref.Key.ToString();
			const FString UPackagePath = FString(Verse::Names::GetUPackagePath(FStringView(AstPackageName)));
			const FString ClassRelativePath = FULangConversionUtils::ULangStrToFString(
				uLang::VersePathUtils::ReplaceSeparators(Ref.Value.ToStringView(), '.', '/'));

			UPackage* VersePackage = FindPackage(nullptr, *UPackagePath);
			if (!VersePackage)
			{
				continue;
			}

			const UClass* VerseClass = nullptr;
			ForEachObjectWithOuter(VersePackage,
				[&VerseClass, &ClassRelativePath](UObject* Obj)
				{
					if (VerseClass)
					{
						return;
					}
					const UVerseClass* Candidate = Cast<UVerseClass>(Obj);
					if (Candidate &&
						Candidate->PackageRelativeVersePath.Equals(ClassRelativePath, ESearchCase::CaseSensitive))
					{
						VerseClass = Candidate;
					}
				},
				EGetObjectsFlags::IncludeNestedObjects);

			if (!VerseClass)
			{
				continue;
			}
			bool bAlreadySeen = false;
			Seen.Add(VerseClass, &bAlreadySeen);
			if (bAlreadySeen)
			{
				continue;
			}

			FAssetIdentifier Id;
			Id.PackageName = VerseClass->GetOutermost()->GetFName();
			Id.ObjectName = VerseClass->GetFName();

			FAssetDependency& Out = InOutDeps.AddDefaulted_GetRef();
			Out.AssetId = Id;
			Out.Category = UE::AssetRegistry::EDependencyCategory::Package;
			Out.Properties = HardGameProperties;
		}
	}

	// No reverse index exists (the wrapper package is PKG_RuntimeGenerated, so the AR has no prefab->component
	// edge), so scan prefabs. Scoped to the component's own mount to bound cost -- prefabs in other mounts are
	// not found.
	static void EmitPrefabsContainingComponentClass(
		const FResolveExtraDependenciesArgs& Args,
		TArray<FAssetDependency>& InOutDeps)
	{
		const FString FullPath = Args.AssetId.PackageName.ToString() + TEXT(".") + Args.AssetId.ObjectName.ToString();
		const UClass* ComponentClass = FindObject<UClass>(nullptr, *FullPath);
		if (!ComponentClass)
		{
			return;
		}

		const FName MountPoint = FPackageName::GetPackageMountPoint(Args.AssetId.PackageName.ToString());
		if (MountPoint.IsNone())
		{
			return;
		}
		const FString MountRoot = FString(TEXT("/")) + MountPoint.ToString();

		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!AssetRegistry)
		{
			return;
		}

		FARFilter Filter;
		Filter.PackagePaths.Add(FName(*MountRoot));
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;

		// GetAssets only returns already-scanned paths; force the (narrow) mount now so referencers are complete
		// even if the viewer is opened before the AssetRegistry's initial scan finishes.
		AssetRegistry->ScanPathsSynchronous({ MountRoot });

		TArray<FAssetData> Candidates;
		AssetRegistry->GetAssets(Filter, Candidates);

		TSet<FName> SeenPrefabs;
		int32 NumScanned = 0;
		for (const FAssetData& Candidate : Candidates)
		{
			// Brute force: with no reverse index we LOAD each candidate to read its Components -- the perf cost
			// the reference viewer pays in large projects (bounded here only by the mount scope). Better would be
			// a cached global index (component class -> prefabs), or making the Verse component dep AR-scannable
			// so the registry answers referencers natively -- either removes these per-query loads.
			const UObject* Asset = Candidate.GetAsset();
			UPackage* PrefabPackage = Asset ? Asset->GetPackage() : nullptr;
			if (!PrefabPackage)
			{
				continue;
			}
			++NumScanned;

			bool bContains = false;
			ForEachPrefabComponentClass(PrefabPackage,
				[&bContains, ComponentClass](const UClass* CompClass)
				{
					if (CompClass == ComponentClass)
					{
						bContains = true;
					}
				});
			if (!bContains)
			{
				continue;
			}

			bool bAlreadySeen = false;
			SeenPrefabs.Add(Candidate.PackageName, &bAlreadySeen);
			if (bAlreadySeen)
			{
				continue;
			}

			FAssetIdentifier Id;
			Id.PackageName = Candidate.PackageName;

			FAssetDependency& Out = InOutDeps.AddDefaulted_GetRef();
			Out.AssetId = Id;
			Out.Category = UE::AssetRegistry::EDependencyCategory::Package;
			Out.Properties = HardGameProperties;
		}

		UE_LOGF(LogSolarisReferenceViewerExtension, Log,
			"Reverse component-class scan: class=%ls scope=%ls scanned=%d prefab(s), emitted=%d referencer(s). "
			"Prefabs outside %ls are not searched.",
			*ComponentClass->GetPathName(), *MountRoot, NumScanned, SeenPrefabs.Num(), *MountRoot);
	}

	static void HandleResolveExtraDependencies(
		const FResolveExtraDependenciesArgs& Args,
		TArray<FAssetDependency>& InOutDeps)
	{
		if (!bEnableSolarisReferenceViewerExtension)
		{
			return;
		}

		// Value / searchable-name identifiers aren't packages.
		if (Args.AssetId.IsValue() || Args.AssetId.PackageName.IsNone())
		{
			return;
		}

		if (Args.bReferencers)
		{
			if (Args.AssetId.ObjectName.IsNone())
			{
				EmitVerseReferencersOfAsset(Args, InOutDeps);
			}
			else if (FPackageName::IsVersePackage(Args.AssetId.PackageName.ToString()))
			{
				// Any Verse component class (asset wrapper in /_Verse/Assets OR behavioral in /_Verse):
				// its referencers are the prefabs that hold it as a component.
				EmitPrefabsContainingComponentClass(Args, InOutDeps);
			}
		}
		else if (!Args.AssetId.ObjectName.IsNone())
		{
			EmitVerseClassAssetRefs(Args, InOutDeps);
		}
		else
		{
			UPackage* Package = FindPackage(nullptr, *Args.AssetId.PackageName.ToString());
			if (Package && !Package->HasAnyPackageFlags(PKG_RuntimeGenerated))
			{
				EmitPrefabComponentClasses(Package, InOutDeps);
			}
		}
	}
}

class FSolarisReferenceViewerExtensionModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (IAssetManagerEditorModule::IsAvailable())
		{
			DelegateHandle = IAssetManagerEditorModule::Get().OnResolveExtraDependencies().AddStatic(
				&UE::SolarisReferenceViewerExtension::Private::HandleResolveExtraDependencies);
		}
	}

	virtual void ShutdownModule() override
	{
		if (DelegateHandle.IsValid() && IAssetManagerEditorModule::IsAvailable())
		{
			IAssetManagerEditorModule::Get().OnResolveExtraDependencies().Remove(DelegateHandle);
		}
		DelegateHandle.Reset();
	}

private:
	FDelegateHandle DelegateHandle;
};

IMPLEMENT_MODULE(FSolarisReferenceViewerExtensionModule, SolarisReferenceViewerExtension);

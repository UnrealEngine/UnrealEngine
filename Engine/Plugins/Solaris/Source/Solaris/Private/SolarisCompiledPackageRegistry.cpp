// Copyright Epic Games, Inc. All Rights Reserved.

#include "SolarisCompiledPackageRegistry.h"
#include "SolarisCVars.h"
#include "SolarisRuntime.h"
#include "UObject/MetaData.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseDigest.h"

#if WITH_ENGINE
#include "GameFeaturesSubsystem.h"
#endif // WITH_ENGINE

DEFINE_LOG_CATEGORY_STATIC(LogSolarisCompiledPackageRegistry, Log, All);

constexpr static int GetDigestVariantIndex(EVerseDigestVariant Variant)
{
	switch (Variant)
	{
	case EVerseDigestVariant::PublicOnly: return 0;
	case EVerseDigestVariant::PublicAndEpicInternal: return 1;
	default: ULANG_UNREACHABLE();
	}
}

FCompiledPackageRegistry::FCompiledPackageRegistry()
{
	Packages.Reserve(32);
}

FCompiledPackageRegistry::~FCompiledPackageRegistry() = default;

void FCompiledPackageRegistry::AddEmptyPackage(FName VersePackageName)
{
	Packages.FindOrAdd(VersePackageName);
}

void FCompiledPackageRegistry::AddCompiledUPackage(UPackage* Package)
{
	FName VersePackageName = Verse::FPackageName::GetVersePackageNameFromUPackagePath(Package->GetFName());
	FCompiledPackage& CompiledPackage = Packages.FindOrAdd(VersePackageName);
	const bool bWasLoaded = Package->HasAnyFlags(RF_WasLoaded);
	check(bWasLoaded || !CompiledPackage.bWasLoaded); // Don't allow a change of heart
	CompiledPackage.bWasLoaded = bWasLoaded;
	ForEachObjectWithOuter(Package, [this, &CompiledPackage, &VersePackageName](UObject* GeneratedType)
	{
		Register(VersePackageName, CompiledPackage, GeneratedType);
	}, EGetObjectsFlags::None);
}

void FCompiledPackageRegistry::Register(FName VersePackageName, FCompiledPackage& CompiledPackage, UObject* GeneratedType)
{
	CompiledPackage.Register(GeneratedType);

	if (UVerseDigest* NewDigest = Cast<UVerseDigest>(GeneratedType))
	{
		AssetsPackages.FindOrAdd(VersePackageName).SetFromDigest(NewDigest);
	}
}

void FCompiledPackageRegistry::SetGeneratedTypes(FName VersePackageName, const TArray<TObjectPtr<UObject>>& Types, const TArray<FCoreRedirect>& Redirects)
{
	UE_LOGF(LogSolarisCompiledPackageRegistry, Log, "FCompiledPackageRegistry::SetGeneratedTypes(%ls, %i types, %i redirects)",
		*VersePackageName.ToString(),
		Types.Num(),
		Redirects.Num());

	FCompiledPackage& CompiledPackage = Packages.FindOrAdd(VersePackageName);
	CompiledPackage.ReleaseGeneratedTypes(VersePackageName);
	for (UObject* Type : Types)
	{
		Register(VersePackageName, CompiledPackage, Type);
	}
	CompiledPackage.Redirects = Redirects;
	FCoreRedirects::AddRedirectList(CompiledPackage.Redirects, VersePackageName.ToString());
}

void FCompiledPackageRegistry::AddRedirects(FName VersePackageName, const TArray<FCoreRedirect>& Redirects)
{
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (ensureMsgf(CompiledPackage != nullptr, TEXT("External Verse package %s was included in a build before being loaded"), *VersePackageName.ToString()))
	{
		if (ensureMsgf(CompiledPackage->Redirects.IsEmpty(), TEXT("Redirects for external Verse package %s have already been registered"), *VersePackageName.ToString()))
		{
			CompiledPackage->Redirects = Redirects;
			FCoreRedirects::AddRedirectList(CompiledPackage->Redirects, VersePackageName.ToString());
		}
	}
}

void FCompiledPackageRegistry::FCompiledPackage::Register(UObject* GeneratedType)
{
	// Don't add default objects.  We get these when loading packages
	if (GeneratedType->HasAllFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// If it's a digest, store it in a special place
	if (UVerseDigest* NewDigest = Cast<UVerseDigest>(GeneratedType))
	{
		Digests[GetDigestVariantIndex(NewDigest->Variant)] = NewDigest;
		
		if (Verse::bProcessPreloadAttributes)
		{
			// Digests are the authority for preload data on cooked packages, so grab them now
			PreloadExports.Empty();
			for (FPreloadAssetSet& PreloadSet : NewDigest->PreloadableAssets)
			{
				PreloadExports.Add(PreloadSet.VersePath, PreloadSet.PreloadAssets);
				TSet<FPrimaryAssetId>& AssetIds = PreloadExports.FindOrAdd(PreloadSet.VersePath);
				AssetIds.Append(PreloadSet.PreloadAssets);
			}
		}
		return;
	}

	RetainedObjects.Add(GeneratedType);
}

void FCompiledPackageRegistry::FCompiledPackage::ReleaseGeneratedTypes(FName VersePackageName)
{
	UE_LOGF(LogSolarisCompiledPackageRegistry, Log, "ReleaseGeneratedTypes(%ls) releasing %i retained objects from %ls package.",
		*VersePackageName.ToString(),
		RetainedObjects.Num(),
		bWasLoaded ? TEXT("loaded") : TEXT("non-loaded"));

	bWasLoaded = false;
	RetainedObjects.Reset();
	FCoreRedirects::RemoveRedirectList(Redirects, VersePackageName.ToString());
}

#if WITH_EDITORONLY_DATA && WITH_VERSE_BPVM
void FCompiledPackageRegistry::FCompiledPackage::GatherAllModuleScopedInstances(TArray<FModuleScopedInstance>& OutInstances, UClass* SubTypeOf /*= nullptr*/) const
{
	for (UObject* Obj : RetainedObjects)
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(Obj))
		{
			if (VerseClass->IsVerseModule())
			{
				// Module scoped instances live on the CDO
				UObject* CDO = VerseClass->GetDefaultObject();
				check(CDO);

				for (TFieldIterator<FObjectProperty> It(VerseClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
				{
					UVerseClass* PropertyClass = Cast<UVerseClass>(It->PropertyClass);
					// Is this an interface? (interfaces use UObject as PropertyClass)
					if (It->PropertyClass == UObject::StaticClass())
					{
						static const FName NAME_ObjectMustImplement(TEXT("ObjectMustImplement"));
						FString VerseClassPath = It->GetOwnerProperty()->GetMetaData(NAME_ObjectMustImplement);
						if (!VerseClassPath.IsEmpty())
						{
							// We know that only one class path is stored in the metadata, so go ahead and look it up
							UVerseClass* InterfaceClass = FindObject<UVerseClass>(nullptr, *VerseClassPath);
							if (ensure(InterfaceClass)) // The code generator must ensure there's proper ObjectMustImplement metadata in WITH_EDITORONLY_DATA builds
							{
								PropertyClass = InterfaceClass;
							}
						}
					}

					// We are just interested in Verse classes
					if (!PropertyClass)
					{
						continue;
					}

					// Filter by desired subtype if provided
					// IMPORTANT: We filter the PropertyClass of the property, NOT the class of the instance itself
					// This is because we're looking for instances that would be compatible with the definition in a static sense, NOT that happen to be compatible with the assigned value
					if (SubTypeOf)
					{
						if (!PropertyClass->IsChildOf(SubTypeOf) && !PropertyClass->ImplementsInterface(SubTypeOf))
						{
							continue;
						}
					}

					// We found a match!
					const UE::Core::FVersePath ModuleVersePath = VerseClass->GetVersePath();
					if (ModuleVersePath.IsValid())
					{
						const FString VerseName = Verse::Names::UEPropToVerseName(It->GetFName());
						UE::Core::FVersePath InstanceVersePath;
						if (UE::Core::FVersePath::TryMake(InstanceVersePath, ModuleVersePath.ToString() / VerseName))
						{
							OutInstances.Add({ InstanceVersePath, PropertyClass, It->GetObjectPropertyValue_InContainer(CDO) });
						}
					}
				}
			}
		}
	}
}

void FCompiledPackageRegistry::FCompiledPackage::GatherAllEditableClasses(TArray<UVerseClass*>& OutClasses, UClass* SubTypeOf /* = nullptr*/) const
{
	for (UObject* Obj : RetainedObjects)
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(Obj))
		{
			if (!VerseClass->IsVerseModule() && !VerseClass->HasAnyClassFlags(CLASS_Interface | CLASS_Abstract))
			{
				// Filter by desired subtype if provided
				if (SubTypeOf)
				{
					if (!VerseClass->IsChildOf(SubTypeOf) && !VerseClass->ImplementsInterface(SubTypeOf))
					{
						continue;
					}
				}

				// Check if this class is editable
				bool bEditable = true;
				if (!VerseClass->IsConcrete())
				{
					for (const FProperty* Property = VerseClass->PropertyLink; Property; Property = Property->PropertyLinkNext)
					{
						// If there's any property that has no default and is also not editable, we can't use it
						if ((Property->PropertyFlags & (CPF_RequiredParm | CPF_Edit)) == CPF_RequiredParm)
						{
							bEditable = false;
							break;
						}
					}
				}

				if (bEditable)
				{
					// We found a match!
					OutClasses.Add(VerseClass);
				}
			}
		}
	}
}
#endif // WITH_EDITORONLY_DATA

int32 FCompiledPackageRegistry::GetNumGeneratedTypesForPackage(FName VersePackageName) const
{
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	return CompiledPackage ? CompiledPackage->RetainedObjects.Num() : 0;
}

Verse::EVersePackageCompiled FCompiledPackageRegistry::IsCompiled(FName VersePackageName) const
{
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		return Verse::EVersePackageCompiled::None;
	}
	// A package can generate no types and still be fully built, ie a module with no reflectable assets gets an `/Assets`
	// package whose only export is its digest (SOL-7873), which should be considered compiled. Restricted to entries whose
	// UPackages were registered from cooked output, so a digest added in-process (eg a reset manifest, or the
	// compile-failure digest fallback) does not by itself make an otherwise empty entry report as compiled
	const bool bHasLoadedDigest = CompiledPackage->bWasLoaded
		&& (CompiledPackage->Digests[GetDigestVariantIndex(EVerseDigestVariant::PublicOnly)] != nullptr
			|| CompiledPackage->Digests[GetDigestVariantIndex(EVerseDigestVariant::PublicAndEpicInternal)] != nullptr);
	if (CompiledPackage->RetainedObjects.IsEmpty() && !bHasLoadedDigest)
	{
		return Verse::EVersePackageCompiled::None;
	}
	return CompiledPackage->bWasLoaded ? Verse::EVersePackageCompiled::Loaded : Verse::EVersePackageCompiled::Compiled;
}

void FCompiledPackageRegistry::ReleasePackage(FName VersePackageName)
{
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (CompiledPackage)
	{
		CompiledPackage->ReleaseGeneratedTypes(VersePackageName);
		Packages.Remove(VersePackageName);

		// In the editor only force unloading of paths when we release the package.
		// For processes loading registry data from disk we want to allow the UVersePathRegistryPayload to manage unregistering instead
#if WITH_EDITOR
		TUtf8StringBuilder<256> Builder;
		VersePackageName.ToString(Builder);
		const FUtf8StringView PackageNameView = Builder.ToView();
		FName PackagePath(Verse::Names::GetUPackagePath(PackageNameView));
		UE::VersePathRegistry::FVersePathRegistry::Get().UnregisterPackagePaths(PackagePath);
#endif
	}
}

void FCompiledPackageRegistry::GatherAllGeneratedTypesForPackage(FName VersePackageName, TArray<UObject*>& OutGeneratedTypes) const
{
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (CompiledPackage)
	{
		OutGeneratedTypes.Append(CompiledPackage->RetainedObjects);
	}
}

#if WITH_EDITORONLY_DATA
bool FCompiledPackageRegistry::HasRedirects(FName VersePackageName) const
{
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	return CompiledPackage ? CompiledPackage->Redirects.Num() > 0 : false;
}

#if WITH_VERSE_BPVM
void FCompiledPackageRegistry::GatherAllModuleScopedInstances(TArray<FModuleScopedInstance>& OutInstances, UClass* SubTypeOf /*= nullptr*/, FName VersePackageNameToFilterBy /*= NAME_None*/) const
{
	if (VersePackageNameToFilterBy != NAME_None)
	{
		const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageNameToFilterBy);
		if (CompiledPackage)
		{
			CompiledPackage->GatherAllModuleScopedInstances(OutInstances, SubTypeOf);
		}
	}
	else
	{
		for (const TPair<FName, FCompiledPackage>& CompiledPackage : Packages)
		{
			CompiledPackage.Value.GatherAllModuleScopedInstances(OutInstances, SubTypeOf);
		}
	}
}

void FCompiledPackageRegistry::GatherAllEditableClasses(TArray<UVerseClass*>& OutClasses, UClass* SubTypeOf /* = nullptr*/, FName VersePackageNameToFilterBy /*=NAME_None*/) const
{
	if (VersePackageNameToFilterBy != NAME_None)
	{
		const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageNameToFilterBy);
		if (CompiledPackage)
		{
			CompiledPackage->GatherAllEditableClasses(OutClasses, SubTypeOf);
		}
	}
	else
	{
		for (const TPair<FName, FCompiledPackage>& CompiledPackage : Packages)
		{
			CompiledPackage.Value.GatherAllEditableClasses(OutClasses, SubTypeOf);
		}
	}
}
#endif // WITH_VERSE_BPVM
#endif // WITH_EDITORONLY_DATA

void FCompiledPackageRegistry::AddDigest(FName VersePackageName, const uLang::CUTF8String& DigestCode, const TCHAR* PackageProjectName, EVerseDigestVariant Variant, uint32 VerseVersion, const TArray<FName>& DigestDependencyPackageNames)
{
	FCompiledPackage& CompiledPackage = Packages.FindOrAdd(VersePackageName);
	TObjectPtr<UVerseDigest>& VariantDigest = CompiledPackage.Digests[GetDigestVariantIndex(Variant)];
	if (!VariantDigest)
	{
		FString VersePackageNameStr = VersePackageName.ToString();
		TCHAR const* VariantDigestName = FSolarisRuntime::GetVariantDigestName(Variant);
		FString DigestObjectName;
		UPackage* DigestPackage; 

		const FString VerseMountPoint = Verse::FPackageName::GetMountPointName(*VersePackageNameStr);
		DigestPackage = FSolarisRuntime::FindOrCreateMetadataPackage(*VersePackageNameStr, VariantDigestName);
		DigestObjectName = VariantDigestName;
		VariantDigest = NewObject<UVerseDigest>(DigestPackage, UVerseDigest::StaticClass(), *DigestObjectName, RF_Public);
		VariantDigest->Variant = Variant;
	}
	VariantDigest->DigestCode.SetNumUninitialized(DigestCode.ByteLen());
	FMemory::Memcpy(VariantDigest->DigestCode.GetData(), DigestCode.AsUTF8(), DigestCode.ByteLen());
	VariantDigest->ProjectName = PackageProjectName;
	VariantDigest->VerseVersion = VerseVersion;
	VariantDigest->DigestDependencyPackageNames = DigestDependencyPackageNames;

	if (Verse::bProcessPreloadAttributes)
	{
		VariantDigest->PreloadableAssets.Empty();
		for (TPair<FString, TSet<FPrimaryAssetId>> Entry : CompiledPackage.PreloadExports)
		{
			FPreloadAssetSet PreloadSet;
			PreloadSet.VersePath = Entry.Key;
			PreloadSet.PreloadAssets = Entry.Value;
			VariantDigest->PreloadableAssets.Emplace(MoveTemp(PreloadSet));
		}
		VariantDigest->PreloadableAssetObjectPaths = CompiledPackage.PreloadExportObjectPaths;
	}

	TSet<uLang::CUTF8String> Dependencies;
	TSet<FSoftObjectPath> ClassImports;

	if (const uLang::CUTF8String* ManifestCode = GetManifest(VersePackageName, &Dependencies, &ClassImports))
	{
		VariantDigest->ManifestCode.SetNumUninitialized(ManifestCode->ByteLen());
		FMemory::Memcpy(VariantDigest->ManifestCode.GetData(), ManifestCode->AsUTF8(), ManifestCode->ByteLen());

		for (const uLang::CUTF8String& Dep : Dependencies)
		{
			FManifestDependency& DepCopy = VariantDigest->DependencyPackages.AddDefaulted_GetRef();
			DepCopy.Dependency.SetNumUninitialized(Dep.ByteLen());
			FMemory::Memcpy(DepCopy.Dependency.GetData(), Dep.AsUTF8(), Dep.ByteLen());
		}

		VariantDigest->ClassImports = ClassImports;
	}
}

void FCompiledPackageRegistry::AddDigestNotes(FName VersePackageName, const uLang::CUTF8String& DigestNotes, const EVerseDigestVariant Variant)
{
	FCompiledPackage& CompiledPackage = Packages.FindOrAdd(VersePackageName);
	CompiledPackage.DigestNotes[GetDigestVariantIndex(Variant)] = DigestNotes;
}

const uLang::CUTF8String* FCompiledPackageRegistry::GetDigestNotes(FName VersePackageName, const EVerseDigestVariant Variant) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		int VariantIndex = GetDigestVariantIndex(Variant);

		if (!CompiledPackage->DigestNotes[VariantIndex].IsEmpty())
		{
			return &CompiledPackage->DigestNotes[VariantIndex];
		}
	}

	return nullptr;
}

void FCompiledPackageRegistry::ResetDigests(FName VersePackageName)
{
	if (FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		constexpr int PublicIndex = GetDigestVariantIndex(EVerseDigestVariant::PublicOnly);
		constexpr int PublicAndEpicInternalIndex = GetDigestVariantIndex(EVerseDigestVariant::PublicAndEpicInternal);
		CompiledPackage->Digests[PublicIndex] = nullptr;
		CompiledPackage->DigestNotes[PublicIndex].Reset();
		CompiledPackage->Digests[PublicAndEpicInternalIndex] = nullptr;
		CompiledPackage->DigestNotes[PublicAndEpicInternalIndex].Reset();
	}
}

const uLang::FSolFingerprint& FCompiledPackageRegistry::GetLastBuildFingerprint(FName VersePackageName, const uLang::SBuildParams& BuildParams) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		// Prefer the code generation fingerprint compared to the digest since we typically generate 
		// both code and digests at the same time, but it is common to only generate digests and not code
		if (BuildParams._bGenerateCode)
		{
			return CompiledPackage->CodeGenerationFingerprint;
		}
		else if (BuildParams._bGenerateDigests)
		{
			return CompiledPackage->DigestGenerationFingerprint;
		}
	}
	return uLang::FSolFingerprint::Zero;
}

void FCompiledPackageRegistry::SetLastBuildFingerprint(FName VersePackageName, const uLang::FSolFingerprint& Fingerprint, const uLang::SBuildParams& BuildParams)
{
	if (FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		if (BuildParams._bGenerateDigests)
		{
			CompiledPackage->DigestGenerationFingerprint= Fingerprint;
		}
		if (BuildParams._bGenerateCode)
		{
			CompiledPackage->CodeGenerationFingerprint = Fingerprint;
		}
	}
}

void FCompiledPackageRegistry::Empty()
{
	for (TPair<FName, FCompiledPackage>& Pair : Packages)
	{
		FName PackageName = Pair.Key;
		FCompiledPackage& CompiledPackage = Pair.Value;
		CompiledPackage.ReleaseGeneratedTypes(PackageName);
	}
	Packages.Empty();
	AssetsPackages.Empty();
}

bool FCompiledPackageRegistry::GetAssetPackageExports(FName VersePackageName, FVersePathAssetPathMap& OutAssetExports) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutAssetExports = CompiledPackage->AssetExports;
		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetAssetPackageExports(FName VersePackageName, const FVersePathAssetPathMap& AssetExports)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->AssetExports = AssetExports;
	return bDidPackageExist;
}

bool FCompiledPackageRegistry::GetPackageAssetDependencies(const FName VersePackageName, TArray<FName>& OutAssetDependencies) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutAssetDependencies = CompiledPackage->AssetDependencies;
		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackageAssetDependencies(const FName VersePackageName, const TArray<FName>& AssetDependencies)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->AssetDependencies = AssetDependencies;
	return bDidPackageExist;
}

bool FCompiledPackageRegistry::SetAssetGraph(const FName VersePackageName, const FVersePathDepsMap& AssetGraph)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->AssetGraph = AssetGraph;
	return bDidPackageExist;
}

bool FCompiledPackageRegistry::GetVersePathDirectDependencies(const FName VersePackageName, const uLang::CUTF8String& VerseScopePath, TSet<FName>& OutDirectAssets, TArray<TPair<FName, uLang::CUTF8String>>& OutDefinitionEdges) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		if (const FVersePathDeps* Deps = CompiledPackage->AssetGraph.Find(VerseScopePath))
		{
			OutDirectAssets = Deps->DirectAssets;
			OutDefinitionEdges = Deps->DefinitionEdges;
			return true;
		}
	}
	return false;
}

bool FCompiledPackageRegistry::GetVersePathAssetDependencies(const FName VersePackageName, const uLang::CUTF8String& VerseScopePath, int32 MaxDepth, TSet<FName>& OutAssetPackages) const
{
	// BFS over the DAG collecting each definition's DirectAssets (plus any CircularAssets inherited from a
	// cycle it participates in) at every node reached within MaxDepth edge-hops (MaxDepth<0 = unbounded /
	// full closure; 0 = the start definition only). A visited-set keys on (package, scopePath) so shared
	// nodes are visited once and cycles terminate.
	const FCompiledPackage* StartPackage = Packages.Find(VersePackageName);
	if (!StartPackage || !StartPackage->AssetGraph.Contains(VerseScopePath))
	{
		return false;
	}

	using FNodeKey = TPair<FName, uLang::CUTF8String>;
	TSet<FNodeKey> Visited;
	TArray<FNodeKey> Frontier;
	const FNodeKey StartKey(VersePackageName, VerseScopePath);
	Visited.Add(StartKey);
	Frontier.Add(StartKey);

	const bool bUnbounded = MaxDepth < 0;
	for (int32 Depth = 0; (bUnbounded || Depth <= MaxDepth) && Frontier.Num() > 0; ++Depth)
	{
		TArray<FNodeKey> NextFrontier;
		for (const FNodeKey& Node : Frontier)
		{
			const FCompiledPackage* Pkg = Packages.Find(Node.Key);
			if (!Pkg)
			{
				continue;
			}
			const FVersePathDeps* Deps = Pkg->AssetGraph.Find(Node.Value);
			if (!Deps)
			{
				continue;
			}
			OutAssetPackages.Append(Deps->DirectAssets);
			// Cycle-inherited assets are not reachable via DefinitionEdges (the back-edge is not modelled),
			// so fold them in here to keep the closure equal to the flattened set for cyclic definitions.
			OutAssetPackages.Append(Deps->CircularAssets);

			// Expand edges unless we've hit the depth budget (never, when unbounded).
			if (bUnbounded || Depth < MaxDepth)
			{
				for (const FNodeKey& Edge : Deps->DefinitionEdges)
				{
					bool bAlreadyVisited = false;
					Visited.Add(Edge, &bAlreadyVisited);
					if (!bAlreadyVisited)
					{
						NextFrontier.Add(Edge);
					}
				}
			}
		}
		Frontier = MoveTemp(NextFrontier);
	}
	return true;
}

bool FCompiledPackageRegistry::GetVersePathsReferencingAsset(const FName AssetPackageName, int32 MaxDepth, TArray<TPair<FName, uLang::CUTF8String>>& OutVersePaths) const
{
	// Precise inverse: a definition references the asset iff the asset is in its DAG closure at MaxDepth --
	// the same walk the forward query uses, so the two directions agree. Build-on-demand scan of every
	// definition's graph node (cold editor/query path; no cached reverse index).
	bool bFound = false;
	for (const TPair<FName, FCompiledPackage>& PackagePair : Packages)
	{
		for (const TPair<uLang::CUTF8String, FVersePathDeps>& NodePair : PackagePair.Value.AssetGraph)
		{
			TSet<FName> Closure;
			if (GetVersePathAssetDependencies(PackagePair.Key, NodePair.Key, MaxDepth, Closure)
				&& Closure.Contains(AssetPackageName))
			{
				OutVersePaths.Emplace(PackagePair.Key, NodePair.Key);
				bFound = true;
			}
		}
	}
	return bFound;
}

void FCompiledPackageRegistry::GetAllCompiledPackageNames(TArray<FName>& OutPackageNames) const
{
	Packages.GetKeys(OutPackageNames);
}

bool FCompiledPackageRegistry::GetVerseClassAssetDependencies(const UClass* VerseClass, int32 MaxDepth, TSet<FName>& OutAssetPackages) const
{
	if (!VerseClass)
	{
		return false;
	}

	const FName VersePackageName = Verse::FPackageName::GetVersePackageNameFromUPackagePath(VerseClass->GetOutermost()->GetFName());
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		return false;
	}

	// GetVersePath() gives "/domain/scope/path"; the graph keys are the compiler's "domain.scope.path". Strip the
	// leading '/' and swap '/'->'.' to align them. Compare case-insensitively: GetVersePath lowercases the domain
	// segment (e.g. "unrealengine.com" vs the key's "UnrealEngine.com") while everything after it matches case-exactly.
	FString ClassScopePath = VerseClass->GetVersePath().ToString();
	ClassScopePath.RemoveFromStart(TEXT("/"));
	ClassScopePath.ReplaceInline(TEXT("/"), TEXT("."));

	for (const TPair<uLang::CUTF8String, FVersePathDeps>& Pair : CompiledPackage->AssetGraph)
	{
		const FString ScopePath = FULangConversionUtils::ULangStrToFString(Pair.Key);
		if (ClassScopePath.Equals(ScopePath, ESearchCase::IgnoreCase))
		{
			return GetVersePathAssetDependencies(VersePackageName, Pair.Key, MaxDepth, OutAssetPackages);
		}
	}
	return false;
}

bool FCompiledPackageRegistry::GetPackageDependencies(const FName VersePackageName, TArray<FName>& OutPackageDependencies) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutPackageDependencies = CompiledPackage->PackageDependencies;
		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackageDependencies(const FName VersePackageName, const TArray<FName>& PackageDependencies)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->PackageDependencies = PackageDependencies;
	return bDidPackageExist;
}

bool FCompiledPackageRegistry::GetPackagePreloadExports(FName VersePackageName, FVersePathPreloadPathMap& OutPreloadExports)
{
	if (FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutPreloadExports = CompiledPackage->PreloadExports;

		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackagePreloadExports(FName VersePackageName, const FVersePathPreloadPathMap& PreloadExports)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->PreloadExports = PreloadExports;
	return bDidPackageExist;
}

bool FCompiledPackageRegistry::SetPackagePreloadExportObjectPaths(FName VersePackageName, const FVersePathPreloadObjectPathMap& ObjectPaths)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->PreloadExportObjectPaths = ObjectPaths;
	return bDidPackageExist;
}

bool FCompiledPackageRegistry::GetPackagePreloadAssetDependencies(FName VersePackageName, TSet<FPrimaryAssetId>& OutPreloadAssetDependencies) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutPreloadAssetDependencies = CompiledPackage->PreloadAssetDependencies;

		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackagePreloadAssetDependencies(FName VersePackageName, const TSet<FPrimaryAssetId>& PreloadAssetDependencies)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->PreloadAssetDependencies = PreloadAssetDependencies;

	return bDidPackageExist;
}

bool FCompiledPackageRegistry::GetPackageExportedMetadata(const FName VersePackageName, uLang::TArray<uLang::SExportedMetadata>& OutEntries)
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutEntries = CompiledPackage->PackageExportedMetadataMap;
		return true;
	}
	else
	{
		return false;
	}
}
bool FCompiledPackageRegistry::SetPackageExportedMetadata(const FName VersePackageName, const uLang::TArray<uLang::SExportedMetadata>& Entries)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->PackageExportedMetadataMap = Entries;

	return bDidPackageExist;
}

uLang::TArray<uLang::SExportedMetadata> FCompiledPackageRegistry::GetAllExportedMetadata()
{
	uLang::TArray<uLang::SExportedMetadata> Result;
	Result.Reserve(Packages.Num());
	for (const auto& Pair : Packages)
	{
		for (const uLang::SExportedMetadata& Entry : Pair.Value.PackageExportedMetadataMap)
		{
			Result.Add(Entry);
		}
	}
	return Result;
}

int32 FCompiledPackageRegistry::ClearAllPackagesExportedMetadata()
{
	int32 NumPackagesEmptied = 0;
	for (auto& Pair : Packages)
	{
		Pair.Value.PackageExportedMetadataMap.Empty();
		++NumPackagesEmptied;
	}
	return NumPackagesEmptied;
}

#if WITH_VERSE_COMPILER
bool FCompiledPackageRegistry::GetPackageBuildDiagnostics(const FName VersePackageName, TArray<FSolDiagnostic>& OutDiagnostics) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutDiagnostics = CompiledPackage->BuildDiagnostics;
		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackageBuildDiagnostics(const FName VersePackageName, const TArray<FSolDiagnostic>& Diagnostics)
{
	// Deliberately does not create the package. Nothing is lost by that: both ways a package can be skipped
	// read state that only exists once it is registered here - IsCompiled needs retained objects, and an
	// unregistered package has a zero fingerprint - so a package with no entry is always recompiled, and a
	// recompiled package diagnoses itself.
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		return false;
	}
	CompiledPackage->BuildDiagnostics = Diagnostics;

	return true;
}

bool FCompiledPackageRegistry::GetPackageBuildStatistics(const FName VersePackageName, uLang::SBuildStatistics& OutStatistics) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutStatistics = CompiledPackage->BuildStatistics;
		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackageBuildStatistics(const FName VersePackageName, const uLang::SBuildStatistics& Statistics)
{
	// Does not create the package: one with no entry here is always recompiled.
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		return false;
	}
	CompiledPackage->BuildStatistics = Statistics;

	return true;
}
#endif // WITH_VERSE_COMPILER

bool FCompiledPackageRegistry::GetPackagePersistentWeakMaps(FName VersePackageName, TArray<FName>& OutWeakMaps, TArray<FName>& OutExternalWriteWeakMaps) const
{
	if (const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName))
	{
		OutWeakMaps = CompiledPackage->PersistentWeakMaps;
		OutExternalWriteWeakMaps = CompiledPackage->PersistentExternalWriteWeakMaps;

		return true;
	}
	else
	{
		return false;
	}
}

bool FCompiledPackageRegistry::SetPackagePersistentWeakMaps(FName VersePackageName, const TArray<FName>& WeakMaps, const TArray<FName>& ExternalWriteWeakMaps)
{
	bool bDidPackageExist = true;
	FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		CompiledPackage = &Packages.Add(VersePackageName);
		bDidPackageExist = false;
	}
	CompiledPackage->PersistentWeakMaps = WeakMaps;
	CompiledPackage->PersistentExternalWriteWeakMaps = ExternalWriteWeakMaps;

	return bDidPackageExist;
}


void FCompiledPackageRegistry::AddManifest(FName VersePackageName, const uLang::CUTF8String& Manifest, const TSet<uLang::CUTF8String>& InDependencyPackages, const TSet<FSoftObjectPath>& InClassImports)
{
	FAssetsPackage& CompiledPackage = AssetsPackages.FindOrAdd(VersePackageName);
	CompiledPackage.Manifest = Manifest;
	CompiledPackage.DependencyPackages = InDependencyPackages;
	CompiledPackage.ClassImports = InClassImports;
}

void FCompiledPackageRegistry::CacheManifestFromDigest(FName VersePackageName, const UVerseDigest* Digest)
{
	AssetsPackages.FindOrAdd(VersePackageName).SetFromDigest(Digest);
}

const uLang::CUTF8String* FCompiledPackageRegistry::GetManifest(FName VersePackageName, TSet<uLang::CUTF8String>* Dependencies, TSet<FSoftObjectPath>* ClassImports)
{
	if (FAssetsPackage* CompiledPackage = AssetsPackages.Find(VersePackageName))
	{
		if (Dependencies)
		{
			*Dependencies = CompiledPackage->DependencyPackages;
		}

		if (ClassImports)
		{
			*ClassImports = CompiledPackage->ClassImports;
		}

		return &CompiledPackage->Manifest;
	}

	return nullptr;
}

void FCompiledPackageRegistry::ResetManifest(FName VersePackageName)
{
	if (FAssetsPackage* CompiledPackage = AssetsPackages.Find(VersePackageName))
	{
		CompiledPackage->Manifest.Reset();
	}
}

#if WITH_VERSE_COMPILER
UVerseDigest* FCompiledPackageRegistry::FindDigestObject(FName VersePackageName, EVerseDigestVariant Variant) const
{
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	if (!CompiledPackage)
	{
		return nullptr;
	}
	return CompiledPackage->Digests[GetDigestVariantIndex(Variant)];
}

void FCompiledPackageRegistry::AllowCookedEpicInternalDigestForPackage(FName VersePackageName)
{
	const FCompiledPackage* CompiledPackage = Packages.Find(VersePackageName);
	int DigestVariantIndex = GetDigestVariantIndex(EVerseDigestVariant::PublicAndEpicInternal);
	if (ensure(CompiledPackage && CompiledPackage->Digests[DigestVariantIndex]))
	{
		ensure(Verse::FPackageName::GetPackageType(*VersePackageName.ToString()) == EVersePackageType::VNI); // This works only for VNI packages
		UVerseDigest* Digest = CompiledPackage->Digests[DigestVariantIndex];
		Digest->ClearFlags(RF_Transient);
	}
}
#endif // WITH_VERSE_COMPILER

void FCompiledPackageRegistry::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<FName,FCompiledPackage>& Package : Packages)
	{
		Collector.AddReferencedObjects(Package.Value.RetainedObjects);
		for (TObjectPtr<UVerseDigest>& Digest : Package.Value.Digests)
		{
			Collector.AddReferencedObject(Digest);
		}
	}
}

FString FCompiledPackageRegistry::GetReferencerName() const
{
	return TEXT("FCompiledPackageRegistry");
}

void FCompiledPackageRegistry::FAssetsPackage::SetFromDigest(const UVerseDigest* Digest)
{
	Manifest = uLang::CUTF8StringView(reinterpret_cast<const char*>(Digest->ManifestCode.GetData()), Digest->ManifestCode.Num());

	DependencyPackages.Empty();
	for (const FManifestDependency& Dep : Digest->DependencyPackages)
	{
		DependencyPackages.Add(uLang::CUTF8StringView(reinterpret_cast<const char*>(Dep.Dependency.GetData()), Dep.Dependency.Num()));
	}

	ClassImports = Digest->ClassImports;
}

FCompiledPackageRegistry::FCompiledPackage::FCompiledPackage() = default;
FCompiledPackageRegistry::FCompiledPackage::~FCompiledPackage() = default;
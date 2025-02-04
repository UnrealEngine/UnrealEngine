// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookPackageArtifacts.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookConfigAccessTracker.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookGenerationHelper.h"
#include "Cooker/PackageBuildDependencyTracker.h"
#include "CookOnTheSide/CookLog.h"
#include "CookPackageSplitter.h"
#include "DerivedDataBuildDefinition.h"
#include "DerivedDataBuildKey.h"
#include "EditorDomain/EditorDomain.h"
#include "EditorDomain/EditorDomainUtils.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Hash/Blake3.h"
#include "Misc/Guid.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TargetDomain/TargetDomainUtils.h"
#include "UObject/CoreRedirects.h"

namespace UE::Cook
{

// Change TargetDomainVersion to a new guid when all TargetDomain keys in an incremental cook need to be invalidated
FGuid TargetDomainVersion(0x10E1BAE8, 0x6CA04033, 0xA7E57A37, 0xD967F493);

// Bump PackageArtifactsVersion version when the serialization of PackageArtifacts has changed and we want to add
// backwards compatibility rather than invalidating everything.
constexpr uint32 PackageArtifactsVersion = 0x00000004;

static const FUtf8StringView PackageArtifactsAttachmentKey = UTF8TEXTVIEW("CookPackageArtifacts");
static const FUtf8StringView BuildDefinitionsAttachmentKey = UTF8TEXTVIEW("BuildDefinitionsAttachmentKey");

bool FBuildDependencySet::HasKeyMatch(FName PackageName, FGenerationHelper* GenerationHelper)
{
	if (!bValid)
	{
		return false;
	}
	if (StoredKey.IsZero())
	{
		return false;
	}
	if (CurrentKey.IsZero())
	{
		ECurrentKeyResult Result = TryCalculateCurrentKey(PackageName, GenerationHelper);
		if (Result != ECurrentKeyResult::Success)
		{
			CurrentKey.Reset();
			return false;
		}
	}
	return CurrentKey == StoredKey;
}

FBuildDependencySet::ECurrentKeyResult FBuildDependencySet::TryCalculateCurrentKey(FName PackageName,
	FGenerationHelper* GenerationHelper, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (PackageName.IsNone())
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("PackageName is not set."));
		return ECurrentKeyResult::Error;
	}
	if (!AssetRegistry)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("AssetRegistry is unavailable."));
		return ECurrentKeyResult::Error;
	}
	FEditorDomain* EditorDomain = FEditorDomain::Get();
	if (!EditorDomain)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("EditorDomain is unavailable."));
		return ECurrentKeyResult::Error;
	}
	FBlake3 KeyBuilder;
	KeyBuilder.Update(&TargetDomainVersion, sizeof(TargetDomainVersion));

	ECurrentKeyResult Result = ECurrentKeyResult::Success;
	FCookDependencyContext Context(&KeyBuilder,
		[&Result, OutMessages](ELogVerbosity::Type Verbosity, FString&& Message)
		{
			if (OutMessages)
			{
				OutMessages->Emplace(Verbosity, MoveTemp(Message));
			}
		},
		[&Result](ELogVerbosity::Type Verbosity)
		{
			ECurrentKeyResult NewResult = Verbosity <= ELogVerbosity::Error
				? ECurrentKeyResult::Error : ECurrentKeyResult::Invalidated;
			Result = FMath::Max(Result, NewResult);
		},
		PackageName);

	// The BuildDependencies have already been sorted, and the CookDependency sort
	// function sorts CookDependencies of the same type together. This allows us
	// to create batches for CookDependencies with Update functions that benefit
	// from being updated in batches.
	int32 NumDependencies = Dependencies.Num();
	for (int32 BatchStart = 0; BatchStart < NumDependencies; )
	{
		ECookDependency BatchCategory = Dependencies[BatchStart].GetType();
		int32 BatchEnd = BatchStart + 1;
		while (BatchEnd < NumDependencies && Dependencies[BatchEnd].GetType() == BatchCategory)
		{
			++BatchEnd;
		}
		TConstArrayView<FCookDependency> Batch(Dependencies.GetData() + BatchStart, BatchEnd - BatchStart);
		BatchStart += Batch.Num();

		// Some CookDependency types can not handle Update being called, because their Update relies on functions
		// only available outside of the CoreUObject module. Handle those types.
		switch (BatchCategory)
		{
		case ECookDependency::Package:
		{
			for (const FCookDependency& PackageDependency : Batch)
			{
				FName DependencyPackageName = PackageDependency.GetPackageName();
				UE::EditorDomain::FPackageDigest PackageDigest = EditorDomain->GetPackageDigest(DependencyPackageName);
				if (!PackageDigest.IsSuccessful() && GenerationHelper)
				{
					PackageDigest = GenerationHelper->GetPackageDigest(DependencyPackageName);
				}
				if (PackageDigest.IsSuccessful())
				{
					KeyBuilder.Update(&PackageDigest.Hash, sizeof(PackageDigest.Hash));
					continue;
				}

				Context.LogError(FString::Printf(
					TEXT("PackageDependency failed: Could not create PackageDigest for %s: %s"),
					*DependencyPackageName.ToString(), *PackageDigest.GetStatusString()));
			}
			break;
		}
		case ECookDependency::Config:
		{
#if UE_WITH_CONFIG_TRACKING
			using namespace UE::ConfigAccessTracking;
			FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
#endif
			for (const FCookDependency& ConfigDependency : Batch)
			{
				FString Value;
#if UE_WITH_CONFIG_TRACKING
				Value = ConfigTracker.GetValue(ConfigDependency.GetConfigAccessData());
#endif
				uint8 Marker = 0;
				KeyBuilder.Update(&Marker, sizeof(Marker));
				if (!Value.IsEmpty())
				{
					KeyBuilder.Update(*Value, Value.Len() * sizeof(Value[0]));
				}
			}
			break;
		}
		case ECookDependency::NativeClass:
		{
			TArray<FTopLevelAssetPath, TInlineAllocator<10>> ClassPaths;
			ClassPaths.Reserve(Batch.Num());
			for (const FCookDependency& ClassDependency : Batch)
			{
				FTopLevelAssetPath& ClassPath = ClassPaths.Emplace_GetRef(ClassDependency.GetClassPath());
				if (!ClassPath.IsValid())
				{
					Context.LogError(FString::Printf(
						TEXT("ClassDependency failed: %s is not a valid TopLevelAssetPath."),
						*WriteToString<256>(ClassDependency.GetClassPath())));
					ClassPaths.Pop();
					continue;
				}
			}
			FString AppendDigestError;
			if (!UE::EditorDomain::TryAppendClassDigests(KeyBuilder, ClassPaths, &AppendDigestError))
			{
				Context.LogError(FString::Printf(TEXT("ClassDependency failed: %s"), *AppendDigestError));
			}
			break;
		}
		case ECookDependency::RedirectionTarget:
		{
			TArray<FName, TInlineAllocator<10>> PackageNames;
			PackageNames.Reserve(Batch.Num());
			for (const FCookDependency& RedirectionDependency : Batch)
			{
				PackageNames.Add(RedirectionDependency.GetPackageName());
			}
			FCoreRedirects::AppendHashOfRedirectsAffectingPackages(KeyBuilder, PackageNames);
			break;
		}
		default:
			for (const FCookDependency& BatchDependency : Batch)
			{
				BatchDependency.UpdateHash(Context);
			}
			break;
		}
	}

	if (Result != ECurrentKeyResult::Error) // -V547
	{
		CurrentKey = KeyBuilder.Finalize();
	}
	return Result;
}

void FBuildDependencySet::Empty()
{
	Dependencies.Empty();
	StoredKey = FIoHash::Zero;
	CurrentKey = FIoHash::Zero;
	bValid = false;
}

bool FBuildDependencySet::TryLoad(FCbFieldView InFieldView)
{
	Empty();

	for (FCbFieldViewIterator FieldView(InFieldView.CreateViewIterator()); FieldView; )
	{
		const FCbFieldViewIterator Last = FieldView;
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Name")))
		{
			if (!LoadFromCompactBinary(FieldView++, Name))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("StoredKey")))
		{
			if (!LoadFromCompactBinary(FieldView++, StoredKey))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Dependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies))
			{
				return false;
			}
		}
		if (FieldView == Last)
		{
			++FieldView;
		}
	}
	bValid = true;
	return true;
}

void FBuildDependencySet::Save(FCbWriter& Writer) const
{
	Writer.BeginObject();
	Writer << "Name" << Name;
	Writer << "StoredKey" << StoredKey;
	if (!Dependencies.IsEmpty())
	{
		Writer << "Dependencies" << Dependencies;
	}
	Writer.EndObject();
}

FName FPackageArtifacts::NAME_Save(TEXT("Save"));
FName FPackageArtifacts::NAME_Load(TEXT("Load"));

FPackageArtifacts::FPackageArtifacts()
{
	LoadBuildDependencies.SetName(NAME_Load);
	SaveBuildDependencies.SetName(NAME_Save);
}

FBuildDependencySet& FPackageArtifacts::FindOrAddBuildDependencySet(FName ResultName)
{
	if (ResultName == NAME_Save)
	{
		return SaveBuildDependencies;
	}
	else if (ResultName == NAME_Load)
	{
		return LoadBuildDependencies;
	}
	else
	{
		// Not yet implemented
		check(false);
		return SaveBuildDependencies;
	}
}

FBuildDependencySet* FPackageArtifacts::FindBuildDependencySet(FName ResultName)
{
	if (ResultName == NAME_Save)
	{
		return &SaveBuildDependencies;
	}
	else if (ResultName == NAME_Load)
	{
		return &LoadBuildDependencies;
	}
	else
	{
		return nullptr;
	}
}

bool FPackageArtifacts::HasSaveResults() const
{
	return bHasSaveResults;
}

bool FPackageArtifacts::HasKeyMatch(FGenerationHelper* GenerationHelper)
{
	return bValid && SaveBuildDependencies.HasKeyMatch(PackageName, GenerationHelper);
}

FBuildDependencySet::ECurrentKeyResult FPackageArtifacts::TryCalculateCurrentKey(
	FGenerationHelper* GenerationHelper, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	return SaveBuildDependencies.TryCalculateCurrentKey(PackageName, GenerationHelper, OutMessages);
}

void FPackageArtifacts::Empty()
{
	SaveBuildDependencies.Empty();
	LoadBuildDependencies.Empty();
	RuntimeDependencies.Empty();
	PackageName = FName();
	bHasSaveResults = false;
	bValid = false;
}

enum class EPackageMountPoint
{
	Transient,
	Script,
	Content,
	GeneratedContent,
};
EPackageMountPoint GetPackageMountPoint(FName PackageName)
{
	TStringBuilder<256> StringBuffer;
	PackageName.ToString(StringBuffer);
	if (
		// Some packages get renamed to "TrashedPackage" during blueprint compilation and are no longer valid for
		// saving but might have been dereferenced by TObjectPtr during PostLoad/PreSave. We need to discard these
		// packages, which we can do by requiring a valid package name; all valid packages start with /MountPoint/.
		!StringBuffer.ToView().StartsWith('/') ||
		// Ignore /Memory and /Temp packages
		FPackageName::IsMemoryPackage(StringBuffer) ||
		FPackageName::IsTempPackage(StringBuffer) ||
		FPackageName::IsInEngineTransientPackages(StringBuffer))
	{
		return EPackageMountPoint::Transient;
	}
	if (FPackageName::IsScriptPackage(StringBuffer))
	{
		return EPackageMountPoint::Script;
	}
	if (ICookPackageSplitter::IsUnderGeneratedPackageSubPath(StringBuffer))
	{
		return EPackageMountPoint::GeneratedContent;
	}
	return EPackageMountPoint::Content;
}

static void JoinMessagesIntoErrorReason(FStringBuilderBase& OutText,
	TArray<TPair<ELogVerbosity::Type, FString>>& Messages)
{
	if (Messages.IsEmpty())
	{
		OutText << TEXT(".");
	}
	else
	{
		OutText << TEXT(":");
		for (TPair<ELogVerbosity::Type, FString>& MessagePair : Messages)
		{
			OutText << TEXT("\n\t") << MessagePair.Value;
		}
	}
}

FPackageArtifacts FPackageArtifacts::Collect(UPackage* Package, const ITargetPlatform* TargetPlatform,
	FSavePackageResultStruct* SaveResult, FGenerationHelper* GenerationHelper, bool bGenerated,
	TArray<FName>&& InRuntimeDependencies, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Package)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null package."));
		return FPackageArtifacts();
	}
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("AssetRegistry is unavailable."));
		return FPackageArtifacts();
	}
	FEditorDomain* EditorDomain = FEditorDomain::Get();
	if (!EditorDomain)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("EditorDomain is unavailable."));
		return FPackageArtifacts();
	}

	FPackageArtifacts Result;
	// Skip the multiple reallocations for an array that grows from 0 to 128, but then reallocate according
	// to normal TArray growth.
	TArray<FCookDependency> BuildDependencies;
	BuildDependencies.Reserve(128);
	Result.PackageName = Package->GetFName();
	Result.bHasSaveResults = SaveResult != nullptr;
	BuildDependencies.Add(FCookDependency::Package(Result.PackageName));
	Result.RuntimeDependencies = MoveTemp(InRuntimeDependencies);

	TArray<FName> AssetDependencies;
	// The equivalent of AssetRegistry dependencies for generated packages come from their generator's TryPopulate
	// function and this function receives them via InRuntimeDependencies.
	if (!bGenerated)
	{
		AssetRegistry->GetDependencies(Result.PackageName, AssetDependencies,
			UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
		Result.RuntimeDependencies.Append(MoveTemp(AssetDependencies));
	}

#if UE_WITH_PACKAGE_ACCESS_TRACKING
	FPackageBuildDependencyTracker& Tracker = FPackageBuildDependencyTracker::Get();

	if (Tracker.IsEnabled())
	{
		TArray<TPair<FBuildDependencyAccessData, FResultProjectionList>> AccessDatas
			= Tracker.GetAccessDatas(Result.PackageName);

		for (TPair<FBuildDependencyAccessData, FResultProjectionList>& Pair : AccessDatas)
		{
			FBuildDependencyAccessData& AccessData = Pair.Key;
			if (AccessData.TargetPlatform == TargetPlatform || AccessData.TargetPlatform == nullptr)
			{
				FResultProjectionList& ProjectionList = Pair.Value;
				constexpr bool bAutoTransitiveDependenciesEnabled = false;
				if (!bAutoTransitiveDependenciesEnabled)
				{
					// We have not yet enabled marking the auto-added dependencies from TObjectPtr resolve
					// as transitive, because it causes a performance regression and we are still working on fixing the
					// regression.
					BuildDependencies.Add(FCookDependency::Package(AccessData.ReferencedPackage));
				}
				else if (ProjectionList.bHasAll)
				{
					// TObjectPtr UE::BuildProjection::All dependencies are added as transitive build dependencies.
					// We have to do this to be conservative, since we do not know which bytes from the target are
					// dependended upon and which of the target's build dependencies influence those bytes.
					BuildDependencies.Add(FCookDependency::TransitiveBuild(AccessData.ReferencedPackage));
				}
				else
				{
					for (FTopLevelAssetPath ClassPath : ProjectionList.Classes)
					{
						BuildDependencies.Add(FCookDependency::NativeClass(WriteToString<256>(ClassPath)));
					}

					for (FName ResultProjection : ProjectionList.ResultProjections)
					{
						if (ResultProjection == UE::Cook::ResultProjection::PackageAndClass)
						{
							BuildDependencies.Add(FCookDependency::Package(AccessData.ReferencedPackage));
						}
						else
						{
							UE_LOG(LogCook, Error,
								TEXT("When saving %s, found ResultProjection %s, which is a system-specific ResultProjection, and this is not yet implemented. ")
								TEXT("Find the call to UE_COOK_RESULTPROJECTION_SCOPED passing in this name and remove it."),
								*Result.PackageName.ToString(), *ResultProjection.ToString());
						}
					}
				}
			}
		}
	}
	else
#endif
	{
		// When PackageAccessTracking is disabled, defensively treat all asset dependencies as transitive build
		// dependencies.
		for (FName AssetDependency : AssetDependencies)
		{
			BuildDependencies.Add(FCookDependency::TransitiveBuild(AssetDependency));
		}
	}

#if UE_WITH_CONFIG_TRACKING
	{
		using namespace UE::ConfigAccessTracking;
		FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
		if (ConfigTracker.IsEnabled())
		{
			TArray<FConfigAccessData> ConfigKeys = ConfigTracker.GetPackageRecords(Result.PackageName, TargetPlatform);
			for (const FConfigAccessData& ConfigKey : ConfigKeys)
			{
				BuildDependencies.Add(FCookDependency::Config(ConfigKey));
			}
		}
	}
#endif
	if (SaveResult)
	{
		BuildDependencies.Append(SaveResult->CookDependencies);
		for (FName SoftPackageReference : SaveResult->UntrackedSoftPackageReferences)
		{
			BuildDependencies.Add(FCookDependency::RedirectionTarget(SoftPackageReference));
		}
	}

	// All Dependencies have been gathered. Format the lists for TryCalculateCurrentKey and for storage.

	// Settings dependencies - Expand transitive dependencies on SettingsObjects into the list of dependencies
	// recorded for that settings object.
	TSet<const UObject*> SettingsDependencies;
	BuildDependencies.RemoveAllSwap([&SettingsDependencies](const FCookDependency& Dependency)
		{
			if (Dependency.GetType() == ECookDependency::SettingsObject)
			{
				SettingsDependencies.Add(Dependency.GetSettingsObject());
				return true;
			}
			return false;
		},
		EAllowShrinking::No);
	for (const UObject* SettingsObject : SettingsDependencies)
	{
		// We rely on the object to be rooted because we use its pointer as a key for the lifetime of
		// the cook process, so it being garbage collected and something else allocated on the same
		// pointer would break our key. IsRooted should have been validated by
		// FCookDependency::SettingsObject.
		check(SettingsObject->IsRooted());
		FCookDependencyGroups::FRecordedDependencies& IncludeDependencies =
			FCookDependencyGroups::Get().FindOrCreate(reinterpret_cast<UPTRINT>(SettingsObject));
		if (!IncludeDependencies.bInitialized)
		{
			IncludeDependencies.Dependencies = CollectSettingsObject(SettingsObject,
				&IncludeDependencies.Messages);
			IncludeDependencies.bInitialized = true;
		}
		if (!IncludeDependencies.Dependencies.IsValid())
		{
			if (OutMessages)
			{
				TStringBuilder<256> ErrorText;
				ErrorText << TEXT("Dependencies for SettingsObject ") << SettingsObject->GetPathName()
					<< TEXT(" are unavailable");
				JoinMessagesIntoErrorReason(ErrorText, IncludeDependencies.Messages);
				OutMessages->Emplace(ELogVerbosity::Error, FString(*ErrorText));
			}
			return FPackageArtifacts();
		}

		for (const FCookDependency& IncludeDependency : IncludeDependencies.Dependencies.GetDependencies())
		{
			// Recursive SettingsDependencies are not allowed. We haven't needed them yet, and not supporting them allows
			// prevents the need for cycle detection.
			if (IncludeDependency.GetType() == ECookDependency::SettingsObject)
			{
				if (OutMessages)
				{
					OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
						TEXT("Settings dependency on object %s, but that object has a recursive Settings dependency on %s, and recursive Settings dependencies are not supported."),
						*SettingsObject->GetPathName(), *IncludeDependency.GetSettingsObject()->GetPathName()));
				}
				return FPackageArtifacts();
			}
			BuildDependencies.Add(IncludeDependency);
		}
	}

	// Process some rules for Package dependencies
	TSet<FName> RedirectionTargets;
	for (TArray<FCookDependency>::TIterator Iter(BuildDependencies); Iter; ++Iter)
	{
		FCookDependency& Dependency = *Iter;
		if (Dependency.GetType() == ECookDependency::TransitiveBuild ||
			Dependency.GetType() == ECookDependency::Package)
		{
			FName DependencyName = Dependency.GetPackageName();
			// Remove transitive dependencies to self, for performance. But keep the package dependency to
			// self; every cooked package has its EditorDomain package as a dependency.
			if (Dependency.GetType() == ECookDependency::TransitiveBuild && DependencyName == Result.PackageName)
			{
				Iter.RemoveCurrentSwap();
				continue;
			}

			// We do not hash dependencies to non-content packages (e.g. temp, memory, script),
			// so remove package or transitive package dependencies to them.
			EPackageMountPoint MountPoint = GetPackageMountPoint(DependencyName);
			if (MountPoint != EPackageMountPoint::Content && MountPoint != EPackageMountPoint::GeneratedContent)
			{
				Iter.RemoveCurrentSwap();
				continue;
			}

			// Remove dependencies to generated packages, except for a generated package's dependency to itself.
			// We do not yet support the availability of the digest of other generated packages when requested from
			// the savepackage and dependency collection of a generated package or a generator; 
			// the digests only become available when the target generated package is saved, which can happen after
			// the save of the packages that refer to it.
			if (MountPoint == EPackageMountPoint::GeneratedContent && DependencyName != Result.PackageName)
			{
				Iter.RemoveCurrentSwap();
				continue;
			}

			bool bPackageExistOnDisk = AssetRegistry->DoesPackageExistOnDisk(DependencyName);
			if (!bPackageExistOnDisk)
			{
				TStringBuilder<256> PackagePath(EInPlace::InPlace, DependencyName);
				UPackage* PackageObject = FindPackage(nullptr, *PackagePath); // The package doesn't exist on disk, maybe it's an in-memory package.
				if (!PackageObject)
				{
					// The package does not exist anywhere so error out.
					if (OutMessages)
					{
						TStringBuilder<256> ErrorText;
						ErrorText << TEXT("Package ") << PackagePath << TEXT(" does not exist.");
						OutMessages->Emplace(ELogVerbosity::Error, FString(*ErrorText));
					}

					return FPackageArtifacts();
				}
				else if (PackageObject->HasAnyPackageFlags(PKG_NewlyCreated))
				{
					// If the package is a newly created package (in-memory package) then ignore it.
					// In-memory packages are ignored because we can't compute their digest. Only packages on disk have a digest.
					Iter.RemoveCurrentSwap();
					continue;
				}

				// Here the package is not on disk, in-memory and not newly created. It's a strange edge case but let's register it to the dependencies.
			}

			// Package dependencies of all kinds (Runtime, Build, TransitiveBuild) also cause RedirectionTarget
			// dependencies.
			RedirectionTargets.Add(DependencyName);

			// Deprecated TransitiveBuildAndRuntime dependencies can also cause runtime dependencies;
			// convert them to separate dependencies now.
			if (Dependency.GetType() == ECookDependency::TransitiveBuild)
			{
				PRAGMA_DISABLE_DEPRECATION_WARNINGS;
				if (Dependency.IsAlsoAddRuntimeDependency())
				{
					Result.RuntimeDependencies.Add(DependencyName);
					// Remove the IsAlsoRuntimeDependency flag
					Dependency = FCookDependency::TransitiveBuild(DependencyName);
				}
				PRAGMA_ENABLE_DEPRECATION_WARNINGS;
			}
		}
	}

	// Pull transient packages out of the runtime dependencies for performance; we don't need them for
	// deciding what gets cooked. 
	// Runtime and script dependencies also cause RedirectionTarget dependencies, so record those.
	for (TArray<FName>::TIterator Iter(Result.RuntimeDependencies); Iter; ++Iter)
	{
		FName PackageName = *Iter;
		EPackageMountPoint MountPoint = GetPackageMountPoint(PackageName);
		switch (MountPoint)
		{
		case EPackageMountPoint::GeneratedContent:
		case EPackageMountPoint::Content:
		case EPackageMountPoint::Script:
			// Keep it
			RedirectionTargets.Add(PackageName);
			break;
		default:
			Iter.RemoveCurrentSwap();
			break;
		}
	}

	// Put all the extra redirection dependencies into BuildDependencies
	for (FName RedirectionTarget : RedirectionTargets)
	{
		BuildDependencies.Add(FCookDependency::RedirectionTarget(RedirectionTarget));
	}

	// Sort and remove duplicates
	Algo::Sort(BuildDependencies);
	BuildDependencies.SetNum(Algo::Unique(BuildDependencies), EAllowShrinking::Yes);
	Algo::Sort(Result.RuntimeDependencies, FNameLexicalLess());
	Result.RuntimeDependencies.SetNum(Algo::Unique(Result.RuntimeDependencies), EAllowShrinking::Yes);

	Result.SaveBuildDependencies.SetNormalizedDependencies(MoveTemp(BuildDependencies));
	FBuildDependencySet::ECurrentKeyResult
		CurrentKeyResult = Result.TryCalculateCurrentKey(GenerationHelper, OutMessages);
	if (CurrentKeyResult == FBuildDependencySet::ECurrentKeyResult::Error)
	{
		return FPackageArtifacts();
	}
	Result.SaveBuildDependencies.StoreCurrentKey();
	Result.SaveBuildDependencies.SetValid(true);
	Result.bValid = true;

	return Result;
}

FBuildDependencySet FPackageArtifacts::CollectSettingsObject(const UObject* Object,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Object)
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null Object."));
		}
		return FBuildDependencySet();
	}

	UClass* Class = Object->GetClass();
	if (!Class->HasAnyClassFlags(CLASS_Config | CLASS_PerObjectConfig))
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a config class."), *Class->GetPathName()));
		}
		return FBuildDependencySet();
	}
	if (!Class->HasAnyClassFlags(CLASS_PerObjectConfig) && Object != Class->GetDefaultObject())
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a per-object-config class."), *Class->GetPathName()));
		}
		return FBuildDependencySet();
	}

	TArray<FCookDependency> BuildDependencies;
	TArray<UE::ConfigAccessTracking::FConfigAccessData> ConfigDatas;
	const_cast<UObject*>(Object)->LoadConfig(nullptr /* ConfigClass */, nullptr /* Filename */,
		UE::LCPF_None /* PropagationFlags */, nullptr /* PropertyToLoad */, &ConfigDatas);
	BuildDependencies.Reserve(ConfigDatas.Num() + 1);
	for (const UE::ConfigAccessTracking::FConfigAccessData& ConfigData : ConfigDatas)
	{
		BuildDependencies.Add(UE::Cook::FCookDependency::Config(ConfigData));
	}

	// In addition to adding the config dependencies, add a dependency on the class schema. If the current class has
	// config fields A,B,C, we add dependencies on those config values. But if the class header is modified to have
	// additional config field D then we need to rebuild packages that depend on it to record the new dependency on D.
	UClass* NativeClass = Class;
	while (NativeClass && !NativeClass->IsNative())
	{
		NativeClass = NativeClass->GetSuperClass();
	}
	if (NativeClass)
	{
		BuildDependencies.Add(UE::Cook::FCookDependency::NativeClass(NativeClass));
	}

	Algo::Sort(BuildDependencies);
	BuildDependencies.SetNum(Algo::Unique(BuildDependencies));
	FBuildDependencySet Result;
	Result.SetNormalizedDependencies(MoveTemp(BuildDependencies));
	Result.SetValid(true);
	return Result;
}

}

bool LoadFromCompactBinary(FCbObjectView ObjectView, UE::Cook::FPackageArtifacts& Artifacts)
{
	using namespace UE::Cook;

	Artifacts.Empty();
	int32 Version = -1;

	for (FCbFieldViewIterator FieldView(ObjectView.CreateViewIterator()); FieldView; )
	{
		const FCbFieldViewIterator Last = FieldView;
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Version")))
		{
			Version = FieldView.AsInt32();
			if ((FieldView++).HasError() || Version != PackageArtifactsVersion)
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("HasSaveResults")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.bHasSaveResults))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("SaveBuildDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.SaveBuildDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("LoadBuildDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.LoadBuildDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("RuntimeDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.RuntimeDependencies))
			{
				return false;
			}
		}
		if (FieldView == Last)
		{
			++FieldView;
		}
	}
	if (Version == -1)
	{
		return false;
	}
	Artifacts.bValid = true;
	return true;
}

FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FPackageArtifacts& Artifacts)
{
	using namespace UE::Cook;

	Writer.BeginObject();
	Writer << "Version" << PackageArtifactsVersion;
	Writer << "HasSaveResults" << Artifacts.bHasSaveResults;
	if (Artifacts.SaveBuildDependencies.IsValid())
	{
		Writer << "SaveBuildDependencies" << Artifacts.SaveBuildDependencies;
	}
	if (Artifacts.LoadBuildDependencies.IsValid())
	{
		Writer << "LoadBuildDependencies" << Artifacts.LoadBuildDependencies;
	}
	if (!Artifacts.RuntimeDependencies.IsEmpty())
	{
		Writer << "RuntimeDependencies" << Artifacts.RuntimeDependencies;
	}

	Writer.EndObject();
	return Writer;
}

namespace UE::Cook
{

FCookDependencyGroups& FCookDependencyGroups::Get()
{
	static FCookDependencyGroups Singleton;
	return Singleton;
}

FCookDependencyGroups::FRecordedDependencies& FCookDependencyGroups::FindOrCreate(UPTRINT Key)
{
	return Groups.FindOrAdd(Key);
}

FBuildDefinitionList FBuildDefinitionList::Collect(UPackage* Package, const ITargetPlatform* TargetPlatform,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	using namespace UE::DerivedData;

	FBuildDefinitionList Result;

	// TODO_BuildDefinitionList: Calculate and store BuildDefinitionList on the PackageData, or collect it here from some other source.
	if (Result.Definitions.IsEmpty())
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("Not yet implemented"));
		return FBuildDefinitionList();
	}

	TArray<FBuildDefinition>& Defs = Result.Definitions;
	Algo::Sort(Defs, [](const FBuildDefinition& A, const FBuildDefinition& B)
		{
			return A.GetKey().Hash < B.GetKey().Hash;
		});

	return Result;
}

void FBuildDefinitionList::Empty()
{
	Definitions.Empty();
}

}

bool LoadFromCompactBinary(FCbObject&& Object, UE::Cook::FBuildDefinitionList& Definitions)
{
	using namespace UE::DerivedData;

	FCbField DefinitionsField = Object["BuildDefinitions"];
	FCbArray DefinitionsArrayField = DefinitionsField.AsArray();
	if (DefinitionsField.HasError())
	{
		return false;
	}
	TArray<FBuildDefinition>& Defs = Definitions.Definitions;
	Defs.Empty(DefinitionsArrayField.Num());
	for (FCbField& BuildDefinitionObj : DefinitionsArrayField)
	{
		FOptionalBuildDefinition BuildDefinition = FBuildDefinition::Load(TEXTVIEW("TargetDomainBuildDefinitionList"),
			BuildDefinitionObj.AsObject());
		if (!BuildDefinition)
		{
			Defs.Empty();
			return false;
		}
		Defs.Add(MoveTemp(BuildDefinition).Get());
	}

	return true;
}

FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FBuildDefinitionList& Definitions)
{
	using namespace UE::DerivedData;

	Writer.BeginObject();
	Writer.BeginArray("BuildDefinitions");
	for (const FBuildDefinition& BuildDefinition : Definitions.Definitions)
	{
		BuildDefinition.Save(Writer);
	}
	Writer.EndArray();
	return Writer;
}

namespace UE::Cook
{

void FIncrementalCookAttachments::Empty()
{
	Artifacts.Empty();
	BuildDefinitions.Empty();
}

void FIncrementalCookAttachments::AppendCommitAttachments(TArray<IPackageWriter::FCommitAttachmentInfo>& OutAttachments)
{
	if (Artifacts.IsValid())
	{
		FCbWriter Writer;
		Writer << Artifacts;
		IPackageWriter::FCommitAttachmentInfo& Attachment = OutAttachments.Emplace_GetRef();
		Attachment.Key = PackageArtifactsAttachmentKey;
		Attachment.Value = Writer.Save().AsObject();
	}

	if (!BuildDefinitions.Definitions.IsEmpty())
	{
		FCbWriter Writer;
		Writer << BuildDefinitions;
		IPackageWriter::FCommitAttachmentInfo& Attachment = OutAttachments.Emplace_GetRef();
		Attachment.Key = BuildDefinitionsAttachmentKey;
		Attachment.Value = Writer.Save().AsObject();
	}
}

FIncrementalCookAttachments FIncrementalCookAttachments::Collect(UPackage* Package,
	const ITargetPlatform* TargetPlatform, FSavePackageResultStruct* SaveResult,
	FGenerationHelper* GenerationHelper, bool bGenerated, TArray<FName>&& RuntimeDependencies)
{
	FIncrementalCookAttachments Result;

	Result.CommitStatus = IPackageWriter::ECommitStatus::NotCommitted;

	TArray<TPair<ELogVerbosity::Type, FString>> Messages;
	Result.Artifacts = FPackageArtifacts::Collect(Package, TargetPlatform, SaveResult,
		GenerationHelper, bGenerated, MoveTemp(RuntimeDependencies), &Messages);
	if (!Result.Artifacts.IsValid())
	{
		TStringBuilder<256> LogText;
		LogText << TEXT("Could not collect PackageArtifacts for package '") << Package->GetFName() << TEXT("'");
		JoinMessagesIntoErrorReason(LogText, Messages);

		// IterativeTODO: This error occurs due to dependencies on _Verse.
		// Raise Verbosity to Error once that is fixed.
		UE_LOG(LogCook, Verbose, TEXT("%s"), *LogText);
	}

	Result.BuildDefinitions = FBuildDefinitionList::Collect(Package, TargetPlatform);

	return Result;
}

void FIncrementalCookAttachments::Fetch(TArrayView<FName> PackageNames, const ITargetPlatform* TargetPlatform,
	ICookedPackageWriter* PackageWriter,
	TUniqueFunction<void(FName PackageName, FIncrementalCookAttachments&& Result)>&& Callback)
{
	using namespace UE::TargetDomain;

	struct FInProgressResult
	{
		FIncrementalCookAttachments Result;
		int ReceivedAttachmentCount = 0;
	};
	TMap<FName, FInProgressResult> InProgressResults;
	TArray<FUtf8StringView> RequestedAttachments = { PackageArtifactsAttachmentKey, BuildDefinitionsAttachmentKey };

	if (TargetPlatform || GEditorDomainOplog)
	{
		auto OnOplogAttachment =
			[PackageWriter, Callback = MoveTemp(Callback), RequestedAttachmentNum = RequestedAttachments.Num(), &InProgressResults]
			(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)
			{
				FInProgressResult& InProgressResult = InProgressResults.FindOrAdd(PackageName);
				InProgressResult.ReceivedAttachmentCount++;
				if (AttachmentKey == PackageArtifactsAttachmentKey)
				{
					if (PackageWriter)
					{
						InProgressResult.Result.CommitStatus = PackageWriter->GetCommitStatus(PackageName);
					}
					else
					{
						InProgressResult.Result.CommitStatus = Attachment ? IPackageWriter::ECommitStatus::Success
							: IPackageWriter::ECommitStatus::NotCommitted;
					}

					if (LoadFromCompactBinary(MoveTemp(Attachment), InProgressResult.Result.Artifacts))
					{
						InProgressResult.Result.Artifacts.PackageName = PackageName;
					}
				}
				else if (AttachmentKey == BuildDefinitionsAttachmentKey)
				{
					LoadFromCompactBinary(MoveTemp(Attachment), InProgressResult.Result.BuildDefinitions);
				}

				if (InProgressResult.ReceivedAttachmentCount == RequestedAttachmentNum)
				{
					Callback(PackageName, MoveTemp(InProgressResult.Result));
					InProgressResults.Remove(PackageName);
				}
			};

		if (PackageWriter)
		{
			PackageWriter->GetOplogAttachments(PackageNames,
				RequestedAttachments, OnOplogAttachment);
		}
		else
		{
			GEditorDomainOplog->GetOplogAttachments(PackageNames,
				RequestedAttachments, OnOplogAttachment);
		}
	}
	else
	{
		for (FName PackageName : PackageNames)
		{
			Callback(PackageName, FIncrementalCookAttachments());
		}
	}
	check(InProgressResults.Num() == 0);
}

} // namespace UE::Cook

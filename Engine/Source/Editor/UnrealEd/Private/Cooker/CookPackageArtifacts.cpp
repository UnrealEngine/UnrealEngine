// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookPackageArtifacts.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookConfigAccessTracker.h"
#include "Cooker/CookDependency.h"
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
constexpr uint32 PackageArtifactsVersion = 0x00000002;

static const FUtf8StringView PackageArtifactsAttachmentKey = UTF8TEXTVIEW("CookPackageArtifacts");
static const FUtf8StringView BuildDefinitionsAttachmentKey = UTF8TEXTVIEW("BuildDefinitionsAttachmentKey");

// Constructor/Destructor defined here in cpp rather than header so we can 
// avoid needing the definition of FCookDependency in the header; it is needed
// for construct/destruct of TArray<FCookDependency>.
FPackageArtifacts::FPackageArtifacts() = default;
FPackageArtifacts::~FPackageArtifacts() = default;
FPackageArtifacts::FPackageArtifacts(const FPackageArtifacts&) = default;
FPackageArtifacts::FPackageArtifacts(FPackageArtifacts&&) = default;
FPackageArtifacts& FPackageArtifacts::operator=(const FPackageArtifacts&) = default;
FPackageArtifacts& FPackageArtifacts::operator=(FPackageArtifacts&&) = default;


bool FPackageArtifacts::IsValid() const
{
	return bValid;
}

bool FPackageArtifacts::HasSaveResults() const
{
	return bHasSaveResults;
}

bool FPackageArtifacts::HasKeyMatch(const FAssetPackageData* OverrideAssetPackageData)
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
		ECurrentKeyResult Result = TryCalculateCurrentKey(OverrideAssetPackageData);
		if (Result != ECurrentKeyResult::Success)
		{
			CurrentKey.Reset();
			return false;
		}
	}
	return CurrentKey == StoredKey;
}

FPackageArtifacts::ECurrentKeyResult FPackageArtifacts::TryCalculateCurrentKey(
	const FAssetPackageData* OverrideAssetPackageData,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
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

	UE::EditorDomain::FPackageDigest PackageDigest = OverrideAssetPackageData ?
		UE::EditorDomain::CalculatePackageDigest(*OverrideAssetPackageData, PackageName) :
		EditorDomain->GetPackageDigest(PackageName);
	if (!PackageDigest.IsSuccessful())
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, PackageDigest.GetStatusString());
		return ECurrentKeyResult::Error;
	}
	KeyBuilder.Update(&PackageDigest.Hash, sizeof(PackageDigest.Hash));

	if (!ClassDependencies.IsEmpty())
	{
		TArray<FTopLevelAssetPath, TInlineAllocator<1>> ClassPaths;
		ClassPaths.Reserve(ClassDependencies.Num());
		for (const FString& ClassPathStr : ClassDependencies)
		{
			FTopLevelAssetPath& ClassPath = ClassPaths.Emplace_GetRef(ClassPathStr);
			if (!ClassPath.IsValid())
			{
				if (OutMessages)
				{
					OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
						TEXT("ClassDependency failed: %s is not a valid TopLevelAssetPath."), *ClassPathStr));
				}
				return ECurrentKeyResult::Error;
			}
		}
		FString AppendDigestError;
		if (!UE::EditorDomain::TryAppendClassDigests(KeyBuilder, ClassPaths, &AppendDigestError))
		{
			if (OutMessages)
			{
				OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
					TEXT("ClassDependency failed: %s"), *AppendDigestError));
			}
			return ECurrentKeyResult::Error;
		}
	}

	for (FName PackageDependency : BuildPackageDependencies)
	{
		PackageDigest = EditorDomain->GetPackageDigest(PackageDependency);
		if (PackageDigest.IsSuccessful())
		{
			KeyBuilder.Update(&PackageDigest.Hash, sizeof(PackageDigest.Hash));
			continue;
		}

		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(TEXT("Could not create PackageDigest for %s: %s"),
				*PackageDependency.ToString(), *PackageDigest.GetStatusString()));
		}
		return ECurrentKeyResult::Error;
	}

	FCoreRedirects::AppendHashOfRedirectsAffectingPackages(KeyBuilder, RuntimePackageDependencies);
	FCoreRedirects::AppendHashOfRedirectsAffectingPackages(KeyBuilder, ScriptPackageDependencies);
	FCoreRedirects::AppendHashOfRedirectsAffectingPackages(KeyBuilder, RedirectorsAffectingPackageDependencies);

	if (!ConfigDependencies.IsEmpty())
	{
#if UE_WITH_CONFIG_TRACKING
		using namespace UE::ConfigAccessTracking;
		FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
#endif
		for (const FString& ConfigDependency : ConfigDependencies)
		{
			FString Value;
#if UE_WITH_CONFIG_TRACKING
			Value = ConfigTracker.GetValue(ConfigDependency);
#endif
			uint8 Marker = 0;
			KeyBuilder.Update(&Marker, sizeof(Marker));
			if (!Value.IsEmpty())
			{
				KeyBuilder.Update(*Value, Value.Len() * sizeof(Value[0]));
			}
		}
	}

	ECurrentKeyResult Result = ECurrentKeyResult::Success;
	if (!CookDependencies.IsEmpty())
	{
		UE::Cook::FCookDependencyContext Context(&KeyBuilder,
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

		for (UE::Cook::FCookDependency& CookDependency : CookDependencies)
		{
			CookDependency.UpdateHash(Context);
		}
	}

	if (Result != ECurrentKeyResult::Error) // -V547
	{
		CurrentKey = KeyBuilder.Finalize();
	}
	return Result;
}

void FPackageArtifacts::Reset()
{
	BuildPackageDependencies.Reset();
	ConfigDependencies.Reset();
	RuntimePackageDependencies.Reset();
	ScriptPackageDependencies.Reset();
	RedirectorsAffectingPackageDependencies.Reset();
	PackageName = FName();
	StoredKey = FIoHash::Zero;
	CurrentKey = FIoHash::Zero;
	bValid = false;
}

void FPackageArtifacts::Empty()
{
	Reset();
	BuildPackageDependencies.Empty();
	ConfigDependencies.Empty();
	RuntimePackageDependencies.Empty();
	RedirectorsAffectingPackageDependencies.Empty();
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
	FSavePackageResultStruct* SaveResult, const FGeneratedPackageResultStruct* GeneratedResult,
	TArray<FName>&& RuntimeDependencies, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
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
	Result.PackageName = Package->GetFName();
	Result.bHasSaveResults = SaveResult != nullptr;
	enum class EBuildDependency
	{
		PackageOnly,
		Transitive,
	};

	TMap<FName, EBuildDependency> PackageBuildDependencies;

	TArray<FName> AssetDependencies;
	if (!GeneratedResult)
	{
		AssetRegistry->GetDependencies(Result.PackageName, AssetDependencies,
			UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
		RuntimeDependencies.Append(MoveTemp(AssetDependencies));
	}
	else
	{
		// GeneratedResult->PackageDependencies are already incorporated into the PackageHash of the generated
		// package by FCookGenerationInfo::CreatePackageHash, so we do not need to add them into the BuildDependencies
	}

#if UE_WITH_PACKAGE_ACCESS_TRACKING
	FPackageBuildDependencyTracker& Tracker = FPackageBuildDependencyTracker::Get();

	if (Tracker.IsEnabled())
	{
		TArray<TPair<FBuildDependencyAccessData, FResultProjectionList>> AccessDatas
			= Tracker.GetAccessDatas(Result.PackageName);

		PackageBuildDependencies.Reserve(AccessDatas.Num());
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
					PackageBuildDependencies.FindOrAdd(AccessData.ReferencedPackage, EBuildDependency::PackageOnly);
				}
				else if (ProjectionList.bHasAll)
				{
					// TObjectPtr UE::BuildProjection::All dependencies are added as transitive build dependencies.
					// We have to do this to be conservative, since we do not know which bytes from the target are
					// dependended upon and which of the target's build dependencies influence those bytes.
					PackageBuildDependencies.FindOrAdd(AccessData.ReferencedPackage) = EBuildDependency::Transitive;
				}
				else
				{
					for (FTopLevelAssetPath ClassPath : ProjectionList.Classes)
					{
						Result.ClassDependencies.Add(ClassPath.ToString());
					}

					for (FName ResultProjection : ProjectionList.ResultProjections)
					{
						if (ResultProjection == UE::Cook::ResultProjection::PackageAndClass)
						{
							PackageBuildDependencies.FindOrAdd(AccessData.ReferencedPackage, EBuildDependency::PackageOnly);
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
			PackageBuildDependencies.FindOrAdd(AssetDependency) = EBuildDependency::Transitive;
		}
	}

#if UE_WITH_CONFIG_TRACKING
	{
		using namespace UE::ConfigAccessTracking;
		FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
		if (ConfigTracker.IsEnabled())
		{
			TArray<FConfigAccessData> ConfigKeys = ConfigTracker.GetPackageRecords(Result.PackageName, TargetPlatform);
			Result.ConfigDependencies.Reserve(ConfigKeys.Num());
			for (const FConfigAccessData& ConfigKey : ConfigKeys)
			{
				Result.ConfigDependencies.Add(ConfigKey.FullPathToString());
			}
		}
	}
#endif
	if (SaveResult)
	{
		// Convert some FCookDependency types into our specially-handled dependencies, and put the more
		// generic ones into this->CookDependencies
		Result.CookDependencies.Reserve(SaveResult->CookDependencies.Num());

		// Additional dependencies can be added from SettingsObject dependencies. Add these included dependencies
		// to a followup list that we process in the second round, if they exist. Handle detecting cycles in the
		// included dependencies; cycle detection is currently simple: nested includes are not yet required
		// so give an error if we ever make it to a third round.
		TArray<UE::Cook::FCookDependency> NextIncludedDependenciesBuffer[2];
		TArray<UE::Cook::FCookDependency>* RemainingDependencies = &SaveResult->CookDependencies;
		int32 IncludedDependenciesRound = 0;
		constexpr int32 MaxNumberOfIncludedDependenciesRounds = 2;
		while (!RemainingDependencies->IsEmpty())
		{
			TArray<UE::Cook::FCookDependency>* NextIncludedDependencies =
				&NextIncludedDependenciesBuffer[IncludedDependenciesRound % UE_ARRAY_COUNT(NextIncludedDependenciesBuffer)];
			if (IncludedDependenciesRound++ > 0)
			{
				NextIncludedDependencies->Reset();
				if (IncludedDependenciesRound > MaxNumberOfIncludedDependenciesRounds)
				{
					if (OutMessages)
					{
						OutMessages->Emplace(ELogVerbosity::Error,
							TEXT("More rounds than expected when handling included dependencies."));
					}
					return FPackageArtifacts();
				}
			}

			for (UE::Cook::FCookDependency& CookDependency : *RemainingDependencies)
			{
				switch (CookDependency.GetType())
				{
				case UE::Cook::ECookDependency::TransitiveBuild:
				{
					// Build dependencies from a package to itself have a performance cost and serve no
					// purpose, so remove them. They can occur in some systems that naively add a build dependency
					// from one object to another without checking whether the second object is in the same package.
					FName DependencyPackageName = CookDependency.GetPackageName();
					if (DependencyPackageName == Result.PackageName)
					{
						continue;
					}
					if (CookDependency.IsAlsoAddRuntimeDependency())
					{
						RuntimeDependencies.Add(DependencyPackageName);
					}
					PackageBuildDependencies.FindOrAdd(DependencyPackageName) = EBuildDependency::Transitive;
					break;
				}
				case UE::Cook::ECookDependency::Package:
					// Add it as a PackageOnly build dependency (lowest level) unless a higher level already exists.
					PackageBuildDependencies.FindOrAdd(CookDependency.GetPackageName(), EBuildDependency::PackageOnly);
					break;
				case UE::Cook::ECookDependency::Config:
					Result.ConfigDependencies.Add(FString(CookDependency.GetConfigPath()));
					break;
				case UE::Cook::ECookDependency::SettingsObject:
				{
					const UObject* SettingsObject = CookDependency.GetSettingsObject();
					if (SettingsObject)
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
							IncludeDependencies.Artifacts = CollectSettingsObject(SettingsObject,
								&IncludeDependencies.Messages);
							IncludeDependencies.bInitialized = true;
						}
						if (!IncludeDependencies.Artifacts.IsValid())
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

						for (const UE::Cook::FCookDependency& IncludeDependency :
							IncludeDependencies.Artifacts.GetCookDependencies())
						{
							NextIncludedDependencies->Add(IncludeDependency);
						}
					}
					break;
				}
				case UE::Cook::ECookDependency::NativeClass:
					Result.ClassDependencies.Add(FString(CookDependency.GetClassPath()));
					break;
				default:
					Result.CookDependencies.Add(MoveTemp(CookDependency));
					break;
				}
			}
			RemainingDependencies = NextIncludedDependencies;
		}

		Result.RedirectorsAffectingPackageDependencies = SaveResult->UntrackedSoftPackageReferences;
		Result.RedirectorsAffectingPackageDependencies.Sort(FNameLexicalLess());
		Result.RedirectorsAffectingPackageDependencies.SetNum(Algo::Unique(Result.RedirectorsAffectingPackageDependencies));
	}

	Algo::Sort(Result.CookDependencies);
	Result.CookDependencies.SetNum(Algo::Unique(Result.CookDependencies));
	for (TPair<FName, EBuildDependency>& Pair : PackageBuildDependencies)
	{
		if (Pair.Key == Result.PackageName)
		{
			// Skip dependencies to self, for performance
			continue;
		}
		if (GetPackageMountPoint(Pair.Key) != EPackageMountPoint::Content)
		{
			// Skip script and temp packages
			continue;
		}

		TStringBuilder<256> PackagePath(EInPlace::InPlace, Pair.Key);
		UPackage* PackageObject = FindPackage(nullptr, *PackagePath);
		if (!PackageObject)
		{
			if (OutMessages)
			{
				TStringBuilder<256> ErrorText;
				ErrorText << TEXT("Package ") << PackagePath << TEXT(" does not exist.");
				OutMessages->Emplace(ELogVerbosity::Error, FString(*ErrorText));
			}

			return FPackageArtifacts();
		}

		if(PackageObject->HasAnyPackageFlags(PKG_NewlyCreated))
		{
			// If the package is a newly created package (in-memory package) then ignore it.
			// In-memory packages are ignored because we can't compute their digest. Only packages on disk have a digest.
			continue;
		}

		if (Pair.Value == EBuildDependency::Transitive)
		{
			Result.TransitiveBuildDependencies.Add(UE::Cook::FCookDependency::Package(Pair.Key));
		}
		else
		{
			Result.BuildPackageDependencies.Add(Pair.Key);
		}
	}
	Algo::Sort(Result.TransitiveBuildDependencies);
	Result.BuildPackageDependencies.Sort(FNameLexicalLess());
	Algo::Sort(Result.ConfigDependencies);
	Result.ConfigDependencies.SetNum(Algo::Unique(Result.ConfigDependencies));
	Algo::Sort(Result.ClassDependencies);
	Result.ClassDependencies.SetNum(Algo::Unique(Result.ClassDependencies));


	for (TArray<FName>::TIterator Iter(RuntimeDependencies); Iter; ++Iter)
	{
		FName PackageName = *Iter;
		EPackageMountPoint MountPoint = GetPackageMountPoint(PackageName);
		switch (MountPoint)
		{
		case EPackageMountPoint::GeneratedContent:
		case EPackageMountPoint::Content:
			Result.RuntimePackageDependencies.Add(PackageName);
			break;
		case EPackageMountPoint::Script:
			Result.ScriptPackageDependencies.Add(PackageName);
			break;
		default:
			break;
		}
	}
	Result.RuntimePackageDependencies.Sort(FNameLexicalLess());
	Result.RuntimePackageDependencies.SetNum(Algo::Unique(Result.RuntimePackageDependencies), EAllowShrinking::Yes);
	Result.ScriptPackageDependencies.Sort(FNameLexicalLess());
	Result.ScriptPackageDependencies.SetNum(Algo::Unique(Result.ScriptPackageDependencies), EAllowShrinking::Yes);

	const FAssetPackageData* AssetPackageData = GeneratedResult ? &GeneratedResult->AssetPackageData : nullptr;
	ECurrentKeyResult CurrentKeyResult = Result.TryCalculateCurrentKey(AssetPackageData, OutMessages);
	if (CurrentKeyResult == ECurrentKeyResult::Error)
	{
		return FPackageArtifacts();
	}
	Result.StoredKey = Result.CurrentKey;
	Result.bValid = true;

	return Result;
}

FPackageArtifacts FPackageArtifacts::CollectSettingsObject(const UObject* Object,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Object)
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null Object."));
		}
		return FPackageArtifacts();
	}

	UClass* Class = Object->GetClass();
	if (!Class->HasAnyClassFlags(CLASS_Config | CLASS_PerObjectConfig))
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a config class."), *Class->GetPathName()));
		}
		return FPackageArtifacts();
	}
	if (!Class->HasAnyClassFlags(CLASS_PerObjectConfig) && Object != Class->GetDefaultObject())
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a per-object-config class."), *Class->GetPathName()));
		}
		return FPackageArtifacts();
	}

	FPackageArtifacts Result;
	TArray<UE::ConfigAccessTracking::FConfigAccessData> ConfigDatas;
	const_cast<UObject*>(Object)->LoadConfig(nullptr /* ConfigClass */, nullptr /* Filename */,
		UE::LCPF_None /* PropagationFlags */, nullptr /* PropertyToLoad */, &ConfigDatas);
	Result.CookDependencies.Reserve(ConfigDatas.Num() + 1);
	for (const UE::ConfigAccessTracking::FConfigAccessData& ConfigData : ConfigDatas)
	{
		Result.CookDependencies.Add(UE::Cook::FCookDependency::Config(ConfigData));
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
		Result.CookDependencies.Add(UE::Cook::FCookDependency::NativeClass(NativeClass));
	}

	Algo::Sort(Result.CookDependencies);
	Result.CookDependencies.SetNum(Algo::Unique(Result.CookDependencies));
	Result.bValid = true;
	return Result;
}

}

bool LoadFromCompactBinary(FCbObjectView ObjectView, UE::Cook::FPackageArtifacts& Artifacts)
{
	using namespace UE::Cook;

	Artifacts.Reset();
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
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("StoredKey")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.StoredKey))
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
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("BuildPackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.BuildPackageDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("ConfigDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.ConfigDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("RuntimePackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.RuntimePackageDependencies))
			{
				return false;
			}
		}
		if (FieldView->GetName().Equals(UTF8TEXTVIEW("RedirectorsAffectingPackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.RedirectorsAffectingPackageDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("ScriptPackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.ScriptPackageDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("CookDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.CookDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("TransitiveBuildDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.TransitiveBuildDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("ClassDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.ClassDependencies))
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
	Writer << "StoredKey" << Artifacts.StoredKey;
	Writer << "HasSaveResults" << Artifacts.bHasSaveResults;
	if (!Artifacts.BuildPackageDependencies.IsEmpty())
	{
		Writer << "BuildPackageDependencies" << Artifacts.BuildPackageDependencies;
	}
	if (!Artifacts.ConfigDependencies.IsEmpty())
	{
		Writer << "ConfigDependencies" << Artifacts.ConfigDependencies;
	}
	if (!Artifacts.RuntimePackageDependencies.IsEmpty())
	{
		Writer << "RuntimePackageDependencies" << Artifacts.RuntimePackageDependencies;
	}
	if (!Artifacts.RedirectorsAffectingPackageDependencies.IsEmpty())
	{
		Writer << "RedirectorsAffectingPackageDependencies" << Artifacts.RedirectorsAffectingPackageDependencies;
	}
	if (!Artifacts.ScriptPackageDependencies.IsEmpty())
	{
		Writer << "ScriptPackageDependencies" << Artifacts.ScriptPackageDependencies;
	}
	if (!Artifacts.CookDependencies.IsEmpty())
	{
		Writer << "CookDependencies" << Artifacts.CookDependencies;
	}
	if (!Artifacts.TransitiveBuildDependencies.IsEmpty())
	{
		Writer << "TransitiveBuildDependencies" << Artifacts.TransitiveBuildDependencies;
	}
	if (!Artifacts.ClassDependencies.IsEmpty())
	{
		Writer << "ClassDependencies" << Artifacts.ClassDependencies;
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

void FBuildDefinitionList::Reset()
{
	Definitions.Reset();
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

void FIncrementalCookAttachments::Reset()
{
	Artifacts.Reset();
	BuildDefinitions.Reset();
}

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
	const FGeneratedPackageResultStruct* GeneratedResult, TArray<FName>&& RuntimeDependencies)
{
	FIncrementalCookAttachments Result;

	Result.CommitStatus = IPackageWriter::ECommitStatus::NotCommitted;

	TArray<TPair<ELogVerbosity::Type, FString>> Messages;
	Result.Artifacts = FPackageArtifacts::Collect(Package, TargetPlatform, SaveResult,
		GeneratedResult, MoveTemp(RuntimeDependencies), &Messages);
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

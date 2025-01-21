// Copyright Epic Games, Inc. All Rights Reserved.

#include "TargetDomain/TargetDomainUtils.h"

#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Set.h"
#include "Containers/SharedString.h"
#include "Containers/UnrealString.h"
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
#include "IO/IoDispatcher.h"
#include "IO/IoHash.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/PackageWriter.h"
#include "UObject/CoreRedirects.h"
#include "ZenStoreHttpClient.h"

namespace UE::TargetDomain
{

// Change TargetDomainVersion to a new guid when all TargetDomain keys in an incremental cook need to be invalidated
FGuid TargetDomainVersion(0xD5476CB0, 0xD7D4482F, 0x966DC671, 0xBBA1BC40);

// Bump CookDependenciesVersion version when the serialization of CookDependencies has changed and we want to add
// backwards compatibility rather than invalidating everything.
constexpr uint32 CookDependenciesVersion = 0x00000002;

static const FUtf8StringView CookDependenciesAttachmentKey = UTF8TEXTVIEW("CookDependencies");
static const FUtf8StringView BuildDefinitionsAttachmentKey = UTF8TEXTVIEW("BuildDefinitionsAttachmentKey");
/**
 * Reads / writes an oplog for EditorDomain BuildDefinitionLists.
 * TODO: Reduce duplication between this class and FZenStoreWriter
 */
class FEditorDomainOplog
{
public:
	FEditorDomainOplog();

	bool IsValid() const;
	void CommitPackage(FName PackageName, TArrayView<IPackageWriter::FCommitAttachmentInfo> Attachments);
	void GetOplogAttachments(TArrayView<FName> PackageName,
		TArrayView<FUtf8StringView> AttachmentKeys,
		TFunctionRef<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)> Callback);

private:
	struct FOplogEntry
	{
		struct FAttachment
		{
			const UTF8CHAR* Key;
			FIoHash Hash;
		};

		TArray<FAttachment> Attachments;
	};

	void InitializeRead();
	
	FCbAttachment CreateAttachment(FSharedBuffer AttachmentData);
	FCbAttachment CreateAttachment(FCbObject AttachmentData)
	{
		return CreateAttachment(AttachmentData.GetBuffer().ToShared());
	}

	static void StaticInit();
	static bool IsReservedOplogKey(FUtf8StringView Key);

	UE::FZenStoreHttpClient HttpClient;
	FCriticalSection Lock;
	TMap<FName, FOplogEntry> Entries;
	bool bConnectSuccessful = false;
	bool bInitializedRead = false;

	static TArray<const UTF8CHAR*> ReservedOplogKeys;
};
TUniquePtr<FEditorDomainOplog> GEditorDomainOplog;

// Constructor/Destructor defined here in cpp rather than header so we can 
// avoid needing the definition of FCookDependency in the header; it is needed
// for construct/destruct of TArray<FCookDependency>.
FCookDependencies::FCookDependencies() = default;
FCookDependencies::~FCookDependencies() = default;
FCookDependencies::FCookDependencies(const FCookDependencies&) = default;
FCookDependencies::FCookDependencies(FCookDependencies&&) = default;
FCookDependencies& FCookDependencies::operator=(const FCookDependencies&) = default;
FCookDependencies& FCookDependencies::operator=(FCookDependencies&&) = default;


bool FCookDependencies::IsValid() const
{
	return bValid;
}

bool FCookDependencies::HasSaveResults() const
{
	return bHasSaveResults;
}

bool FCookDependencies::HasKeyMatch(const FAssetPackageData* OverrideAssetPackageData)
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

FCookDependencies::ECurrentKeyResult FCookDependencies::TryCalculateCurrentKey(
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
		if (!PackageDigest.IsSuccessful())
		{
			if (OutMessages)
			{
				OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(TEXT("Could not create PackageDigest for %s: %s"),
					*PackageDependency.ToString(), *PackageDigest.GetStatusString()));
			}
			return ECurrentKeyResult::Error;
		}
		KeyBuilder.Update(&PackageDigest.Hash, sizeof(PackageDigest.Hash));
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

void FCookDependencies::Reset()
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

void FCookDependencies::Empty()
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

FCookDependencies FCookDependencies::Collect(UPackage* Package, const ITargetPlatform* TargetPlatform,
	FSavePackageResultStruct* SaveResult, const FGeneratedPackageResultStruct* GeneratedResult, 
	TArray<FName>&& RuntimeDependencies, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Package)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null package."));
		return FCookDependencies();
	}
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("AssetRegistry is unavailable."));
		return FCookDependencies();
	}
	FEditorDomain* EditorDomain = FEditorDomain::Get();
	if (!EditorDomain)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("EditorDomain is unavailable."));
		return FCookDependencies();
	}

	FCookDependencies Result;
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
					return FCookDependencies();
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
							return FCookDependencies();
						}

						for (const UE::Cook::FCookDependency& IncludeDependency :
							IncludeDependencies.Dependencies.GetCookDependencies())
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
		return FCookDependencies();
	}
	Result.StoredKey = Result.CurrentKey;
	Result.bValid = true;

	return Result;
}

FCookDependencies FCookDependencies::CollectSettingsObject(const UObject* Object,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Object)
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null Object."));
		}
		return FCookDependencies();
	}

	UClass* Class = Object->GetClass();
	if (!Class->HasAnyClassFlags(CLASS_Config | CLASS_PerObjectConfig))
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a config class."), *Class->GetPathName()));
		}
		return FCookDependencies();
	}
	if (!Class->HasAnyClassFlags(CLASS_PerObjectConfig) && Object != Class->GetDefaultObject())
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a per-object-config class."), *Class->GetPathName()));
		}
		return FCookDependencies();
	}

	FCookDependencies Result;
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

bool LoadFromCompactBinary(FCbObjectView ObjectView, UE::TargetDomain::FCookDependencies& Dependencies)
{
	using namespace UE::TargetDomain;

	Dependencies.Reset();
	int32 Version = -1;

	for (FCbFieldViewIterator FieldView(ObjectView.CreateViewIterator()); FieldView; )
	{
		const FCbFieldViewIterator Last = FieldView;
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Version")))
		{
			Version = FieldView.AsInt32();
			if ((FieldView++).HasError() || Version != CookDependenciesVersion)
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("StoredKey")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.StoredKey))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("HasSaveResults")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.bHasSaveResults))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("BuildPackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.BuildPackageDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("ConfigDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.ConfigDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("RuntimePackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.RuntimePackageDependencies))
			{
				return false;
			}
		}
		if (FieldView->GetName().Equals(UTF8TEXTVIEW("RedirectorsAffectingPackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.RedirectorsAffectingPackageDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("ScriptPackageDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.ScriptPackageDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("CookDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.CookDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("TransitiveBuildDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.TransitiveBuildDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("ClassDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies.ClassDependencies))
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
	Dependencies.bValid = true;
	return true;
}

FCbWriter& operator<<(FCbWriter& Writer, const UE::TargetDomain::FCookDependencies& CookDependencies)
{
	using namespace UE::TargetDomain;

	Writer.BeginObject();
	Writer << "Version" << CookDependenciesVersion;
	Writer << "StoredKey" << CookDependencies.StoredKey;
	Writer << "HasSaveResults" << CookDependencies.bHasSaveResults;
	if (!CookDependencies.BuildPackageDependencies.IsEmpty())
	{
		Writer << "BuildPackageDependencies" << CookDependencies.BuildPackageDependencies;
	}
	if (!CookDependencies.ConfigDependencies.IsEmpty())
	{
		Writer << "ConfigDependencies" << CookDependencies.ConfigDependencies;
	}
	if (!CookDependencies.RuntimePackageDependencies.IsEmpty())
	{
		Writer << "RuntimePackageDependencies" << CookDependencies.RuntimePackageDependencies;
	}
	if (!CookDependencies.RedirectorsAffectingPackageDependencies.IsEmpty())
	{
		Writer << "RedirectorsAffectingPackageDependencies" << CookDependencies.RedirectorsAffectingPackageDependencies;
	}
	if (!CookDependencies.ScriptPackageDependencies.IsEmpty())
	{
		Writer << "ScriptPackageDependencies" << CookDependencies.ScriptPackageDependencies;
	}
	if (!CookDependencies.CookDependencies.IsEmpty())
	{
		Writer << "CookDependencies" << CookDependencies.CookDependencies;
	}
	if (!CookDependencies.TransitiveBuildDependencies.IsEmpty())
	{
		Writer << "TransitiveBuildDependencies" << CookDependencies.TransitiveBuildDependencies;
	}
	if (!CookDependencies.ClassDependencies.IsEmpty())
	{
		Writer << "ClassDependencies" << CookDependencies.ClassDependencies;
	}

	Writer.EndObject();
	return Writer;
}

namespace UE::TargetDomain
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

bool LoadFromCompactBinary(FCbObject&& Object, UE::TargetDomain::FBuildDefinitionList& Definitions)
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

FCbWriter& operator<<(FCbWriter& Writer, const UE::TargetDomain::FBuildDefinitionList& Definitions)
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

namespace UE::TargetDomain
{

void FIncrementalCookAttachments::Reset()
{
	Dependencies.Reset();
	BuildDefinitions.Reset();
}

void FIncrementalCookAttachments::Empty()
{
	Dependencies.Empty();
	BuildDefinitions.Empty();
}

void FIncrementalCookAttachments::AppendCommitAttachments(TArray<IPackageWriter::FCommitAttachmentInfo>& OutAttachments)
{
	if (Dependencies.IsValid())
	{
		FCbWriter Writer;
		Writer << Dependencies;
		IPackageWriter::FCommitAttachmentInfo& Attachment = OutAttachments.Emplace_GetRef();
		Attachment.Key = CookDependenciesAttachmentKey;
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
	Result.Dependencies = FCookDependencies::Collect(Package, TargetPlatform, SaveResult,
		GeneratedResult, MoveTemp(RuntimeDependencies), &Messages);
	if (!Result.Dependencies.IsValid())
	{
		TStringBuilder<256> LogText;
		LogText << TEXT("Could not collect CookDependencies for package '") << Package->GetFName() << TEXT("'");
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
	struct FInProgressResult
	{
		FIncrementalCookAttachments Result;
		int ReceivedAttachmentCount = 0;
	};
	TMap<FName, FInProgressResult> InProgressResults;
	TArray<FUtf8StringView> RequestedAttachments = {CookDependenciesAttachmentKey, BuildDefinitionsAttachmentKey};

	if (TargetPlatform || GEditorDomainOplog)
	{
		auto OnOplogAttachment = 
		[PackageWriter, Callback = MoveTemp(Callback), RequestedAttachmentNum = RequestedAttachments.Num(), &InProgressResults]
		(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)
		{
			FInProgressResult& InProgressResult = InProgressResults.FindOrAdd(PackageName);
			InProgressResult.ReceivedAttachmentCount++;
			if (AttachmentKey == CookDependenciesAttachmentKey)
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

				if (LoadFromCompactBinary(MoveTemp(Attachment), InProgressResult.Result.Dependencies))
				{
					InProgressResult.Result.Dependencies.PackageName = PackageName;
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
				RequestedAttachments,OnOplogAttachment);
		}
		else
		{
			GEditorDomainOplog->GetOplogAttachments(PackageNames,
				RequestedAttachments,OnOplogAttachment);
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

bool IsIterativeEnabled(FName PackageName, bool bAllowAllClasses, const FAssetPackageData* OverrideAssetPackageData)
{
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		return false;
	}
	TOptional<FAssetPackageData> PackageDataOpt;
	if (!OverrideAssetPackageData)
	{
		PackageDataOpt = AssetRegistry->GetAssetPackageDataCopy(PackageName);
		if (!PackageDataOpt)
		{
			return false;
		}
		OverrideAssetPackageData = PackageDataOpt.GetPtrOrNull();
	}
	const FAssetPackageData& PackageData = *OverrideAssetPackageData;

	if (!bAllowAllClasses)
	{
		auto LogInvalidDueTo = [](FName PackageName, FName ClassPath)
			{
				UE_LOG(LogEditorDomain, Verbose, TEXT("NonIterative Package %s due to %s"), *PackageName.ToString(), *ClassPath.ToString());
			};

		UE::EditorDomain::FClassDigestMap& ClassDigests = UE::EditorDomain::GetClassDigests();
		FReadScopeLock ClassDigestsScopeLock(ClassDigests.Lock);
		for (FName ClassName : PackageData.ImportedClasses)
		{
			FTopLevelAssetPath ClassPath(WriteToString<256>(ClassName).ToView());
			UE::EditorDomain::FClassDigestData* ExistingData = nullptr;
			if (ClassPath.IsValid())
			{
				ExistingData = ClassDigests.Map.Find(ClassPath);
			}
			else if (!ClassName.IsNone())
			{
				// All classes are top-level objects, but user-defined structs are not top-level
				// objects.  In this code we don't need to handle user-defined structs because
				// we do not support deny-listing user-defined structs.  So if the ClassName is
				// not a top level asset, then ignore it.
				continue;
			}

			if (!ExistingData)
			{
				// !ExistingData -> !allowed, because caller has already called CalculatePackageDigest, so all
				// existing classes in the package have been added to ClassDigests.
				LogInvalidDueTo(PackageName, ClassName);
				return false;
			}
			if (!ExistingData->bNative)
			{
				// TODO: We need to add a way to mark non-native classes (there can be many of them) as allowed or denied.
				// Currently we are allowing them all, so long as their closest native is allowed. But this is not completely
				// safe to do, because non-native classes can add constructionevents that e.g. use the Random function.
				ExistingData = ClassDigests.Map.Find(ExistingData->ClosestNative);
				if (!ExistingData)
				{
					LogInvalidDueTo(PackageName, ClassName);
					return false;
				}
			}
			if (!ExistingData->bTargetIterativeEnabled)
			{
				LogInvalidDueTo(PackageName, ClassName);
				return false;
			}
		}
	}
	return true;
}

TArray<const UTF8CHAR*> FEditorDomainOplog::ReservedOplogKeys;

FEditorDomainOplog::FEditorDomainOplog()
#if UE_WITH_ZEN
: HttpClient(TEXT("localhost"), UE::Zen::FZenServiceInstance::GetAutoLaunchedPort() > 0 ? UE::Zen::FZenServiceInstance::GetAutoLaunchedPort() : 8558)
#else
: HttpClient(TEXT("localhost"), 8558)
#endif
{
	StaticInit();

	FString ProjectId = FApp::GetZenStoreProjectId();
	FString OplogId = TEXT("EditorDomain");

	FString RootDir = FPaths::RootDir();
	FString EngineDir = FPaths::EngineDir();
	FPaths::NormalizeDirectoryName(EngineDir);
	FString ProjectDir = FPaths::ProjectDir();
	FPaths::NormalizeDirectoryName(ProjectDir);
	FString ProjectPath = FPaths::GetProjectFilePath();
	FPaths::NormalizeFilename(ProjectPath);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	FString AbsServerRoot = PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*RootDir);
	FString AbsEngineDir = PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*EngineDir);
	FString AbsProjectDir = PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*ProjectDir);
	FString ProjectFilePath = PlatformFile.ConvertToAbsolutePathForExternalAppForRead(*ProjectPath);

#if UE_WITH_ZEN
	if (UE::Zen::IsDefaultServicePresent())
	{
		bool IsLocalConnection = HttpClient.GetZenServiceInstance().IsServiceRunningLocally();
		HttpClient.TryCreateProject(ProjectId, FStringView(), OplogId, AbsServerRoot, AbsEngineDir, AbsProjectDir, IsLocalConnection ? ProjectFilePath : FStringView());
		HttpClient.TryCreateOplog(ProjectId, OplogId, TEXT("") /*InOplogMarkerFile*/);
	}
#endif
}

void FEditorDomainOplog::InitializeRead()
{
	if (bInitializedRead)
	{
		return;
	}
	UE_LOG(LogEditorDomain, Display, TEXT("Fetching EditorDomain oplog..."));

	TFuture<FIoStatus> FutureOplogStatus = HttpClient.GetOplog().Next([this](TIoStatusOr<FCbObject> OplogStatus)
		{
			if (!OplogStatus.IsOk())
			{
				return OplogStatus.Status();
			}

			FCbObject Oplog = OplogStatus.ConsumeValueOrDie();

			for (FCbField& EntryObject : Oplog["entries"])
			{
				FUtf8StringView PackageName = EntryObject["key"].AsString();
				if (PackageName.IsEmpty())
				{
					continue;
				}
				FName PackageFName(PackageName);
				FOplogEntry& Entry = Entries.FindOrAdd(PackageFName);
				Entry.Attachments.Empty();

				for (FCbFieldView Field : EntryObject)
				{
					FUtf8StringView FieldName = Field.GetName();
					if (IsReservedOplogKey(FieldName))
					{
						continue;
					}
					if (Field.IsHash())
					{
						const UTF8CHAR* AttachmentId = UE::FZenStoreHttpClient::FindOrAddAttachmentId(FieldName);
						Entry.Attachments.Add({ AttachmentId, Field.AsHash() });
					}
				}
				Entry.Attachments.Shrink();
				check(Algo::IsSorted(Entry.Attachments, [](const FOplogEntry::FAttachment& A, const FOplogEntry::FAttachment& B)
					{
						return FUtf8StringView(A.Key).Compare(FUtf8StringView(B.Key), ESearchCase::IgnoreCase) < 0;
					}));
			}

			return FIoStatus::Ok;
		});
	FutureOplogStatus.Get();
	bInitializedRead = true;
}

FCbAttachment FEditorDomainOplog::CreateAttachment(FSharedBuffer AttachmentData)
{
	FCompressedBuffer CompressedBuffer = FCompressedBuffer::Compress(AttachmentData);
	check(!CompressedBuffer.IsNull());
	return FCbAttachment(CompressedBuffer);
}

void FEditorDomainOplog::StaticInit()
{
	if (ReservedOplogKeys.Num() > 0)
	{
		return;
	}

	ReservedOplogKeys.Append({ UTF8TEXT("key") });
	Algo::Sort(ReservedOplogKeys, [](const UTF8CHAR* A, const UTF8CHAR* B)
		{
			return FUtf8StringView(A).Compare(FUtf8StringView(B), ESearchCase::IgnoreCase) < 0;
		});;
}

bool FEditorDomainOplog::IsReservedOplogKey(FUtf8StringView Key)
{
	int32 Index = Algo::LowerBound(ReservedOplogKeys, Key,
		[](const UTF8CHAR* Existing, FUtf8StringView Key)
		{
			return FUtf8StringView(Existing).Compare(Key, ESearchCase::IgnoreCase) < 0;
		});
	return Index != ReservedOplogKeys.Num() &&
		FUtf8StringView(ReservedOplogKeys[Index]).Equals(Key, ESearchCase::IgnoreCase);
}

bool FEditorDomainOplog::IsValid() const
{
	return HttpClient.IsConnected();
}

void FEditorDomainOplog::CommitPackage(FName PackageName, TArrayView<IPackageWriter::FCommitAttachmentInfo> Attachments)
{
	FScopeLock ScopeLock(&Lock);

	FCbPackage Pkg;

	TArray<FCbAttachment, TInlineAllocator<2>> CbAttachments;
	int32 NumAttachments = Attachments.Num();
	FOplogEntry& Entry = Entries.FindOrAdd(PackageName);
	Entry.Attachments.Empty(NumAttachments);
	if (NumAttachments)
	{
		TArray<const IPackageWriter::FCommitAttachmentInfo*, TInlineAllocator<2>> SortedAttachments;
		SortedAttachments.Reserve(NumAttachments);
		for (const IPackageWriter::FCommitAttachmentInfo& AttachmentInfo : Attachments)
		{
			SortedAttachments.Add(&AttachmentInfo);
		}
		SortedAttachments.Sort([](const IPackageWriter::FCommitAttachmentInfo& A, const IPackageWriter::FCommitAttachmentInfo& B)
			{
				return A.Key.Compare(B.Key, ESearchCase::IgnoreCase) < 0;
			});
		CbAttachments.Reserve(NumAttachments);
		for (const IPackageWriter::FCommitAttachmentInfo* AttachmentInfo : SortedAttachments)
		{
			const FCbAttachment& CbAttachment = CbAttachments.Add_GetRef(CreateAttachment(AttachmentInfo->Value));
			check(!IsReservedOplogKey(AttachmentInfo->Key));
			Pkg.AddAttachment(CbAttachment);
			Entry.Attachments.Add(FOplogEntry::FAttachment{
				UE::FZenStoreHttpClient::FindOrAddAttachmentId(AttachmentInfo->Key), CbAttachment.GetHash() });
		}
	}

	FCbWriter PackageObj;
	FString PackageNameKey = PackageName.ToString();
	PackageNameKey.ToLowerInline();
	PackageObj.BeginObject();
	PackageObj << "key" << PackageNameKey;
	for (int32 Index = 0; Index < NumAttachments; ++Index)
	{
		FCbAttachment& CbAttachment = CbAttachments[Index];
		FOplogEntry::FAttachment& EntryAttachment = Entry.Attachments[Index];
		PackageObj << EntryAttachment.Key << CbAttachment;
	}
	PackageObj.EndObject();

	FCbObject Obj = PackageObj.Save().AsObject();
	Pkg.SetObject(Obj);
	HttpClient.AppendOp(Pkg);
}

// Note that this is destructive - we yank out the buffer memory from the 
// IoBuffer into the FSharedBuffer
FSharedBuffer IoBufferToSharedBuffer(FIoBuffer& InBuffer)
{
	InBuffer.EnsureOwned();
	const uint64 DataSize = InBuffer.DataSize();
	uint8* DataPtr = InBuffer.Release().ValueOrDie();
	return FSharedBuffer{ FSharedBuffer::TakeOwnership(DataPtr, DataSize, FMemory::Free) };
};

void FEditorDomainOplog::GetOplogAttachments(TArrayView<FName> PackageNames,
	TArrayView<FUtf8StringView> AttachmentKeys,
	TFunctionRef<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)> Callback)
{
	const int MaximumHashCount = PackageNames.Num() * AttachmentKeys.Num();
	TArray<FIoHash> AttachmentHashes;
	AttachmentHashes.Reserve(MaximumHashCount);
	struct FAttachmentHashParam
	{
		FName PackageName;
		FUtf8StringView AttachmentKey;

		FAttachmentHashParam(const FName& InPackageName, FUtf8StringView InAttachmentKey)
		: PackageName(InPackageName), AttachmentKey(InAttachmentKey)
		{
		}
	};
	TMultiMap<FIoHash, FAttachmentHashParam> AttachmentHashParams;
	AttachmentHashParams.Reserve(MaximumHashCount);

	TArray<FAttachmentHashParam> InvalidAttachmentHashParams;
	InvalidAttachmentHashParams.Reserve(MaximumHashCount);

	TArray<const UTF8CHAR*, TInlineAllocator<2>> AttachmentIds;
	for (FUtf8StringView AttachmentKey : AttachmentKeys)
	{
		AttachmentIds.Add(UE::FZenStoreHttpClient::FindAttachmentId(AttachmentKey));
	}

	{
		FScopeLock _(&Lock);
		InitializeRead();

		for (FName PackageName : PackageNames)
		{
			FOplogEntry* Entry = Entries.Find(PackageName);

			for (int32 InputAttachmentIndex = 0; InputAttachmentIndex < AttachmentKeys.Num(); ++InputAttachmentIndex)
			{
				FUtf8StringView AttachmentKey = AttachmentKeys[InputAttachmentIndex];
				const UTF8CHAR* AttachmentId = AttachmentIds[InputAttachmentIndex];

				FIoHash AttachmentHash;
				ON_SCOPE_EXIT
				{
					if (AttachmentHash.IsZero())
					{
						InvalidAttachmentHashParams.Emplace(PackageName, AttachmentKey);
					}
					else
					{
						AttachmentHashes.Add(AttachmentHash);
						AttachmentHashParams.Emplace(AttachmentHash, FAttachmentHashParam{PackageName, AttachmentKey});
					}
				};

				if (!Entry || !AttachmentId)
				{
					continue;
				}

				FUtf8StringView AttachmentIdView(AttachmentId);

				int32 AttachmentIndex = Algo::LowerBound(Entry->Attachments, AttachmentIdView,
					[](const FOplogEntry::FAttachment& Existing, FUtf8StringView AttachmentIdView)
					{
						return FUtf8StringView(Existing.Key).Compare(AttachmentIdView, ESearchCase::IgnoreCase) < 0;
					});
				if (AttachmentIndex == Entry->Attachments.Num())
				{
					continue;
				}
				const FOplogEntry::FAttachment& Existing = Entry->Attachments[AttachmentIndex];
				if (!FUtf8StringView(Existing.Key).Equals(AttachmentIdView, ESearchCase::IgnoreCase))
				{
					continue;
				}
				AttachmentHash = Existing.Hash;
			}
		}
	}

	// Invoke the callback for all invalid attachment hashes
	for (FAttachmentHashParam& InvalidAttachmentHashParam : InvalidAttachmentHashParams)
	{
		Callback(InvalidAttachmentHashParam.PackageName, InvalidAttachmentHashParam.AttachmentKey, FCbObject());
	}
	
	if (AttachmentHashes.IsEmpty())
	{
		return;
	}

	HttpClient.ReadChunks(AttachmentHashes, [Callback,&AttachmentHashParams](const FIoHash& RawHash, TIoStatusOr<FIoBuffer> Result)
	{
		for (auto It(AttachmentHashParams.CreateConstKeyIterator(RawHash)); It; ++It)
		{
			const FAttachmentHashParam& Param = It.Value();
			if (!Result.IsOk())
			{
				Callback(Param.PackageName, Param.AttachmentKey, FCbObject());
				continue;
			}

			FIoBuffer Buffer = Result.ConsumeValueOrDie();
			if (Buffer.DataSize() == 0)
			{
				Callback(Param.PackageName, Param.AttachmentKey, FCbObject());
				continue;
			}
			FSharedBuffer SharedBuffer = IoBufferToSharedBuffer(Buffer);
			Callback(Param.PackageName, Param.AttachmentKey, FCbObject(SharedBuffer));
		}
	});
}

void CommitEditorDomainCookAttachments(FName PackageName, TArrayView<IPackageWriter::FCommitAttachmentInfo> Attachments)
{
	if (!GEditorDomainOplog)
	{
		return;
	}
	GEditorDomainOplog->CommitPackage(PackageName, Attachments);
}

void CookInitialize()
{
	bool bCookAttachmentsEnabled = true;
	GConfig->GetBool(TEXT("EditorDomain"), TEXT("CookAttachmentsEnabled"), bCookAttachmentsEnabled, GEditorIni);
	if (bCookAttachmentsEnabled)
	{
		GEditorDomainOplog = MakeUnique<FEditorDomainOplog>();
		if (!GEditorDomainOplog->IsValid())
		{
			UE_LOG(LogEditorDomain, Display, TEXT("Failed to connect to ZenServer; EditorDomain oplog is unavailable."));
			GEditorDomainOplog.Reset();
		}
	}
}


} // namespace UE::TargetDomain

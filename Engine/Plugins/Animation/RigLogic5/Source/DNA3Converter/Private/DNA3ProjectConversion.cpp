// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3ProjectConversion.h"

#include "DNA3Asset.h"
#include "DNA3AssetFactory.h"
#include "DNA3AssetImportData.h"
#include "DNA3AssetUserData.h"
#include "DNA3Editor.h"
#include "DNA3ImportSteps.h"
#include "DNA3LegacyDNAConverter.h"
#include "DNA3ScriptResult.h"
#include "DNA3VendoredRevisions.h"
#include "DNA.h"
#include "DNAAsset.h"
#include "DNAAssetUserData.h"
#include "DNACommon.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DNA3ProjectConversion)

namespace UE::DNA3Converter::Private
{
	// The legacy objects converted between two collections of garbage.
	constexpr int32 NumObjectsBetweenCollections = 50;

	// The script packages whose referencers still use the legacy plugin: the anim graph node lives in
	// RigLogicDeveloper; the anim node, the control rig unit and the legacy DNA classes in RigLogicModule. The
	// registry records a package's dependency on every script package but CoreUObject, Engine, BlueprintGraph and
	// UnrealEd, so these referencers are found without a load.
	const TCHAR* const LegacyGraphNodePackage = TEXT("/Script/RigLogicDeveloper");
	const TCHAR* const LegacyRuntimePackage = TEXT("/Script/RigLogicModule");

	struct FConversion
	{
		const FDNA3ProjectConversionConfig& Config;
		FFeedbackContext* Warn;
		IAssetRegistry& Registry;
		FDNA3LegacyDNAConverter Converter;
		TStrongObjectPtr<UDNA3AssetFactory> Factory;
		FDNA3ProjectConversionReport Report;
		// The packages holding the legacy node or unit, found ahead of any attachment.
		int32 NumLegacyUsers = 0;

		FConversion(const FDNA3ProjectConversionConfig& InConfig, FFeedbackContext* InWarn, IAssetRegistry& InRegistry) :
			Config(InConfig),
			Warn(InWarn),
			Registry(InRegistry),
			Factory(UE::DNA3Converter::MakeFactoryAskingNobody())
		{
			Converter.ConversionConfig.bKeepLegacyUserData = Config.bKeepLegacyUserData;
			Converter.ConversionConfig.bUseSourceControl = !Config.bNoSourceControl;
			Converter.ConversionConfig.bAttachEveryMesh = true;
		}

		// A report line, logged; the line of a refusal's own cause is logged as an Error where it arose.
		void Add(TArray<FString>& Section, ELogVerbosity::Type Verbosity, const FString& Line)
		{
			Section.Add(Line);
			UE::DNA3Editor::Private::LogImportLine(Warn, Verbosity, Line);
		}

		bool UnderPaths(FName PackageName) const
		{
			const FString Name = PackageName.ToString();
			for (const FString& Path : Config.Paths)
			{
				if (Name == Path || Name.StartsWith(Path + TEXT("/")))
				{
					return true;
				}
			}
			return false;
		}

		TArray<FAssetData> AssetsOf(FName PackageName) const
		{
			TArray<FAssetData> Assets;
			Registry.GetAssetsByPackageName(PackageName, Assets);
			return Assets;
		}

		bool IsMeshPackage(FName PackageName) const
		{
			for (const FAssetData& Asset : AssetsOf(PackageName))
			{
				if (Asset.IsInstanceOf(USkeletalMesh::StaticClass()))
				{
					return true;
				}
			}
			return false;
		}

		void ReportLegacyUsers()
		{
			TArray<FName> GraphHolders;
			Registry.GetReferencers(FName(LegacyGraphNodePackage), GraphHolders);
			TArray<FName> RuntimeUsers;
			Registry.GetReferencers(FName(LegacyRuntimePackage), RuntimeUsers);
			for (const FName Holder : GraphHolders)
			{
				if (!UnderPaths(Holder))
				{
					continue;
				}
				for (const FAssetData& Asset : AssetsOf(Holder))
				{
					++NumLegacyUsers;
					Add(Report.ToEditByHand, ELogVerbosity::Display, FString::Printf(TEXT("%s (%s): an anim graph holding the legacy RigLogic node; by hand: delete the node, place RigLogic 5, relink the two pose pins, set LOD Threshold"),
						*Asset.GetObjectPathString(), *Asset.AssetClassPath.ToString()));
				}
			}
			for (const FName User : RuntimeUsers)
			{
				// A mesh or a legacy asset is the conversion's own subject; an anim graph is named above.
				if (!UnderPaths(User) || GraphHolders.Contains(User))
				{
					continue;
				}
				for (const FAssetData& Asset : AssetsOf(User))
				{
					if (Asset.IsInstanceOf(USkeletalMesh::StaticClass()) || Asset.IsInstanceOf(UDNA::StaticClass()))
					{
						continue;
					}
					++NumLegacyUsers;
					Add(Report.ToEditByHand, ELogVerbosity::Display, FString::Printf(TEXT("%s (%s): uses the legacy RigLogic module (a control rig's RigLogic unit, which has no RigLogic 5 unit, or a blueprint reading the legacy DNA); edit by hand"),
						*Asset.GetObjectPathString(), *Asset.AssetClassPath.ToString()));
				}
			}
		}

		// Each setting of a legacy asset its conversion does not carry, where it is not the default: the coordinate
		// system is carried as the system offered, the LOD limit as MinLOD and MaxLOD.
		void ReportConfiguration(const UDNA& Legacy)
		{
			const UDNA* Default = GetDefault<UDNA>();
			const FName Carried[] = {
				GET_MEMBER_NAME_CHECKED(FDNAConfig, CoordinateSystemTransformPolicy),
				GET_MEMBER_NAME_CHECKED(FDNAConfig, CoordinateSystem),
				GET_MEMBER_NAME_CHECKED(FDNAConfig, RotationSign),
				GET_MEMBER_NAME_CHECKED(FDNAConfig, RotationSequence),
				GET_MEMBER_NAME_CHECKED(FDNAConfig, FaceWindingOrder),
				GET_MEMBER_NAME_CHECKED(FDNAConfig, MaxLODPerPlatform),
				GET_MEMBER_NAME_CHECKED(FDNAConfig, MinLODPerPlatform)};
			// FDNAConfig's struct through UDNA's property: FDNAConfig is declared without the legacy module's export macro.
			const FStructProperty* DNAConfig = CastFieldChecked<FStructProperty>(UDNA::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UDNA, DNAConfig)));
			TArray<FString> Names;
			for (TFieldIterator<FProperty> It(DNAConfig->Struct); It; ++It)
			{
				if (!It->HasAnyPropertyFlags(CPF_Transient) && !TArrayView<const FName>(Carried).Contains(It->GetFName()) &&
					!It->Identical_InContainer(&Legacy.DNAConfig, &Default->DNAConfig))
				{
					Names.Add(FString(TEXT("DNAConfig.")) + It->GetName());
				}
			}
			for (TFieldIterator<FProperty> It(UDNA::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_EditConst) && It->GetFName() != GET_MEMBER_NAME_CHECKED(UDNA, DNAConfig) &&
					!It->Identical_InContainer(&Legacy, Default))
				{
					Names.Add(It->GetName());
				}
			}
			if (!Names.IsEmpty())
			{
				Add(Report.ToEditByHand, ELogVerbosity::Display, FString::Printf(TEXT("%s: not carried, not the default: %s; by hand: Project Settings > RigLogic 5"),
					*Legacy.GetPathName(), *FString::Join(Names, TEXT(", "))));
			}
		}

		// The earlier conversion standing as <Legacy>_DNA3, read from the registry: whether it names Legacy, and at
		// which DNA3Tools revision.
		bool EarlierConversion(const FAssetData& Legacy, FName DNA3Package, FString& OutRevision) const
		{
			for (const FAssetData& Asset : AssetsOf(DNA3Package))
			{
				FString From;
				if (Asset.IsInstanceOf(UDNA3Asset::StaticClass()) && Asset.GetTagValue(FName(UE::DNA3Module::ConvertedFromTagName), From) &&
					From == Legacy.GetSoftObjectPath().ToString())
				{
					Asset.GetTagValue(FName(UE::DNA3Module::DNA3ToolsRevisionTagName), OutRevision);
					return true;
				}
			}
			return false;
		}

		// Done: the conversion stands at this build's revision, every mesh referring to the legacy asset refers to
		// it too, and none refers to the legacy asset any more unless the legacy user data is kept.
		bool IsDone(const FAssetData& Legacy, FName DNA3Package) const
		{
			FString Revision;
			if (!EarlierConversion(Legacy, DNA3Package, Revision) || Revision != TEXT(DNA3LIB_DNA3TOOLS_REVISION))
			{
				return false;
			}
			TArray<FName> Referencers;
			Registry.GetReferencers(Legacy.PackageName, Referencers);
			for (const FName Referencer : Referencers)
			{
				if (!IsMeshPackage(Referencer))
				{
					continue;
				}
				TArray<FName> Dependencies;
				Registry.GetDependencies(Referencer, Dependencies);
				if (!Config.bKeepLegacyUserData || !Dependencies.Contains(DNA3Package))
				{
					return false;
				}
			}
			return true;
		}

		// A dry run reports what the run would: its lines are the run's but for the verb of the CONVERTED line.
		void ConvertObject(UObject* LegacyObject, bool bEarlierKept)
		{
			const FDNA3LegacyPreflight Preflight = Converter.Preflight(LegacyObject, Warn);
			if (!Preflight.Refusal.IsEmpty())
			{
				// Preflight logged it.
				Report.Refused.Add(Preflight.Refusal);
				return;
			}
			if (const UDNA* Legacy = Cast<UDNA>(Preflight.ConvertedFrom))
			{
				ReportConfiguration(*Legacy);
			}
			const FString From = Preflight.ConvertedFrom->GetPathName();
			UDNA3Asset* Asset = bEarlierKept ? Preflight.Earlier : nullptr;
			if (!Config.bDryRun)
			{
				if (Asset == nullptr)
				{
					Asset = Converter.Convert(Preflight, *Factory, Warn).Asset;
				}
				if (Asset == nullptr)
				{
					Add(Report.Refused, ELogVerbosity::Display, FString::Printf(TEXT("%s: the import made no asset"), *From));
					return;
				}
				// A kept conversion is saved only where its file is missing, and added where the depot lacks it.
				if (!Converter.Save(*Asset, Warn))
				{
					Add(Report.Refused, ELogVerbosity::Display, FString::Printf(TEXT("%s: converted into %s, not saved, attached to no mesh"), *From, *Preflight.PackageName));
					return;
				}
			}
			TArray<FString> Attached;
			for (USkeletalMesh* Mesh : Preflight.Meshes)
			{
				const bool bHadLegacyUserData = Mesh->GetAssetUserData<UDNAAssetUserData>() != nullptr || Mesh->GetAssetUserData<UDNAAsset>() != nullptr;
				if (!Config.bDryRun && !Converter.Attach(*Asset, *Mesh, Warn))
				{
					Add(Report.Refused, ELogVerbosity::Display, FString::Printf(TEXT("%s: converted into %s, not attached"), *Mesh->GetPathName(), *Preflight.PackageName));
					continue;
				}
				Attached.Add(Mesh->GetPathName());
				if (bHadLegacyUserData && !Config.bKeepLegacyUserData && NumLegacyUsers > 0)
				{
					Add(Report.Warnings, ELogVerbosity::Warning, FString::Printf(TEXT("WARNING %s: its legacy user data is removed while %d packages hold the legacy RigLogic node or unit (TO EDIT BY HAND): a legacy node evaluating it passes the pose through from now on"),
						*Mesh->GetPathName(), NumLegacyUsers));
				}
			}
			const TCHAR* Verb = Config.bDryRun ? (bEarlierKept ? TEXT("would keep") : TEXT("would convert into")) : (bEarlierKept ? TEXT("kept") : TEXT("converted into"));
			// A kept conversion carries nothing: its LOD limit is the one it holds.
			const UDNA* LegacyAsset = Cast<UDNA>(Preflight.ConvertedFrom);
			const FString Carried = LegacyAsset != nullptr && !bEarlierKept ? UE::DNA3Converter::DescribeCarried(UE::DNA3Converter::LODLimitOf(LegacyAsset->DNAConfig)) : FString();
			Add(Report.Converted, ELogVerbosity::Display, FString::Printf(TEXT("%s: %s %s (%s), attached to %s, the legacy user data %s%s%s"),
				*From, Verb, *Preflight.PackageName, Preflight.Source.Conversion.IsEmpty() ? TEXT("no report entry") : *Preflight.Source.Conversion,
				Attached.IsEmpty() ? TEXT("no mesh") : *FString::Join(Attached, TEXT(", ")), Config.bKeepLegacyUserData ? TEXT("kept") : TEXT("removed"),
				Carried.IsEmpty() ? TEXT("") : TEXT(", the LOD limit carried: "), *Carried));
			if (!Config.bKeepLegacyUserData && Attached.Num() == Preflight.Meshes.Num() && Cast<UDNA>(Preflight.ConvertedFrom) != nullptr)
			{
				Add(Report.ToEditByHand, ELogVerbosity::Display, FString::Printf(TEXT("%s: no mesh names it any more; left as it is, remove it by hand"), *From));
			}
		}

		void ConvertAsset(const FAssetData& Legacy)
		{
			const FName DNA3Package(*(Legacy.PackagePath.ToString() / (Legacy.AssetName.ToString() + TEXT("_DNA3"))));
			if (IsDone(Legacy, DNA3Package))
			{
				Add(Report.Skipped, ELogVerbosity::Display, FString::Printf(TEXT("%s: already converted into %s and attached"), *Legacy.GetObjectPathString(), *DNA3Package.ToString()));
				return;
			}
			FString Revision;
			const bool bEarlier = EarlierConversion(Legacy, DNA3Package, Revision);
			const bool bEarlierKept = bEarlier && (Revision == TEXT(DNA3LIB_DNA3TOOLS_REVISION) || !Config.bReconvert);
			if (bEarlier && !bEarlierKept)
			{
				UE_LOGF(LogDNA3Editor, Display, "%ls: converted again over its conversion by DNA3Tools %ls (-Reconvert)", *Legacy.GetObjectPathString(), *Revision);
			}
			else if (bEarlierKept && Revision != TEXT(DNA3LIB_DNA3TOOLS_REVISION))
			{
				UE_LOGF(LogDNA3Editor, Display, "%ls: its conversion by DNA3Tools %ls is kept; -Reconvert converts it again", *Legacy.GetObjectPathString(), *Revision);
			}
			ConvertObject(Legacy.GetAsset(), bEarlierKept);
		}

		// A mesh embedding the older UDNAAsset, loaded; done where it carries the DNA3 user data of a conversion of
		// itself at this build's revision and, unless kept, no legacy user data.
		void ConvertEmbedding(USkeletalMesh& Mesh)
		{
			if (Mesh.GetAssetUserData<UDNAAssetUserData>() != nullptr)
			{
				return;
			}
			const UDNA3AssetUserData* UserData = Mesh.GetAssetUserData<UDNA3AssetUserData>();
			const UDNA3Asset* Earlier = UserData != nullptr ? UserData->DNA3Asset.Get() : nullptr;
			const bool bOfItself = Earlier != nullptr && Earlier->AssetImportData != nullptr && Earlier->AssetImportData->ConvertedFrom == FSoftObjectPath(&Mesh);
			const bool bAtThisRevision = bOfItself && Earlier->AssetImportData->DNA3ToolsRevision == TEXT(DNA3LIB_DNA3TOOLS_REVISION);
			const bool bEmbeds = Mesh.GetAssetUserData<UDNAAsset>() != nullptr;
			if (bAtThisRevision && (!bEmbeds || Config.bKeepLegacyUserData))
			{
				Add(Report.Skipped, ELogVerbosity::Display, FString::Printf(TEXT("%s: already converted into %s and attached"), *Mesh.GetPathName(), *Earlier->GetPathName()));
				return;
			}
			if (bEmbeds)
			{
				ConvertObject(&Mesh, bOfItself && (bAtThisRevision || !Config.bReconvert));
			}
		}
	};
}

namespace UE::DNA3Converter
{
	FDNA3ProjectConversionReport ConvertProject(const FDNA3ProjectConversionConfig& Config, FFeedbackContext* Warn)
	{
		using namespace Private;

		FDNA3ProjectConversionConfig Searched = Config;
		if (Searched.Paths.IsEmpty())
		{
			Searched.Paths.Add(TEXT("/Game"));
		}
		for (FString& Path : Searched.Paths)
		{
			Path.RemoveFromEnd(TEXT("/"));
		}
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		// Rescanned: the done decision reads the dependencies the files hold now, not those an earlier scan took.
		Registry.ScanPathsSynchronous(Searched.Paths, true);
		Registry.WaitForCompletion();

		FConversion Conversion(Searched, Warn, Registry);
		Conversion.ReportLegacyUsers();

		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.bRecursiveClasses = true;
		for (const FString& Path : Searched.Paths)
		{
			Filter.PackagePaths.Add(FName(*Path));
		}
		Filter.ClassPaths.Add(UDNA::StaticClass()->GetClassPathName());
		TArray<FAssetData> LegacyAssets;
		Registry.GetAssets(Filter, LegacyAssets);
		for (int32 Index = 0; Index < LegacyAssets.Num(); ++Index)
		{
			Conversion.ConvertAsset(LegacyAssets[Index]);
			if ((Index + 1) % NumObjectsBetweenCollections == 0)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}
		}
		if (Searched.bAllMeshes)
		{
			Filter.ClassPaths.Reset();
			Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
			TArray<FAssetData> Meshes;
			Registry.GetAssets(Filter, Meshes);
			for (int32 Index = 0; Index < Meshes.Num(); ++Index)
			{
				if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(Meshes[Index].GetAsset()))
				{
					Conversion.ConvertEmbedding(*Mesh);
				}
				if ((Index + 1) % NumObjectsBetweenCollections == 0)
				{
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				}
			}
		}
		Conversion.Add(Conversion.Report.ToEditByHand, ELogVerbosity::Display, TEXT("C++ calling USkelMeshDNAUtils (GetMeshDNA, GetMeshDNAAsset, GetDNAReader, SetDNAReader) is beyond an asset scan: search the project's sources by hand"));
		return MoveTemp(Conversion.Report);
	}
}

void UDNA3ProjectConversionResult::Complete(FDNA3ProjectConversionReport&& InValue)
{
	check(IsInGameThread());
	if (InValue.ExitCode() == 0)
	{
		MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
		return;
	}
	FDNA3ScriptResult Refusal;
	Refusal.Status = EDNA3ScriptStatus::ConversionRefused;
	Refusal.Message = FString::Printf(TEXT("%d refused"), InValue.Refused.Num());
	Value = MoveTemp(InValue);
	SetError(UE::DNA3Module::DescribeScriptResult(Refusal));
}

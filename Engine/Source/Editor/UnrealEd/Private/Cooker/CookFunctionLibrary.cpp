// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookFunctionLibrary.h"

#include "Commandlets/Commandlet.h"
#include "Cooker/AsyncIODelete.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookDirector.h"
#include "Cooker/CookFunctionLibraryBlueprint.h"
#include "Cooker/CookGlobalDependencies.h"
#include "Cooker/CookPackageArtifacts.h"
#include "Cooker/CookSandbox.h"
#include "Cooker/EditorCookHost.h"
#include "Cooker/LooseCookedPackageWriter.h"
#include "CookOnTheSide/CookLog.h"
#include "Editor/EditorEngine.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LooseFilesCookArtifactView.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Serialization/BasePackageWriter.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/FieldPath.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealTypePrivate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CookFunctionLibraryBlueprint)

extern UNREALED_API UEditorEngine* GEditor;

namespace UE::Private
{
	void SaveDepsToFile(const UE::Cook::FPackageArtifacts& Artifacts, const FString& Filename)
	{
		FCbWriter Writer;
		Writer.BeginObject();
		Writer << "CookTestSnapshot" << Artifacts;
		Writer.EndObject();
		TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateDebugFileWriter(*Filename));
		Writer.Save(*FileArchive);
	}

	bool LoadDepsFromFile(UE::Cook::FPackageArtifacts& Artifacts, const FString& Filename)
	{
		TArray<uint8> Data;
		{
			TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileReader(*Filename));
			Data.SetNum(FileArchive->TotalSize());
			FileArchive->Serialize(Data.GetData(), Data.Num());
		}

		FSharedBuffer SharedBuffer = FSharedBuffer::MakeView(MakeMemoryView(Data)); // strange boilerplate, i don't understand it
		FCbObject CbObject(SharedBuffer);
		FCbField TestSnapshot = CbObject["CookTestSnapshot"];
		return LoadFromCompactBinary(TestSnapshot.AsObject(), Artifacts);
	}

	FString GetDepsFilename(const UObject* Object, const FString& TempRoot, const FString& DestinationSubfolder)
	{
		return FPaths::ConvertRelativePathToFull(
			FPaths::Combine(TempRoot, DestinationSubfolder, Object->GetPackage()->GetName() + TEXT(".cookdeps")));
	}
}

void UCookFunctionLibrary::CookAsset(UObject* Object, const FString& ForPlatform, const FString& DestinationSubfolder, const FString& CookCommandlineArgs)
{
	UE::Cook::Internal::CookAsset(Object, ForPlatform, DestinationSubfolder, CookCommandlineArgs);
}

namespace UE::Cook::Internal
{

void CookAsset(UObject* Object, const FString& ForPlatform, const FString& DestinationSubfolder, const FString& CookCommandlineArgs)
{
	if (Object == nullptr)
	{
		UE_LOGF(LogCook, Warning, "CookAsset expected an object to cook, but received nullptr");
		return;
	}

	ITargetPlatformManagerModule* PMM = GetTargetPlatformManager();
	if (PMM == nullptr)
	{
		return;
	}

	UPackage* Package = Cast<UPackage>(Object);
	if (!Package)
	{
		Package = Object->GetPackage();
	}

	if (Package == GetTransientPackage())
	{
		UE_LOGF(LogCook, Warning, 
			"CookAsset cannot cook the transient package: %ls", *Object->GetPathName());
		return;
	}

	const FString TempRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp/")));
	const FString OutputName = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(TempRoot, DestinationSubfolder, Package->GetName() + TEXT(".uasset")));
	const FString DepsFilename = UE::Private::GetDepsFilename(Object, TempRoot, DestinationSubfolder + "_" + ForPlatform);
	if (!FPathViews::IsParentPathOf(TempRoot, OutputName))
	{
		UE_LOGF(LogCook, Warning,
			"Invalid DestinationSubfolder %ls passed to CookAsset. DestinationSubfolder must be a relative path that stays under Saved/Temp.",
			*DestinationSubfolder);
		return;
	}
	if (!FPathViews::IsParentPathOf(TempRoot, DepsFilename))
	{
		UE_LOGF(LogCook, Warning,
			"Invalid ForPlatform %ls passed to CookAsset. ForPlatform is used in the filepath name and must not have '/..' or '\\..' substrings.",
			*ForPlatform);
		return;
	}

	const ITargetPlatform* TargetPlatform = PMM->FindTargetPlatform(*ForPlatform);
	if (!TargetPlatform)
	{
		TargetPlatform = PMM->GetRunningTargetPlatform();
		if (!TargetPlatform)
		{
			UE_LOGF(LogCook, Warning, 
				"Could not find any platform to cook for when requested to cook %ls", 
				*ForPlatform);
			return;
		}
		else
		{
			UE_LOGF(LogCook, Warning, 
				"Could not find requested platform %ls, fell back to %ls!", 
				*ForPlatform, *TargetPlatform->IniPlatformName());
		}
	}

	// Since FCookDependency is no longer lazy-initialized on first access, we have to initialize it explicitly.
	Dependency::Private::CookInitialize();

	bool bUnversioned = false;
	if (!CookCommandlineArgs.IsEmpty())
	{
		TArray<FString> Tokens;
		TArray<FString> Switches;
		UCommandlet::ParseCommandLine(*CookCommandlineArgs, Tokens, Switches);
		if (Tokens.Num() > 0)
		{
			UE_LOGF(LogCook, Warning, 
				"CookAsset does not expect tokens - they have been discarded: %ls",
				*FString::Join(Tokens, TEXT(" ")));
		}
		if (Switches.Num() > 0)
		{
			bUnversioned = (Switches.RemoveSingle(TEXT("UNVERSIONED")) == 1);
			if (Switches.Num() > 0)
			{
				UE_LOGF(LogCook, Warning, 
					"CookAsset found switches it does not yet support - they have been discarded: %ls",
					*FString::Join(Switches, TEXT(" ")));
			}
		}
	}

	// FPackageArtifacts::Collect below includes the global dependencies hash in the package's key. Without a
	// FCookDirector session nothing else calculates it; use the cooker's default RequiredReachability.
	CalculateGlobalDependenciesHash(TargetPlatform, ERequiredReachability::UsedInGame, bUnversioned,
		false /* bEnableLogging */);

	// TODO: Create an ICookInfo provider that does not require FCookDirector and pass it in so we can collect
	// manual BuildDependencies.
	ICookInfo* CookInfo = nullptr; // TODO: NeedSimpleCookInfoClass
	FArchiveCookContext ArchiveCookContext(Package,
		UE::Cook::ECookType::ByTheBook,
		UE::Cook::ECookingDLC::No, // used only by UMaterialInterface::Serialize, we could expose via command line arguments
		TargetPlatform, CookInfo);
	FArchiveCookData CookData(*TargetPlatform, ArchiveCookContext);

	class FCookerInterface : public UE::PackageWriter::Private::ICookerInterface
	{
	public:
		virtual EPackageWriterResult CookerBeginCacheForCookedPlatformData(
			UE::PackageWriter::Private::FBeginCacheForCookedPlatformDataInfo& Info) override
		{
			return EPackageWriterResult::Success; // saving will fail if we don't say good things happened
		}
		virtual void RegisterDeterminismHelper(ICookedPackageWriter* PackageWriter, UObject* SourceObject,
			const TRefCountPtr<UE::Cook::IDeterminismHelper>& DeterminismHelper) override
		{
		}
		virtual bool IsDeterminismDebug() const override
		{
			return false;
		}
		virtual void WriteFileOnCoordinator(const UE::PackageWriter::Private::FWriteFileData& FileData,
			FMD5& AccumulatedHash, const TRefCountPtr<FPackageHashes>& PackageHashes,
			IPackageWriter::EWriteOptions WriteOptions) override
		{
			UE::PackageWriter::Private::HashAndWrite(FileData, AccumulatedHash, PackageHashes, WriteOptions);
		}
		virtual UE::Cook::ICookSandbox* GetCookSandbox() override
		{
			return nullptr;
		}
		virtual bool InternalTryReadClassesOfExportsInUnloadedPackage(FName PackageName,
			TMap<FString, FString>& OutObjectPathToClassPath) const override
		{
			return false;
		}
	};
	FCookerInterface CookerInterface;

	// The AsyncIODelete object optimizes the cleaning of the saved/cook directory. Happily not relevant
	// for callers of this function, but an important optimization for the cook commandlet.
	TUniquePtr<FAsyncIODelete> AsyncIODelete = MakeUnique<FAsyncIODelete>(); 

	// The writer and the sandbox take the root directory of the cook output. The cooked files are still written to
	// OutputName, which the save below passes as the package's filename.
	const FString OutputRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(TempRoot, DestinationSubfolder));
	const FString MetadataDirectory = FPaths::Combine(OutputRoot, TEXT("Metadata"));
	TArray<TSharedRef<IPlugin> > PluginsToRemap; // none?
	TUniquePtr<UE::Cook::FCookSandbox> SandboxFileObj = MakeUnique<UE::Cook::FCookSandbox>(OutputRoot, PluginsToRemap);
	FLooseCookedPackageWriter* LooseWriter = new FLooseCookedPackageWriter(
		OutputRoot,
		MetadataDirectory,
		TargetPlatform,
		*AsyncIODelete, 
		*SandboxFileObj,
		MakeShared<FLooseFilesCookArtifactView>());
	LooseWriter->SetCooker(&CookerInterface);

	// ~FSavePackageContext will delete the loose writer, hence naked new above:
	FSavePackageContext SaveContext(TargetPlatform, LooseWriter); 
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public;
	SaveArgs.bForceByteSwapping = (!TargetPlatform->IsLittleEndian()) ^ (!PLATFORM_LITTLE_ENDIAN);;
	SaveArgs.bWarnOfLongFilename = false;
	SaveArgs.SaveFlags = SAVE_AllowTimeout;
	SaveArgs.ArchiveCookData = &CookData;
	SaveArgs.bSlowTask = true;
	SaveArgs.SavePackageContext = &SaveContext;
	if(bUnversioned)
	{
		SaveArgs.SaveFlags |= SAVE_Unversioned;
	}

	TArray<TPair<ELogVerbosity::Type, FString>> Messages;
	FBuildResultDependenciesMap LoadDependencies = FBuildDependencySet::CollectLoadedPackage(Package, &Messages);

	// TODO: Execute the asynchronous transformation steps that packages go through after loading and before saving
	// BeginCacheForCookedPlatformData(); // Call once on each object
	// IsCachedCookedPlatformDataLoaded(); // Call on each object until it returns true

	// We'll need to support this if we want to support cook diffing or incrementalvalidate, 
	// but for now it's not needed:
	// SaveContext.PackageWriter->UpdateSaveArguments(SaveArgs);
	
	// The platform determines whether it wants editor only data, but lets restore the package
	// flag at the end of this function:
	const bool bWasFilterEditorOnly = Package->HasAllPackagesFlags(PKG_FilterEditorOnly);
	if(!TargetPlatform->HasEditorOnlyData())
	{
		Package->SetPackageFlags(PKG_FilterEditorOnly); 
	}
	
	ICookedPackageWriter::FBeginPackageInfo Info;
	Info.PackageName = Package->GetFName();
	Info.LooseFilePath = OutputName;
	LooseWriter->BeginPackage(Info);

	FSavePackageResultStruct Result = GEditor->Save(Package, Package->FindAssetInPackage(), *OutputName, SaveArgs);
	if (!Result.IsSuccessful())
	{
		UE_LOGF(LogCook, Warning, "Saving failed - asset not cooked!");
	}
	else
	{
		ICookedPackageWriter::FCommitPackageInfo CommitInfo;
		CommitInfo.Status = IPackageWriter::ECommitStatus::Success;
		CommitInfo.PackageName = Package->GetFName();
		CommitInfo.WriteOptions = IPackageWriter::EWriteOptions::Write;
		LooseWriter->CommitPackage(MoveTemp(CommitInfo)); // please clap

		// FGenerationHelper is used to support the creation of generated 
		// streamingcells from WorldPartition. Supporting streaming cells would require 
		// several other changes to this function, and is not the priority of this 
		// routine at this time.
		UE::Cook::FGenerationHelper* GenerationHelper = nullptr;
		bool bGenerated = false;
		Messages.Reset();

		// TODO: Call OnCookEvent(ECookEvent::PlatformLoadDependencies) on every object in the package, as is done in
		// FSaveCookedPackageContext::CalculateCookDependencies.
		// Doing this requires implementing the NeedSimpleCookInfoClass TODO first.
		FBuildResultDependenciesMap& BuildResultDependencies = Result.BuildResultDependencies;
		BuildResultDependencies.Append(LoadDependencies);
		// TODO: Populate RuntimeDependencies in the same way they are calculated in
		// FSaveCookedPackageContext::CalculateCookDependencies
		TArray<FName> RuntimeDependencies;

		FEditorCookHost Host;
		FPackageArtifacts Deps = FPackageArtifacts::Collect(Host, Package, TargetPlatform,
			MoveTemp(BuildResultDependencies), true /* bHasSaveResult */, Result.UntrackedSoftPackageReferences,
			GenerationHelper, bGenerated, MoveTemp(RuntimeDependencies), false /* bOnlyReportedRuntimeDependencies */,
			&Messages);
		if (!Deps.IsValid())
		{
			TStringBuilder<256> ErrorMessage;
			ErrorMessage << TEXT("Error collecting cook dependencies:");
			for (TPair<ELogVerbosity::Type, FString>& MessagePair : Messages)
			{
				ErrorMessage << TEXT("\n\t") << MessagePair.Value;
			}
			UE_LOGF(LogCook, Warning, "%ls", *ErrorMessage);
		}

		// persist cook dependencies along side the loose files we wrote above..
		UE::Private::SaveDepsToFile(Deps, DepsFilename);

		UPackage::WaitForAsyncFileWrites();
	}

	if (bWasFilterEditorOnly)
	{
		Package->SetPackageFlags(PKG_FilterEditorOnly);
	}
	else
	{
		Package->ClearPackageFlags(PKG_FilterEditorOnly);
	}
}

static FAutoConsoleCommand CookAssetCommand(
	TEXT("cook.cookasset"),
	TEXT("Cook a single package with UCookFunctionLibrary::CookAsset, into Saved/Temp/<DestinationSubfolder>. ")
	TEXT("Usage: cook.cookasset <PackageName> [Platform] [DestinationSubfolder]. Default Platform is the editor's running platform. Default DestinationSubfolder is \"CookAsset\"."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.IsEmpty())
		{
			UE_LOGF(LogCook, Warning,
				"Usage: cook.cookasset <PackageName> [Platform] [DestinationSubfolder]");
			return;
		}

		FString Platform = Args.IsValidIndex(1) ? Args[1] : FString();
		if (Platform.IsEmpty())
		{
			if (const ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform())
			{
				Platform = RunningPlatform->PlatformName();
			}
		}
		const FString DestinationSubfolder = Args.IsValidIndex(2) ? Args[2] : FString(TEXT("CookAsset"));

		UPackage* Package = LoadPackage(nullptr, *Args[0], LOAD_None);
		if (!Package)
		{
			UE_LOGF(LogCook, Warning, "cook.cookasset: could not load package %ls.", *Args[0]);
			return;
		}

		CookAsset(Package, Platform, DestinationSubfolder, FString());
		// CookAsset reports failures with its own warnings.
		UE_LOGF(LogCook, Display, "cook.cookasset: finished %ls for %ls; output is in %ls.", *Package->GetName(), *Platform,
			*FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp"),
				DestinationSubfolder)));
	}));

} // namespace UE::Cook::Internal


// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VNITestHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "TestUtils/PlaceholderObjectForContentScope.h"
#include "ULangUEUtils.h"
#include "VerseContentScope.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMIntrinsics.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMProgram.h"

// VNI specific includes
#include "IVerseNativeModule.h"
#include "VVMAssembler.h"
#include "VerseInteropTypes.h"
#include "uLang/HostServices/FileSystem.h"
#include "uLang/Parser/ParserPass.h"
#include "uLang/SemanticAnalyzer/IRGeneratorPass.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "uLang/SourceProject/SourceProjectWriter.h"
#include "uLang/Toolchain/ModularFeatureManager.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
static TOptional<verse::FTransientContentScopeGuard> ScopeGuard;

// Initialize and build the Verse code associated with this project
void FVNITestHelper::Begin()
{
	using namespace uLang;
	using namespace ::Verse::Names;

	// Enable Franken GC just for these tests. This mirrors FHeap::Initialize.
	Verse::FIOContext Context = Verse::FIOContext::CreateForManualStackScanning();
	Context.AcquireAccessForManualStackScanning();
	UE::GC::EnableFrankenGCMode(true);

	// Create an active content scope.
	static UPlaceholderObjectForContentScope* PlaceholderObject = UPlaceholderObjectForContentScope::MakeRooted();
	ScopeGuard.Emplace(PlaceholderObject);

	// Set up file system
	const TSRef<IFileSystem> FileSystem = TSRef<CFileSystem>::New();

	// Register the tool chain passes
	const uLang::TModularFeatureRegHandle<uLang::CParserPass> Parser;
	const uLang::TModularFeatureRegHandle<uLang::CSemanticAnalyzerPass> SemanticAnalyzer;
	const uLang::TModularFeatureRegHandle<uLang::CIrGeneratorPass> IrGenerator;
	const uLang::TModularFeatureRegHandle<FVerseVmAssembler> Assembler;

	// Create a build manager
	const SBuildManagerParams Params;
	const TSRef<CProgramBuildManager> BuildManager = TSRef<CProgramBuildManager>::New(Params);

	// Create a source project with all the VNI packages
	IVerseNativeModule& VerseNativeModule = IVerseNativeModule::Get();
	const ::TArray<const FVniPackageDesc*> AllVNIPackages = VerseNativeModule.GetAllVniPackages();
	const TSRef<CSourceProject> Project = TSRef<CSourceProject>::New("VerseRuntimeTests");
	const TSRef<CDiagnostics> Diagnostics = TSRef<CDiagnostics>::New();
	for (const FVniPackageDesc* VNIPackageDesc : AllVNIPackages)
	{
		const FVniPackageName& PackageName = VNIPackageDesc->Name;
		const SPackageDesc PackageDesc{
			._Name = FULangConversionUtils::TCharToULangStr(*GetVersePackageNameForVni(
				FStringView(PackageName.MountPointName), FStringView(PackageName.CppModuleName))),
			._PublicName = "",
			._DirPath = FULangConversionUtils::FStringToULangStr(FPaths::ConvertRelativePathToFull(VNIPackageDesc->VerseDirectoryPath)),
			._FilePaths = {},
			._Settings = {
						   ._VersePath = FULangConversionUtils::TCharToULangStr(VNIPackageDesc->VersePath),
						   ._VerseScope = uLang::EVerseScope(VNIPackageDesc->VerseScope),
						   ._Role = uLang::EPackageRole::Source,
						   ._VerseVersion = {},
						   ._UploadedAtFNVersion = {},
						   ._bTreatModulesAsImplicit = false,
						   ._DependencyPackages = {},
						   ._VniDestDir = FULangConversionUtils::TCharToULangStr(VNIPackageDesc->Name.CppModuleName),
						   ._bAllowExperimental = true,
						   ._bEnableVNI = VNIPackageDesc->bEnableVNI,
						   },
		};

		CSourceProject::SPackage& Package = Project->_Packages.AddDefaulted_GetRef();
		Package._Package = TSRef<CSourceFilePackage>::New(PackageDesc, FileSystem, Diagnostics);
		for (const FVniPackageName& DependencyName : MakeArrayView(VNIPackageDesc->Dependencies, VNIPackageDesc->NumDependencies))
		{
			Package._Package->AddDependencyPackage(FULangConversionUtils::TCharToULangStr(*GetVersePackageNameForVni(
				FStringView(DependencyName.MountPointName), FStringView(DependencyName.CppModuleName))));
		}
	}

	// Now build
	BuildManager->SetSourceProject(Project);
	SBuildResults Results = BuildManager->Build(SBuildParams(), Diagnostics);
	check(!Diagnostics->HasErrors());
}

// Release generated code and deinitialize
void FVNITestHelper::End()
{
	Verse::FRunningContext Context = Verse::FRunningContextPromise{};
	Verse::GlobalProgram->Reset(Context);
	ScopeGuard.Reset();
	Verse::VIntrinsics::Initialize(Context);
	Verse::VTask::BindStructTrivial(Context);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// it can happen that after GC and then recompilation, UPackages will receive the exact same object indices again
	// Because FLoadedPackageRef stores only PackageObjectIndex but not a serial number like TWeakObjPtr
	// which will lead to malfunction in the AsyncLoader's GlobalImportStore
	// To work around this bug, let's allocate a dummy object so that object indices will be different next time we compile
	UPackage* DummyPackage = NewObject<UPackage>(GetTransientPackage(), NAME_None);

	// Disable FrankenGC and release the context for other tests to run.
	UE::GC::EnableFrankenGCMode(false);
	Verse::FIOContext IOContext = Context.RelinquishAccessForManualStackScanning();
	IOContext.ReleaseForManualStackScanning();
}

Verse::VFunction& FVNITestHelper::FindFunctionChecked(Verse::FRunningContext Context, const char* QualifiedName)
{
	// Temporary hack using Verse::GlobalProgram
	const Verse::VPackage* Package = Verse::GlobalProgram->LookupPackage("Engine/VerseRuntimeTests");
	check(Package);
	// Function names are decorated twice: Once with the scope path they are defined in,
	// and once with the scope path of their base definition (usually these two are the same)
	Verse::VFunction* Function = Package->LookupDefinition<Verse::VFunction>(
		Verse::Names::GetDecoratedName<UTF8CHAR>("/Verse.org/Tests/VerseRuntimeTests/BasicVNI", QualifiedName).ToView());
	check(Function);
	return *Function;
}
#endif

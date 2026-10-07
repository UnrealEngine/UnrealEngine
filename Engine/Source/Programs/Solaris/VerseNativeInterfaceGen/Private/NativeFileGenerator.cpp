// Copyright Epic Games, Inc. All Rights Reserved.

#include "NativeFileGenerator.h"
#include "FileWriters.h"
#include "NativeInterfaceWriter.h"
#include "VniLogFile.h"

#include "uLang/Common/Text/StringUtils.h"
#include "uLang/Common/Text/Unicode.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/HostServices/CmdLineUtils.h"
#include "uLang/HostServices/FileSystem.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticEnumeration.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticScope.h"
#include "uLang/Semantics/SemanticTypes.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Toolchain/CommandLine.h"

namespace
{

//-------------------------------------------------------------------------------------------------
void EmitDefinition(
	uLang::IFileSystem& FileSystem,
	bool bUseVerseBPVM,
	const uLang::TSRef<uLang::CSemanticProgram>& SemProgram,
	FVniManifest& PackageManifest,
	uLang::CDefinition& Definition,
	const uLang::CUTF8String& DefinitionName,
	const uLang::CAstNode* DefinitionAstNode,
	FDiagnosticsProxy& Diagnostics)
{
	FDiagnosticsProxy::FScopedDiagLocus ScopedEnumerationDiag = Diagnostics.PushDiagnosticAst(DefinitionAstNode);
	FVniFileWriter VniFileWriter = FVniFileWriter::MakeForDefinition(Definition, DefinitionName);
	FUhtFileWriter& UhtFileWriter = PackageManifest.GetUHTWriter(Definition);
	FNativeInterfaceWriter CodeWriter(SemProgram, PackageManifest.APIMacro, bUseVerseBPVM, Diagnostics);

	{
		FFileWriterRollback VniRollback(VniFileWriter);
		FFileWriterRollback UhtRollback(UhtFileWriter);
		switch (Definition.GetKind())
		{
		case uLang::CDefinition::EKind::Class:
		{
			const uLang::CClass& Class = Definition.AsChecked<uLang::CClass>();
			if (Class.IsInterface())
			{
				CodeWriter.WriteInterface(&Class, VniFileWriter, UhtFileWriter);
			}
			else
			{
				CodeWriter.WriteClass(Class, VniFileWriter, UhtFileWriter);
			}
			break;
		}
		case uLang::CDefinition::EKind::Enumeration: CodeWriter.WriteEnumeration(&Definition.AsChecked<uLang::CEnumeration>(), VniFileWriter, UhtFileWriter); break;
		case uLang::CDefinition::EKind::Function:
		{
			const uLang::CFunction& Function = Definition.AsChecked<uLang::CFunction>();
			if (uLang::CExprClassDefinition* BodyClassDefinition = Function.GetBodyClassDefinitionIr())
			{
				if (BodyClassDefinition->_Class.IsInterface())
				{
					CodeWriter.WriteInterface(&BodyClassDefinition->_Class, VniFileWriter, UhtFileWriter);
				}
				else
				{
					CodeWriter.WriteClass(BodyClassDefinition->_Class, VniFileWriter, UhtFileWriter);
				}
			}
			else
			{
				// Note that native functions are handled by the class or module that contains them, so this only needs to handle native parametric types.
				ULANG_ERRORF("Native function %s has unhandled definition node %s.",
					uLang::GetQualifiedNameString(Definition).AsCString(),
					Function.GetBodyIr()->GetErrorDesc().AsCString());
			}
			break;
		}
		case uLang::CDefinition::EKind::Data:
		case uLang::CDefinition::EKind::Enumerator:
		case uLang::CDefinition::EKind::Module:
		case uLang::CDefinition::EKind::ModuleAlias:
		case uLang::CDefinition::EKind::TypeAlias:
		case uLang::CDefinition::EKind::TypeVariable:
		case uLang::CDefinition::EKind::Union:
		case uLang::CDefinition::EKind::UnionVariant:
			ULANG_ERRORF("Unhandled definition kind %s for %s.",
				uLang::DefinitionKindAsCString(Definition.GetKind()),
				uLang::GetQualifiedNameString(Definition).AsCString());
		default:
			ULANG_UNREACHABLE();
		};
	}

	if (PackageManifest.VstPackage->_bEnableVNI)
	{
		VniFileWriter.SaveOutput(FileSystem, Diagnostics, PackageManifest);
	}
}

} // internal namespace


//-------------------------------------------------------------------------------------------------
// FNativeFileGenerator
//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------
FNativeFileGenerator::FNativeFileGenerator(const uLang::TSRef<uLang::CSemanticProgram>& InSemProgram, const uLang::TSRef<uLang::IFileSystem>& InFileSystem, const uLang::TSRef<uLang::CDiagnostics>& OutDiagnostics)
	: SemProgram(InSemProgram)
	, FileSystem(InFileSystem)
	, Diagnostics(OutDiagnostics)
{
}


//-------------------------------------------------------------------------------------------------
FVniManifest& FNativeFileGenerator::GetPackageManifest(const Verse::Vst::Package& InVstPackage)
{
	using namespace uLang;

	ULANG_ASSERTF(InVstPackage._VniDestDir, "The package '%s' doesn't have a directory defined", InVstPackage._Name.AsCString());

	// Try to find the package from the manifest first
	uLang::TUPtr<FVniManifest>* FoundManifest = PackageToManifest.Find(&InVstPackage);
	if (FoundManifest != nullptr)
	{
		return **FoundManifest;
	}

	// If we find an existing manifest with the same directory, then we have a problem
	ULANG_ASSERTF(!DirectoryToManifest.Contains(*InVstPackage._VniDestDir), "The package '%s' has an output directory matching another package");

	// Create a new package manifest
	uLang::TUPtr<FVniManifest> Manifest = uLang::TUPtr<FVniManifest>::New(InVstPackage);
	FVniManifest* OutManifest = Manifest.Get();
	PackageToManifest.Insert(&InVstPackage, uLang::Move(Manifest));
	DirectoryToManifest.Insert(*InVstPackage._VniDestDir, OutManifest);
	return *OutManifest;
}

//-------------------------------------------------------------------------------------------------
void FNativeFileGenerator::EmitVniPackageDescs()
{
	using namespace uLang;

	for (const uLang::TKeyValuePair<const Verse::Vst::Package*, uLang::TUPtr<FVniManifest>>& Kvp : PackageToManifest)
	{
		const Verse::Vst::Package& VstPackage = *Kvp._Key;
		FVniManifest& PackageManifest = *Kvp._Value;

		if (!VstPackage._bEnableVNI)
		{
			continue;
		}

		if (VstPackage._VerseVersion.IsSet())
		{
			Diagnostics.AppendGlitch("Package %s overrides VerseVersion, which isn't supported for VNI packages.", *VstPackage._Name);
		}

		// Collect the list of inline files
		uLang::TArray<CUTF8String> InlineFiles;
		for (const CUTF8String& Output : PackageManifest.GetOutputs())
		{
			if (CUTF8StringView(Output).EndsWith(".ipp"))
			{
				InlineFiles.Add(Output);
			}
		}

		// Split package name into mount point and C++ module name
		CUTF8StringView MountPointNameView, CppModuleNameView;
		FilePathUtils::SplitPath(VstPackage._Name, MountPointNameView, CppModuleNameView);
		ULANG_ENSUREF(MountPointNameView.IsFilled() && CppModuleNameView.IsFilled(), "Name of Verse VNI package `%s` is not of form `<mount_point_name>/<cpp_module_name>`", *VstPackage._Name);
		CUTF8String MountPointName(MountPointNameView), CppModuleName(CppModuleNameView);

		// Make Verse directory relative to the base directory for compiled-in paths
		CUTF8String RelativeVerseDirectory;
		CUTF8String BaseDirectory = CompiledInBaseDirectory;
		if (BaseDirectory.IsEmpty())
		{
			// If no executable directory is given, use the directory the vproject is in
			const Verse::Vst::Project* VstProject = VstPackage.GetParentOfType<Verse::Vst::Project>();
			if (VstProject)
			{
				BaseDirectory = FilePathUtils::GetDirectory(VstProject->_FilePath);
			}
		}
		if (BaseDirectory.IsFilled())
		{
			RelativeVerseDirectory = FilePathUtils::ConvertFullPathToRelative(VstPackage._DirPath, BaseDirectory);
			if (RelativeVerseDirectory.IsEmpty())
			{
				// No common root (e.g. different drives): use the absolute path, the same string UHT writes for this package.
				RelativeVerseDirectory = FilePathUtils::NormalizePath(VstPackage._DirPath);
			}
		}
		else
		{
			Diagnostics.AppendGlitch("Couldn't find base directory for package %s.", *VstPackage._Name);
			RelativeVerseDirectory = VstPackage._DirPath;
		}

		FVniFileWriter FileWriter = FVniFileWriter::MakeForPackage(CppModuleName);

		FVniBlockWriter& CppWriter = FileWriter.GetCurrentCppWriter();
		CppWriter.WriteLine("");
		if (InlineFiles.IsFilled())
		{
			CppWriter.WriteLine("#if UE_BUILD_SHIPPING");
		}
		CppWriter.WriteFormattedLine("constexpr const bool* %s_DebugReferences = nullptr;", *CppModuleName);
		if (InlineFiles.IsFilled())
		{
			CppWriter.WriteLine("#else");
			for (const uLang::CUTF8String& InlineFile : InlineFiles)
			{
				CppWriter.WriteFormattedLine("bool %s;", *GetDebugReferenceNameForIpp(InlineFile));
			}
			CppWriter.WriteFormattedLine("const bool %s_DebugReferences[] =", *CppModuleName);
			CppWriter.WriteLine("{");
			{
				FVniBlockWriter::FScopedIndent ReferencesIndent = CppWriter.MakeScopedIndent();
				for (const uLang::CUTF8String& InlineFile : InlineFiles)
				{
					CppWriter.WriteFormattedLine("%s,", *GetDebugReferenceNameForIpp(InlineFile));
				}
			}
			CppWriter.WriteLine("};");
			CppWriter.WriteLine("#endif // UE_BUILD_SHIPPING");
		}
		if (VstPackage._DependencyPackages.IsFilled())
		{
			CppWriter.WriteFormat("const FVniPackageName %s_Dependencies[] = {", *CppModuleName);
			const char* Separator = "";
			for (const CUTF8String& Dependency : VstPackage._DependencyPackages)
			{
				FilePathUtils::SplitPath(Dependency, MountPointNameView, CppModuleNameView);
				CppWriter.WriteFormat(R"(%s{TEXT("%s"), TEXT("%s")})", Separator, *CUTF8String(MountPointNameView), *CUTF8String(CppModuleNameView));
				Separator = ", ";
			}
			CppWriter.WriteLine("};");
		}
		else
		{
			CppWriter.WriteFormattedLine("const FVniPackageName* const %s_Dependencies = nullptr;", *CppModuleName);
		}
		CppWriter.WriteFormattedLine(R"(const FVniPackageName %s_Name = {TEXT("%s"), TEXT("%s")};)", *CppModuleName, *MountPointName, *CppModuleName);
		CppWriter.WriteFormattedLine(R"(V_DEFINE_CPP_MODULE_REGISTRAR(VNI, %s, %s_Name, TEXT("%s"), TEXT("%s"), EVerseScope::%s, TEXT("%s"), %s_Dependencies, %d, %s_DebugReferences, %s);)",
			*CppModuleName,
			*CppModuleName,
			*VstPackage._PublicName,
			*VstPackage._VersePath,
			uLang::ToString(VstPackage._VerseScope),
			*FilePathUtils::NormalizePath(RelativeVerseDirectory),
			*CppModuleName,
			VstPackage._DependencyPackages.Num(),
			*CppModuleName,
			"true");
		CppWriter.WriteLine("");

		FileWriter.CommitOutput();
		FileWriter.SaveOutput(*FileSystem, Diagnostics, PackageManifest);
	}
}

//-------------------------------------------------------------------------------------------------
void FNativeFileGenerator::EmitModule(const uLang::CModule& Module)
{
	using namespace uLang;

	//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
	// Recursively process submodules.
	for (const CModule* Submodule : Module.GetDefinitionsOfKind<CModule>())
	{
		EmitModule(*Submodule);
	}

	// Note module for any errors or warnings
	FDiagnosticsProxy::FScopedDiagLocus ScopedModuleDiag = Diagnostics.PushDiagnosticAst(Module.GetIrNode());

	const CClass* TaskClass = SemProgram->GetTaskClass();

	for (const uLang::CModulePart* Part : Module.GetParts())
	{
		if (Part->IsBuiltInScope())
		{
			continue;
		}

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		// Find the package this module is in.
		const uLang::CAstPackage* AstPackage = Part->GetPackage();
		const Verse::Vst::Package* VstPackage = &AstPackage->GetMappedVstNode()->As<Verse::Vst::Package>();
		if (!VstPackage)
		{
			Diagnostics.AppendGlitch("Couldn't find package for module %s.", Module.GetScopePath('/', uLang::CScope::EPathMode::PrefixSeparator).AsCString());
			return;
		}

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		// Get package info
		FVniManifest& PackageManifest = GetPackageManifest(*VstPackage);

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		// Emit native class headers.
		CSemanticProgram& Program = *SemProgram;
		IFileSystem& FileSys = *FileSystem;

		uLang::TArray<CFunction*> NativeModuleFunctions;
		uLang::TArray<CDataDefinition*> NativeModuleDataDefinitions;
		for (const uLang::TSRef<uLang::CDefinition>& Definition : Module.GetDefinitions())
		{
			// Only handle definitions that are in this module part.
			if (Definition->_EnclosingScope.GetModulePart() == Part)
			{
				if (uLang::CFunction* Function = Definition->AsNullable<uLang::CFunction>())
				{
					// Record native and native_callable functions for later processing.
					if (CExprClassDefinition* BodyClassDefinition = Function->GetBodyClassDefinitionIr())
					{
						// The `task` class is implemented as intrinsics in VerseVM.
						// We always emit on BPVM or if the package doesn't have VNI enabled (because we still want to the UHT samples generated)
						const bool bUsesVNI = bUseVerseBPVM || !VstPackage->_bEnableVNI || &BodyClassDefinition->_Class != TaskClass;

                        if (BodyClassDefinition->_Class.IsNative() && bUsesVNI)
                        {
                            EmitDefinition(FileSys, bUseVerseBPVM, SemProgram, PackageManifest, *Function, Function->AsNameStringView(), BodyClassDefinition, Diagnostics);
                        }
					}
					else if (Function->IsNative() || Function->HasAttributeClass(Program._nativeCallClass, Program))
                    {
                        NativeModuleFunctions.Add(Function);
                    }
				}
				else if (uLang::CDataDefinition* DataDefinition = Definition->AsNullable<uLang::CDataDefinition>())
				{
					// Record native data definitions for later processing.
					if (DataDefinition->IsNative())
					{
						NativeModuleDataDefinitions.Add(DataDefinition);
					}
				}
				else if (Definition->IsA<uLang::CModule>())
				{
					// Ignore submodules, since they're processed separately at the beginning of the function.
				}
				else if (Definition->IsNative())
				{
					EmitDefinition(FileSys, bUseVerseBPVM, SemProgram, PackageManifest, *Definition, Definition->AsNameStringView(), Definition->GetIrNode(), Diagnostics);
				}
			}
		}

		// Handle native module functions and data definitions.
		if (NativeModuleFunctions.Num() || NativeModuleDataDefinitions.Num())
		{
			//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
			// Generate a manifest with the input and output file names for this module's VNI.
			FVniFileWriter VniFileWriter = FVniFileWriter::MakeForModule(*Part);
			FUhtFileWriter& UhtFileWriter = PackageManifest.GetUHTWriter(NativeModuleFunctions, NativeModuleDataDefinitions);
			FNativeInterfaceWriter CodeWriter(SemProgram, PackageManifest.APIMacro, bUseVerseBPVM, Diagnostics);
			{
				FFileWriterRollback VniRollback(VniFileWriter);
				CodeWriter.WriteModuleClass(Part, NativeModuleFunctions, NativeModuleDataDefinitions, VniFileWriter, UhtFileWriter);
			}
			if (VstPackage->_bEnableVNI)
			{
				VniFileWriter.SaveOutput(*FileSystem, Diagnostics, PackageManifest);
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
void FNativeFileGenerator::Emit()
{
	using namespace uLang;

	// Parse switches
	for (const CUTF8String& CmdSwitch : CommandLine::Get()._Switches)
	{
		CUTF8StringView SwitchValue;
		if (CmdLineUtils::ParseSwitchValue(CmdSwitch, "useVerseBPVM", SwitchValue))
		{
			bUseVerseBPVM = true;
		}
		else if (CmdLineUtils::ParseSwitchValue(CmdSwitch, "basedir", SwitchValue))
		{
			CompiledInBaseDirectory = SwitchValue;
		}
	}

	// Generate module files
	for (CModule* Module : SemProgram->GetDefinitionsOfKind<CModule>())
	{
		EmitModule(*Module);
	}

	EmitVniPackageDescs();

	// Finalize the packages
	for (const uLang::TKeyValuePair<const Verse::Vst::Package*, uLang::TUPtr<FVniManifest>>& Kvp : PackageToManifest)
	{
		Kvp._Value->FinalizeOutput(*FileSystem, Diagnostics);
	}
}

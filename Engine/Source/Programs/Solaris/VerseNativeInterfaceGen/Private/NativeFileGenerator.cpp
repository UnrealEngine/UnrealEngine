// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	if (PackageManifest.VstPackage->IsEnableVNI())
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
FVniManifest& FNativeFileGenerator::GetPackageManifest(const Verse::Vst::TNodeRef<Verse::Vst::Package>& InVstPackage)
{
	using namespace uLang;

	const uLang::TOptional<CUTF8StringView> VniDestDir = InVstPackage->GetVniDestDir();
	ULANG_ASSERTF(VniDestDir, "The package '%.*s' doesn't have a directory defined", InVstPackage->GetName().ByteLen(), InVstPackage->GetName().Data());

	// Try to find the package from the manifest first
	uLang::TUPtr<FVniManifest>* FoundManifest = PackageToManifest.Find(InVstPackage);
	if (FoundManifest != nullptr)
	{
		return **FoundManifest;
	}

	// If we find an existing manifest with the same directory, then we have a problem
	ULANG_ASSERTF(!DirectoryToManifest.Contains(CUTF8String(VniDestDir.GetValue())), "The package '%.*s' has an output directory matching another package", InVstPackage->GetName().ByteLen(), InVstPackage->GetName().Data());

	// Create a new package manifest
	uLang::TUPtr<FVniManifest> Manifest = uLang::TUPtr<FVniManifest>::New(InVstPackage);
	FVniManifest* OutManifest = Manifest.Get();
	PackageToManifest.Insert(InVstPackage, uLang::Move(Manifest));
	DirectoryToManifest.Insert(CUTF8String(VniDestDir.GetValue()), OutManifest);
	return *OutManifest;
}

//-------------------------------------------------------------------------------------------------
void FNativeFileGenerator::EmitVniPackageDescs()
{
	using namespace uLang;

	for (const uLang::TKeyValuePair<Verse::Vst::TNodeRef<Verse::Vst::Package>, uLang::TUPtr<FVniManifest>>& Kvp : PackageToManifest)
	{
		const Verse::Vst::Package& VstPackage = *Kvp._Key;
		FVniManifest& PackageManifest = *Kvp._Value;

		if (!VstPackage.IsEnableVNI())
		{
			continue;
		}

		if (VstPackage.GetVerseVersion().IsSet())
		{
			Diagnostics.AppendGlitch("Package %.*s overrides VerseVersion, which isn't supported for VNI packages.", VstPackage.GetName().ByteLen(), VstPackage.GetName().Data());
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
		FilePathUtils::SplitPath(VstPackage.GetName(), MountPointNameView, CppModuleNameView);
		ULANG_ENSUREF(MountPointNameView.IsFilled() && CppModuleNameView.IsFilled(), "Name of Verse VNI package `%.*s` is not of form `<mount_point_name>/<cpp_module_name>`", VstPackage.GetName().ByteLen(), VstPackage.GetName().Data());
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
				BaseDirectory = FilePathUtils::GetDirectory(VstProject->GetFilePath());
			}
		}
		if (BaseDirectory.IsFilled())
		{
			RelativeVerseDirectory = FilePathUtils::ConvertFullPathToRelative(VstPackage.GetDirPath(), BaseDirectory);
			if (RelativeVerseDirectory.IsEmpty())
			{
				// No common root (e.g. different drives): use the absolute path, the same string UHT writes for this package.
				RelativeVerseDirectory = FilePathUtils::NormalizePath(VstPackage.GetDirPath());
			}
		}
		else
		{
			Diagnostics.AppendGlitch("Couldn't find base directory for package %.*s.", VstPackage.GetName().ByteLen(), VstPackage.GetName().Data());
			RelativeVerseDirectory = VstPackage.GetDirPath();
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
		if (!VstPackage.GetDependencyPackages().IsEmpty())
		{
			CppWriter.WriteFormat("const FVniPackageName %s_Dependencies[] = {", *CppModuleName);
			const char* Separator = "";
			for (const CUTF8StringView Dependency : VstPackage.GetDependencyPackages())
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
		CppWriter.WriteFormattedLine(R"(V_DEFINE_CPP_MODULE_REGISTRAR(VNI, %s, %s_Name, TEXT("%.*s"), TEXT("%.*s"), EVerseScope::%s, TEXT("%s"), %s_Dependencies, %d, %s_DebugReferences, %s);)",
			*CppModuleName,
			*CppModuleName,
			VstPackage.GetPublicName().ByteLen(), VstPackage.GetPublicName().Data(),
			VstPackage.GetVersePath().ByteLen(), VstPackage.GetVersePath().Data(),
			uLang::ToString(VstPackage.GetVerseScope()),
			*FilePathUtils::NormalizePath(RelativeVerseDirectory),
			*CppModuleName,
			VstPackage.GetDependencyPackages().Num(),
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
		const Verse::Vst::Package* VstPackagePtr = AstPackage->GetMappedVstNode() ? AstPackage->GetMappedVstNode()->AsNullable<Verse::Vst::Package>() : nullptr;
		if (!VstPackagePtr)
		{
			Diagnostics.AppendGlitch("Couldn't find package for module %s.", Module.GetScopePath('/', uLang::CScope::EPathMode::PrefixSeparator).AsCString());
			return;
		}
		const Verse::Vst::TNodeRef<Verse::Vst::Package> VstPackage = VstPackagePtr->ToRef().As<Verse::Vst::Package>();

		//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
		// Get package info
		FVniManifest& PackageManifest = GetPackageManifest(VstPackage);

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
						const bool bUsesVNI = bUseVerseBPVM || !VstPackage->IsEnableVNI() || &BodyClassDefinition->_Class != TaskClass;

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
			if (VstPackage->IsEnableVNI())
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
	for (const uLang::TKeyValuePair<Verse::Vst::TNodeRef<Verse::Vst::Package>, uLang::TUPtr<FVniManifest>>& Kvp : PackageToManifest)
	{
		Kvp._Value->FinalizeOutput(*FileSystem, Diagnostics);
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistry/IAssetRegistry.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "FileHelpers.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPythonScriptPlugin.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "PackageTools.h"
#include "PythonScriptTypes.h"
#include "String/Find.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/GarbageCollection.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/WeakObjectPtr.h"

#include "Tests/PythonPersistentTypeTestTypes.h"

#if WITH_AUTOMATION_TESTS

/**
 * Tests for the types that a Python file in the Content/Python folder of a mounted root declares: they live in a package that
 * is not transient and acts like a native script package (PKG_CompiledIn), so that saved editor assets can keep hard references
 * to them, which resolve when the Python that declares them has run before the asset loads. Nothing imports Python on demand.
 */
namespace UE::PythonScriptPlugin::Tests::PersistentTypes
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** The package flags of the package of the types of a file with a stable package path. */
	constexpr EPackageFlags ExpectedTypePackageFlags = PKG_CompiledIn | PKG_RuntimeGenerated | PKG_EditorOnly | PKG_ContainsScript;

	static bool IsPythonAvailable(FAutomationTestBase& Test)
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (Python == nullptr || !Python->IsPythonAvailable() || !Python->IsPythonInitialized())
		{
			Test.AddInfo(TEXT("Skipped: Python is not available."));
			return false;
		}
		return true;
	}

	/** Package or class flags as hex, for test messages */
	static FString FlagsToString(const uint32 Flags)
	{
		return FString::Printf(TEXT("0x%08x"), Flags);
	}

	/** Whether the object, or any of its outers up to and including its package, is RF_Transient, ie, a reference to it is never saved */
	static bool IsTransientObject(const UObject* Object)
	{
		for (const UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
		{
			if (Outer->HasAnyFlags(RF_Transient) || Outer == GetTransientPackage())
			{
				return true;
			}
		}
		return false;
	}

	/** Run Python source in the console scope, and fail the test if it doesn't succeed. */
	static bool RunPython(FAutomationTestBase& Test, const TCHAR* Description, const FString& Source, const EPythonCommandExecutionMode ExecutionMode = EPythonCommandExecutionMode::ExecuteFile)
	{
		FPythonCommandEx Command;
		Command.ExecutionMode = ExecutionMode;
		Command.FileExecutionScope = EPythonFileExecutionScope::Public;
		Command.Flags = EPythonCommandFlags::Unattended;
		Command.Command = Source;
		const bool bSucceeded = IPythonScriptPlugin::Get()->ExecPythonCommandEx(Command);
		return Test.TestTrue(*FString::Printf(TEXT("%s [%s]"), Description, *Command.CommandResult), bSucceeded);
	}

	/** Evaluate a Python expression in the console scope, and return its repr, or an empty string (with a test error) if it fails. */
	static FString EvalPython(FAutomationTestBase& Test, const FString& Expression)
	{
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;
		Command.FileExecutionScope = EPythonFileExecutionScope::Public;
		Command.Flags = EPythonCommandFlags::Unattended;
		Command.Command = Expression;
		if (!IPythonScriptPlugin::Get()->ExecPythonCommandEx(Command))
		{
			Test.AddError(FString::Printf(TEXT("Evaluating '%s' failed: %s"), *Expression, *Command.CommandResult));
			return FString();
		}
		return Command.CommandResult;
	}

	/** The text of a Python string repr, without its quotes (escapes are kept, which is enough to compare paths). */
	static FString UnquotePythonRepr(const FString& Repr)
	{
		if (Repr.Len() >= 2 && (Repr[0] == TEXT('\'') || Repr[0] == TEXT('"')) && Repr[Repr.Len() - 1] == Repr[0])
		{
			return Repr.Mid(1, Repr.Len() - 2);
		}
		return Repr;
	}

	/**
	 * Run Python's cycle collector. A reload (importlib.reload) leaves the previous Python type of a reused enum in a reference
	 * cycle with its enum values, and that type still points at the meta-data inside the UEnum: if the UEnum is destroyed (eg, by
	 * the purge of the fixture's content module) before Python frees the old type, the next garbage collection reads freed memory
	 * through the old values (a pre-existing bug: a reused UEnum leaves the previous Python enum type pointing at its freed meta-data). Collecting the cycle while the UEnum is alive avoids it.
	 */
	static void CollectPythonGarbage()
	{
		if (IPythonScriptPlugin* Python = IPythonScriptPlugin::Get(); Python && Python->IsPythonInitialized())
		{
			Python->ExecPythonCommand(TEXT("import gc\ngc.collect()\n"));
		}
	}

	static bool IsModuleImported(FAutomationTestBase& Test, const FString& ModuleName)
	{
		return EvalPython(Test, FString::Printf(TEXT("'%s' in __import__('sys').modules"), *ModuleName)) == TEXT("True");
	}

	static FString GetAssetPackageFilename(const FString& PackageName)
	{
		return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));
	}

	/** Unload a package the way the editor does (resetting its loader), and collect garbage so that it is really gone. */
	static bool UnloadPackage(const FString& PackageName)
	{
		if (UPackage* Package = FindPackage(nullptr, *PackageName))
		{
			// Collects garbage itself
			FText ErrorMessage;
			UPackageTools::UnloadPackages({ Package }, ErrorMessage, /*bUnloadDirtyPackages*/true);
		}
		if (FindPackage(nullptr, *PackageName))
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
		return FindPackage(nullptr, *PackageName) == nullptr;
	}

	/** Save the package to the file its name maps to, as an editor save of an asset does (without the editor's save dialogs and validation). */
	static bool SavePackageToDisk(UPackage* Package, UObject* Asset)
	{
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		return UPackage::SavePackage(Package, Asset, *GetAssetPackageFilename(Package->GetName()), SaveArgs);
	}

	/** Whether a file contains the given text (eg, a name in the name table of a saved package). */
	static bool DoesFileContainText(const FString& Filename, const FStringView Text)
	{
		TArray<uint8> FileBytes;
		if (!FFileHelper::LoadFileToArray(FileBytes, *Filename))
		{
			return false;
		}
		// Names are saved as UTF-8 or ANSI strings, so a search of the raw bytes finds them
		const FTCHARToUTF8 Utf8Text(Text.GetData(), Text.Len());
		const FUtf8StringView FileText(reinterpret_cast<const UTF8CHAR*>(FileBytes.GetData()), FileBytes.Num());
		return UE::String::FindFirst(FileText, FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(Utf8Text.Get()), Utf8Text.Length())) != INDEX_NONE;
	}

	/** Scan a saved asset into the asset registry, which records the packages that it imports as its dependencies. */
	static void ScanSavedPackage(const FString& PackageName)
	{
		IAssetRegistry::GetChecked().ScanFilesSynchronous({ GetAssetPackageFilename(PackageName) }, /*bForceRescan*/true);
	}

	enum class ELinkerImport : uint8
	{
		Imported,
		NotImported,
		NoLinker,
	};

	/** Whether the import table of the loader of a loaded package has the given package. */
	static ELinkerImport DoesLinkerImportPackage(const UPackage* Package, const FString& ImportedPackageName)
	{
		const FLinkerLoad* Linker = Package ? FLinkerLoad::FindExistingLinkerForPackage(Package) : nullptr;
		if (!Linker)
		{
			return ELinkerImport::NoLinker;
		}
		const FName ImportedPackageFName(*ImportedPackageName);
		for (const FObjectImport& Import : Linker->ImportMap)
		{
			if (Import.OuterIndex.IsNull() && Import.ClassName == NAME_Package && Import.ObjectName == ImportedPackageFName)
			{
				return ELinkerImport::Imported;
			}
		}
		return ELinkerImport::NotImported;
	}

	/** Captures the log lines (of any verbosity that reaches the log) while it exists. */
	class FScopedLogCapture final : public FOutputDevice
	{
	public:
		FScopedLogCapture()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedLogCapture() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			const FString Line = FString::Printf(TEXT("%s: %s: %s"), *Category.ToString(), ToString(static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask)), V);
			FScopeLock Lock(&LinesCriticalSection);
			Lines.Add(Line);
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

		/** The captured lines that contain the text, after the lines logged on other threads have arrived. */
		TArray<FString> GetLinesContaining(const FString& Text)
		{
			GLog->Flush();
			TArray<FString> MatchingLines;
			FScopeLock Lock(&LinesCriticalSection);
			for (const FString& Line : Lines)
			{
				if (Line.Contains(Text))
				{
					MatchingLines.Add(Line);
				}
			}
			return MatchingLines;
		}

	private:
		FCriticalSection LinesCriticalSection;
		TArray<FString> Lines;
	};

	static FProperty* FindPropertyChecked(FAutomationTestBase& Test, const UStruct* Struct, const FName PropertyName)
	{
		FProperty* Property = Struct ? Struct->FindPropertyByName(PropertyName) : nullptr;
		Test.TestNotNull(*FString::Printf(TEXT("Property '%s' exists on '%s'"), *PropertyName.ToString(), *GetPathNameSafe(Struct)), Property);
		return Property;
	}

	/** Set an integer property, or an enum property by its value, of an object or struct. */
	static void SetIntegerValue(FAutomationTestBase& Test, const UStruct* Struct, void* Container, const FName PropertyName, const int64 Value)
	{
		const FProperty* Property = FindPropertyChecked(Test, Struct, PropertyName);
		void* ValuePtr = Property ? Property->ContainerPtrToValuePtr<void>(Container) : nullptr;
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(ValuePtr, Value);
		}
		else if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			NumericProperty->SetIntPropertyValue(ValuePtr, Value);
		}
	}

	static int64 GetIntegerValue(FAutomationTestBase& Test, const UStruct* Struct, const void* Container, const FName PropertyName)
	{
		const FProperty* Property = FindPropertyChecked(Test, Struct, PropertyName);
		const void* ValuePtr = Property ? Property->ContainerPtrToValuePtr<void>(Container) : nullptr;
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			return EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValuePtr);
		}
		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			return NumericProperty->GetSignedIntPropertyValue(ValuePtr);
		}
		return INDEX_NONE;
	}

	/** Get the value of a struct property of an object, and its struct. */
	static void* GetStructValue(FAutomationTestBase& Test, UObject* Object, const FName PropertyName, const UScriptStruct*& OutStruct)
	{
		const FStructProperty* StructProperty = CastField<FStructProperty>(FindPropertyChecked(Test, Object->GetClass(), PropertyName));
		OutStruct = StructProperty ? StructProperty->Struct.Get() : nullptr;
		return StructProperty ? StructProperty->ContainerPtrToValuePtr<void>(Object) : nullptr;
	}

	/**
	 * A temporary content root, mounted from the project's Intermediate folder, with a Python module in its Content/Python folder
	 * that declares the test types. The module maps to the stable package "/<Tag>/Python/<module>_PY" (see PyUtil.cpp
	 * GetGeneratedTypeOuterAndName). Mounting the root registers a Python content module (which adds its Python folder to sys.path),
	 * and unloading that content module purges the types and modules it declared: the state of a session that never ran the module.
	 * Destroying the fixture unloads the assets saved under the root, unmounts it (purging its types) and deletes its files.
	 */
	class FTypeFixture
	{
	public:
		explicit FTypeFixture(const TCHAR* InName)
			: Tag(FString::Printf(TEXT("PyPersistentTest%s%s"), InName, *FGuid::NewGuid().ToString(EGuidFormats::Digits).Right(8)))
			, ModuleName(Tag.ToLower() + TEXT("_types"))
			, ContentDir(FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("PyPersistentTypeTests") / Tag))
			, MountPoint(TEXT("/") + Tag)
			, OwnerName(*Tag)
		{
			DeleteLeftoverFixtureFolders();
			IFileManager::Get().MakeDirectory(*GetPythonDir(), /*Tree*/true);
		}

		/** Delete the folders that fixtures of an earlier session (eg, one that crashed) left behind: those whose root isn't mounted */
		static void DeleteLeftoverFixtureFolders()
		{
			const FString FixturesDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("PyPersistentTypeTests"));
			TArray<FString> FixtureFolderNames;
			IFileManager::Get().FindFiles(FixtureFolderNames, *(FixturesDir / TEXT("*")), /*Files*/false, /*Directories*/true);
			for (const FString& FixtureFolderName : FixtureFolderNames)
			{
				const FString RootPath = TEXT("/") + FixtureFolderName;
				if (FixtureFolderName.StartsWith(TEXT("PyPersistentTest")) && !FPackageName::MountPointExists(RootPath) && !FPackageName::MountPointExists(RootPath + TEXT("/")))
				{
					IFileManager::Get().DeleteDirectory(*(FixturesDir / FixtureFolderName), /*RequireExists*/false, /*Tree*/true);
				}
			}
		}

		~FTypeFixture()
		{
			TArray<UPackage*> AssetPackages;
			for (const FString& AssetPackageName : AssetPackageNames)
			{
				if (UPackage* AssetPackage = FindPackage(nullptr, *AssetPackageName))
				{
					AssetPackages.Add(AssetPackage);
				}
			}
			if (!AssetPackages.IsEmpty())
			{
				FText ErrorMessage;
				UPackageTools::UnloadPackages(AssetPackages, ErrorMessage, /*bUnloadDirtyPackages*/true);
			}
			// Before unmounting purges the types: no stale Python type may outlive the UEnum it points at
			CollectPythonGarbage();
			Unmount();
			if (IPythonScriptPlugin* Python = IPythonScriptPlugin::Get(); Python && Python->IsPythonInitialized())
			{
				const FString PythonDir = GetPythonDir();
				Python->ExecPythonCommand(*FString::Printf(TEXT("import importlib, sys\nsys.modules.pop('%s', None)\nif r'%s' in sys.path: sys.path.remove(r'%s')\nimportlib.invalidate_caches()\n"), *ModuleName, *PythonDir, *PythonDir));
			}
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			IFileManager::Get().DeleteDirectory(*ContentDir, /*RequireExists*/false, /*Tree*/true);
			// Only removes the parent folder if no other fixture is using it
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(ContentDir), /*RequireExists*/false, /*Tree*/false);
		}

		const FString& GetTag() const
		{
			return Tag;
		}

		const FString& GetModuleName() const
		{
			return ModuleName;
		}

		const FString& GetContentDir() const
		{
			return ContentDir;
		}

		const FString& GetMountPoint() const
		{
			return MountPoint;
		}

		FString GetPythonDir() const
		{
			return ContentDir / TEXT("Python");
		}

		FString GetModuleFilename() const
		{
			return GetPythonDir() / ModuleName + TEXT(".py");
		}

		/** The package of the types that the fixture module declares, eg, "/PyPersistentTestFlags12345678/Python/pypersistenttestflags12345678_types_PY" */
		FString GetTypePackageName() const
		{
			return MountPoint / TEXT("Python") / ModuleName + TEXT("_PY");
		}

		UPackage* FindTypePackage() const
		{
			return FindPackage(nullptr, *GetTypePackageName());
		}

		/** The path of a type that the fixture module declares, from the suffix of its name (eg, "Instanced") */
		FString GetTypePath(const TCHAR* InTypeSuffix) const
		{
			return FString::Printf(TEXT("%s.%s%s"), *GetTypePackageName(), *Tag, InTypeSuffix);
		}

		/** The Python name of a type that the fixture module declares, eg, "pypersistenttestflags12345678_types.PyPersistentTestFlags12345678Plain" */
		FString GetPythonTypeName(const TCHAR* InTypeSuffix) const
		{
			return FString::Printf(TEXT("%s.%s%s"), *ModuleName, *Tag, InTypeSuffix);
		}

		template <typename T>
		T* FindType(const TCHAR* InTypeSuffix) const
		{
			return FindObject<T>(nullptr, *GetTypePath(InTypeSuffix));
		}

		/** An asset package under the fixture's content root, unloaded and deleted with the fixture */
		FString MakeAssetPackageName(const TCHAR* InAssetName)
		{
			const FString AssetPackageName = MountPoint / TEXT("Assets") / InAssetName;
			AssetPackageNames.AddUnique(AssetPackageName);
			return AssetPackageName;
		}

		/** Whether mounting the root registered a Python content module, which is what can purge the fixture's types */
		bool HasContentModule() const
		{
			return bHasContentModule;
		}

		/** The source of the module that declares the test types. InExtraSource is appended to it. */
		FString MakeModuleSource(const FStringView InExtraSource = FStringView()) const
		{
			TStringBuilder<4096> Source;
			Source.Append(TEXT("import unreal\n\n"));
			Source.Appendf(TEXT("@unreal.uenum()\nclass %sEnum(unreal.EnumBase):\n    FIRST = unreal.uvalue(0)\n    SECOND = unreal.uvalue(1)\n    THIRD = unreal.uvalue(2)\n\n"), *Tag);
			Source.Appendf(TEXT("@unreal.ustruct()\nclass %sStruct(unreal.StructBase):\n    number = unreal.uproperty(int)\n    label = unreal.uproperty(str)\n\n"), *Tag);
			Source.Appendf(TEXT("@unreal.uclass()\nclass %sInstanced(unreal.PyPersistentTypeTestInstancedBase):\n    int_value = unreal.uproperty(int)\n    struct_value = unreal.uproperty(%sStruct)\n    enum_value = unreal.uproperty(%sEnum)\n\n"), *Tag, *Tag, *Tag);
			Source.Appendf(TEXT("@unreal.uclass()\nclass %sInstancedChild(%sInstanced):\n    child_value = unreal.uproperty(int)\n\n"), *Tag, *Tag);
			Source.Appendf(TEXT("@unreal.uclass()\nclass %sPlain(unreal.Object):\n    plain_value = unreal.uproperty(int)\n\n"), *Tag);
			Source.Appendf(TEXT("@unreal.uclass()\nclass %sConfig(unreal.PyPersistentTypeTestConfigBase):\n    pass\n\n"), *Tag);
			Source.Appendf(TEXT("@unreal.uclass()\nclass %sWithin(unreal.PyPersistentTypeTestWithinBase):\n    pass\n\n"), *Tag);
			Source.Append(InExtraSource);
			return FString(Source.ToView());
		}

		bool WriteModuleSource(const FString& InSource) const
		{
			return FFileHelper::SaveStringToFile(InSource, *GetModuleFilename());
		}

		bool WriteModule() const
		{
			return WriteModuleSource(MakeModuleSource());
		}

		/** Mount the content root, which registers its Python content module but doesn't import the fixture module */
		void Mount(FAutomationTestBase& Test)
		{
			check(!bIsMounted);
			IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
			// Restrictive mode needs an explicit grant for the content module to be admitted
			Python->AddStartupScriptAllowPath(OwnerName, MountPoint / TEXT("Python/"));
			bIsAllowPathAdded = true;
			FPackageName::RegisterMountPoint(MountPoint + TEXT("/"), ContentDir + TEXT("/"));
			bIsMounted = true;

			bHasContentModule = IsContentModuleLoaded();
			if (!bHasContentModule)
			{
				// The types still get the stable package of the mount point; only purging them (MissingTypes) needs the content module
				Test.AddInfo(FString::Printf(TEXT("Mounting '%s' didn't register a Python content module; adding its Python folder to sys.path instead"), *MountPoint));
				const FString PythonDir = GetPythonDir();
				RunPython(Test, TEXT("Add the fixture's Python folder to sys.path"), FString::Printf(TEXT("import sys\nif r'%s' not in sys.path: sys.path.append(r'%s')\n"), *PythonDir, *PythonDir));
			}
		}

		bool ImportModule(FAutomationTestBase& Test) const
		{
			return RunPython(Test, TEXT("Import the fixture module"), FString::Printf(TEXT("import importlib\nimportlib.invalidate_caches()\nimport %s\n"), *ModuleName))
				&& Test.TestNotNull(*FString::Printf(TEXT("Importing the fixture module declared '%s'"), *GetTypePath(TEXT("Instanced"))), FindType<UClass>(TEXT("Instanced")));
		}

		/** Write the module, mount the root and import the module */
		bool Setup(FAutomationTestBase& Test)
		{
			if (!Test.TestTrue(*FString::Printf(TEXT("Write the fixture module '%s'"), *GetModuleFilename()), WriteModule()))
			{
				return false;
			}
			Mount(Test);
			if (!ImportModule(Test))
			{
				return false;
			}
			Test.AddInfo(FString::Printf(TEXT("Declared the fixture types in '%s' (package flags: %s)"), *GetTypePackageName(),
				*FlagsToString(FindTypePackage() ? FindTypePackage()->GetPackageFlags() : 0)));
			return true;
		}

		/** Re-run the module with importlib.reload, which redefines its types */
		bool ReloadModule(FAutomationTestBase& Test, const TCHAR* Description) const
		{
			const bool bReloaded = RunPython(Test, Description, FString::Printf(TEXT("import importlib\nimportlib.invalidate_caches()\nimport %s\nimportlib.reload(%s)\n"), *ModuleName, *ModuleName));
			// A redefinition that succeeds gives the reused enum a new Python type, which leaves the previous one stale
			DetachStaleEnumTypes(Test, /*bExpectStaleEnumType*/bReloaded);
			return bReloaded;
		}

		/**
		 * Workaround for a pre-existing engine bug (the previous Python type of a reused enum keeps a pointer to the UEnum's meta-data, and GC crashes in FPyReferenceCollector once the UEnum is destroyed; it crashes the unpatched engine too). After a
		 * reload, the previous Python type of the reused enum still points at the meta-data inside the UEnum, and once the purge of the
		 * content module destroys the UEnum, the next garbage collection reads freed memory through the old type's values. Detach every
		 * such stale type that Python still holds (as the suggested fix in FPythonGeneratedEnumBuilder::Finalize would), and collect the
		 * cycles, while the UEnum is alive. Remove this when PyWrapperEnum's Finalize detaches the previous type.
		 */
		void DetachStaleEnumTypes(FAutomationTestBase& Test, const bool bExpectStaleEnumType) const
		{
			const FString EnumName = Tag + TEXT("Enum");
			RunPython(Test, TEXT("Detach the stale Python types of the reused enum"), FString::Printf(TEXT(
				"def _py_persistent_test_detach_stale_enum_types(module_name, enum_name):\n"
				"    import builtins, gc, sys\n"
				"    module = sys.modules.get(module_name)\n"
				"    current = getattr(module, enum_name, None)\n"
				"    detached = 0\n"
				"    for stale in [o for o in gc.get_objects() if isinstance(o, type) and o.__name__ == enum_name and o is not current]:\n"
				"        if '_wrapper_meta_data' in stale.__dict__:\n"
				"            delattr(stale, '_wrapper_meta_data')\n"
				"            detached += 1\n"
				"    stale = None\n"
				"    gc.collect()\n"
				"    builtins._py_persistent_test_detached_enum_types = detached\n"
				"_py_persistent_test_detach_stale_enum_types('%s', '%s')\n"
				"del _py_persistent_test_detach_stale_enum_types\n"),
				*ModuleName, *EnumName));
			const FString NumDetached = EvalPython(Test, TEXT("__import__('builtins').__dict__.pop('_py_persistent_test_detached_enum_types', None)"));
			Test.AddInfo(FString::Printf(TEXT("Workaround for the pre-existing enum GC crash (stale Python enum types after a redefinition): detached %s stale Python type(s) of '%s' after the reload"), *NumDetached, *EnumName));
			if (bExpectStaleEnumType && FCString::Atoi(*NumDetached) < 1)
			{
				// The workaround relies on a plugin internal (the "_wrapper_meta_data" type attribute): if it did nothing, the crash can come back
				Test.AddWarning(FString::Printf(TEXT("The enum GC crash workaround detached no stale Python type of '%s' after a redefinition (%s); the purge of the fixture may crash (pre-existing enum GC crash)"), *EnumName, *NumDetached));
			}
		}

		/**
		 * Re-run the module with importlib.reload, catching the exception it raises so that Python doesn't log it as errors.
		 * Returns the exception (type and message), or an empty string if the reload succeeded.
		 */
		FString ReloadModuleCatchingException(FAutomationTestBase& Test, const bool bExpectStaleEnumType) const
		{
			const FString ResultName = TEXT("_") + Tag + TEXT("_reload_exception");
			RunPython(Test, TEXT("Reload the fixture module, catching its exception"), FString::Printf(
				TEXT("import builtins, importlib\nimportlib.invalidate_caches()\nimport %s\ntry:\n    importlib.reload(%s)\n    builtins.%s = ''\nexcept Exception as e:\n    builtins.%s = '%%s: %%s' %% (type(e).__name__, e)\n"),
				*ModuleName, *ModuleName, *ResultName, *ResultName));
			const FString Result = UnquotePythonRepr(EvalPython(Test, FString::Printf(TEXT("__import__('builtins').%s"), *ResultName)));
			RunPython(Test, TEXT("Release the reload result"), FString::Printf(TEXT("del __import__('builtins').%s"), *ResultName));
			DetachStaleEnumTypes(Test, bExpectStaleEnumType);
			return Result;
		}

		/** Unload the Python content module of the root, which purges the fixture's types and module but keeps the root mounted */
		bool UnloadContentModule(FAutomationTestBase& Test) const
		{
			CollectPythonGarbage();
			if (!Test.TestTrue(*FString::Printf(TEXT("Unload the Python content module '%s'"), *Tag), IPythonScriptPlugin::Get()->UnloadPythonContentModule(Tag)))
			{
				return false;
			}
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			bool bPurged = true;
			for (const TCHAR* TypeSuffix : { TEXT("Instanced"), TEXT("InstancedChild"), TEXT("Plain"), TEXT("Struct"), TEXT("Enum") })
			{
				bPurged &= Test.TestNull(*FString::Printf(TEXT("Unloading the Python content module purged '%s'"), *GetTypePath(TypeSuffix)), FindType<UObject>(TypeSuffix));
			}
			bPurged &= Test.TestFalse(TEXT("Unloading the Python content module removed the fixture module from sys.modules"), IsModuleImported(Test, ModuleName));
			return bPurged;
		}

	private:
		void Unmount()
		{
			if (bIsMounted)
			{
				bIsMounted = false;
				FPackageName::UnRegisterMountPoint(MountPoint + TEXT("/"), ContentDir + TEXT("/"));
			}
			if (bIsAllowPathAdded)
			{
				bIsAllowPathAdded = false;
				if (IPythonScriptPlugin* Python = IPythonScriptPlugin::Get())
				{
					Python->RemoveStartupScriptAllowPath(OwnerName);
				}
			}
		}

		bool IsContentModuleLoaded() const
		{
			TArray<FPythonContentModuleInfo> ContentModules;
			IPythonScriptPlugin::Get()->GetPythonContentModules(ContentModules);
			for (const FPythonContentModuleInfo& ContentModule : ContentModules)
			{
				if (ContentModule.Name == Tag)
				{
					return true;
				}
			}
			return false;
		}

		FString Tag;
		FString ModuleName;
		FString ContentDir;
		FString MountPoint;
		FName OwnerName;
		TArray<FString> AssetPackageNames;
		bool bIsMounted = false;
		bool bIsAllowPathAdded = false;
		bool bHasContentModule = false;
	};

	/** The values that FillInstancedObject gives an instanced subobject */
	constexpr int32 TestIntValue = 42;
	constexpr int32 TestStructNumber = 7;
	constexpr int64 TestEnumValue = 2; // THIRD
	const TCHAR* const TestStructLabel = TEXT("persistent label");

	static void FillInstancedObject(FAutomationTestBase& Test, UObject* Object)
	{
		UClass* Class = Object->GetClass();
		SetIntegerValue(Test, Class, Object, TEXT("int_value"), TestIntValue);
		SetIntegerValue(Test, Class, Object, TEXT("enum_value"), TestEnumValue);
		const UScriptStruct* Struct = nullptr;
		if (void* StructValue = GetStructValue(Test, Object, TEXT("struct_value"), Struct))
		{
			SetIntegerValue(Test, Struct, StructValue, TEXT("number"), TestStructNumber);
			if (const FStrProperty* LabelProperty = CastField<FStrProperty>(FindPropertyChecked(Test, Struct, TEXT("label"))))
			{
				LabelProperty->SetPropertyValue_InContainer(StructValue, TestStructLabel);
			}
		}
		CastChecked<UPyPersistentTypeTestInstancedBase>(Object)->NativeValue = TestIntValue + 1;
	}

	/** Which of the values that FillInstancedObject gives an object TestInstancedObject expects it to keep */
	enum class EExpectedValues : uint8
	{
		All,
		/**
		 * Redefining a Python struct doesn't reinstance the values of the old struct: the properties of reinstanced objects
		 * that hold one go back to their defaults (a known limitation of FPyWrapperTypeReinstancer, not changed here).
		 */
		AllButStructs,
	};

	static void TestInstancedObject(FAutomationTestBase& Test, const TCHAR* What, UObject* Object, const UClass* ExpectedClass, const EExpectedValues ExpectedValues)
	{
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s exists (the reference to an object of a Python class survives a save and load)"), What), Object))
		{
			return;
		}
		UClass* Class = Object->GetClass();
		if (!Test.TestTrue(*FString::Printf(TEXT("%s has the Python class '%s' (it has '%s')"), What, *GetPathNameSafe(ExpectedClass), *GetPathNameSafe(Class)), ExpectedClass && Class == ExpectedClass))
		{
			return;
		}
		Test.TestEqual(*FString::Printf(TEXT("%s keeps its Python int property"), What), GetIntegerValue(Test, Class, Object, TEXT("int_value")), static_cast<int64>(TestIntValue));
		Test.TestEqual(*FString::Printf(TEXT("%s keeps its Python enum property"), What), GetIntegerValue(Test, Class, Object, TEXT("enum_value")), TestEnumValue);
		Test.TestEqual(*FString::Printf(TEXT("%s keeps its native property"), What), CastChecked<UPyPersistentTypeTestInstancedBase>(Object)->NativeValue, TestIntValue + 1);
		const UScriptStruct* Struct = nullptr;
		const void* StructValue = GetStructValue(Test, Object, TEXT("struct_value"), Struct);
		if (StructValue && ExpectedValues == EExpectedValues::All)
		{
			Test.TestEqual(*FString::Printf(TEXT("%s keeps the number of its Python struct property"), What), GetIntegerValue(Test, Struct, StructValue, TEXT("number")), static_cast<int64>(TestStructNumber));
			if (const FStrProperty* LabelProperty = CastField<FStrProperty>(FindPropertyChecked(Test, Struct, TEXT("label"))))
			{
				Test.TestEqual(*FString::Printf(TEXT("%s keeps the label of its Python struct property"), What), LabelProperty->GetPropertyValue_InContainer(StructValue), FString(TestStructLabel));
			}
		}
	}

	/** What CreateHolder puts in a holder, and what TestHolder expects of it */
	struct FHolderContents
	{
		/** Instanced subobjects of a Python class (editor-only and not), which carry a Python struct and enum property */
		bool bInstancedObjects = true;
		/** A hard reference to the Python struct type */
		bool bStructTypeRef = true;
		EExpectedValues ExpectedValues = EExpectedValues::All;
	};

	/** Create an asset holding every kind of reference to the fixture's types */
	static UPyPersistentTypeTestHolder* CreateHolder(FAutomationTestBase& Test, const FTypeFixture& Fixture, const FString& PackageName, const FHolderContents& Contents = FHolderContents())
	{
		UClass* PlainClass = Fixture.FindType<UClass>(TEXT("Plain"));
		UClass* InstancedClass = Fixture.FindType<UClass>(TEXT("Instanced"));
		UScriptStruct* Struct = Fixture.FindType<UScriptStruct>(TEXT("Struct"));
		UEnum* Enum = Fixture.FindType<UEnum>(TEXT("Enum"));
		if (!Test.TestNotNull(TEXT("The Python class 'Plain' exists"), PlainClass)
			|| !Test.TestNotNull(TEXT("The Python class 'Instanced' exists"), InstancedClass)
			|| !Test.TestNotNull(TEXT("The Python struct exists"), Struct)
			|| !Test.TestNotNull(TEXT("The Python enum exists"), Enum))
		{
			return nullptr;
		}

		UPackage* Package = CreatePackage(*PackageName);
		UPyPersistentTypeTestHolder* Holder = NewObject<UPyPersistentTypeTestHolder>(Package, *FPackageName::GetShortName(PackageName), RF_Public | RF_Standalone);
		Holder->ClassRef = PlainClass;
		Holder->SoftClassRef = InstancedClass;
		Holder->DefaultObjectRef = PlainClass->GetDefaultObject();
		Holder->StructTypeRef = Contents.bStructTypeRef ? Struct : nullptr;
		Holder->EnumTypeRef = Enum;
		if (Contents.bInstancedObjects)
		{
			Holder->InstancedObject = NewObject<UPyPersistentTypeTestInstancedBase>(Holder, InstancedClass);
			FillInstancedObject(Test, Holder->InstancedObject);
		}
#if WITH_EDITORONLY_DATA
		Holder->EditorOnlyClassRef = InstancedClass;
		if (Contents.bInstancedObjects)
		{
			Holder->EditorOnlyInstancedObject = NewObject<UPyPersistentTypeTestInstancedBase>(Holder, InstancedClass);
			FillInstancedObject(Test, Holder->EditorOnlyInstancedObject);
		}
#endif	// WITH_EDITORONLY_DATA
		return Holder;
	}

	/** Check that the asset made by CreateHolder references the fixture's current types, with the values it was given */
	static void TestHolder(FAutomationTestBase& Test, const TCHAR* When, const FTypeFixture& Fixture, const UPyPersistentTypeTestHolder* Holder, const FHolderContents& Contents = FHolderContents())
	{
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s: the holder asset exists"), When), Holder))
		{
			return;
		}
		UClass* PlainClass = Fixture.FindType<UClass>(TEXT("Plain"));
		UClass* InstancedClass = Fixture.FindType<UClass>(TEXT("Instanced"));
		const UScriptStruct* Struct = Fixture.FindType<UScriptStruct>(TEXT("Struct"));
		const UEnum* Enum = Fixture.FindType<UEnum>(TEXT("Enum"));
		Test.TestNotNull(*FString::Printf(TEXT("%s: the Python class 'Plain' exists"), When), PlainClass);
		Test.TestNotNull(*FString::Printf(TEXT("%s: the Python class 'Instanced' exists"), When), InstancedClass);

		Test.TestTrue(*FString::Printf(TEXT("%s: TSubclassOf references the Python class (it references '%s')"), When, *GetPathNameSafe(Holder->ClassRef.Get())),
			PlainClass && Holder->ClassRef.Get() == PlainClass);
		Test.TestEqual(*FString::Printf(TEXT("%s: TSoftClassPtr keeps the path of the Python class"), When), Holder->SoftClassRef.ToSoftObjectPath().ToString(), Fixture.GetTypePath(TEXT("Instanced")));
		Test.TestTrue(*FString::Printf(TEXT("%s: TSoftClassPtr resolves to the Python class"), When), InstancedClass && Holder->SoftClassRef.Get() == InstancedClass);
		Test.TestTrue(*FString::Printf(TEXT("%s: the hard reference to the default object of the Python class resolves (it references '%s')"), When, *GetPathNameSafe(Holder->DefaultObjectRef.Get())),
			PlainClass && Holder->DefaultObjectRef.Get() == PlainClass->GetDefaultObject());
		Test.TestTrue(*FString::Printf(TEXT("%s: the hard reference to the Python enum resolves (it references '%s')"), When, *GetPathNameSafe(Holder->EnumTypeRef.Get())),
			Enum && Holder->EnumTypeRef.Get() == Enum);
		if (Contents.bStructTypeRef)
		{
			Test.TestTrue(*FString::Printf(TEXT("%s: the hard reference to the Python struct resolves (it references '%s')"), When, *GetPathNameSafe(Holder->StructTypeRef.Get())),
				Struct && Holder->StructTypeRef.Get() == Struct);
		}
		if (Contents.bInstancedObjects)
		{
			TestInstancedObject(Test, *FString::Printf(TEXT("%s: the instanced subobject"), When), Holder->InstancedObject, InstancedClass, Contents.ExpectedValues);
			Test.TestTrue(*FString::Printf(TEXT("%s: the instanced subobject is outered to the holder"), When), Holder->InstancedObject && Holder->InstancedObject->GetOuter() == Holder);
		}
#if WITH_EDITORONLY_DATA
		Test.TestTrue(*FString::Printf(TEXT("%s: the editor-only TSubclassOf references the Python class (it references '%s')"), When, *GetPathNameSafe(Holder->EditorOnlyClassRef.Get())),
			InstancedClass && Holder->EditorOnlyClassRef.Get() == InstancedClass);
		if (Contents.bInstancedObjects)
		{
			TestInstancedObject(Test, *FString::Printf(TEXT("%s: the editor-only instanced subobject"), When), Holder->EditorOnlyInstancedObject, InstancedClass, Contents.ExpectedValues);
		}
#endif	// WITH_EDITORONLY_DATA
	}

	/** Load an asset package synchronously and find the holder in it */
	static UPyPersistentTypeTestHolder* LoadHolder(const FString& PackageName)
	{
		UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
		return Package ? FindObject<UPyPersistentTypeTestHolder>(Package, *FPackageName::GetShortName(PackageName)) : nullptr;
	}

	/** Save the holder package, unload it and load it again */
	static UPyPersistentTypeTestHolder* SaveAndReloadHolder(FAutomationTestBase& Test, const FString& PackageName, TStrongObjectPtr<UPyPersistentTypeTestHolder>& InOutHolder)
	{
		UPyPersistentTypeTestHolder* Holder = InOutHolder.Get();
		InOutHolder.Reset();
		if (!Test.TestTrue(TEXT("Save the holder asset"), Holder && SavePackageToDisk(Holder->GetPackage(), Holder)))
		{
			return nullptr;
		}
		Holder = nullptr;
		if (!Test.TestTrue(TEXT("Unload the holder asset"), UnloadPackage(PackageName)))
		{
			return nullptr;
		}
		Holder = LoadHolder(PackageName);
		InOutHolder.Reset(Holder);
		return Holder;
	}

	/** Whether a class is offered by the class picker of an instanced property: the checks of SPropertyEditorEditInline's FPropertyEditorInlineClassFilter */
	class FInstancedPropertyClassFilter final : public IClassViewerFilter
	{
	public:
		FInstancedPropertyClassFilter(const FObjectPropertyBase* InProperty, const TSet<const UObject*>& InOwningObjects)
			: Property(InProperty)
			, OwningObjects(InOwningObjects)
		{
		}

		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			if (!InClass->HasAnyClassFlags(CLASS_EditInlineNew) || InClass->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated | CLASS_Abstract))
			{
				return false;
			}
			if (!Property || !InClass->IsChildOf(Property->PropertyClass))
			{
				return false;
			}
			// The owners of the property must satisfy the ClassWithin of the class (no owners passes, as the picker does)
			return !InClass->ClassWithin || InFilterFuncs->IfMatchesAll_ObjectsSetIsAClass(OwningObjects, InClass->ClassWithin) != EFilterReturn::Failed;
		}

		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			return false;
		}

	private:
		const FObjectPropertyBase* Property;
		TSet<const UObject*> OwningObjects;
	};

	/** The result of offering a class to the class picker of an instanced property */
	struct FPickerResult
	{
		/** The instanced property picker's own checks */
		bool bAllowedByInstancedFilter = false;
		/** Those checks within the Class Viewer's filter, which adds the project's class viewer settings and global filter */
		bool bAllowedByClassViewer = false;
	};

	static FPickerResult OfferClassToInstancedPicker(const UClass* Class, const FName PropertyName, const TSet<const UObject*>& OwningObjects)
	{
		FPickerResult Result;
		const FObjectPropertyBase* Property = CastField<FObjectPropertyBase>(UPyPersistentTypeTestHolder::StaticClass()->FindPropertyByName(PropertyName));
		if (!Class || !Property)
		{
			return Result;
		}

		FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
		TSharedRef<FInstancedPropertyClassFilter> InstancedFilter = MakeShared<FInstancedPropertyClassFilter>(Property, OwningObjects);
		FClassViewerInitializationOptions Options;
		Options.Mode = EClassViewerMode::ClassPicker;
		Options.bShowUnloadedBlueprints = true;
		Options.bShowNoneOption = true;
		Options.ClassFilters.Add(InstancedFilter);

		TSharedRef<FClassViewerFilterFuncs> FilterFuncs = ClassViewerModule.CreateFilterFuncs();
		Result.bAllowedByInstancedFilter = InstancedFilter->IsClassAllowed(Options, Class, FilterFuncs);

		// The Class Viewer's filter also asks the project's asset reference filter (eg, the domains of AssetReferenceRestrictions)
		// whether the referencing asset may reference the package of a class that isn't native. That filter only knows the roots of
		// the engine, the project and plugins (where real Python type packages are), not the fixture's temporary mount point, so it
		// is left out, as in a project without one. It is captured when the Class Viewer's filter is made.
		TSharedPtr<IClassViewerFilter> ClassViewerFilter;
		{
			UEditorEngine::FOnMakeAssetReferenceFilter SavedMakeAssetReferenceFilter;
			if (GEditor)
			{
				SavedMakeAssetReferenceFilter = GEditor->OnMakeAssetReferenceFilter();
				GEditor->OnMakeAssetReferenceFilter().Unbind();
			}
			ON_SCOPE_EXIT
			{
				if (GEditor)
				{
					GEditor->OnMakeAssetReferenceFilter() = SavedMakeAssetReferenceFilter;
				}
			};
			ClassViewerFilter = ClassViewerModule.CreateClassFilter(Options);
		}
		Result.bAllowedByClassViewer = ClassViewerFilter->IsClassAllowed(Options, Class, FilterFuncs);
		return Result;
	}

	static void TestTransientClass(FAutomationTestBase& Test, const TCHAR* What, const FString& ClassPath)
	{
		const UClass* Class = FindObject<UClass>(nullptr, *ClassPath);
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s: the class '%s' exists"), What, *ClassPath), Class))
		{
			return;
		}
		Test.TestTrue(*FString::Printf(TEXT("%s: the class is RF_Transient"), What), Class->HasAnyFlags(RF_Transient));
		Test.TestTrue(*FString::Printf(TEXT("%s: the class is in a transient package ('%s')"), What, *Class->GetPackage()->GetName()), Class->GetPackage()->HasAnyFlags(RF_Transient));
		Test.TestFalse(*FString::Printf(TEXT("%s: the package of the class isn't a script package (PKG_CompiledIn)"), What), Class->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn));
		Test.TestFalse(*FString::Printf(TEXT("%s: the package of the class isn't PKG_RuntimeGenerated"), What), Class->GetPackage()->HasAnyPackageFlags(PKG_RuntimeGenerated));
		Test.TestTrue(*FString::Printf(TEXT("%s: the default object can't be saved"), What), IsTransientObject(Class->GetDefaultObject()));
	}

	static void TestTypePackageNeverListed(FAutomationTestBase& Test, const TWeakObjectPtr<UPackage>& WeakTypePackage, const TCHAR* When)
	{
		UPackage* TypePackage = WeakTypePackage.Get();
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s: the type package exists"), When), TypePackage))
		{
			return;
		}
		TArray<UPackage*> DirtyPackages;
		FEditorFileUtils::GetDirtyContentPackages(DirtyPackages);
		Test.TestFalse(*FString::Printf(TEXT("%s: the type package isn't in the dirty content packages"), When), DirtyPackages.Contains(TypePackage));
		DirtyPackages.Reset();
		FEditorFileUtils::GetDirtyPackages(DirtyPackages);
		Test.TestFalse(*FString::Printf(TEXT("%s: the type package isn't in the dirty packages"), When), DirtyPackages.Contains(TypePackage));
		DirtyPackages.Reset();
		UEditorLoadingAndSavingUtils::GetDirtyContentPackages(DirtyPackages);
		Test.TestFalse(*FString::Printf(TEXT("%s: the type package isn't in the dirty content packages that scripts see"), When), DirtyPackages.Contains(TypePackage));
	}

	static void TestTypePackageNotDirty(FAutomationTestBase& Test, const TWeakObjectPtr<UPackage>& WeakTypePackage, const TCHAR* When)
	{
		const UPackage* TypePackage = WeakTypePackage.Get();
		Test.TestTrue(*FString::Printf(TEXT("%s: the type package isn't dirty (the renames of a redefinition use REN_DoNotDirty)"), When), TypePackage && !TypePackage->IsDirty());
	}

	static FString GetTypePackageDirtyString(const TWeakObjectPtr<UPackage>& WeakTypePackage)
	{
		const UPackage* TypePackage = WeakTypePackage.Get();
		return FString(TypePackage ? (TypePackage->IsDirty() ? TEXT("true") : TEXT("false")) : TEXT("<no package>"));
	}

	static UClass* FindChildClass(const FString& ChildPackageName, const FString& Tag, const TCHAR* ParentSuffix)
	{
		return FindObject<UClass>(nullptr, *FString::Printf(TEXT("%s.%sRe%s"), *ChildPackageName, *Tag, ParentSuffix));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeFlagsTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.Flags", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeFlagsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("Flags"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}

	UPackage* TypePackage = Fixture.FindTypePackage();
	if (!TestNotNull(*FString::Printf(TEXT("The type package '%s' exists"), *Fixture.GetTypePackageName()), TypePackage))
	{
		return false;
	}

	// The package of a file with a stable package path acts like a native script package
	TestEqual(TEXT("The type package has exactly the flags of a runtime generated, editor-only script package"),
		FlagsToString(TypePackage->GetPackageFlags()), FlagsToString(ExpectedTypePackageFlags));
	TestTrue(TEXT("The type package has PKG_CompiledIn, so it is never saved and its types are native imports"), TypePackage->HasAnyPackageFlags(PKG_CompiledIn));
	TestFalse(TEXT("The type package isn't PKG_NewlyCreated"), TypePackage->HasAnyPackageFlags(PKG_NewlyCreated));
	TestFalse(TEXT("The type package isn't PKG_NotExternallyReferenceable, so assets of other mount points can reference its types"), TypePackage->HasAnyPackageFlags(PKG_NotExternallyReferenceable));
	TestFalse(TEXT("The type package isn't RF_Transient"), TypePackage->HasAnyFlags(RF_Transient));
	TestTrue(TEXT("The type package is RF_Public"), TypePackage->HasAnyFlags(RF_Public));
	TestTrue(TEXT("The type package counts as fully loaded"), TypePackage->IsFullyLoaded());
	TestFalse(TEXT("The type package isn't dirty"), TypePackage->IsDirty());

	for (const TCHAR* TypeSuffix : { TEXT("Instanced"), TEXT("InstancedChild"), TEXT("Plain"), TEXT("Config"), TEXT("Within"), TEXT("Struct"), TEXT("Enum") })
	{
		const UObject* Type = Fixture.FindType<UObject>(TypeSuffix);
		if (!TestNotNull(*FString::Printf(TEXT("The type '%s' exists"), *Fixture.GetTypePath(TypeSuffix)), Type))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("The type '%s' is in the type package"), TypeSuffix), Type->GetPackage() == TypePackage);
		TestTrue(*FString::Printf(TEXT("The type '%s' is RF_Public"), TypeSuffix), Type->HasAnyFlags(RF_Public));
		TestFalse(*FString::Printf(TEXT("The type '%s' isn't RF_Transient (it has %s)"), TypeSuffix, *LexToString(Type->GetFlags())), Type->HasAnyFlags(RF_Transient));
		TestFalse(*FString::Printf(TEXT("A reference to the type '%s' can be saved: nothing in its outer chain is transient"), TypeSuffix), IsTransientObject(Type));
		TestFalse(*FString::Printf(TEXT("The type '%s' isn't an asset"), TypeSuffix), Type->IsAsset());
	}

	for (const TCHAR* ClassSuffix : { TEXT("Instanced"), TEXT("Plain") })
	{
		const UClass* Class = Fixture.FindType<UClass>(ClassSuffix);
		if (!Class)
		{
			continue;
		}
		TestFalse(*FString::Printf(TEXT("The class of the Python class '%s' (UPythonGeneratedClass) isn't CLASS_Transient"), ClassSuffix), Class->GetClass()->HasAnyClassFlags(CLASS_Transient));
		const UObject* DefaultObject = Class->GetDefaultObject();
		TestFalse(*FString::Printf(TEXT("The default object of '%s' isn't RF_Transient (it has %s)"), ClassSuffix, *LexToString(DefaultObject->GetFlags())), DefaultObject->HasAnyFlags(RF_Transient));
		TestTrue(*FString::Printf(TEXT("The default object of '%s' is in the type package"), ClassSuffix), DefaultObject->GetPackage() == TypePackage);
		TestFalse(*FString::Printf(TEXT("A reference to the default object of '%s' can be saved"), ClassSuffix), IsTransientObject(DefaultObject));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeTransientTypesTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.TransientTypes", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeTransientTypesTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	// The types stay in memory (transient) after the test, so each run uses new names
	const FString Tag = FString::Printf(TEXT("PyPersistentTestTransient%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits).Right(8));


	// A type declared by literal code in the console scope (as the Python console and ExecPythonCommand run it) has no file, so no stable path
	const FString ConsoleClassName = Tag + TEXT("Console");
	if (RunPython(*this, TEXT("Declare a class from literal code in the console scope"), FString::Printf(TEXT("import builtins, unreal\n@unreal.uclass()\nclass %s(unreal.Object):\n    pass\nbuiltins._%s = %s\n"), *ConsoleClassName, *ConsoleClassName, *ConsoleClassName)))
	{
		TestTransientClass(*this, TEXT("Console (ExecuteFile of literal code)"), UnquotePythonRepr(EvalPython(*this, FString::Printf(TEXT("__import__('builtins')._%s.static_class().get_path_name()"), *ConsoleClassName))));
		RunPython(*this, TEXT("Release the console class"), FString::Printf(TEXT("del __import__('builtins')._%s"), *ConsoleClassName));
	}

	// So does a type declared by a single statement
	const FString StatementClassName = Tag + TEXT("Statement");
	if (RunPython(*this, TEXT("Declare a class from a single statement"), FString::Printf(TEXT("setattr(__import__('builtins'), '_%s', __import__('unreal').uclass()(type('%s', (__import__('unreal').Object,), {})))"), *StatementClassName, *StatementClassName), EPythonCommandExecutionMode::ExecuteStatement))
	{
		TestTransientClass(*this, TEXT("Console (ExecuteStatement)"), UnquotePythonRepr(EvalPython(*this, FString::Printf(TEXT("__import__('builtins')._%s.static_class().get_path_name()"), *StatementClassName))));
		RunPython(*this, TEXT("Release the statement class"), FString::Printf(TEXT("del __import__('builtins')._%s"), *StatementClassName));
	}

	// So does a type declared by a module outside every mount point, the engine and the project
	const FString UnmappedDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::UserTempDir()) / Tag;
	const FString UnmappedModuleName = Tag.ToLower() + TEXT("_unmapped");
	const FString UnmappedClassName = Tag + TEXT("Unmapped");
	if (FPaths::IsUnderDirectory(UnmappedDir, FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) || FPaths::IsUnderDirectory(UnmappedDir, FPaths::ConvertRelativePathToFull(FPaths::EngineDir())))
	{
		AddInfo(FString::Printf(TEXT("Skipped the unmapped module case: the temp folder '%s' is under the project or engine folder"), *UnmappedDir));
	}
	else
	{
		ON_SCOPE_EXIT
		{
			IPythonScriptPlugin::Get()->ExecPythonCommand(*FString::Printf(TEXT("import sys\nsys.modules.pop('%s', None)\nif r'%s' in sys.path: sys.path.remove(r'%s')\n"), *UnmappedModuleName, *UnmappedDir, *UnmappedDir));
			IFileManager::Get().DeleteDirectory(*UnmappedDir, /*RequireExists*/false, /*Tree*/true);
		};
		if (TestTrue(TEXT("Write a module outside every mount point"), FFileHelper::SaveStringToFile(FString::Printf(TEXT("import unreal\n@unreal.uclass()\nclass %s(unreal.Object):\n    pass\n"), *UnmappedClassName), *(UnmappedDir / UnmappedModuleName + TEXT(".py"))))
			&& RunPython(*this, TEXT("Import a module outside every mount point"), FString::Printf(TEXT("import importlib, sys\nsys.path.append(r'%s')\nimportlib.invalidate_caches()\nimport %s\n"), *UnmappedDir, *UnmappedModuleName)))
		{
			const FString UnmappedClassPath = UnquotePythonRepr(EvalPython(*this, FString::Printf(TEXT("__import__('%s').%s.static_class().get_path_name()"), *UnmappedModuleName, *UnmappedClassName)));
			TestTrue(*FString::Printf(TEXT("The class of an unmapped module is named after its file ('%s')"), *UnmappedClassPath), UnmappedClassPath.Contains(TEXT("_0x")));
			TestTransientClass(*this, TEXT("Unmapped module"), UnmappedClassPath);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeClassFlagsTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.ClassFlags", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeClassFlagsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("ClassFlags"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}

	const TStrongObjectPtr<UPyPersistentTypeTestHolder> Owner(NewObject<UPyPersistentTypeTestHolder>(GetTransientPackage()));
	const TSet<const UObject*> HolderOwner = { Owner.Get() };
	const TSet<const UObject*> OtherOwner = { GetTransientPackage() };

	// If the project's class viewer settings or global filter hide the test classes, only the instanced picker's own checks can be tested
	const FPickerResult NativeResult = OfferClassToInstancedPicker(UPyPersistentTypeTestInstancedNative::StaticClass(), GET_MEMBER_NAME_CHECKED(UPyPersistentTypeTestHolder, InstancedObject), HolderOwner);
	TestTrue(TEXT("The instanced picker's checks offer the native EditInlineNew test class"), NativeResult.bAllowedByInstancedFilter);
	const bool bCanTestClassViewer = NativeResult.bAllowedByClassViewer;
	if (!bCanTestClassViewer)
	{
		AddInfo(TEXT("The project's class viewer settings or global class filter hide the native test class, so only the instanced picker's own checks are tested"));
	}

	const UClass* NativeBase = UPyPersistentTypeTestInstancedBase::StaticClass();
	for (const TCHAR* ClassSuffix : { TEXT("Instanced"), TEXT("InstancedChild") })
	{
		const UClass* Class = Fixture.FindType<UClass>(ClassSuffix);
		if (!TestNotNull(*FString::Printf(TEXT("The Python class '%s' exists"), ClassSuffix), Class))
		{
			continue;
		}
		const FString ClassFlags = FlagsToString(Class->ClassFlags);
		TestTrue(*FString::Printf(TEXT("'%s' inherits EditInlineNew from its native parent (it has %s)"), ClassSuffix, *ClassFlags), Class->HasAnyClassFlags(CLASS_EditInlineNew));
		TestTrue(*FString::Printf(TEXT("'%s' inherits DefaultToInstanced and CollapseCategories (it has %s)"), ClassSuffix, *ClassFlags), Class->HasAllClassFlags(CLASS_DefaultToInstanced | CLASS_CollapseCategories));
		TestFalse(*FString::Printf(TEXT("'%s' doesn't inherit Abstract"), ClassSuffix), Class->HasAnyClassFlags(CLASS_Abstract));
		TestEqual(*FString::Printf(TEXT("'%s' inherits the config name"), ClassSuffix), Class->ClassConfigName.ToString(), NativeBase->ClassConfigName.ToString());
		TestTrue(*FString::Printf(TEXT("'%s' inherits the ClassWithin of its parent ('%s')"), ClassSuffix, *GetPathNameSafe(Class->ClassWithin)), Class->ClassWithin == NativeBase->ClassWithin);

		const FPickerResult Result = OfferClassToInstancedPicker(Class, GET_MEMBER_NAME_CHECKED(UPyPersistentTypeTestHolder, InstancedObject), HolderOwner);
		TestTrue(*FString::Printf(TEXT("The class picker of an instanced property offers '%s'"), ClassSuffix), Result.bAllowedByInstancedFilter);
		if (bCanTestClassViewer)
		{
			TestTrue(*FString::Printf(TEXT("The Class Viewer's filter for the class picker of an instanced property offers '%s'"), ClassSuffix), Result.bAllowedByClassViewer);
		}
	}

	if (const UClass* PlainClass = Fixture.FindType<UClass>(TEXT("Plain")); TestNotNull(TEXT("The Python class 'Plain' exists"), PlainClass))
	{
		TestFalse(TEXT("A Python subclass of UObject isn't EditInlineNew, DefaultToInstanced or Config"), PlainClass->HasAnyClassFlags(CLASS_EditInlineNew | CLASS_DefaultToInstanced | CLASS_Config));
		TestFalse(TEXT("The class picker of an instanced property doesn't offer a Python subclass of UObject"), OfferClassToInstancedPicker(PlainClass, GET_MEMBER_NAME_CHECKED(UPyPersistentTypeTestHolder, InstancedObject), HolderOwner).bAllowedByInstancedFilter);
	}

	if (const UClass* ConfigClass = Fixture.FindType<UClass>(TEXT("Config")); TestNotNull(TEXT("The Python class 'Config' exists"), ConfigClass))
	{
		const UClass* ConfigBase = UPyPersistentTypeTestConfigBase::StaticClass();
		TestTrue(*FString::Printf(TEXT("A Python subclass of a config class is a config class (it has %s)"), *FlagsToString(ConfigClass->ClassFlags)), ConfigClass->HasAnyClassFlags(CLASS_Config));
		TestEqual(TEXT("A Python subclass of a config class uses its config file"), ConfigClass->ClassConfigName.ToString(), ConfigBase->ClassConfigName.ToString());
	}

	if (const UClass* WithinClass = Fixture.FindType<UClass>(TEXT("Within")); TestNotNull(TEXT("The Python class 'Within' exists"), WithinClass))
	{
		TestTrue(*FString::Printf(TEXT("A Python subclass of a Within= class inherits ClassWithin (it has '%s')"), *GetPathNameSafe(WithinClass->ClassWithin)),
			WithinClass->ClassWithin == UPyPersistentTypeTestHolder::StaticClass());
		TestTrue(TEXT("A Python subclass of a Within= class inherits EditInlineNew"), WithinClass->HasAnyClassFlags(CLASS_EditInlineNew));

		const FPickerResult InHolder = OfferClassToInstancedPicker(WithinClass, GET_MEMBER_NAME_CHECKED(UPyPersistentTypeTestHolder, WithinObject), HolderOwner);
		TestTrue(TEXT("The class picker offers the Python subclass of a Within= class for a property of an owner it can be within"), InHolder.bAllowedByInstancedFilter);
		if (bCanTestClassViewer)
		{
			TestTrue(TEXT("The Class Viewer's filter offers the Python subclass of a Within= class for a property of an owner it can be within"), InHolder.bAllowedByClassViewer);
		}
		TestFalse(TEXT("The class picker doesn't offer the Python subclass of a Within= class for an owner it can't be within"),
			OfferClassToInstancedPicker(WithinClass, GET_MEMBER_NAME_CHECKED(UPyPersistentTypeTestHolder, WithinObject), OtherOwner).bAllowedByInstancedFilter);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeSaveLoadTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.SaveLoad", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeSaveLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("SaveLoad"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}

	const FString HolderPackageName = Fixture.MakeAssetPackageName(TEXT("Holder"));
	const FString HolderFilename = GetAssetPackageFilename(HolderPackageName);
	TStrongObjectPtr<UPyPersistentTypeTestHolder> Holder(CreateHolder(*this, Fixture, HolderPackageName));
	if (!Holder)
	{
		return false;
	}
	TestHolder(*this, TEXT("Before saving"), Fixture, Holder.Get());

	const UPyPersistentTypeTestHolder* ReloadedHolder = SaveAndReloadHolder(*this, HolderPackageName, Holder);
	TestHolder(*this, TEXT("After saving, unloading and loading"), Fixture, ReloadedHolder);

	// The types are script imports of the asset: the import table names the type package, whose file is never written
	switch (DoesLinkerImportPackage(ReloadedHolder ? ReloadedHolder->GetPackage() : nullptr, Fixture.GetTypePackageName()))
	{
	case ELinkerImport::Imported:
		break;
	case ELinkerImport::NotImported:
		AddError(FString::Printf(TEXT("The import table of the saved asset doesn't name the type package '%s' (hard references to Python types are saved as imports)"), *Fixture.GetTypePackageName()));
		break;
	case ELinkerImport::NoLinker:
		AddInfo(TEXT("The loaded asset has no loader to read the import table from; checking the saved file and the asset registry only"));
		break;
	}
	TestTrue(TEXT("The saved file names the type package (the soft class path alone would also put it there)"), DoesFileContainText(HolderFilename, Fixture.GetTypePackageName()));
	TestTrue(TEXT("The saved file stores the Python enum value by its name"), DoesFileContainText(HolderFilename, Fixture.GetTag() + TEXT("Enum::THIRD")));

	ScanSavedPackage(HolderPackageName);
	TArray<FName> HardDependencies;
	IAssetRegistry::GetChecked().GetDependencies(FName(*HolderPackageName), HardDependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
	TestTrue(*FString::Printf(TEXT("The asset registry records the type package '%s' as a hard dependency of the saved asset"), *Fixture.GetTypePackageName()), HardDependencies.Contains(FName(*Fixture.GetTypePackageName())));

	TestFalse(TEXT("No file was written for the type package"), IFileManager::Get().FileExists(*GetAssetPackageFilename(Fixture.GetTypePackageName())));
	if (const UPackage* TypePackage = Fixture.FindTypePackage())
	{
		TestFalse(TEXT("Saving and loading an asset that references the types doesn't dirty the type package"), TypePackage->IsDirty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeMissingTypesTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.MissingTypes", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeMissingTypesTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	// Shared, as the fixture must outlive RunTest: the loader reports the missing types on a later frame (see the latent command below)
	const TSharedRef<FTypeFixture> Fixture = MakeShared<FTypeFixture>(TEXT("Missing"));
	if (!Fixture->Setup(*this))
	{
		return false;
	}
	if (!Fixture->HasContentModule())
	{
		AddInfo(TEXT("Skipped: the fixture's root has no Python content module, so its types can't be purged"));
		return true;
	}

	const FString HolderPackageName = Fixture->MakeAssetPackageName(TEXT("Holder"));
	const FString HolderFilename = GetAssetPackageFilename(HolderPackageName);
	{
		TStrongObjectPtr<UPyPersistentTypeTestHolder> Holder(CreateHolder(*this, *Fixture, HolderPackageName));
		if (!TestTrue(TEXT("Save the holder asset"), Holder && SavePackageToDisk(Holder->GetPackage(), Holder.Get())))
		{
			return false;
		}
	}
	if (!TestTrue(TEXT("Unload the holder asset"), UnloadPackage(HolderPackageName)))
	{
		return false;
	}
	const FMD5Hash HashBeforeLoad = FMD5Hash::HashFile(*HolderFilename);
	const int64 SizeBeforeLoad = IFileManager::Get().FileSize(*HolderFilename);
	const FDateTime TimeStampBeforeLoad = IFileManager::Get().GetTimeStamp(*HolderFilename);
	AddInfo(FString::Printf(TEXT("Saved and unloaded '%s' (%lld bytes, MD5 %s)"), *HolderFilename, SizeBeforeLoad, *LexToString(HashBeforeLoad)));
	TestTrue(TEXT("The saved file names the type package (the soft class path alone would also put it there)"), DoesFileContainText(HolderFilename, Fixture->GetTypePackageName()));

	// The state of a session in which the Python that declares the types hasn't run
	if (!Fixture->UnloadContentModule(*this))
	{
		return false;
	}

	AddInfo(TEXT("Purged the fixture types and module; loading the asset that references them"));
	const TSharedRef<FScopedLogCapture> LogCapture = MakeShared<FScopedLogCapture>();
	UPyPersistentTypeTestHolder* Holder = LoadHolder(HolderPackageName);
	if (TestNotNull(TEXT("The asset loads while the Python types it references don't exist"), Holder))
	{
		TestNull(TEXT("TSubclassOf is null when the Python type doesn't exist"), Holder->ClassRef.Get());
		TestNull(TEXT("The hard reference to a default object is null when the Python type doesn't exist"), Holder->DefaultObjectRef.Get());
		TestNull(TEXT("The hard reference to a Python struct is null when it doesn't exist"), Holder->StructTypeRef.Get());
		TestNull(TEXT("The hard reference to a Python enum is null when it doesn't exist"), Holder->EnumTypeRef.Get());
		TestNull(TEXT("The instanced subobject of a Python class is null when the class doesn't exist"), Holder->InstancedObject.Get());
		TestEqual(TEXT("TSoftClassPtr keeps its path when the Python type doesn't exist"), Holder->SoftClassRef.ToSoftObjectPath().ToString(), Fixture->GetTypePath(TEXT("Instanced")));
		TestNull(TEXT("TSoftClassPtr doesn't resolve when the Python type doesn't exist"), Holder->SoftClassRef.Get());
#if WITH_EDITORONLY_DATA
		TestNull(TEXT("The editor-only TSubclassOf is null when the Python type doesn't exist"), Holder->EditorOnlyClassRef.Get());
		TestNull(TEXT("The editor-only instanced subobject of a Python class is null when the class doesn't exist"), Holder->EditorOnlyInstancedObject.Get());
#endif	// WITH_EDITORONLY_DATA
		TestFalse(TEXT("Loading the asset with unresolved Python types doesn't dirty it"), Holder->GetPackage()->IsDirty());
	}
	TestNull(TEXT("Loading the asset didn't make the Python types exist"), Fixture->FindType<UClass>(TEXT("Plain")));

	Holder = nullptr;
	TestTrue(TEXT("Unload the holder asset after loading it with unresolved Python types"), UnloadPackage(HolderPackageName));
	TestTrue(TEXT("The file of the asset is unchanged by the load (MD5)"), FMD5Hash::HashFile(*HolderFilename) == HashBeforeLoad);
	TestEqual(TEXT("The file of the asset is unchanged by the load (size)"), IFileManager::Get().FileSize(*HolderFilename), SizeBeforeLoad);
	TestTrue(TEXT("The file of the asset is unchanged by the load (time stamp)"), IFileManager::Get().GetTimeStamp(*HolderFilename) == TimeStampBeforeLoad);

	// With the Zen loader, a missing imported package is only logged at Log verbosity by LogStreaming ("Skipping non mounted imported
	// package"), and reported as an Info message of the LoadErrors message log ("a dependent package ... was not available"), which
	// AsyncLoading2 posts to the core ticker (ExecuteOnGameThread): it arrives on a later frame, and the message log mirrors it to the log.
	// Nothing logs a warning. Wait a few frames for the report.
	const FString TypePackageName = Fixture->GetTypePackageName();
	const uint64 StartFrame = GFrameCounter;
	const double StartTime = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, LogCapture, TypePackageName, StartFrame, StartTime]()
	{
		const TArray<FString> ReportedLines = LogCapture->GetLinesContaining(TypePackageName);
		if (ReportedLines.IsEmpty() && (GFrameCounter < StartFrame + 5 || FPlatformTime::Seconds() - StartTime < 2.0))
		{
			return false;
		}

		bool bReportedAsWarningOrError = false;
		for (const FString& ReportedLine : ReportedLines)
		{
			AddInfo(FString::Printf(TEXT("Logged about the missing type package: %s"), *ReportedLine));
			bReportedAsWarningOrError |= ReportedLine.Contains(TEXT(": Warning: ")) || ReportedLine.Contains(TEXT(": Error: "));
		}
		TestTrue(*FString::Printf(TEXT("Loading the asset reports the missing type package '%s' (the LoadErrors message, on a later frame)"), *TypePackageName), !ReportedLines.IsEmpty());
		if (!bReportedAsWarningOrError)
		{
			AddInfo(TEXT("No warning or error names the missing type package: the load is only reported as an Info message of the LoadErrors message log (no warning is logged)"));
		}
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeNeverSavedTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.NeverSaved", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeNeverSavedTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("NeverSaved"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}
	const TWeakObjectPtr<UPackage> WeakTypePackage = Fixture.FindTypePackage();
	if (!TestTrue(TEXT("The type package exists"), WeakTypePackage.IsValid()))
	{
		return false;
	}
	const FString TypePackageFilename = GetAssetPackageFilename(Fixture.GetTypePackageName());


	TestTypePackageNotDirty(*this, WeakTypePackage, TEXT("After declaring the types"));
	TestTypePackageNeverListed(*this, WeakTypePackage, TEXT("After declaring the types"));

	if (Fixture.ReloadModule(*this, TEXT("Redefine the types")))
	{
		TestTypePackageNotDirty(*this, WeakTypePackage, TEXT("After redefining the types"));
		TestTypePackageNeverListed(*this, WeakTypePackage, TEXT("After redefining the types"));
	}

	// Editing a default object. UObject::Modify skips the objects of a script package, except those of a config class: a Python subclass
	// of a config class is one now (it inherits CLASS_Config), and its default object is no longer transient. The details panel calls
	// MarkPackageDirty on an edited object directly. Both can dirty the type package, as they dirty a native /Script/ package; that is
	// only logged. The dirty package lists and the save paths skip PKG_CompiledIn packages, so the package must never be listed or saved.
	if (RunPython(*this, TEXT("Edit the default object of a Python config class"), FString::Printf(TEXT("import unreal, %s\nunreal.get_default_object(%s).set_editor_property('config_value', 5)\n"), *Fixture.GetModuleName(), *Fixture.GetPythonTypeName(TEXT("Config")))))
	{
		if (const UClass* ConfigClass = Fixture.FindType<UClass>(TEXT("Config")))
		{
			ConfigClass->GetDefaultObject()->Modify();
		}
		AddInfo(FString::Printf(TEXT("After editing the default object of a Python config class (set_editor_property, then Modify), the type package IsDirty=%s"), *GetTypePackageDirtyString(WeakTypePackage)));
	}
	if (UPackage* TypePackage = WeakTypePackage.Get())
	{
		TypePackage->SetDirtyFlag(false);
	}
	if (const UClass* PlainClass = Fixture.FindType<UClass>(TEXT("Plain")))
	{
		PlainClass->GetDefaultObject()->MarkPackageDirty();
		AddInfo(FString::Printf(TEXT("After MarkPackageDirty on a Python default object (as the details panel does), the type package IsDirty=%s"), *GetTypePackageDirtyString(WeakTypePackage)));
	}
	TestTypePackageNeverListed(*this, WeakTypePackage, TEXT("After editing default objects"));

	// Saving it from the editor is skipped. Without PKG_CompiledIn a save could write a file, so it isn't tried.
	UPackage* TypePackage = WeakTypePackage.Get();
	if (!TypePackage)
	{
		AddError(TEXT("The type package no longer exists"));
	}
	else if (!TypePackage->HasAnyPackageFlags(PKG_CompiledIn))
	{
		AddError(FString::Printf(TEXT("The type package isn't PKG_CompiledIn (it has %s), so the editor would try to save it: not trying (PKG_CompiledIn packages are never saved)"), *FlagsToString(TypePackage->GetPackageFlags())));
	}
	else
	{
		TestTrue(TEXT("Saving the type package with UEditorLoadingAndSavingUtils::SavePackages skips it, and reports success"), UEditorLoadingAndSavingUtils::SavePackages({ TypePackage }, /*bOnlyDirty*/false));
		TestFalse(TEXT("UEditorLoadingAndSavingUtils::SavePackages didn't write a file for the type package"), IFileManager::Get().FileExists(*TypePackageFilename));

		// Depending on the path taken (eg, unattended, or the package isn't dirty) the package is either skipped silently or refused with
		// this warning: either is fine, as long as no file is written
		AddExpectedMessage(TEXT("PromptForCheckoutAndSave attempted to save a compiled in package"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/false);
		FEditorFileUtils::PromptForCheckoutAndSave({ TypePackage }, /*bCheckDirty*/false, /*bPromptToSave*/false);
		TestFalse(TEXT("FEditorFileUtils::PromptForCheckoutAndSave refused the type package and didn't write a file for it"), IFileManager::Get().FileExists(*TypePackageFilename));
	}

	TArray<FString> TypePackageFiles;
	IFileManager::Get().FindFilesRecursive(TypePackageFiles, *Fixture.GetContentDir(), TEXT("*_PY.*"), /*Files*/true, /*Directories*/false);
	TestEqual(*FString::Printf(TEXT("No file of a type package was written under the fixture's root [%s]"), *FString::Join(TypePackageFiles, TEXT(", "))), TypePackageFiles.Num(), 0);
	TestTypePackageNeverListed(*this, WeakTypePackage, TEXT("After trying to save it"));
	AddInfo(FString::Printf(TEXT("At the end, the type package IsDirty=%s"), *GetTypePackageDirtyString(WeakTypePackage)));
	if (TypePackage)
	{
		TypePackage->SetDirtyFlag(false);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeRedefinitionTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.Redefinition", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeRedefinitionTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("Redefine"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}

	// Redefining a struct makes a new struct object, and nothing updates a plain object reference to the old one
	FHolderContents Contents;
	Contents.bStructTypeRef = false;
	const FString HolderPackageName = Fixture.MakeAssetPackageName(TEXT("Holder"));
	const FString HolderFilename = GetAssetPackageFilename(HolderPackageName);
	TStrongObjectPtr<UPyPersistentTypeTestHolder> Holder(CreateHolder(*this, Fixture, HolderPackageName, Contents));
	if (!Holder)
	{
		return false;
	}

	const TWeakObjectPtr<UClass> OldInstancedClass = Fixture.FindType<UClass>(TEXT("Instanced"));
	const TWeakObjectPtr<UClass> OldPlainClass = Fixture.FindType<UClass>(TEXT("Plain"));
	const TWeakObjectPtr<UEnum> OldEnum = Fixture.FindType<UEnum>(TEXT("Enum"));

	// Redefining the types reinstances the objects that use them. The values of the old struct are dropped (see EExpectedValues).
	AddExpectedMessage(TEXT("has a struct type mismatch"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/false);
	if (!Fixture.ReloadModule(*this, TEXT("Redefine the fixture types with importlib.reload")))
	{
		return false;
	}
	Contents.ExpectedValues = EExpectedValues::AllButStructs;

	UClass* NewInstancedClass = Fixture.FindType<UClass>(TEXT("Instanced"));
	TestNotNull(TEXT("The redefined class exists"), NewInstancedClass);
	TestTrue(TEXT("The redefined class replaces the old one"), NewInstancedClass && NewInstancedClass != OldInstancedClass.Get());
	TestTrue(TEXT("The redefined plain class replaces the old one"), Fixture.FindType<UClass>(TEXT("Plain")) != OldPlainClass.Get());
	TestTrue(TEXT("The redefined enum reuses the old one"), Fixture.FindType<UEnum>(TEXT("Enum")) == OldEnum.Get());
	if (const UClass* OldClass = OldInstancedClass.Get())
	{
		TestTrue(TEXT("The old class knows that it was replaced"), OldClass->HasAnyClassFlags(CLASS_NewerVersionExists));
		TestTrue(TEXT("The old class was renamed out of the way"), OldClass->GetName().Contains(TEXT("_REINST")));
	}
	if (NewInstancedClass)
	{
		TestFalse(TEXT("The redefined class isn't RF_Transient"), NewInstancedClass->HasAnyFlags(RF_Transient));
		TestTrue(TEXT("The redefined class is RF_Public"), NewInstancedClass->HasAnyFlags(RF_Public));
		TestTrue(TEXT("The redefined class still inherits EditInlineNew"), NewInstancedClass->HasAnyClassFlags(CLASS_EditInlineNew));
	}
	if (const UClass* ChildClass = Fixture.FindType<UClass>(TEXT("InstancedChild")))
	{
		TestTrue(TEXT("Redefining a class re-parents its Python subclasses"), ChildClass->GetSuperClass() == NewInstancedClass);
		TestTrue(TEXT("A re-parented Python subclass keeps the inherited class flags"), ChildClass->HasAllClassFlags(CLASS_EditInlineNew | CLASS_DefaultToInstanced));
	}
	TestHolder(*this, TEXT("After redefining the types"), Fixture, Holder.Get(), Contents);
	if (const UPackage* TypePackage = Fixture.FindTypePackage())
	{
		TestFalse(TEXT("Redefining the types doesn't dirty the type package (the renames use REN_DoNotDirty)"), TypePackage->IsDirty());
	}

	// The asset saved after the redefinition references the new types by their usual names
	const UPyPersistentTypeTestHolder* ReloadedHolder = SaveAndReloadHolder(*this, HolderPackageName, Holder);
	TestHolder(*this, TEXT("After redefining the types, saving, unloading and loading"), Fixture, ReloadedHolder, Contents);
	if (TestTrue(TEXT("The holder asset was saved after the redefinition"), IFileManager::Get().FileExists(*HolderFilename)))
	{
		TestFalse(TEXT("The saved asset doesn't reference a replaced type (_REINST)"), DoesFileContainText(HolderFilename, TEXT("_REINST")));
		TestFalse(TEXT("The saved asset doesn't reference a type being built (_NEWINST)"), DoesFileContainText(HolderFilename, TEXT("_NEWINST")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeReparentTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.Reparent", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeReparentTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("Reparent"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}

	// Python subclasses in a second module of the same Python folder. Reloading only the parents' module rebuilds them on the redefined
	// parents (UPythonGeneratedClass::ReparentClass, which uses the second constructor of the class builder) instead of redefining them
	const FString& Tag = Fixture.GetTag();
	const FString ChildModuleName = Fixture.GetModuleName() + TEXT("_children");
	const FString ChildPackageName = Fixture.GetMountPoint() / TEXT("Python") / ChildModuleName + TEXT("_PY");
	// The purge of the fixture's content module unloads both modules: the module of the subclasses must stay in sys.modules until then, and
	// nothing else may hold it (it holds the parents' module), or the purge reports the parents' module as leaked. Without a content
	// module, drop it here, before the fixture's destructor collects Python garbage.
	ON_SCOPE_EXIT
	{
		if (!Fixture.HasContentModule())
		{
			IPythonScriptPlugin::Get()->ExecPythonCommand(*FString::Printf(TEXT("import sys\nsys.modules.pop('%s', None)\n"), *ChildModuleName));
		}
	};
	TStringBuilder<1024> ChildSource;
	ChildSource.Appendf(TEXT("import unreal, %s\n\n"), *Fixture.GetModuleName());
	for (const TCHAR* ParentSuffix : { TEXT("Instanced"), TEXT("Config"), TEXT("Within") })
	{
		ChildSource.Appendf(TEXT("@unreal.uclass()\nclass %sRe%s(%s):\n    pass\n\n"), *Tag, ParentSuffix, *Fixture.GetPythonTypeName(ParentSuffix));
	}
	if (!TestTrue(TEXT("Write the module of the subclasses"), FFileHelper::SaveStringToFile(ChildSource.ToView(), *(Fixture.GetPythonDir() / ChildModuleName + TEXT(".py"))))
		|| !RunPython(*this, TEXT("Import the module of the subclasses (without binding it in the console scope)"), FString::Printf(TEXT("import importlib\nimportlib.invalidate_caches()\nimportlib.import_module('%s')\n"), *ChildModuleName)))
	{
		return false;
	}

	TMap<FString, TWeakObjectPtr<UClass>> OldChildClasses;
	for (const TCHAR* ParentSuffix : { TEXT("Instanced"), TEXT("Config"), TEXT("Within") })
	{
		UClass* ChildClass = FindChildClass(ChildPackageName, Tag, ParentSuffix);
		if (!TestNotNull(*FString::Printf(TEXT("The Python subclass of '%s' in the second module exists"), ParentSuffix), ChildClass))
		{
			return false;
		}
		OldChildClasses.Add(ParentSuffix, ChildClass);
	}

	AddExpectedMessage(TEXT("has a struct type mismatch"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/false);
	if (!Fixture.ReloadModule(*this, TEXT("Redefine the parents only (importlib.reload of their module)")))
	{
		return false;
	}

	struct FExpectedInheritance
	{
		const TCHAR* ParentSuffix;
		EClassFlags ClassFlags;
		const UClass* ClassWithin;
		FName ConfigName;
	};
	const FExpectedInheritance ExpectedInheritances[] =
	{
		{ TEXT("Instanced"), CLASS_EditInlineNew | CLASS_DefaultToInstanced | CLASS_CollapseCategories, UPyPersistentTypeTestInstancedBase::StaticClass()->ClassWithin, UPyPersistentTypeTestInstancedBase::StaticClass()->ClassConfigName },
		{ TEXT("Config"), CLASS_Config, UPyPersistentTypeTestConfigBase::StaticClass()->ClassWithin, UPyPersistentTypeTestConfigBase::StaticClass()->ClassConfigName },
		{ TEXT("Within"), CLASS_EditInlineNew, UPyPersistentTypeTestHolder::StaticClass(), UPyPersistentTypeTestWithinBase::StaticClass()->ClassConfigName },
	};
	for (const FExpectedInheritance& Expected : ExpectedInheritances)
	{
		const UClass* ParentClass = Fixture.FindType<UClass>(Expected.ParentSuffix);
		const UClass* ChildClass = FindChildClass(ChildPackageName, Tag, Expected.ParentSuffix);
		if (!TestNotNull(*FString::Printf(TEXT("The Python subclass of '%s' exists after the parents' redefinition"), Expected.ParentSuffix), ChildClass))
		{
			continue;
		}
		// Precondition: otherwise the reparent path (the second builder constructor) wasn't taken and the checks below test nothing
		if (!TestTrue(*FString::Printf(TEXT("The Python subclass of '%s' was rebuilt on the redefined parent"), Expected.ParentSuffix), ChildClass != OldChildClasses.FindRef(Expected.ParentSuffix).Get() && ParentClass && ChildClass->GetSuperClass() == ParentClass))
		{
			continue;
		}
		const FString ClassFlags = FlagsToString(ChildClass->ClassFlags);
		TestTrue(*FString::Printf(TEXT("The re-parented subclass of '%s' inherits %s (it has %s)"), Expected.ParentSuffix, *FlagsToString(Expected.ClassFlags), *ClassFlags), ChildClass->HasAllClassFlags(Expected.ClassFlags));
		TestEqual(*FString::Printf(TEXT("The re-parented subclass of '%s' inherits the config name"), Expected.ParentSuffix), ChildClass->ClassConfigName.ToString(), Expected.ConfigName.ToString());
		TestTrue(*FString::Printf(TEXT("The re-parented subclass of '%s' inherits ClassWithin '%s' (it has '%s')"), Expected.ParentSuffix, *GetPathNameSafe(Expected.ClassWithin), *GetPathNameSafe(ChildClass->ClassWithin)), ChildClass->ClassWithin == Expected.ClassWithin);
		TestFalse(*FString::Printf(TEXT("The re-parented subclass of '%s' isn't RF_Transient"), Expected.ParentSuffix), ChildClass->HasAnyFlags(RF_Transient));
		TestFalse(*FString::Printf(TEXT("The re-parented subclass of '%s' isn't replaced"), Expected.ParentSuffix), ChildClass->HasAnyClassFlags(CLASS_NewerVersionExists));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeEnumRedefinitionTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.EnumRedefinition", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeEnumRedefinitionTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	FTypeFixture Fixture(TEXT("EnumFail"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}
	TStrongObjectPtr<UEnum> Enum(Fixture.FindType<UEnum>(TEXT("Enum")));
	if (!TestNotNull(TEXT("The enum exists"), Enum.Get()))
	{
		return false;
	}
	TestTrue(TEXT("The enum is RF_Public"), Enum->HasAnyFlags(RF_Public));

	// A definition of the enum that fails reuses the enum, and clears its RF_Public (the enum outlives it, held by the classes that use it).
	// The exception is caught in Python, so nothing is logged as an error.
	AddExpectedMessage(TEXT("Cannot nativize"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/false);
	AddExpectedMessage(TEXT("Failed to generate an Unreal enum"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/false);
	const FString FailingSource = FString::Printf(TEXT("import unreal\n\n@unreal.uenum()\nclass %sEnum(unreal.EnumBase):\n    FIRST = unreal.uvalue('not a number')\n"), *Fixture.GetTag());
	if (TestTrue(TEXT("Write a definition of the enum that fails"), Fixture.WriteModuleSource(FailingSource)))
	{
		const FString Exception = Fixture.ReloadModuleCatchingException(*this, /*bExpectStaleEnumType*/false);
		TestFalse(TEXT("A definition of the enum with a value that isn't a number fails"), Exception.IsEmpty());
		AddInfo(FString::Printf(TEXT("The failed definition raised: %s"), *Exception));
		TestTrue(TEXT("The failed definition reused the enum"), Fixture.FindType<UEnum>(TEXT("Enum")) == Enum.Get());
		TestFalse(TEXT("The enum that failed to be defined isn't RF_Public"), Enum->HasAnyFlags(RF_Public));
	}

	// A definition that succeeds reuses it again, and restores its flags
	if (TestTrue(TEXT("Write the module again"), Fixture.WriteModule()) && Fixture.ReloadModule(*this, TEXT("Define the enum again")))
	{
		TestTrue(TEXT("The new definition reused the enum"), Fixture.FindType<UEnum>(TEXT("Enum")) == Enum.Get());
		TestTrue(TEXT("The reused enum is RF_Public again (a reused enum gets its flags back)"), Enum->HasAnyFlags(RF_Public));
		TestFalse(TEXT("The reused enum isn't RF_Transient"), Enum->HasAnyFlags(RF_Transient));
	}
	Enum.Reset();

	// So an asset can save a hard reference to it (a reference to an object that isn't RF_Public fails to save: "Illegal reference to
	// private object"), and load it again. No instanced objects of a Python class, so that a failed save is down to the enum alone
	FHolderContents Contents;
	Contents.bInstancedObjects = false;
	const FString HolderPackageName = Fixture.MakeAssetPackageName(TEXT("Holder"));
	TStrongObjectPtr<UPyPersistentTypeTestHolder> Holder(CreateHolder(*this, Fixture, HolderPackageName, Contents));
	if (!Holder)
	{
		return false;
	}
	TestHolder(*this, TEXT("After saving a reference to the reused enum, unloading and loading"), Fixture, SaveAndReloadHolder(*this, HolderPackageName, Holder), Contents);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonPersistentTypeAssetReferenceValidationTest, "System.Plugins.PythonScriptPlugin.PersistentTypes.AssetReferenceValidation", UE::PythonScriptPlugin::Tests::PersistentTypes::TestFlags)
bool FPythonPersistentTypeAssetReferenceValidationTest::RunTest(const FString& Parameters)
{
	using namespace UE::PythonScriptPlugin::Tests::PersistentTypes;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	// Asset reference restrictions are a plugin that a project opts into (eg, Fortnite); this module may not depend on it
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("AssetReferenceRestrictions")))
	{
		AddInfo(TEXT("Skipped: the AssetReferenceRestrictions plugin isn't loaded"));
		return true;
	}
	UClass* PolicySubsystemClass = FindObject<UClass>(nullptr, TEXT("/Script/AssetReferenceRestrictions.AssetReferencingPolicySubsystem"));
	TArray<UObject*> PolicySubsystems;
	if (PolicySubsystemClass)
	{
		GetObjectsOfClass(PolicySubsystemClass, PolicySubsystems);
	}
	if (PolicySubsystems.IsEmpty())
	{
		AddInfo(TEXT("Skipped: the project doesn't use asset reference restrictions (no AssetReferencingPolicySubsystem)"));
		return true;
	}
	if (EvalPython(*this, TEXT("hasattr(__import__('unreal'), 'EditorValidatorSubsystem')")) != TEXT("True"))
	{
		AddInfo(TEXT("Skipped: the DataValidation plugin isn't loaded (no unreal.EditorValidatorSubsystem)"));
		return true;
	}

	FTypeFixture Fixture(TEXT("AssetRefs"));
	if (!Fixture.Setup(*this))
	{
		return false;
	}

	// References to the types only: objects of a Python class aren't needed to validate them
	FHolderContents Contents;
	Contents.bInstancedObjects = false;
	const FString HolderPackageName = Fixture.MakeAssetPackageName(TEXT("Holder"));
	const FString HolderPath = HolderPackageName + TEXT(".") + FPackageName::GetShortName(HolderPackageName);
	TStrongObjectPtr<UPyPersistentTypeTestHolder> Holder(CreateHolder(*this, Fixture, HolderPackageName, Contents));
	if (!Holder)
	{
		return false;
	}
	// A deliberately missing reference, which the validator must report: it shows that the validator validated the asset
	const FString MissingAssetName = TEXT("NoSuchAsset") + Fixture.GetTag();
	Holder->SoftObjectRef = TSoftObjectPtr<UObject>(FSoftObjectPath(Fixture.GetMountPoint() / TEXT("Missing") / MissingAssetName + TEXT(".") + MissingAssetName));
	if (!TestTrue(TEXT("Save the holder asset"), SavePackageToDisk(Holder->GetPackage(), Holder.Get())))
	{
		return false;
	}
	// The validator checks the dependencies that the asset registry records for the asset: without the type package among them, no
	// error about it would prove nothing
	ScanSavedPackage(HolderPackageName);
	const FName TypePackageFName(*Fixture.GetTypePackageName());
	TArray<FName> Dependencies;
	IAssetRegistry::GetChecked().GetDependencies(FName(*HolderPackageName), Dependencies, UE::AssetRegistry::EDependencyCategory::Package);
	if (!TestTrue(*FString::Printf(TEXT("Precondition: the asset registry records the type package '%s' as a dependency of the holder"), *Fixture.GetTypePackageName()), Dependencies.Contains(TypePackageFName)))
	{
		return false;
	}
	TArray<FName> HardDependencies;
	IAssetRegistry::GetChecked().GetDependencies(FName(*HolderPackageName), HardDependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
	AddInfo(FString::Printf(TEXT("The type package is a %s dependency of the holder"), HardDependencies.Contains(TypePackageFName) ? TEXT("hard (and soft)") : TEXT("soft only")));

	// Strict enough to check every hard reference, editor-only ones included (as the validator's check of script packages needs).
	// Set at console priority, which nothing else outranks, and restored with the value and priority it had.
	IConsoleVariable* CheckForMissingHardRefs = IConsoleManager::Get().FindConsoleVariable(TEXT("AssetReferencingPolicy.CheckForMissingHardRefs"));
	const FString OldCheckForMissingHardRefs = CheckForMissingHardRefs ? CheckForMissingHardRefs->GetString() : FString();
	const bool bCheckForMissingHardRefsWasSetByConsole = CheckForMissingHardRefs && (CheckForMissingHardRefs->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	if (CheckForMissingHardRefs)
	{
		CheckForMissingHardRefs->Set(TEXT("1"), ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (CheckForMissingHardRefs)
		{
			if (!bCheckForMissingHardRefsWasSetByConsole)
			{
				CheckForMissingHardRefs->Unset(ECVF_SetByConsole);
			}
			if (CheckForMissingHardRefs->GetString() != OldCheckForMissingHardRefs)
			{
				CheckForMissingHardRefs->Set(*OldCheckForMissingHardRefs, ECVF_SetByConsole);
			}
		}
	};
	if (!CheckForMissingHardRefs || !CheckForMissingHardRefs->GetBool())
	{
		AddInfo(TEXT("AssetReferencingPolicy.CheckForMissingHardRefs doesn't exist or can't be enabled: only the soft reference to the type package is validated, not the hard ones"));
	}

	UClass* PolicySettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/AssetReferenceRestrictions.AssetReferencingPolicySettings"));
	UObject* PolicySettings = PolicySettingsClass ? PolicySettingsClass->GetDefaultObject() : nullptr;
	const FBoolProperty* IgnoreEditorOnlyReferences = PolicySettingsClass ? FindFProperty<FBoolProperty>(PolicySettingsClass, TEXT("bIgnoreEditorOnlyReferences")) : nullptr;
	const bool bOldIgnoreEditorOnlyReferences = IgnoreEditorOnlyReferences && IgnoreEditorOnlyReferences->GetPropertyValue_InContainer(PolicySettings);
	if (IgnoreEditorOnlyReferences)
	{
		IgnoreEditorOnlyReferences->SetPropertyValue_InContainer(PolicySettings, false);
	}
	else
	{
		AddInfo(TEXT("AssetReferencingPolicySettings::bIgnoreEditorOnlyReferences doesn't exist; validating with the project's settings"));
	}
	ON_SCOPE_EXIT
	{
		if (IgnoreEditorOnlyReferences)
		{
			IgnoreEditorOnlyReferences->SetPropertyValue_InContainer(PolicySettings, bOldIgnoreEditorOnlyReferences);
		}
	};

	const FString ResultsFilename = Fixture.GetContentDir() / TEXT("ValidationResults.txt");
	const bool bValidated = RunPython(*this, TEXT("Validate the holder asset with the EditorValidatorSubsystem"), FString::Printf(TEXT(
		"import unreal\n"
		"def _py_persistent_test_validate():\n"
		"    subsystem = unreal.get_editor_subsystem(unreal.EditorValidatorSubsystem)\n"
		"    result = subsystem.is_object_valid(unreal.find_object(None, r'%s'), unreal.DataValidationUsecase.MANUAL)\n"
		"    lines = ['RESULT ' + str(result[0])]\n"
		"    lines += ['ERROR ' + str(e).replace('\\n', ' ') for e in result[1]]\n"
		"    lines += ['WARNING ' + str(w).replace('\\n', ' ') for w in result[2]]\n"
		"    with open(r'%s', 'w', encoding='utf-8') as results_file:\n"
		"        results_file.write('\\n'.join(lines))\n"
		"_py_persistent_test_validate()\n"
		"del _py_persistent_test_validate\n"),
		*HolderPath, *ResultsFilename));

	TArray<FString> ResultLines;
	if (!bValidated || !TestTrue(TEXT("Read the validation results"), FFileHelper::LoadFileToStringArray(ResultLines, *ResultsFilename)))
	{
		return false;
	}
	int32 NumErrorsAboutTypes = 0;
	bool bReportedMissingAsset = false;
	for (const FString& ResultLine : ResultLines)
	{
		AddInfo(FString::Printf(TEXT("Validation: %s"), *ResultLine));
		if (ResultLine.StartsWith(TEXT("ERROR ")))
		{
			bReportedMissingAsset |= ResultLine.Contains(MissingAssetName);
			if (ResultLine.Contains(Fixture.GetTypePackageName()) || ResultLine.Contains(Fixture.GetModuleName()))
			{
				++NumErrorsAboutTypes;
			}
		}
	}
	TestTrue(TEXT("Precondition: the asset reference validator reports the deliberately missing soft reference, so it validated the asset"), bReportedMissingAsset);
	TestEqual(*FString::Printf(TEXT("Validating an asset that references declared Python types gives no error about the type package '%s' (a runtime generated script package is skipped, like a Verse package)"), *Fixture.GetTypePackageName()),
		NumErrorsAboutTypes, 0);
	return true;
}

#endif	// WITH_AUTOMATION_TESTS

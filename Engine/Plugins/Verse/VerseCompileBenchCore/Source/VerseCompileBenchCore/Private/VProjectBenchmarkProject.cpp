// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VProjectBenchmarkProject.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "VerseVM/VVMNames.h"

namespace
{
bool IsPlainSourceFile(const FString& Path)
{
	return Path.EndsWith(TEXT(".verse")) && !Path.EndsWith(TEXT(".digest.verse")) && !Path.EndsWith(TEXT(".assets.verse"));
}

// Packages that transitively depend on Target, excluding Target itself.
TSet<FName> ComputeTransitiveDependents(const FName& Target, const TMap<FName, int32>& NameToIndex, const TArray<TArray<FName>>& PackageDependencies)
{
	TSet<FName> Dependents;
	for (const TPair<FName, int32>& Candidate : NameToIndex)
	{
		if (Candidate.Key == Target)
		{
			continue;
		}
		TSet<FName> Visited;
		TArray<FName> Stack = PackageDependencies[Candidate.Value];
		while (!Stack.IsEmpty())
		{
			const FName Current = Stack.Pop();
			bool bAlreadyVisited = false;
			Visited.Add(Current, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}
			if (const int32* CurrentIndex = NameToIndex.Find(Current))
			{
				Stack.Append(PackageDependencies[*CurrentIndex]);
			}
		}
		if (Visited.Contains(Target))
		{
			Dependents.Add(Candidate.Key);
		}
	}
	return Dependents;
}

// A .vproject-backed benchmark project. Compilation goes through the engine's native .vproject loader
// (ISolarisModule::GetProjectSource), which treats packages marked External as prebuilt digests - so only source
// packages compile. Scenarios edit one source file on disk and reload; the original content is restored on destruction.
class FVProjectBenchmarkProject : public IBenchmarkProject
{
public:
	explicit FVProjectBenchmarkProject(const FVProjectBenchmarkProjectOptions& InOptions)
		: Options(InOptions)
	{
	}

	virtual ~FVProjectBenchmarkProject() override
	{
		if (!EditTargetFilePath.IsEmpty())
		{
			// Force UTF-8 so non-ASCII source restores as the bytes the native Verse loader expects; the default
			// encoding would emit UTF-16 for non-ASCII content, which the loader rejects.
			FFileHelper::SaveStringToFile(OriginalTargetContent, *EditTargetFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}
	}

	//~ Begin IBenchmarkProject interface
	virtual const FString& GetName() const override
	{
		return Name;
	}
	AUTORTFM_DISABLE virtual TOptional<TSharedRef<ISolIdeSourceProject>> CreateSourceProject(const FBenchEdit& Edit, const TSharedRef<ISolarisIdeDiagnostics>& Diagnostics) const override;
	virtual FName GetEditTargetName() const override
	{
		return EditTargetName;
	}
	virtual const TSet<FName>& GetSourcePackageNames() const override
	{
		return SourcePackageNames;
	}
	virtual const TSet<FName>& GetEditTargetDependents() const override
	{
		return EditTargetDependents;
	}
	virtual int32 GetPackageCount() const override
	{
		return PackageCount;
	}
	virtual int32 GetFunctionCount() const override
	{
		return SourceLineCount;
	}
	virtual int32 GetAssetCount() const override
	{
		return ExternalPackageCount;
	}
	//~ End IBenchmarkProject interface

	bool Load(const FString& VProjectPath, FString& OutError);

private:
	FVProjectBenchmarkProjectOptions Options;
	FString Name;
	FString ResolvedVProjectPath;
	FString EditTargetFilePath;
	FString OriginalTargetContent;
	FName EditTargetName;
	TSet<FName> SourcePackageNames;
	TArray<FName> ExternalPackageNames;
	TSet<FName> EditTargetDependents;
	int32 PackageCount = 0;
	int32 SourceLineCount = 0;
	int32 ExternalPackageCount = 0;
};

AUTORTFM_DISABLE TOptional<TSharedRef<ISolIdeSourceProject>> FVProjectBenchmarkProject::CreateSourceProject(const FBenchEdit& Edit, const TSharedRef<ISolarisIdeDiagnostics>& Diagnostics) const
{
	// Reload reads source from disk, so apply the edit by rewriting the target file. A None edit restores the original
	// content (identical bytes keep the fingerprint stable, so settled scenarios recompile nothing).
	if (!EditTargetFilePath.IsEmpty())
	{
		FString Content = OriginalTargetContent;
		if (Edit.Kind == EBenchEditKind::Api)
		{
			Content += FString::Printf(TEXT("\n\nVerseCompileBench_Api_%d<public>():void = {}\n"), Edit.Nonce);
		}
		else if (Edit.Kind == EBenchEditKind::NonApi)
		{
			Content += FString::Printf(TEXT("\n# VerseCompileBench non-API edit %d\n"), Edit.Nonce);
		}
		// Force UTF-8 (the native Verse loader rejects UTF-16, which the default encoding emits for non-ASCII source).
		// A failed write would otherwise leave the previous source on disk and silently benchmark the wrong scenario,
		// so bail out and let the runner report the failure.
		if (!FFileHelper::SaveStringToFile(Content, *EditTargetFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			return {};
		}
	}

	// Code generation requires every external package's UObject UPackage to already exist. When the external packages'
	// real C++ modules are loaded they create it themselves; when they are not (the engine-free Program) pre-create the
	// rest as empty in-memory packages, satisfying the linker's lookup without pulling in the real modules.
	if (Options.bPreCreateExternalPackages)
	{
		const TSharedRef<ISolarisRuntime> Runtime = ISolarisModule::Get().GetRuntime();
		for (const FName& ExternalName : ExternalPackageNames)
		{
			const FString NameStr = ExternalName.ToString();
			const FTCHARToUTF8 NameUtf8(*NameStr);
			const auto PathBuilder = Verse::Names::GetUPackagePath(FUtf8StringView(NameUtf8.Get(), NameUtf8.Length()));
			const FString Path(FUTF8ToTCHAR(PathBuilder.GetData(), PathBuilder.Len()));
			Runtime->CreateUClassPackage(*Path);
		}
	}

	return ISolarisModule::Get().GetProjectSource(ResolvedVProjectPath, Diagnostics);
}

bool FVProjectBenchmarkProject::Load(const FString& VProjectPath, FString& OutError)
{
	if (!IFileManager::Get().FileExists(*VProjectPath))
	{
		OutError = FString::Printf(TEXT("no .vproject file at %s"), *VProjectPath);
		return false;
	}
	const FString VProjectDir = FPaths::GetPath(VProjectPath);
	Name = Options.Name.IsEmpty() ? FPaths::GetBaseFilename(VProjectPath) : Options.Name;

	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *VProjectPath))
	{
		OutError = FString::Printf(TEXT("failed to read %s"), *VProjectPath);
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("failed to parse %s"), *VProjectPath);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Packages = nullptr;
	if (!Root->TryGetArrayField(TEXT("packages"), Packages))
	{
		OutError = TEXT("vproject has no packages array");
		return false;
	}

	TMap<FName, int32> NameToIndex;
	TArray<TArray<FName>> PackageDependencies;
	TArray<FName> PackageNames;
	TArray<FString> PackageDirPaths;
	TArray<bool> PackageIsSource;

	for (const TSharedPtr<FJsonValue>& PackageValue : *Packages)
	{
		const TSharedPtr<FJsonObject>& PackageObject = PackageValue->AsObject();
		const TSharedPtr<FJsonObject>* DescObject = nullptr;
		if (!PackageObject.IsValid() || !PackageObject->TryGetObjectField(TEXT("desc"), DescObject))
		{
			continue;
		}

		// The native loader skips package refs flagged build=false (e.g. amalgamated digests) entirely, so exclude
		// them here too; otherwise the bench would classify and possibly edit a package the compiler never builds.
		bool bBuild = true;
		PackageObject->TryGetBoolField(TEXT("build"), bBuild);
		if (!bBuild)
		{
			continue;
		}

		FString PackageName;
		FString DirPath;
		(*DescObject)->TryGetStringField(TEXT("name"), PackageName);
		(*DescObject)->TryGetStringField(TEXT("dirPath"), DirPath);
		if (PackageName.IsEmpty())
		{
			continue;
		}

		// Resolve project-relative paths against the vproject location and write them back absolute, so the project the
		// engine loader reads (below) is independent of the working directory.
		const FString ResolvedDir = DirPath.IsEmpty() || !FPaths::IsRelative(DirPath)
			? DirPath
			: FPaths::ConvertRelativePathToFull(VProjectDir, DirPath);
		(*DescObject)->SetStringField(TEXT("dirPath"), ResolvedDir);

		const TSharedPtr<FJsonObject>* SettingsObject = nullptr;
		(*DescObject)->TryGetObjectField(TEXT("settings"), SettingsObject);
		const TSharedPtr<FJsonObject> Settings = SettingsObject ? *SettingsObject : MakeShared<FJsonObject>();

		FString RoleString;
		Settings->TryGetStringField(TEXT("role"), RoleString);
		const bool bIsSource = RoleString != TEXT("External");

		TArray<FName> Dependencies;
		const TArray<TSharedPtr<FJsonValue>>* DependencyArray = nullptr;
		if (Settings->TryGetArrayField(TEXT("dependencyPackages"), DependencyArray))
		{
			for (const TSharedPtr<FJsonValue>& DependencyValue : *DependencyArray)
			{
				Dependencies.Add(FName(DependencyValue->AsString()));
			}
		}

		const int32 Index = PackageNames.Num();
		NameToIndex.Add(FName(PackageName), Index);
		PackageNames.Add(FName(PackageName));
		PackageDirPaths.Add(ResolvedDir);
		PackageDependencies.Add(MoveTemp(Dependencies));
		PackageIsSource.Add(bIsSource);
		if (bIsSource)
		{
			SourcePackageNames.Add(FName(PackageName));
		}
		else
		{
			ExternalPackageNames.Add(FName(PackageName));
			++ExternalPackageCount;
		}
	}

	PackageCount = PackageNames.Num();
	if (SourcePackageNames.IsEmpty())
	{
		OutError = TEXT("no source packages to compile");
		return false;
	}

	// Emit a resolved copy of the project (absolute dirPaths) for the engine loader to read, in a scratch directory so
	// the on-disk project is never mutated.
	const FString ScratchDir = Options.ScratchDir.IsEmpty() ? VProjectDir : Options.ScratchDir;
	IFileManager::Get().MakeDirectory(*ScratchDir, true);
	FString ResolvedJson;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ResolvedJson);
	if (!FJsonSerializer::Serialize(Root.ToSharedRef(), Writer))
	{
		OutError = TEXT("failed to serialize resolved vproject");
		return false;
	}
	ResolvedVProjectPath = ScratchDir / (FPaths::GetBaseFilename(VProjectPath) + TEXT(".resolved.vproject"));
	// Force UTF-8 without BOM: the native loader parses the .vproject as UTF-8 JSON, and the default encoding would
	// emit UTF-16 (or a BOM) for a path containing non-ASCII characters, which the parser cannot read.
	if (!FFileHelper::SaveStringToFile(ResolvedJson, *ResolvedVProjectPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("failed to write %s"), *ResolvedVProjectPath);
		return false;
	}

	// Pick the edit target: the source package with the most transitive source dependents that has an editable file.
	int32 BestDependentCount = -1;
	int32 EditTargetIndex = INDEX_NONE;
	FString EditTargetFirstFile;
	for (int32 Index = 0; Index < PackageNames.Num(); ++Index)
	{
		if (!PackageIsSource[Index] || PackageDirPaths[Index].IsEmpty())
		{
			continue;
		}
		TArray<FString> VerseFiles;
		IFileManager::Get().FindFilesRecursive(VerseFiles, *PackageDirPaths[Index], TEXT("*.verse"), true, false);
		FString FirstPlainFile;
		for (const FString& VerseFile : VerseFiles)
		{
			if (!IsPlainSourceFile(VerseFile))
			{
				continue;
			}
			if (FirstPlainFile.IsEmpty())
			{
				FirstPlainFile = VerseFile;
			}
			FString FileContent;
			if (FFileHelper::LoadFileToString(FileContent, *VerseFile))
			{
				for (const TCHAR Character : FileContent)
				{
					SourceLineCount += Character == TEXT('\n') ? 1 : 0;
				}
			}
		}
		if (FirstPlainFile.IsEmpty())
		{
			continue;
		}

		int32 SourceDependentCount = 0;
		for (const FName& Dependent : ComputeTransitiveDependents(PackageNames[Index], NameToIndex, PackageDependencies))
		{
			if (SourcePackageNames.Contains(Dependent))
			{
				++SourceDependentCount;
			}
		}
		if (SourceDependentCount > BestDependentCount)
		{
			BestDependentCount = SourceDependentCount;
			EditTargetIndex = Index;
			EditTargetFirstFile = FirstPlainFile;
		}
	}

	if (EditTargetIndex == INDEX_NONE)
	{
		OutError = TEXT("no editable source package found");
		return false;
	}

	EditTargetName = PackageNames[EditTargetIndex];
	// Capture the original content before committing EditTargetFilePath. The destructor restores EditTargetFilePath from
	// OriginalTargetContent, so setting the path before a successful read would make a read failure truncate the file.
	if (!FFileHelper::LoadFileToString(OriginalTargetContent, *EditTargetFirstFile))
	{
		OutError = FString::Printf(TEXT("failed to read edit target %s"), *EditTargetFirstFile);
		return false;
	}
	EditTargetFilePath = EditTargetFirstFile;

	// Scenarios rewrite this one file in place and restore it on destruction. Source-controlled trees mark files
	// read-only, which would make those writes fail silently and break the incremental scenarios, so clear the flag.
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*EditTargetFilePath, false);
	for (const FName& Dependent : ComputeTransitiveDependents(EditTargetName, NameToIndex, PackageDependencies))
	{
		if (SourcePackageNames.Contains(Dependent))
		{
			EditTargetDependents.Add(Dependent);
		}
	}
	return true;
}
} // namespace

TUniquePtr<IBenchmarkProject> LoadVProjectBenchmarkProject(const FString& VProjectPath, const FVProjectBenchmarkProjectOptions& Options, FString& OutError)
{
	TUniquePtr<FVProjectBenchmarkProject> Project = MakeUnique<FVProjectBenchmarkProject>(Options);
	if (!Project->Load(VProjectPath, OutError))
	{
		return nullptr;
	}
	return Project;
}

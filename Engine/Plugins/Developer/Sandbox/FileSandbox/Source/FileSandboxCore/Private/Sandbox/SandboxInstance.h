// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISandboxInstance.h"
#include "Data/ManifestData.h"
#include "Data/SandboxMetaData.h"
#include "Platform/SandboxPlatformFile.h"
#include "SourceControl/SandboxedSourceControl.h"
#include "Templates/UnrealTemplate.h"

namespace UE::FileSandboxCore
{
struct FSandboxInitArgs;
	
class FSandboxInstance : public ISandboxInstance, public FNoncopyable
{
public:

	/** Initializes InRootDirectory with a new sandbox. */
	static TUniquePtr<FSandboxInstance> CreateNewSandbox(
		FString InRootDirectory, const FSandboxInitArgs& InInitArgs, const FFileSandboxCore_SandboxMetaData& InMetaData
		);
	/** Loads a preexisting sandbox from InRootDirectory. */
	static TUniquePtr<FSandboxInstance> LoadSandbox(FString InRootDirectory, const FSandboxInitArgs& InInitArgs);

	explicit FSandboxInstance(
		FString InRootDirectory,
		const FSandboxInitArgs& InitArgs,
		FFileSandboxCore_ManifestData InManifestData,
		FFileSandboxCore_SandboxMetaData InMetaData
		);
	virtual ~FSandboxInstance() override;

	using ISandboxInstance::DiscardSandbox;

	//~ Begin ISandboxInstance Interface
	virtual FPersistResult PersistSandbox(const FPersistArgs& InArgs) override;
	virtual FDiscardResult DiscardSandbox(const FDiscardArgs& InArgs) override;
	virtual void EnumerateFileChanges(TFunctionRef<FProcessFileChangeSignature> InProcess) const override;
	virtual bool DeletedPackageExistsInNonSandbox(const FString& InFilename) const override;
	virtual const FFileSandboxCore_SandboxMetaData& GetInitialMetaData() const override { return MetaData; }
	virtual const TCHAR* GetRootDirectory() const override { return *RootDirectory; }
	//~ End ISandboxInstance Interface

private:

	/** Root directory in which we save all out content. */
	const FString RootDirectory;

	/** Current manifest data. */
	FFileSandboxCore_ManifestData ManifestContent;
	/**
	 * Metadata about this sandbox.
	 * 
	 * The sandbox does not actively use the metadata, but we keep it in memory in case anything happens to the file, e.g. the user manually deleting
	 * it while in the sandbox. This way we can always guarantee to the API user that there is always valid metadata.
	 */
	const FFileSandboxCore_SandboxMetaData MetaData;

	/** Hooks into the engine's I/O system to redirect saving & loading of files. */
	TUniquePtr<FSandboxPlatformFile> PlatformFile;
	
	/** Sandboxes source control operations and reroutes them to use instead. */
	FSandboxedSourceControl SourceControlSandbox;

	/** Marks the file as deleted in the manifest. */
	void OnFileDeletionStateChanged(const FSandboxedPlatformFilePath& InFile, bool bIsDeleted);

	/** Saves the manifest file. */
	bool SaveManifest() const;
};
}


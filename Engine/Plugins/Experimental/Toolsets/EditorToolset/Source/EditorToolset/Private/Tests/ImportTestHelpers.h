// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "InterchangeProjectSettings.h"
#include "UObject/StrongObjectPtr.h"

class FAutomationTestBase;
class UInterchangePipelineBase;

namespace UE::EditorToolset::Testing
{
	/**
	 * For as long as it lives, makes the project's default Interchange pipeline stack for
	 * SourceFile consist of Pipelines, so a test can give the project a setting of its own and see
	 * whether an import keeps it. Imports copy the stack when they start, so the scope need only
	 * cover starting them. The change is in memory only, not saved, and is undone on destruction.
	 */
	class FScopedImportPipelineStack
	{
	public:
		FScopedImportPipelineStack(const FString& SourceFile, const TArray<UInterchangePipelineBase*>& Pipelines);
		~FScopedImportPipelineStack();

		/** False if the project has no default stack for SourceFile to replace the pipelines of. */
		bool IsValid() const { return bReplaced; }

	private:
		FName StackName;
		FInterchangePipelineStack OriginalStack;
		TArray<TStrongObjectPtr<UInterchangePipelineBase>> Pipelines;
		bool bReplaced = false;
	};

	/** Writes Content to a new uniquely named file under the project's Intermediate directory and returns its path. */
	FString WriteTempFile(const FString& Prefix, const FString& Extension, const FString& Content);

	/** Creates an Actor Blueprint at Folder/AssetName, an asset of a class no import tool produces. */
	UObject* CreateBlockingBlueprint(const FString& Folder, const FString& AssetName);

	/** Creates a folder at Folder/AssetName, so an import there collides with it. */
	bool CreateBlockingFolder(const FString& Folder, const FString& AssetName);

	/**
	 * Sets or clears the read-only flag on Asset's saved package file, so its next save fails.
	 * Returns false if the package has no file on disk.
	 */
	bool SetPackageFileReadOnly(const UObject* Asset, bool bReadOnly);

	/** Declares the errors SavePackage logs when it cannot overwrite a read-only package file. */
	void AddExpectedSaveFailureErrors(FAutomationTestBase& Test);
}

#endif // WITH_DEV_AUTOMATION_TESTS

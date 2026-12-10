// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptModularTest.h"

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "VerseTestScriptHost.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTestScriptModularTest)

TArray<FName> UVerseTestScriptModularTest::GetParameterNames_Implementation() const
{
	TArray<FName> Names;
	const FString Directory = GetVerseTestsDirectory();
	if (Directory.IsEmpty())
	{
		return Names;
	}

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*.versetest"), true, false);
	Files.Sort();
	for (FString& File : Files)
	{
		FPaths::MakePathRelativeTo(File, *(Directory / TEXT("")));
		Names.Add(FName(*FPaths::ChangeExtension(File, TEXT(""))));
	}
	return Names;
}

float UVerseTestScriptModularTest::GetPhaseTimeout_Implementation() const
{
	return 1800.0f;
}

void UVerseTestScriptModularTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString Directory = GetVerseTestsDirectory();
	if (Directory.IsEmpty())
	{
		AddError(FString::Printf(TEXT("Plugin '%s' was not found."), *GetVerseTestsPluginName()));
		return;
	}

	const FString File = Directory / (GetParameterName().ToString() + TEXT(".versetest"));
	const size_t NumErrors = UE::VerseTestScript::RunHosted({File});
	if (NumErrors != 0)
	{
		AddError(FString::Printf(TEXT("%s failed with %llu error(s)."), *File, static_cast<uint64>(NumErrors)));
	}
}

FString UVerseTestScriptModularTest::GetVerseTestsDirectory() const
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(GetVerseTestsPluginName());
	if (!Plugin.IsValid())
	{
		return FString();
	}
	return FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("VerseTests"));
}

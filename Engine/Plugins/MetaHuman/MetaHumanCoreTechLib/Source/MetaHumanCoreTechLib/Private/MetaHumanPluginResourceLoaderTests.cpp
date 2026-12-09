// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaHumanPluginResourceLoader.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/StaticArray.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMetaHumanResourceLoaderPathResolutionTest,
	"MetaHuman.Core.ResourceLoader.PathResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
const FString BothInputsEmpty = TEXT("Both inputs empty");
const FString NullInputWithNonzeroSize = TEXT("Null input with nonzero size");

struct FPathCase
{
	const TCHAR* Name;
	FString Base;
	FString Append;
	const TCHAR* ExpectedSuffix;
};

TConstArrayView<FPathCase> GetPathCases()
{
	// The descriptor is MetaHumanCoreTech.uplugin, but its source folder is MetaHumanCoreTechLib.
	// Use a logical plugin path to exercise remapping rather than assuming both names match.
	const FString RelativeRoot = TEXT("../../../Engine/Plugins/MetaHuman/MetaHumanCoreTech/Content/");
	const FString AbsoluteRoot = FPaths::ConvertRelativePathToFull(RelativeRoot);
	const FString BaseSuffix = TEXT("Face/IdentityTemplate/");

	static const TStaticArray<FPathCase, 19> Cases =
	{
		FPathCase{ TEXT("Absolute base and filename"), AbsoluteRoot + BaseSuffix, TEXT("presets.json"), TEXT("Face/IdentityTemplate/presets.json") },
		FPathCase{ TEXT("Relative base and filename"), RelativeRoot + BaseSuffix, TEXT("presets.json"), TEXT("Face/IdentityTemplate/presets.json") },
		FPathCase{ TEXT("Dot segments"), RelativeRoot + BaseSuffix, TEXT("./models/../presets.json"), TEXT("Face/IdentityTemplate/presets.json") },
		FPathCase{ TEXT("Parent stays inside Content"), AbsoluteRoot + BaseSuffix, TEXT("../Shared/presets.json"), TEXT("Face/Shared/presets.json") },
		FPathCase{ TEXT("Traversal in base"), RelativeRoot + TEXT("Face/Unused/../IdentityTemplate/"), TEXT("./presets.json"), TEXT("Face/IdentityTemplate/presets.json") },
		FPathCase{ TEXT("Empty append"), AbsoluteRoot + TEXT("Face/presets.json"), TEXT(""), TEXT("Face/presets.json") },
		FPathCase{ TEXT("Empty base and relative plugin path"), TEXT(""), RelativeRoot + TEXT("Face/presets.json"), TEXT("Face/presets.json") },
		FPathCase{ TEXT("Empty base and absolute plugin path"), TEXT(""), AbsoluteRoot + TEXT("Face/presets.json"), TEXT("Face/presets.json") },
		FPathCase{ TEXT("Absolute append replaces base"), AbsoluteRoot + BaseSuffix, AbsoluteRoot + TEXT("Body/presets.json"), TEXT("Body/presets.json") },
		FPathCase{ TEXT("Backslash separators"), RelativeRoot.Replace(TEXT("/"), TEXT("\\")) + TEXT("Face\\IdentityTemplate\\"), TEXT("..\\Shared\\presets.json"), TEXT("Face/Shared/presets.json") },
		FPathCase{ TEXT("UTF-8 filename"), AbsoluteRoot + BaseSuffix, TEXT("pr\u00e9sets.json"), TEXT("Face/IdentityTemplate/pr\u00e9sets.json") },
		FPathCase{ TEXT("Escape Content"), AbsoluteRoot + BaseSuffix, TEXT("../../../outside.json"), nullptr },
		FPathCase{ TEXT("Sibling Content prefix is not contained"), AbsoluteRoot, TEXT("../ContentExtra/presets.json"), nullptr },
		FPathCase{ TEXT("Escape into a different plugin"), AbsoluteRoot, TEXT("../../MetaHumanCharacter/Content/presets.json"), nullptr },
		FPathCase{ TEXT("Invalid Content prefix"), TEXT("../../../Engine/Plugins/MetaHuman/MetaHumanCoreTech/ContentExtra/"), TEXT("presets.json"), nullptr },
		FPathCase{ TEXT("Missing Content prefix"), TEXT("../../../Engine/Plugins/MetaHuman/MetaHumanCoreTech/"), TEXT("presets.json"), nullptr },
		FPathCase{ TEXT("Unknown plugin"), TEXT("../../../Engine/Plugins/MetaHuman/NonexistentResourceLoaderTestPlugin/Content/"), TEXT("presets.json"), nullptr },
		FPathCase{ TEXT("Unsupported external path"), FPaths::ProjectSavedDir(), TEXT("presets.json"), nullptr },
		FPathCase{ TEXT("Bare relative filename without base"), TEXT(""), TEXT("presets.json"), nullptr }
	};

	return MakeArrayView(Cases.GetData(), Cases.Num());
}
} // namespace

void FMetaHumanResourceLoaderPathResolutionTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const FPathCase& Case : GetPathCases())
	{
		OutBeautifiedNames.Add(Case.Name);
		OutTestCommands.Add(Case.Name);
	}
	OutBeautifiedNames.Add(BothInputsEmpty);
	OutTestCommands.Add(BothInputsEmpty);
	OutBeautifiedNames.Add(NullInputWithNonzeroSize);
	OutTestCommands.Add(NullInputWithNonzeroSize);
}

bool FMetaHumanResourceLoaderPathResolutionTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetaHumanCoreTech"));
	if (!TestTrue(TEXT("The owning plugin is discoverable"), Plugin.IsValid()))
	{
		return false;
	}

	FString ContentDir = FPaths::ConvertRelativePathToFull(Plugin->GetContentDir());
	FPaths::NormalizeFilename(ContentDir);
	if (!TestTrue(TEXT("The Content root can be normalized"), FPaths::CollapseRelativeDirectories(ContentDir)))
	{
		return false;
	}

	FMetaHumanPluginResourceLoader Loader;

	for (const FPathCase& Case : GetPathCases())
	{
		if (Parameters != Case.Name)
		{
			continue;
		}

		const auto BaseUtf8 = StringCast<UTF8CHAR>(*Case.Base);
		const auto AppendUtf8 = StringCast<UTF8CHAR>(*Case.Append);
		const std::size_t BaseSize = static_cast<std::size_t>(BaseUtf8.Length());
		std::size_t AppendSize = static_cast<std::size_t>(AppendUtf8.Length());
		char* Output = nullptr;
		std::size_t OutputSize = 123; // Arbitrary nonzero value expected to be reset to zero on failure.
		const bool bExpectedSuccess = Case.ExpectedSuffix != nullptr;

		if (!bExpectedSuccess)
		{
			FString Base = Case.Base;
			FString Append = Case.Append;
			FPaths::NormalizeFilename(Base);
			FPaths::NormalizeFilename(Append);
			AddExpectedMessage(FString::Printf(TEXT("Unable to resolve a file path for %s and %s"), *Base, *Append),
				ELogVerbosity::Error, EAutomationExpectedMessageFlags::Exact, 1, false);
		}
		
		const bool bSuccess = Loader.ResolveDataLoadingPath(
			BaseSize == 0 ? nullptr : reinterpret_cast<const char*>(BaseUtf8.Get()),
			BaseSize,
			AppendSize == 0 ? nullptr : reinterpret_cast<const char*>(AppendUtf8.Get()),
			AppendSize,
			Output,
			OutputSize);
		TestEqual(Case.Name, bSuccess, bExpectedSuccess);
		
		if (bSuccess)
		{
			if (!TestNotNull(TEXT("Success provides an output buffer"), Output))
			{
				return false;
			}
			
			const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Output), static_cast<int32>(OutputSize));
			const FString Actual = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
			
			if (bExpectedSuccess)
			{
				TestEqual(Case.Name, Actual, FPaths::Combine(ContentDir, Case.ExpectedSuffix));
			}
			
			TestTrue(TEXT("Resolved path stays inside Content"), FPaths::IsUnderDirectory(Actual, ContentDir));
		}
		else
		{
			TestNull(TEXT("Failure clears the output pointer"), Output);
			TestEqual(TEXT("Failure clears the output size"), OutputSize, std::size_t(0));
		}
		
		Loader.Free(Output);
		return true;
	}

	if (Parameters == BothInputsEmpty)
	{
		char* Output = nullptr;
		std::size_t OutputSize = 123; // Arbitrary nonzero value expected to be reset to zero on failure.
		std::size_t EmptySize = 0;
		AddExpectedMessage(TEXT("Unable to resolve data loading path as input data was empty"),
			ELogVerbosity::Error, EAutomationExpectedMessageFlags::Exact, 1, false);
		TestFalse(BothInputsEmpty, Loader.ResolveDataLoadingPath(nullptr, EmptySize, nullptr, EmptySize, Output, OutputSize));
		TestNull(TEXT("Empty inputs clear output"), Output);
		TestEqual(TEXT("Empty inputs clear size"), OutputSize, std::size_t(0));

		Loader.Free(Output);
		return true;
	}

	if (Parameters == NullInputWithNonzeroSize)
	{
		char* Output = nullptr;
		std::size_t OutputSize = 123; // Arbitrary nonzero value expected to be reset to zero on failure.
		std::size_t EmptySize = 0;
		const std::size_t InvalidSize = 1;
		AddExpectedMessage(TEXT("Unable to resolve data loading path. Input data is invalid"),
			ELogVerbosity::Error, EAutomationExpectedMessageFlags::Exact, 1, false);
		TestFalse(NullInputWithNonzeroSize, Loader.ResolveDataLoadingPath(nullptr, InvalidSize, nullptr, EmptySize, Output, OutputSize));
		TestNull(TEXT("Invalid input clears output"), Output);
		TestEqual(TEXT("Invalid input clears size"), OutputSize, std::size_t(0));

		Loader.Free(Output);
		return true;
	}

	AddError(FString::Printf(TEXT("Unknown path-resolution test case: %s"), *Parameters));
	return false;
}

#endif // WITH_DEV_AUTOMATION_TESTS

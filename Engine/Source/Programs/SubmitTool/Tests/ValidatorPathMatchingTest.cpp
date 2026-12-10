// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/Validators/JsonValidator.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Models/SCFile.h"
#include "Parameters/SubmitToolParameters.h"

// These cases pin which string FValidatorBase::AppliesToFile matches against. AppliesToCLRegex is
// tested against the DEPOT path while IncludeFilesWithExtension is tested against the LOCAL
// filename, and the two are mutually exclusive branches. Anything that changes the accessor behind
// either branch changes which files every validator claims, so the distinction is pinned here
// rather than left to the validators' own suites. The other selectors on that branch
// (IncludeFilesInDirectory, IncludeFilesInDirectoryPerExtension) are not covered.
namespace ValidatorPathMatchingTestConstants
{
	// The depot-root-anchored shape: a pattern tied to a specific stream root. Shipped configs use it,
	// and it is the shape that fails outright if the match target stops being the depot path.
	static const FString DepotAnchoredRegex = TEXT("^\\/\\/Depot\\/Main\\/Engine\\/.*\\.(cpp|cc|cxx|h|hpp|inl)$");

	// The bare-dot shape: '.' stands in for the path separator, unanchored. The other common form in
	// shipped configs, and the one that exercises the unanchored and case-insensitive behaviour.
	static const FString DotSeparatorRegex = TEXT("Engine.Source.Programs.Shared");

	static FSCFileRef MakeFile(const FString& InLocalPath, const FString& InDepotPath, ESCFileState InState = ESCFileState::Edit)
	{
		return MakeShared<FSCFile>(InLocalPath, InDepotPath, InState);
	}

	static FString MakeDefinition(const FString& InBody)
	{
		return FString::Printf(TEXT("(%s)"), *InBody);
	}
}

using namespace ValidatorPathMatchingTestConstants;

namespace
{
	// A base so these are constructed before, and destroyed after, the validator that keeps references to them
	struct FPathMatchingTestDependencies
	{
		FSubmitToolParameters Parameters;
		TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	};

	// AppliesToFile is inherited from FValidatorBase and driven entirely by the definition; Validate is
	// never called. A concrete validator is needed only because FValidatorBase leaves Validate and
	// GetValidatorTypeName pure virtual.
	class FPathMatchingTestHelper : private FPathMatchingTestDependencies, public FJsonValidator
	{
	public:
		explicit FPathMatchingTestHelper(const FString& InDefinition)
			: FPathMatchingTestDependencies()
			, FJsonValidator(FName(TEXT("TestPathMatching")), Parameters, Provider, InDefinition)
		{}

		bool TestAppliesToFile(const FSCFileRef InFile) const
		{
			bool bUnusedIncrementalSkip = false;
			return AppliesToFile(InFile, false, bUnusedIncrementalSkip);
		}
	};
}

GROUP_TEST_CASE("ValidatorPathMatchingTest", "SubmitTool::Logic::Validators::FValidatorBase::AppliesToFile::RegexMatchesDepotPathNotLocalPath", "[SubmitTool][Logic][Validators][FValidatorBase]")
{
	const FPathMatchingTestHelper Helper(MakeDefinition(FString::Printf(TEXT("AppliesToCLRegex=\"%s\""), *DepotAnchoredRegex)));

	// An unknown key fails to import silently and leaves the field default-constructed. An empty regex
	// sends AppliesToFile down the extension branch, where an empty filter then claims every file.
	// Fixtures whose assertions would still pass in that state assert their definition imported first.
	REQUIRE(Helper.Definition->AppliesToCLRegex.Equals(DepotAnchoredRegex, ESearchCase::CaseSensitive));

	// Fixtures sharing one helper need distinct local paths: AppliesToFile memoises its answer in a
	// per-instance FileHashes keyed on a case-insensitive hash of the normalized filename, so two
	// paths differing only in case, or sharing one path outright, share one cached result.
	CHECK_EQUALS(TEXT("A depot path under the anchored root applies"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/Workspace/Engine/Source/Runtime/Core/Private/Foo.cpp"), TEXT("//Depot/Main/Engine/Source/Runtime/Core/Private/Foo.cpp"))), true);

	CHECK_EQUALS(TEXT("A depot path outside the anchored root does not apply"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/Workspace/Engine/Source/Runtime/Core/Private/Other.cpp"), TEXT("//Depot/Release-1.0/Engine/Source/Runtime/Core/Private/Other.cpp"))), false);

	// The local path here is itself a depot-shaped string that the pattern would match. It must still
	// not apply, because the match target is the depot path. If that ever becomes the filename this
	// returns true and the pin fails.
	CHECK_EQUALS(TEXT("A depot-shaped local path does not satisfy the pattern"),
		Helper.TestAppliesToFile(MakeFile(TEXT("//Depot/Main/Engine/Source/Faked.cpp"), TEXT("//SomeOtherDepot/Place/Faked.cpp"))), false);
}

GROUP_TEST_CASE("ValidatorPathMatchingTest", "SubmitTool::Logic::Validators::FValidatorBase::AppliesToFile::RegexIsUnanchoredAndCaseInsensitive", "[SubmitTool][Logic][Validators][FValidatorBase]")
{
	const FPathMatchingTestHelper Helper(MakeDefinition(FString::Printf(TEXT("AppliesToCLRegex=\"%s\""), *DotSeparatorRegex)));
	REQUIRE(Helper.Definition->AppliesToCLRegex.Equals(DotSeparatorRegex, ESearchCase::CaseSensitive));

	// FindNext, not a full match, so the pattern hits mid-path.
	CHECK_EQUALS(TEXT("A pattern without anchors matches mid-path"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/a/Engine/Source/Programs/Shared/A.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/A.cs"))), true);

	CHECK_EQUALS(TEXT("Matching is case insensitive"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/b/engine/source/programs/shared/B.cs"), TEXT("//Depot/Main/ENGINE/SOURCE/PROGRAMS/SHARED/B.cs"))), true);

	CHECK_EQUALS(TEXT("An unrelated path does not apply"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/d/Engine/Source/Runtime/D.cpp"), TEXT("//Depot/Main/Engine/Source/Runtime/D.cpp"))), false);
}

GROUP_TEST_CASE("ValidatorPathMatchingTest", "SubmitTool::Logic::Validators::FValidatorBase::AppliesToFile::RegexBranchIgnoresExtensionFilter", "[SubmitTool][Logic][Validators][FValidatorBase]")
{
	// Both filters set. A non-empty AppliesToCLRegex means IncludeFilesWithExtension is never consulted.
	const FPathMatchingTestHelper Helper(MakeDefinition(
		FString::Printf(TEXT("AppliesToCLRegex=\"%s\",IncludeFilesWithExtension=(\".uasset\")"), *DotSeparatorRegex)));

	// Both halves have to be checked. Neither assertion below changes its answer if the extension
	// filter silently fails to import, so without this the case would pin nothing.
	REQUIRE(Helper.Definition->AppliesToCLRegex.Equals(DotSeparatorRegex, ESearchCase::CaseSensitive));
	REQUIRE(Helper.Definition->IncludeFilesWithExtension.Num() == 1);
	REQUIRE(Helper.Definition->IncludeFilesWithExtension[0].Equals(TEXT(".uasset"), ESearchCase::CaseSensitive));

	CHECK_EQUALS(TEXT("A regex match applies even though the extension filter excludes it"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/e/Engine/Source/Programs/Shared/E.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/E.cs"))), true);

	CHECK_EQUALS(TEXT("A file satisfying only the extension filter does not apply"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/f/Content/F.uasset"), TEXT("//Depot/Main/Content/F.uasset"))), false);

	// The same token does claim the file once the regex is gone, so the assertion above is the regex
	// branch winning, not a filter that never matched anything.
	const FPathMatchingTestHelper ExtensionOnly(MakeDefinition(TEXT("IncludeFilesWithExtension=(\".uasset\")")));
	REQUIRE(ExtensionOnly.Definition->IncludeFilesWithExtension.Num() == 1);
	CHECK_EQUALS(TEXT("The same file applies when only the extension filter is set"),
		ExtensionOnly.TestAppliesToFile(MakeFile(TEXT("D:/f/Content/F.uasset"), TEXT("//Depot/Main/Content/F.uasset"))), true);
}

GROUP_TEST_CASE("ValidatorPathMatchingTest", "SubmitTool::Logic::Validators::FValidatorBase::AppliesToFile::ExtensionFilterIsSuffixOfLocalFilename", "[SubmitTool][Logic][Validators][FValidatorBase]")
{
	// Shipped configs put whole-filename and partial-path tokens in this field, not just extensions:
	// "Engine.ini" and "/Config/Tests/Tags.ini" are both real values. They are matched with EndsWith
	// against the local filename.
	const FPathMatchingTestHelper Helper(MakeDefinition(TEXT("IncludeFilesWithExtension=(\"Engine.ini\",\"/Config/Tests/Tags.ini\")")));

	CHECK_EQUALS(TEXT("A whole-filename token matches as a suffix"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/g/MyGame/Config/DefaultEngine.ini"), TEXT("//Depot/Main/MyGame/Config/DefaultEngine.ini"))), true);

	CHECK_EQUALS(TEXT("A partial-path token matches as a suffix"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/h/MyGame/Config/Tests/Tags.ini"), TEXT("//Depot/Main/MyGame/Config/Tests/Tags.ini"))), true);

	CHECK_EQUALS(TEXT("A same-extension file not matching either token does not apply"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/i/MyGame/Config/DefaultGame.ini"), TEXT("//Depot/Main/MyGame/Config/DefaultGame.ini"))), false);

	// Only the local path is consulted, so a depot path ending in a token does not pull the file in.
	// This is the assertion that flips if the filter ever moves to the depot path.
	CHECK_EQUALS(TEXT("A token matching only the depot path does not apply"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/j/Workspace/Renamed.ini"), TEXT("//Depot/Main/MyGame/Config/DefaultEngine.ini"))), false);

	// The token has to be a suffix, not merely present: this one would apply under a Contains.
	CHECK_EQUALS(TEXT("A token appearing mid-path does not apply"),
		Helper.TestAppliesToFile(MakeFile(TEXT("D:/o/MyGame/Config/Engine.ini.bak"), TEXT("//Depot/Main/MyGame/Config/Engine.ini.bak"))), false);
}

GROUP_TEST_CASE("ValidatorPathMatchingTest", "SubmitTool::Logic::Validators::FValidatorBase::AppliesToFile::DeletedFilesNeedOptIn", "[SubmitTool][Logic][Validators][FValidatorBase]")
{
	const FString Body = FString::Printf(TEXT("AppliesToCLRegex=\"%s\""), *DotSeparatorRegex);

	const FPathMatchingTestHelper Default(MakeDefinition(Body));
	REQUIRE(Default.Definition->AppliesToCLRegex.Equals(DotSeparatorRegex, ESearchCase::CaseSensitive));
	REQUIRE(Default.Definition->bAcceptDeletedFiles == false);

	// The edit fixture shows the path matches, so the delete fixture below is excluded by its state
	// rather than by failing the regex.
	CHECK_EQUALS(TEXT("The same path applies when the file is an edit"),
		Default.TestAppliesToFile(MakeFile(TEXT("D:/k/Engine/Source/Programs/Shared/K.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/K.cs"))), true);

	CHECK_EQUALS(TEXT("A deleted file is excluded by default"),
		Default.TestAppliesToFile(MakeFile(TEXT("D:/m/Engine/Source/Programs/Shared/M.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/M.cs"), ESCFileState::Delete)), false);

	const FPathMatchingTestHelper OptedIn(MakeDefinition(Body + TEXT(",bAcceptDeletedFiles=true")));
	REQUIRE(OptedIn.Definition->AppliesToCLRegex.Equals(DotSeparatorRegex, ESearchCase::CaseSensitive));
	REQUIRE(OptedIn.Definition->bAcceptDeletedFiles == true);
	CHECK_EQUALS(TEXT("A deleted file is included once bAcceptDeletedFiles is set"),
		OptedIn.TestAppliesToFile(MakeFile(TEXT("D:/l/Engine/Source/Programs/Shared/L.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/L.cs"), ESCFileState::Delete)), true);
}

GROUP_TEST_CASE("ValidatorPathMatchingTest", "SubmitTool::Logic::Validators::FValidatorBase::AppliesToFile::CaseOnlyRenameKeepsAddAndDeleteApart", "[SubmitTool][Logic][Validators][FValidatorBase]")
{
	const FString Body = FString::Printf(TEXT("AppliesToCLRegex=\"%s\""), *DotSeparatorRegex);
	const FSCFileRef Added = MakeFile(TEXT("D:/n/Engine/Source/Programs/Shared/N.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/N.cs"), ESCFileState::Add);
	const FSCFileRef Deleted = MakeFile(TEXT("D:/n/Engine/Source/Programs/Shared/n.cs"), TEXT("//Depot/Main/Engine/Source/Programs/Shared/n.cs"), ESCFileState::Delete);

	const FPathMatchingTestHelper AddFirst(MakeDefinition(Body));
	CHECK_EQUALS(TEXT("The add applies"), AddFirst.TestAppliesToFile(Added), true);
	CHECK_EQUALS(TEXT("The delete after it is still excluded"), AddFirst.TestAppliesToFile(Deleted), false);

	const FPathMatchingTestHelper DeleteFirst(MakeDefinition(Body));
	CHECK_EQUALS(TEXT("The delete is excluded"), DeleteFirst.TestAppliesToFile(Deleted), false);
	CHECK_EQUALS(TEXT("The add after it still applies"), DeleteFirst.TestAppliesToFile(Added), true);
}

#endif

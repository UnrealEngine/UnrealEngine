// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "FabToolset.h"
#include "FabToolsetJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const auto FabToolsetTestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	TSharedPtr<FJsonObject> ParseObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(Reader, Root);
		return Root;
	}

	FFabEngineVersion MakeEngine(int32 Major, int32 Minor)
	{
		FFabEngineVersion Engine;
		Engine.Major = Major;
		Engine.Minor = Minor;
		return Engine;
	}

	/** An asset pack with builds for 5.5 and 5.6, owned and downloadable. */
	FFabOwnedListing MakeInstallableOwned()
	{
		FFabCatalogAssetFormat UnrealFormat;
		UnrealFormat.Code = TEXT("unreal-engine");
		UnrealFormat.EngineVersions = {TEXT("UE_5.5"), TEXT("UE_5.6")};
		UnrealFormat.DistributionMethod = TEXT("asset_pack");

		FFabOwnedListing Owned;
		Owned.ListingUid = TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125");
		Owned.Title = TEXT("Norway Maple");
		Owned.SellerName = TEXT("Quixel Megascans");
		Owned.bCanRequestDownloadUrl = true;
		Owned.AssetFormats.Add(UnrealFormat);

		return Owned;
	}

	/** The same asset with its Unreal format's distribution method replaced. */
	FFabOwnedListing MakeOwnedWithDistributionMethod(const FString& DistributionMethod)
	{
		FFabOwnedListing Owned = MakeInstallableOwned();
		Owned.AssetFormats[0].DistributionMethod = DistributionMethod;
		return Owned;
	}

	/** A Unity-only asset: owned, listable, and nothing install_fab_listing can fetch. */
	FFabOwnedListing MakeUnityOnlyOwned()
	{
		FFabCatalogAssetFormat UnityFormat;
		UnityFormat.Code = TEXT("unity");

		FFabOwnedListing Owned;
		Owned.ListingUid = TEXT("77ee88ff-9900-4122-8334-455667788990");
		Owned.Title = TEXT("Unity Only Shader Set");
		Owned.bCanRequestDownloadUrl = true;
		Owned.AssetFormats.Add(UnityFormat);

		return Owned;
	}
}

BEGIN_DEFINE_SPEC(FFabToolsetJsonSpec, "FabToolset.Json", FabToolsetTestFlags)
	/** The first result of a serialized page, or null with the test already failed. */
	TSharedPtr<FJsonObject> FirstResultOf(const FString& Serialized);
END_DEFINE_SPEC(FFabToolsetJsonSpec)

TSharedPtr<FJsonObject> FFabToolsetJsonSpec::FirstResultOf(const FString& Serialized)
{
	const TSharedPtr<FJsonObject> Root = ParseObject(Serialized);
	if (!Root)
	{
		AddError(TEXT("The serialized page was not readable JSON."));
		return nullptr;
	}

	const TArray<TSharedPtr<FJsonValue>>* Results = nullptr;
	if (!Root->TryGetArrayField(TEXT("results"), Results) || Results->IsEmpty())
	{
		AddError(TEXT("The serialized page carried no results."));
		return nullptr;
	}

	const TSharedPtr<FJsonObject>* First = nullptr;
	if (!(*Results)[0]->TryGetObject(First))
	{
		AddError(TEXT("The first result was not an object."));
		return nullptr;
	}

	return *First;
}

void FFabToolsetJsonSpec::Define()
{
	Describe("Identifier validation", [this]()
	{
		It("accepts the identifiers Fab issues", [this]()
		{
			// A listing uid, a hex item id, and an engine version with a dot.
			TestTrue(TEXT("listing id"), FabToolsetJson::IsSafeIdentifier(TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125")));
			TestTrue(TEXT("item id"), FabToolsetJson::IsSafeIdentifier(TEXT("fd7dd72feb27420a84e96757bb6b1d2d")));
			TestTrue(TEXT("dotted engine version"), FabToolsetJson::IsSafeIdentifier(TEXT("UE_5.7")));
		});

		It("rejects an empty identifier", [this]()
		{
			TestFalse(TEXT("empty"), FabToolsetJson::IsSafeIdentifier(FString()));
		});

		It("rejects path separators", [this]()
		{
			// The listing id becomes the installed asset's id, which the install workflows turn
			// into a directory.
			TestFalse(TEXT("forward slash"), FabToolsetJson::IsSafeIdentifier(TEXT("assets/evil")));
			TestFalse(TEXT("backslash"), FabToolsetJson::IsSafeIdentifier(TEXT("assets\\evil")));
			TestFalse(TEXT("drive letter"), FabToolsetJson::IsSafeIdentifier(TEXT("C:temp")));
		});

		It("rejects a parent directory reference", [this]()
		{
			TestFalse(TEXT("bare"), FabToolsetJson::IsSafeIdentifier(TEXT("..")));
			TestFalse(TEXT("embedded"), FabToolsetJson::IsSafeIdentifier(TEXT("a..b")));
		});

		It("rejects an id that starts or ends with a dot", [this]()
		{
			// "." names the current directory, so an asset id of "." would make the download cache
			// itself the install directory, and a url would drop it from the path.
			TestFalse(TEXT("lone dot"), FabToolsetJson::IsSafeIdentifier(TEXT(".")));
			TestFalse(TEXT("leading dot"), FabToolsetJson::IsSafeIdentifier(TEXT(".x")));
			TestFalse(TEXT("trailing dot"), FabToolsetJson::IsSafeIdentifier(TEXT("x.")));
		});

		It("rejects characters that would change a url", [this]()
		{
			// The listing id is a path segment of the download-info request.
			TestFalse(TEXT("query"), FabToolsetJson::IsSafeIdentifier(TEXT("id?count=1")));
			TestFalse(TEXT("fragment"), FabToolsetJson::IsSafeIdentifier(TEXT("id#frag")));
			TestFalse(TEXT("percent"), FabToolsetJson::IsSafeIdentifier(TEXT("id%2Fevil")));
			TestFalse(TEXT("space"), FabToolsetJson::IsSafeIdentifier(TEXT("two words")));
		});

		It("rejects letters from other scripts", [this]()
		{
			// U+0430 reads as "a" and is not one. The allowlist is written as ASCII ranges rather
			// than handed to a character classifier for exactly this reason. Built from the code
			// point so the source file stays ASCII and the check does not depend on how a
			// compiler reads this file's encoding.
			const FString CyrillicA = FString::Chr(static_cast<TCHAR>(0x0430)) + TEXT("sset");
			TestFalse(TEXT("cyrillic a"), FabToolsetJson::IsSafeIdentifier(CyrillicA));
		});
	});

	Describe("Install kind", [this]()
	{
		It("routes an asset pack to a content install", [this]()
		{
			TestTrue(TEXT("asset pack"),
				FabToolsetJson::GetInstallKind(TEXT("asset_pack")) == FabToolsetJson::EFabInstallKind::Content);
		});

		It("refuses a complete project, whose manifest the pack download rejects", [this]()
		{
			TestTrue(TEXT("complete project"),
				FabToolsetJson::GetInstallKind(TEXT("complete_project")) == FabToolsetJson::EFabInstallKind::Unsupported);
		});

		It("routes a code plugin to a plugin install", [this]()
		{
			// The distinction the whole parameter exists for: same resolved download, different
			// destination, and only this field says which.
			TestTrue(TEXT("code plugin"),
				FabToolsetJson::GetInstallKind(TEXT("code_plugin")) == FabToolsetJson::EFabInstallKind::Plugin);
		});

		It("reads the method regardless of case", [this]()
		{
			// Fab has spelled these in both cases across its APIs. The word selects the install.
			TestTrue(TEXT("upper case"),
				FabToolsetJson::GetInstallKind(TEXT("CODE_PLUGIN")) == FabToolsetJson::EFabInstallKind::Plugin);
			TestTrue(TEXT("mixed case"),
				FabToolsetJson::GetInstallKind(TEXT("Asset_Pack")) == FabToolsetJson::EFabInstallKind::Content);
		});

		It("refuses a method it does not know", [this]()
		{
			// Empty, a real but uninstallable method, and something invented. All three are the
			// caller not passing the field through, and all three have one remedy.
			TestTrue(TEXT("empty"),
				FabToolsetJson::GetInstallKind(FString()) == FabToolsetJson::EFabInstallKind::Unsupported);
			TestTrue(TEXT("engine"),
				FabToolsetJson::GetInstallKind(TEXT("engine")) == FabToolsetJson::EFabInstallKind::Unsupported);
			TestTrue(TEXT("invented"),
				FabToolsetJson::GetInstallKind(TEXT("plugin")) == FabToolsetJson::EFabInstallKind::Unsupported);
		});
	});

	Describe("Display title", [this]()
	{
		It("keeps a title as the user would read it", [this]()
		{
			// Spaces, punctuation and non-ASCII letters all pass: this is the name of something
			// somebody bought, not an identifier.
			TestEqual(TEXT("spaces and punctuation"),
				FabToolsetJson::SanitizeDisplayTitle(TEXT("Dark Ruins - Vol. 2"), TEXT("fallback")),
				TEXT("Dark Ruins - Vol. 2"));

			const FString Accented = FString::Chr(static_cast<TCHAR>(0x00E9)) + TEXT("cole");
			TestEqual(TEXT("non-ascii letter"),
				FabToolsetJson::SanitizeDisplayTitle(Accented, TEXT("fallback")), Accented);
		});

		It("falls back when nothing usable was supplied", [this]()
		{
			// The default for the parameter, and the two ways a supplied title can still amount to
			// nothing.
			TestEqual(TEXT("empty"),
				FabToolsetJson::SanitizeDisplayTitle(FString(), TEXT("abc123")), TEXT("abc123"));
			TestEqual(TEXT("whitespace"),
				FabToolsetJson::SanitizeDisplayTitle(TEXT("   "), TEXT("abc123")), TEXT("abc123"));
			TestEqual(TEXT("control characters only"),
				FabToolsetJson::SanitizeDisplayTitle(TEXT("\n\t"), TEXT("abc123")), TEXT("abc123"));
		});

		It("collapses a title broken across lines onto one line", [this]()
		{
			// The notification is a single line, so a newline in it renders as a box or ends the
			// line early.
			TestEqual(TEXT("newline becomes a space"),
				FabToolsetJson::SanitizeDisplayTitle(TEXT("Norway\nMaple"), TEXT("fallback")),
				TEXT("Norway Maple"));
			TestEqual(TEXT("run collapses"),
				FabToolsetJson::SanitizeDisplayTitle(TEXT("Norway \n\t Maple"), TEXT("fallback")),
				TEXT("Norway Maple"));
		});

		It("breaks no line on the Unicode line separators either", [this]()
		{
			// Slate starts a new line at these as it does at a newline. Built from the code points so
			// the source file stays ASCII.
			const FString LineSeparator = TEXT("Norway") + FString::Chr(static_cast<TCHAR>(0x2028)) + TEXT("Maple");
			TestEqual(TEXT("line separator"),
				FabToolsetJson::SanitizeDisplayTitle(LineSeparator, TEXT("fallback")), TEXT("Norway Maple"));

			const FString NextLine = TEXT("Norway") + FString::Chr(static_cast<TCHAR>(0x0085)) + TEXT("Maple");
			TestEqual(TEXT("next line"),
				FabToolsetJson::SanitizeDisplayTitle(NextLine, TEXT("fallback")), TEXT("Norway Maple"));
		});

		It("keeps a surrogate pair whole at the length limit", [this]()
		{
			// The first half of a pair alone is not a character, and would reach the notification as a
			// box. The limit is read back from the function rather than repeated here.
			const int32 Limit = FabToolsetJson::SanitizeDisplayTitle(FString::ChrN(400, TEXT('a')), TEXT("fallback")).Len();

			FString Pair;
			Pair.AppendChar(static_cast<TCHAR>(0xD83D));
			Pair.AppendChar(static_cast<TCHAR>(0xDE00));

			TestEqual(TEXT("pair dropped when only half fits"),
				FabToolsetJson::SanitizeDisplayTitle(FString::ChrN(Limit - 1, TEXT('a')) + Pair, TEXT("fallback")),
				FString::ChrN(Limit - 1, TEXT('a')));
			TestEqual(TEXT("pair kept when it fits"),
				FabToolsetJson::SanitizeDisplayTitle(FString::ChrN(Limit - 2, TEXT('a')) + Pair, TEXT("fallback")),
				FString::ChrN(Limit - 2, TEXT('a')) + Pair);
		});

		It("bounds the length", [this]()
		{
			// Whatever this returns is echoed in the result as the name of the download, so it has
			// to be the part that fits rather than everything the caller sent.
			const FString TooLong = FString::ChrN(400, TEXT('a'));
			const FString Clamped = FabToolsetJson::SanitizeDisplayTitle(TooLong, TEXT("fallback"));

			TestTrue(TEXT("shortened"), Clamped.Len() < TooLong.Len());
			TestFalse(TEXT("not the fallback"), Clamped.Equals(TEXT("fallback")));
		});
	});

	Describe("Install argument validation", [this]()
	{
		// These run ahead of the module lookup, and none starts a request. No test here passes a
		// complete set of valid arguments, because that one would.
		auto ErrorFor = [](
			const FString& ListingId,
			const FString& AssetFormat,
			const FString& EngineVersion = FString(),
			const FString& DistributionMethod = FString(),
			const FString& FileId = FString())
		{
			const TStrongObjectPtr<UAsyncFunctionResultString> Result(
				UFabToolset::InstallFabListing(ListingId, AssetFormat, EngineVersion, DistributionMethod, FString(), FileId));

			return Result.IsValid() ? Result->Error : FString();
		};

		const FString ListingId = TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125");

		// The running engine's own version, which is never newer than itself. A fixed one would trip
		// the newer-engine check first on an older editor, and the check a test aims at would never
		// be reached.
		const FFabEngineVersion RunningEngine = FFabEngineVersion::Running();
		const FString RunningVersion = FString::Printf(TEXT("UE_%d.%d"), RunningEngine.Major, RunningEngine.Minor);

		It("rejects a missing listing id and says where to get one", [this, ErrorFor, RunningVersion]()
		{
			// Matched against the message rather than merely against emptiness: the module lookup
			// also answers with an error, and these checks are only worth anything if they still run
			// ahead of that one.
			const FString Error = ErrorFor(FString(), TEXT("unreal-engine"), RunningVersion, TEXT("asset_pack"));
			TestTrue(TEXT("names the argument"), Error.Contains(TEXT("listingId is required")));
			TestTrue(TEXT("names the tool to call"), Error.Contains(TEXT("search_fab_my_library")));
		});

		It("rejects a listing id that was not copied unchanged", [this, ErrorFor]()
		{
			TestTrue(TEXT("path"), ErrorFor(TEXT("../../etc"), TEXT("glb")).Contains(TEXT("copied unchanged")));
			TestTrue(TEXT("query"), ErrorFor(TEXT("id?x=1"), TEXT("glb")).Contains(TEXT("copied unchanged")));
		});

		It("rejects a format this editor does not install", [this, ErrorFor, ListingId]()
		{
			TestTrue(TEXT("missing"), ErrorFor(ListingId, FString()).Contains(TEXT("assetFormat must be")));
			TestTrue(TEXT("unity"), ErrorFor(ListingId, TEXT("unity")).Contains(TEXT("assetFormat must be")));
			TestTrue(TEXT("usd"), ErrorFor(ListingId, TEXT("usd")).Contains(TEXT("assetFormat must be")));
		});

		It("requires an engine version for the Unreal format", [this, ErrorFor, ListingId]()
		{
			// The Unreal format builds per engine version, so there is nothing to resolve without
			// one - and the remedy has to name where it comes from.
			const FString Error = ErrorFor(ListingId, TEXT("unreal-engine"), FString(), TEXT("asset_pack"));
			TestTrue(TEXT("names the argument"), Error.Contains(TEXT("engineVersion is required")));
			TestTrue(TEXT("names the tool to call"), Error.Contains(TEXT("search_fab_my_library")));
		});

		It("rejects an engine version in another spelling", [this, ErrorFor, ListingId]()
		{
			TestTrue(TEXT("no prefix"),
				ErrorFor(ListingId, TEXT("unreal-engine"), TEXT("5.6"), TEXT("asset_pack")).Contains(TEXT("copied unchanged")));
			TestTrue(TEXT("metahuman too"),
				ErrorFor(ListingId, TEXT("metahuman"), TEXT("latest")).Contains(TEXT("copied unchanged")));
		});

		It("rejects a build for a newer engine than the one running", [this, ErrorFor, ListingId]()
		{
			// Picked out of engineVersions by hand rather than copied from an option. Content built
			// for a newer engine would download and then fail to load.
			TestTrue(TEXT("names the reason"),
				ErrorFor(ListingId, TEXT("unreal-engine"), TEXT("UE_99.0"), TEXT("asset_pack")).Contains(TEXT("newer than this editor")));
		});

		It("rejects a missing distribution method for the Unreal format rather than guessing one", [this, ErrorFor, ListingId, RunningVersion]()
		{
			// The check that matters most here. A default would install a code plugin as content:
			// source and binaries unpacked under the project's Content directory, nothing mounted,
			// and a result claiming the install started.
			const FString Error = ErrorFor(ListingId, TEXT("unreal-engine"), RunningVersion, FString());
			TestTrue(TEXT("names the accepted values"), Error.Contains(TEXT("code_plugin")));
			TestTrue(TEXT("names the tool to call"), Error.Contains(TEXT("search_fab_my_library")));
		});

		It("rejects a distribution method this editor cannot install", [this, ErrorFor, ListingId, RunningVersion]()
		{
			// Matched on the message, as above: any error at all would also pass for the missing-plugin
			// one an editor built with Fab but running without it returns.
			TestTrue(TEXT("engine"),
				ErrorFor(ListingId, TEXT("unreal-engine"), RunningVersion, TEXT("engine")).Contains(TEXT("distributionMethod must be")));
			TestTrue(TEXT("invented"),
				ErrorFor(ListingId, TEXT("unreal-engine"), RunningVersion, TEXT("plugin")).Contains(TEXT("distributionMethod must be")));
		});

		It("rejects a file id that was not copied unchanged", [this, ErrorFor, ListingId]()
		{
			TestTrue(TEXT("names the argument"),
				ErrorFor(ListingId, TEXT("glb"), FString(), FString(), TEXT("../x")).Contains(TEXT("fileId must be")));
		});

		It("rejects a file id for the Unreal format, which never offers a choice", [this, ErrorFor, ListingId, RunningVersion]()
		{
			// The id is well formed, so only the format makes it wrong. Ignoring it would report a
			// started install of something other than the file the user picked.
			TestTrue(TEXT("names the argument"),
				ErrorFor(ListingId, TEXT("unreal-engine"), RunningVersion, TEXT("asset_pack"), TEXT("3b1f0c9e2a8d4f6b9c7e1a2b3c4d5e6f"))
					.Contains(TEXT("fileId does not apply to unreal-engine")));
		});
	});

	Describe("Format filter", [this]()
	{
		It("asks for every format install_fab_listing installs when none is named", [this]()
		{
			TArray<FString> Formats;
			TestTrue(TEXT("accepted"), FabToolsetJson::ResolveAssetFormatFilter(FString(), Formats));
			TestEqual(TEXT("installable formats"), Formats, FabToolsetJson::GetInstallableFormats());

			TestTrue(TEXT("only separators"), FabToolsetJson::ResolveAssetFormatFilter(TEXT(" , ,"), Formats));
			TestEqual(TEXT("installable formats again"), Formats, FabToolsetJson::GetInstallableFormats());
		});

		It("advertises the installable formats as search_fab_listings' AssetFormats default", [this]()
		{
			const UFunction* const Function = UFabToolset::StaticClass()->FindFunctionByName(
				GET_FUNCTION_NAME_CHECKED(UFabToolset, SearchFabListings));
			if (!TestNotNull(TEXT("SearchFabListings"), Function))
			{
				return;
			}

			TestEqual(TEXT("default"), Function->GetMetaData(TEXT("CPP_Default_AssetFormats")),
				FString::Join(FabToolsetJson::GetInstallableFormats(), TEXT(",")));
		});

		It("takes several formats, and adds converted-files once for glb and gltf", [this]()
		{
			TArray<FString> Formats;
			TestTrue(TEXT("accepted"), FabToolsetJson::ResolveAssetFormatFilter(TEXT("glb, FBX ,gltf,glb"), Formats));
			TestEqual(TEXT("formats"), Formats, TArray<FString>{TEXT("glb"), TEXT("converted-files"), TEXT("fbx"), TEXT("gltf")});
		});

		It("rejects the whole filter when one format is unknown", [this]()
		{
			// Fab ignores a code it does not know, so passing the rest would widen the search unseen.
			TArray<FString> Formats;
			TestFalse(TEXT("rejected"), FabToolsetJson::ResolveAssetFormatFilter(TEXT("unity,blend"), Formats));
			TestTrue(TEXT("nothing to search"), Formats.IsEmpty());
		});
	});

	Describe("Format routing", [this]()
	{
		It("installs the formats FabAssetInstaller has a workflow for", [this]()
		{
			for (const TCHAR* Format : { TEXT("unreal-engine"), TEXT("glb"), TEXT("gltf"), TEXT("fbx"), TEXT("converted-files"), TEXT("metahuman") })
			{
				TestTrue(Format, FabToolsetJson::IsInstallableFormat(Format));
			}

			TestFalse(TEXT("unity"), FabToolsetJson::IsInstallableFormat(TEXT("unity")));
			TestFalse(TEXT("usd"), FabToolsetJson::IsInstallableFormat(TEXT("usd")));
			TestFalse(TEXT("uefn"), FabToolsetJson::IsInstallableFormat(TEXT("uefn")));
		});

		It("routes Interchange files by their extension, including archives", [this]()
		{
			TestEqual(TEXT("glb"), FabToolsetJson::GetImportAssetType(TEXT("glb"), TEXT("Rock.glb")), TEXT("glb"));
			TestEqual(TEXT("upper case"), FabToolsetJson::GetImportAssetType(TEXT("fbx"), TEXT("Rock.FBX")), TEXT("fbx"));
			TestEqual(TEXT("archive keeps its format"), FabToolsetJson::GetImportAssetType(TEXT("fbx"), TEXT("Rock.zip")), TEXT("fbx"));
			TestTrue(TEXT("rar is not taken"), FabToolsetJson::GetImportAssetType(TEXT("gltf"), TEXT("Rock.rar")).IsEmpty());
		});

		It("routes each converted file by what it is, and leaves out what the editor cannot read", [this]()
		{
			// converted-files has no workflow of its own; its files are whatever Fab converted to.
			TestEqual(TEXT("glb"), FabToolsetJson::GetImportAssetType(TEXT("converted-files"), TEXT("x.glb")), TEXT("glb"));
			TestEqual(TEXT("archive"), FabToolsetJson::GetImportAssetType(TEXT("converted-files"), TEXT("x.zip")), TEXT("gltf"));
			TestTrue(TEXT("usdz"), FabToolsetJson::GetImportAssetType(TEXT("converted-files"), TEXT("x.usdz")).IsEmpty());
			TestTrue(TEXT("obj"), FabToolsetJson::GetImportAssetType(TEXT("converted-files"), TEXT("x.obj")).IsEmpty());
		});

		It("routes a MetaHuman file to the MetaHuman import", [this]()
		{
			TestEqual(TEXT("metahuman"), FabToolsetJson::GetImportAssetType(TEXT("metahuman"), TEXT("Groom.mhpkg")), TEXT("metahuman"));
		});

		It("routes nothing for the Unreal format, which installs from a manifest", [this]()
		{
			TestTrue(TEXT("unreal"), FabToolsetJson::GetImportAssetType(TEXT("unreal-engine"), TEXT("Pack.manifest")).IsEmpty());
		});
	});

	Describe("Installability", [this]()
	{
		It("offers the Unreal format with the newest build the running engine can load", [this]()
		{
			const FabToolsetJson::FInstallability Latest =
				FabToolsetJson::GetInstallability(MakeInstallableOwned(), MakeEngine(6, 0));
			if (!TestEqual(TEXT("one option"), Latest.Options.Num(), 1))
			{
				return;
			}

			TestEqual(TEXT("format"), Latest.Options[0].AssetFormat, TEXT("unreal-engine"));
			TestEqual(TEXT("newest build"), Latest.Options[0].EngineVersion, TEXT("UE_5.6"));
			TestEqual(TEXT("method"), Latest.Options[0].DistributionMethod, TEXT("asset_pack"));

			// An editor between the two builds takes the one it can load, not the newest.
			const FabToolsetJson::FInstallability Between =
				FabToolsetJson::GetInstallability(MakeInstallableOwned(), MakeEngine(5, 5));
			if (TestEqual(TEXT("one option"), Between.Options.Num(), 1))
			{
				TestEqual(TEXT("the build this editor can load"), Between.Options[0].EngineVersion, TEXT("UE_5.5"));
			}
		});

		It("offers every installable format, and only those", [this]()
		{
			FFabOwnedListing Owned = MakeInstallableOwned();

			FFabCatalogAssetFormat Gltf;
			Gltf.Code = TEXT("gltf");
			Owned.AssetFormats.Add(Gltf);

			FFabCatalogAssetFormat MetaHuman;
			MetaHuman.Code = TEXT("metahuman");
			MetaHuman.EngineVersions = {TEXT("UE_5.6")};
			Owned.AssetFormats.Add(MetaHuman);

			FFabCatalogAssetFormat Unity;
			Unity.Code = TEXT("unity");
			Owned.AssetFormats.Add(Unity);

			const FabToolsetJson::FInstallability Result = FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0));
			if (!TestEqual(TEXT("three options"), Result.Options.Num(), 3))
			{
				return;
			}

			TestEqual(TEXT("gltf"), Result.Options[1].AssetFormat, TEXT("gltf"));
			TestTrue(TEXT("gltf needs no version"), Result.Options[1].EngineVersion.IsEmpty());
			TestTrue(TEXT("gltf needs no method"), Result.Options[1].DistributionMethod.IsEmpty());
			TestEqual(TEXT("metahuman"), Result.Options[2].AssetFormat, TEXT("metahuman"));
			TestEqual(TEXT("metahuman build"), Result.Options[2].EngineVersion, TEXT("UE_5.6"));
		});

		It("offers a Megascans listing gltf in place of the other Interchange formats", [this]()
		{
			// Only gltf reaches the Megascans import, which builds the materials. fbx imports the mesh
			// with untextured ones.
			FFabCatalogAssetFormat Fbx;
			Fbx.Code = TEXT("fbx");

			FFabCatalogAssetFormat Gltf;
			Gltf.Code = TEXT("gltf");

			FFabOwnedListing Owned = MakeUnityOnlyOwned();
			Owned.AssetFormats = {Fbx, Gltf};
			Owned.bIsQuixel = true;

			const FabToolsetJson::FInstallability Megascans = FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0));
			if (TestEqual(TEXT("one option"), Megascans.Options.Num(), 1))
			{
				TestEqual(TEXT("gltf"), Megascans.Options[0].AssetFormat, TEXT("gltf"));
			}

			// With no gltf there is nothing better to offer, so fbx stays.
			Owned.AssetFormats = {Fbx};
			TestEqual(TEXT("fbx kept without gltf"), FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0)).Options.Num(), 1);

			// Nor when gltf is listed but not offered, here for an engine newer than the editor.
			FFabCatalogAssetFormat SkippedGltf = Gltf;
			SkippedGltf.EngineVersions = {TEXT("UE_9.0")};
			Owned.AssetFormats = {Fbx, SkippedGltf};
			const FabToolsetJson::FInstallability Skipped = FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0));
			if (TestEqual(TEXT("fbx kept when gltf is skipped"), Skipped.Options.Num(), 1))
			{
				TestEqual(TEXT("fbx"), Skipped.Options[0].AssetFormat, TEXT("fbx"));
			}

			Owned.AssetFormats = {Fbx, Gltf};
			Owned.bIsQuixel = false;
			TestEqual(TEXT("another seller keeps both"), FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0)).Options.Num(), 2);
		});

		It("offers MetaHuman without a version when Fab lists none", [this]()
		{
			FFabCatalogAssetFormat MetaHuman;
			MetaHuman.Code = TEXT("metahuman");

			FFabOwnedListing Owned = MakeUnityOnlyOwned();
			Owned.AssetFormats = {MetaHuman};

			const FabToolsetJson::FInstallability Result = FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0));
			if (TestEqual(TEXT("one option"), Result.Options.Num(), 1))
			{
				TestTrue(TEXT("no version"), Result.Options[0].EngineVersion.IsEmpty());
			}
		});

		It("still offers the other formats when every Unreal build is for a newer engine", [this]()
		{
			FFabOwnedListing Owned = MakeInstallableOwned();

			FFabCatalogAssetFormat Glb;
			Glb.Code = TEXT("glb");
			Owned.AssetFormats.Add(Glb);

			const FabToolsetJson::FInstallability Result = FabToolsetJson::GetInstallability(Owned, MakeEngine(5, 4));
			if (TestEqual(TEXT("one option"), Result.Options.Num(), 1))
			{
				TestEqual(TEXT("glb only"), Result.Options[0].AssetFormat, TEXT("glb"));
			}
		});

		It("offers a code plugin only with a build for the running engine", [this]()
		{
			// Compiled modules built for 5.6 do not load in 5.7, unlike content.
			const FabToolsetJson::FInstallability Newer =
				FabToolsetJson::GetInstallability(MakeOwnedWithDistributionMethod(TEXT("code_plugin")), MakeEngine(5, 7));
			TestFalse(TEXT("not installable on a newer engine"), Newer.IsInstallable());
			TestTrue(TEXT("says why"), Newer.Reason.Contains(TEXT("no build for this editor")));

			const FabToolsetJson::FInstallability Exact =
				FabToolsetJson::GetInstallability(MakeOwnedWithDistributionMethod(TEXT("code_plugin")), MakeEngine(5, 6));
			if (TestEqual(TEXT("one option"), Exact.Options.Num(), 1))
			{
				TestEqual(TEXT("the matching build"), Exact.Options[0].EngineVersion, TEXT("UE_5.6"));
			}
		});

		It("gives the Unreal reason when that was the only format", [this]()
		{
			const FabToolsetJson::FInstallability Newer =
				FabToolsetJson::GetInstallability(MakeInstallableOwned(), MakeEngine(5, 4));
			TestFalse(TEXT("not installable"), Newer.IsInstallable());
			TestTrue(TEXT("says why"), Newer.Reason.Contains(TEXT("newer")));

			const FabToolsetJson::FInstallability Engine =
				FabToolsetJson::GetInstallability(MakeOwnedWithDistributionMethod(TEXT("engine")), MakeEngine(6, 0));
			TestTrue(TEXT("engine installation"), Engine.Reason.Contains(TEXT("installation")));

			const FabToolsetJson::FInstallability Project =
				FabToolsetJson::GetInstallability(MakeOwnedWithDistributionMethod(TEXT("complete_project")), MakeEngine(6, 0));
			TestFalse(TEXT("complete project not installable"), Project.IsInstallable());
			TestTrue(TEXT("complete project"), Project.Reason.Contains(TEXT("complete project")));
		});

		It("says no version is readable rather than calling every build newer", [this]()
		{
			// The selection skips spellings it cannot read as well as builds that are too new. For a
			// list it cannot read at all, "every build is newer" would be the opposite of the truth.
			FFabOwnedListing Unreal = MakeInstallableOwned();
			Unreal.AssetFormats[0].EngineVersions = {TEXT("UE_5.0EA")};

			const FabToolsetJson::FInstallability UnrealResult = FabToolsetJson::GetInstallability(Unreal, MakeEngine(6, 0));
			TestFalse(TEXT("not installable"), UnrealResult.IsInstallable());
			TestTrue(TEXT("says none is readable"), UnrealResult.Reason.Contains(TEXT("no engine version this editor can read")));
			TestFalse(TEXT("does not say newer"), UnrealResult.Reason.Contains(TEXT("newer")));

			// MetaHuman can be requested without a version, so an unreadable list rules nothing out
			// and the format is offered the way it is when Fab lists none.
			FFabCatalogAssetFormat MetaHuman;
			MetaHuman.Code = TEXT("metahuman");
			MetaHuman.EngineVersions = {TEXT("UE_5.0EA")};

			FFabOwnedListing MetaHumanOwned = MakeUnityOnlyOwned();
			MetaHumanOwned.AssetFormats = {MetaHuman};

			const FabToolsetJson::FInstallability MetaHumanResult = FabToolsetJson::GetInstallability(MetaHumanOwned, MakeEngine(6, 0));
			if (TestEqual(TEXT("one option"), MetaHumanResult.Options.Num(), 1))
			{
				TestTrue(TEXT("no version"), MetaHumanResult.Options[0].EngineVersion.IsEmpty());
			}
		});

		It("gives the MetaHuman reason when that was the only installable format", [this]()
		{
			// Skipped for its engine just as the Unreal format can be. Saying the listing has none of
			// the installable formats would send the user looking for a format it does have.
			FFabCatalogAssetFormat MetaHuman;
			MetaHuman.Code = TEXT("metahuman");
			MetaHuman.EngineVersions = {TEXT("UE_5.7")};

			FFabOwnedListing Owned = MakeUnityOnlyOwned();
			Owned.AssetFormats.Add(MetaHuman);

			const FabToolsetJson::FInstallability Result = FabToolsetJson::GetInstallability(Owned, MakeEngine(5, 6));
			TestFalse(TEXT("not installable"), Result.IsInstallable());
			TestTrue(TEXT("names MetaHuman"), Result.Reason.Contains(TEXT("MetaHuman")));
			TestTrue(TEXT("says why"), Result.Reason.Contains(TEXT("newer")));

			// Listed first on purpose: the Unreal format's reason is kept whichever order they arrive in.
			FFabOwnedListing Both = MakeInstallableOwned();
			Both.AssetFormats.Insert(MetaHuman, 0);

			const FabToolsetJson::FInstallability BothResult = FabToolsetJson::GetInstallability(Both, MakeEngine(5, 4));
			TestTrue(TEXT("unreal reason kept"), BothResult.Reason.Contains(TEXT("Unreal Engine")));
		});

		It("gives a reason when none of the formats installs", [this]()
		{
			const FabToolsetJson::FInstallability Result =
				FabToolsetJson::GetInstallability(MakeUnityOnlyOwned(), MakeEngine(6, 0));
			TestFalse(TEXT("not installable"), Result.IsInstallable());
			TestTrue(TEXT("names the formats that do"), Result.Reason.Contains(TEXT("metahuman")));
		});

		It("says a listing is no longer live rather than blaming its formats", [this]()
		{
			// Live responses carry exactly this: an owned entry whose listing is withdrawn, with no
			// formats and no thumbnails.
			FFabOwnedListing Owned = MakeUnityOnlyOwned();
			Owned.AssetFormats.Reset();
			Owned.bIsActiveInLive = false;

			const FabToolsetJson::FInstallability Result = FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0));
			TestTrue(TEXT("says why"), Result.Reason.Contains(TEXT("no longer live")));
		});

		It("gives a reason when Fab offers no download", [this]()
		{
			FFabOwnedListing Owned = MakeInstallableOwned();
			Owned.bCanRequestDownloadUrl = false;

			const FabToolsetJson::FInstallability Result = FabToolsetJson::GetInstallability(Owned, MakeEngine(6, 0));
			TestFalse(TEXT("not installable"), Result.IsInstallable());
			TestTrue(TEXT("says why"), Result.Reason.Contains(TEXT("download")));
			// Fab also reports this for a while after the item is added to the library.
			TestTrue(TEXT("says it may still be syncing"), Result.Reason.Contains(TEXT("syncing")));
		});
	});

	Describe("Library results", [this]()
	{
		It("carries the seller id and license slugs the library filters take", [this]()
		{
			FFabOwnedListing Owned = MakeInstallableOwned();
			Owned.SellerId = TEXT("s1");
			Owned.LicenseSlugs = {TEXT("professional")};

			FFabOwnedListingPage Page;
			Page.Listings.Add(Owned);
			Page.Listings.Add(MakeUnityOnlyOwned());

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeOwnedListingPage(FString(), Page, MakeEngine(6, 0)));
			if (!Root)
			{
				AddError(TEXT("The serialized page was not readable JSON."));
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>& Results = Root->GetArrayField(TEXT("results"));
			if (!TestEqual(TEXT("two results"), Results.Num(), 2))
			{
				return;
			}

			const TSharedPtr<FJsonObject> WithBoth = Results[0]->AsObject();
			TestEqual(TEXT("sellerId"), WithBoth->GetStringField(TEXT("sellerId")), TEXT("s1"));
			const TArray<TSharedPtr<FJsonValue>>& Licenses = WithBoth->GetArrayField(TEXT("licenses"));
			TestTrue(TEXT("licenses"), Licenses.Num() == 1 && Licenses[0]->AsString() == TEXT("professional"));

			// Absent rather than empty, so that neither reads as a value to filter on.
			const TSharedPtr<FJsonObject> WithNeither = Results[1]->AsObject();
			TestFalse(TEXT("no sellerId"), WithNeither->HasField(TEXT("sellerId")));
			TestFalse(TEXT("no licenses"), WithNeither->HasField(TEXT("licenses")));
		});

		It("carries each option's arguments beside the listing id and title", [this]()
		{
			// The model cannot construct or guess these, so a result that drops one strands the
			// asset: there is no other way back to it.
			FFabOwnedListingPage Page;
			Page.Listings.Add(MakeInstallableOwned());

			const TSharedPtr<FJsonObject> Result =
				FirstResultOf(FabToolsetJson::SerializeOwnedListingPage(TEXT("maple"), Page, MakeEngine(6, 0)));
			if (!Result)
			{
				return;
			}

			TestEqual(TEXT("listingId"), Result->GetStringField(TEXT("listingId")), TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"));
			TestEqual(TEXT("title"), Result->GetStringField(TEXT("title")), TEXT("Norway Maple"));
			TestTrue(TEXT("installable"), Result->GetBoolField(TEXT("installable")));
			TestTrue(TEXT("owned"), Result->GetBoolField(TEXT("owned")));

			const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
			if (!Result->TryGetArrayField(TEXT("installOptions"), Options))
			{
				AddError(TEXT("installOptions missing."));
				return;
			}

			// TestEqual has already reported a wrong count, so the array is not called missing too.
			if (!TestEqual(TEXT("one option"), Options->Num(), 1))
			{
				return;
			}

			const TSharedPtr<FJsonObject> Option = (*Options)[0]->AsObject();
			TestEqual(TEXT("assetFormat"), Option->GetStringField(TEXT("assetFormat")), TEXT("unreal-engine"));
			TestEqual(TEXT("engineVersion"), Option->GetStringField(TEXT("engineVersion")), TEXT("UE_5.6"));
			TestEqual(TEXT("distributionMethod"), Option->GetStringField(TEXT("distributionMethod")), TEXT("asset_pack"));
			TestFalse(TEXT("no reason beside options"), Result->HasField(TEXT("notInstallableReason")));
		});

		It("leaves out the fields a format does not take", [this]()
		{
			// An empty engineVersion on a glb option would be passed straight back.
			FFabCatalogAssetFormat Glb;
			Glb.Code = TEXT("glb");

			FFabOwnedListing Owned = MakeUnityOnlyOwned();
			Owned.AssetFormats = {Glb};

			FFabOwnedListingPage Page;
			Page.Listings.Add(Owned);

			const TSharedPtr<FJsonObject> Result =
				FirstResultOf(FabToolsetJson::SerializeOwnedListingPage(FString(), Page, MakeEngine(6, 0)));
			if (!Result)
			{
				// FirstResultOf has already reported why.
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
			if (!Result->TryGetArrayField(TEXT("installOptions"), Options) || Options->IsEmpty())
			{
				AddError(TEXT("installOptions missing."));
				return;
			}

			const TSharedPtr<FJsonObject> Option = (*Options)[0]->AsObject();
			TestFalse(TEXT("no engineVersion"), Option->HasField(TEXT("engineVersion")));
			TestFalse(TEXT("no distributionMethod"), Option->HasField(TEXT("distributionMethod")));
		});

		It("gives a reason and no options when a result does not install", [this]()
		{
			FFabOwnedListingPage Page;
			Page.Listings.Add(MakeUnityOnlyOwned());

			const TSharedPtr<FJsonObject> Result =
				FirstResultOf(FabToolsetJson::SerializeOwnedListingPage(FString(), Page, MakeEngine(6, 0)));
			if (!Result)
			{
				return;
			}

			TestFalse(TEXT("not installable"), Result->GetBoolField(TEXT("installable")));
			TestFalse(TEXT("reason given"), Result->GetStringField(TEXT("notInstallableReason")).IsEmpty());
			TestFalse(TEXT("no installOptions"), Result->HasField(TEXT("installOptions")));
		});

		It("carries no total, and routes the caller to install", [this]()
		{
			// The endpoint reports no count, so any number in the payload would be one a caller
			// could repeat to the user as the size of their library.
			FFabOwnedListingPage Page;
			Page.Listings.Add(MakeInstallableOwned());
			Page.Listings.Add(MakeUnityOnlyOwned());

			const TSharedPtr<FJsonObject> Root =
				ParseObject(FabToolsetJson::SerializeOwnedListingPage(TEXT("maple"), Page, MakeEngine(6, 0)));
			if (!Root)
			{
				AddError(TEXT("The serialized page was not readable JSON."));
				return;
			}

			TestEqual(TEXT("query and results only"), Root->Values.Num(), 2);
			TestEqual(TEXT("results"), Root->GetArrayField(TEXT("results")).Num(), 2);
		});
	});

	Describe("Catalog results", [this]()
	{
		It("carries the arguments to install each format this editor can install", [this]()
		{
			// A free listing installs straight from this result, so the options carry everything
			// install_fab_listing takes, as a library result's do.
			FFabCatalogAssetFormat Unreal;
			Unreal.Code = TEXT("unreal-engine");
			Unreal.EngineVersions = {TEXT("UE_5.6")};
			Unreal.DistributionMethod = TEXT("asset_pack");

			FFabCatalogAssetFormat Unity;
			Unity.Code = TEXT("unity");

			FFabCatalogAssetFormat Fbx;
			Fbx.Code = TEXT("fbx");

			FFabCatalogListing Listing;
			Listing.Uid = TEXT("9d3f2a1b-4c5e-4f70-8a1b-2c3d4e5f6a7b");
			Listing.Title = TEXT("Medieval Village Pack");
			Listing.AssetFormats = {Unreal, Unity, Fbx};

			FFabCatalogPage Page;
			Page.Listings.Add(Listing);

			const TSharedPtr<FJsonObject> Result =
				FirstResultOf(FabToolsetJson::SerializeCatalogPage(FString(), Page, MakeEngine(6, 0)));
			const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
			if (!Result || !Result->TryGetArrayField(TEXT("installOptions"), Options))
			{
				AddError(TEXT("installOptions missing."));
				return;
			}

			TMap<FString, TSharedPtr<FJsonObject>> OptionsByFormat;
			for (const TSharedPtr<FJsonValue>& Value : *Options)
			{
				const TSharedPtr<FJsonObject> Option = Value->AsObject();
				OptionsByFormat.Add(Option->GetStringField(TEXT("assetFormat")), Option);
			}

			TestEqual(TEXT("two of three"), OptionsByFormat.Num(), 2);
			TestTrue(TEXT("fbx"), OptionsByFormat.Contains(TEXT("fbx")));
			if (const TSharedPtr<FJsonObject>* UnrealOption = OptionsByFormat.Find(TEXT("unreal-engine")))
			{
				TestEqual(TEXT("engineVersion"), (*UnrealOption)->GetStringField(TEXT("engineVersion")), TEXT("UE_5.6"));
				TestEqual(TEXT("distributionMethod"), (*UnrealOption)->GetStringField(TEXT("distributionMethod")), TEXT("asset_pack"));
			}
			else
			{
				AddError(TEXT("No unreal-engine option."));
			}
		});

		It("states an empty list rather than leaving the field out", [this]()
		{
			// "None of these installs" is the answer a caller is looking for.
			FFabCatalogAssetFormat Unity;
			Unity.Code = TEXT("unity");

			FFabCatalogListing Listing;
			Listing.Uid = TEXT("77ee88ff-9900-4122-8334-455667788990");
			Listing.AssetFormats = {Unity};

			FFabCatalogPage Page;
			Page.Listings.Add(Listing);

			const TSharedPtr<FJsonObject> Result =
				FirstResultOf(FabToolsetJson::SerializeCatalogPage(FString(), Page, MakeEngine(6, 0)));
			const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
			TestTrue(TEXT("present"), Result && Result->TryGetArrayField(TEXT("installOptions"), Options));
			TestTrue(TEXT("empty"), Options && Options->IsEmpty());
		});

		It("lists each license by name and id, and nothing else", [this]()
		{
			FFabCatalogLicense License;
			License.Uid = TEXT("l1");
			License.Name = TEXT("CC-BY");

			FFabCatalogListing Listing;
			Listing.Uid = TEXT("a1");
			Listing.Licenses.Add(License);

			FFabCatalogPage Page;
			Page.Listings.Add(Listing);

			const TSharedPtr<FJsonObject> Result =
				FirstResultOf(FabToolsetJson::SerializeCatalogPage(FString(), Page, MakeEngine(6, 0)));
			const TArray<TSharedPtr<FJsonValue>>* Licenses = nullptr;
			if (!Result || !Result->TryGetArrayField(TEXT("licenses"), Licenses) || Licenses == nullptr)
			{
				AddError(TEXT("licenses missing."));
				return;
			}

			if (!TestEqual(TEXT("one license"), Licenses->Num(), 1))
			{
				return;
			}

			const TSharedPtr<FJsonObject> LicenseJson = (*Licenses)[0]->AsObject();
			TestEqual(TEXT("name"), LicenseJson->GetStringField(TEXT("name")), TEXT("CC-BY"));
			TestEqual(TEXT("id"), LicenseJson->GetStringField(TEXT("licenseId")), TEXT("l1"));
			TestEqual(TEXT("nothing else"), LicenseJson->Values.Num(), 2);
			TestFalse(TEXT("no price"), Result->HasField(TEXT("startingPrice")));
		});

		It("carries the seller id the seller filters take, and only when Fab sent one", [this]()
		{
			FFabCatalogListing WithSeller;
			WithSeller.Uid = TEXT("a1");
			WithSeller.SellerId = TEXT("s1");

			FFabCatalogListing WithoutSeller;
			WithoutSeller.Uid = TEXT("a2");

			FFabCatalogPage Page;
			Page.Listings = {WithSeller, WithoutSeller};

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeCatalogPage(FString(), Page, MakeEngine(6, 0)));
			if (!Root)
			{
				AddError(TEXT("The serialized page was not readable JSON."));
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>& Results = Root->GetArrayField(TEXT("results"));
			if (!TestEqual(TEXT("two results"), Results.Num(), 2))
			{
				return;
			}

			TestEqual(TEXT("sellerId"), Results[0]->AsObject()->GetStringField(TEXT("sellerId")), TEXT("s1"));
			// Absent rather than empty, so that it does not read as a value to filter on.
			TestFalse(TEXT("no sellerId"), Results[1]->AsObject()->HasField(TEXT("sellerId")));
		});

		It("carries the listing's fabUrl, and no link when Fab gave none", [this]()
		{
			FFabCatalogListing Linked;
			Linked.Uid = TEXT("a1");
			Linked.FabUrl = TEXT("https://www.fab.com/listings/a1");

			FFabCatalogListing Unlinked;
			Unlinked.Uid = TEXT("a2");

			FFabCatalogPage Page;
			Page.Listings = {Linked, Unlinked};

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeCatalogPage(FString(), Page, MakeEngine(6, 0)));
			if (!Root)
			{
				AddError(TEXT("The serialized page was not readable JSON."));
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>& Results = Root->GetArrayField(TEXT("results"));
			if (!TestEqual(TEXT("two results"), Results.Num(), 2))
			{
				return;
			}

			TestEqual(TEXT("linked"), Results[0]->AsObject()->GetStringField(TEXT("fabUrl")), TEXT("https://www.fab.com/listings/a1"));
			TestFalse(TEXT("unlinked"), Results[1]->AsObject()->HasField(TEXT("fabUrl")));
		});

		It("gives a clear thumbnail, and a mature listing only Fab's blurred copy", [this]()
		{
			// Fab lists the blurred 144px copy first, as it does for every image.
			const TArray<FFabCatalogThumbnail> Sizes = {
				{TEXT("https://media.example/blurred-144.jpg"), 144, 81},
				{TEXT("https://media.example/clear-160.jpg"), 160, 90}};

			FFabCatalogListing Normal;
			Normal.Uid = TEXT("a1");
			Normal.Thumbnails = Sizes;

			FFabCatalogListing Mature;
			Mature.Uid = TEXT("a2");
			Mature.bIsMature = true;
			Mature.Thumbnails = Sizes;

			FFabCatalogListing MatureWithoutBlurredCopy;
			MatureWithoutBlurredCopy.Uid = TEXT("a3");
			MatureWithoutBlurredCopy.bIsMature = true;
			MatureWithoutBlurredCopy.Thumbnails = {{TEXT("https://media.example/original.jpg"), 1920, 1080}};

			FFabCatalogPage Page;
			Page.Listings = {Normal, Mature, MatureWithoutBlurredCopy};

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeCatalogPage(FString(), Page, MakeEngine(6, 0)));
			if (!Root)
			{
				AddError(TEXT("The serialized page was not readable JSON."));
				return;
			}

			const TArray<TSharedPtr<FJsonValue>>& Results = Root->GetArrayField(TEXT("results"));
			if (!TestEqual(TEXT("three results"), Results.Num(), 3))
			{
				return;
			}

			TestEqual(TEXT("normal"), Results[0]->AsObject()->GetStringField(TEXT("thumbnailUrl")), TEXT("https://media.example/clear-160.jpg"));
			TestEqual(TEXT("mature"), Results[1]->AsObject()->GetStringField(TEXT("thumbnailUrl")), TEXT("https://media.example/blurred-144.jpg"));
			// No thumbnail rather than a clear image of 18+ content.
			TestFalse(TEXT("mature, no blurred copy"), Results[2]->AsObject()->HasField(TEXT("thumbnailUrl")));
		});
	});

	Describe("Install results", [this]()
	{
		It("reports a started download rather than a finished install", [this]()
		{
			// The workflow reports nothing back once the download is handed over. A status of
			// "installed" would be relayed to the user as fact minutes before it is true.
			const TSharedPtr<FJsonObject> Root = ParseObject(
				FabToolsetJson::SerializeInstallStarted(
					TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"), TEXT("unreal-engine"), TEXT("UE_5.6"), TEXT("Norway Maple"),
					FabToolsetJson::EFabInstallKind::Content));
			if (!Root)
			{
				AddError(TEXT("The install result was not readable JSON."));
				return;
			}

			TestEqual(TEXT("status"), Root->GetStringField(TEXT("status")), TEXT("handed-to-editor"));
			TestEqual(TEXT("listingId"), Root->GetStringField(TEXT("listingId")), TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"));
			TestEqual(TEXT("assetFormat"), Root->GetStringField(TEXT("assetFormat")), TEXT("unreal-engine"));
			TestEqual(TEXT("engineVersion"), Root->GetStringField(TEXT("engineVersion")), TEXT("UE_5.6"));
			TestEqual(TEXT("title"), Root->GetStringField(TEXT("title")), TEXT("Norway Maple"));
			TestEqual(TEXT("kind"), Root->GetStringField(TEXT("kind")), TEXT("content"));
			TestFalse(TEXT("no url field"), Root->HasField(TEXT("downloadUrl")));
		});

		It("omits the engine version for a format that has none", [this]()
		{
			const TSharedPtr<FJsonObject> Root = ParseObject(
				FabToolsetJson::SerializeInstallStarted(
					TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"), TEXT("glb"), FString(), TEXT("Norway Maple"),
					FabToolsetJson::EFabInstallKind::Content));
			if (!Root)
			{
				AddError(TEXT("The install result was not readable JSON."));
				return;
			}

			TestEqual(TEXT("assetFormat"), Root->GetStringField(TEXT("assetFormat")), TEXT("glb"));
			TestFalse(TEXT("no engineVersion"), Root->HasField(TEXT("engineVersion")));
		});

		It("says a plugin install needs a restart", [this]()
		{
			// A plugin download finishes and then stops. Reported the same way as content, the
			// caller would tell the user to wait for something that never arrives.
			const TSharedPtr<FJsonObject> Root = ParseObject(
				FabToolsetJson::SerializeInstallStarted(
					TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"), TEXT("unreal-engine"), TEXT("UE_5.6"), TEXT("Voxel Plugin"),
					FabToolsetJson::EFabInstallKind::Plugin));
			if (!Root)
			{
				AddError(TEXT("The install result was not readable JSON."));
				return;
			}

			TestEqual(TEXT("kind"), Root->GetStringField(TEXT("kind")), TEXT("plugin"));
			TestTrue(TEXT("message names the restart"),
				Root->GetStringField(TEXT("message")).Contains(TEXT("restart")));
			TestTrue(TEXT("message says it is not usable yet"),
				Root->GetStringField(TEXT("message")).Contains(TEXT("not usable yet")));
		});

		It("distinguishes an install that was already running", [this]()
		{
			// InstallAsset drops a duplicate with only a log line, so this case has to be visible
			// in the result. "The download has started" would describe a call that did nothing.
			const TSharedPtr<FJsonObject> Root = ParseObject(
				FabToolsetJson::SerializeInstallAlreadyRunning(
					TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"), TEXT("gltf"), TEXT("Norway Maple")));
			if (!Root)
			{
				AddError(TEXT("The install result was not readable JSON."));
				return;
			}

			TestEqual(TEXT("status"), Root->GetStringField(TEXT("status")), TEXT("already-in-progress"));
			TestEqual(TEXT("assetFormat"), Root->GetStringField(TEXT("assetFormat")), TEXT("gltf"));
			TestTrue(TEXT("message says nothing was started"),
				Root->GetStringField(TEXT("message")).Contains(TEXT("Nothing new was started")));
		});

		It("hands a choice of files back without starting anything", [this]()
		{
			FFabResolvedDownload Low;
			Low.Kind = EFabDownloadKind::File;
			Low.ArtifactId = TEXT("3b1f0c9e2a8d4f6b9c7e1a2b3c4d5e6f");
			Low.FileName = TEXT("Rock_Low.glb");
			Low.DownloadUrl = TEXT("https://cdn.example/files/Rock_Low.glb?sig=1");

			FFabResolvedDownload High = Low;
			High.ArtifactId = TEXT("9a7e5d3c1b0f4e2d8c6a4b2e0f1d3c5a");
			High.FileName = TEXT("Rock_High.glb");
			High.DownloadUrl = TEXT("https://cdn.example/files/Rock_High.glb?sig=2");

			const FString Serialized = FabToolsetJson::SerializeChooseFile(
				TEXT("ac91908b-5c8b-4073-b4e0-d60c18798125"), TEXT("glb"), TEXT("Rock"), {Low, High});
			const TSharedPtr<FJsonObject> Root = ParseObject(Serialized);
			if (!Root)
			{
				AddError(TEXT("The choose-file result was not readable JSON."));
				return;
			}

			TestEqual(TEXT("status"), Root->GetStringField(TEXT("status")), TEXT("choose-file"));
			TestTrue(TEXT("message names the argument to pass back"),
				Root->GetStringField(TEXT("message")).Contains(TEXT("fileId")));

			const TArray<TSharedPtr<FJsonValue>>& Files = Root->GetArrayField(TEXT("files"));
			if (TestEqual(TEXT("both files"), Files.Num(), 2))
			{
				TestEqual(TEXT("fileId"), Files[1]->AsObject()->GetStringField(TEXT("fileId")), TEXT("9a7e5d3c1b0f4e2d8c6a4b2e0f1d3c5a"));
				TestEqual(TEXT("fileName"), Files[1]->AsObject()->GetStringField(TEXT("fileName")), TEXT("Rock_High.glb"));
			}

			// The urls are signed and expire in minutes; in a tool result they would outlive their use.
			TestFalse(TEXT("no signed url anywhere"), Serialized.Contains(TEXT("sig=")));
		});

		It("refuses a choice of files whose ids cannot be passed back", [this]()
		{
			// The choice is answered with a fileId. A file without one, with one install_fab_listing
			// rejects, or with the same one as another leaves the caller no answer that works.
			FFabResolvedDownload Low;
			Low.Kind = EFabDownloadKind::File;
			Low.ArtifactId = TEXT("3b1f0c9e2a8d4f6b9c7e1a2b3c4d5e6f");
			Low.FileName = TEXT("Rock_Low.glb");

			FFabResolvedDownload High = Low;
			High.ArtifactId = TEXT("9a7e5d3c1b0f4e2d8c6a4b2e0f1d3c5a");
			High.FileName = TEXT("Rock_High.glb");

			TestTrue(TEXT("distinct ids"), FabToolsetJson::HasDistinctFileIds({Low, High}));

			FFabResolvedDownload Unnamed = High;
			Unnamed.ArtifactId.Reset();
			TestFalse(TEXT("missing id"), FabToolsetJson::HasDistinctFileIds({Low, Unnamed}));

			FFabResolvedDownload Unsafe = High;
			Unsafe.ArtifactId = TEXT("files/high");
			TestFalse(TEXT("unsafe id"), FabToolsetJson::HasDistinctFileIds({Low, Unsafe}));

			// install_fab_listing matches a fileId without case, so these two are the same answer.
			FFabResolvedDownload Repeated = High;
			Repeated.ArtifactId = Low.ArtifactId.ToUpper();
			TestFalse(TEXT("same id in another case"), FabToolsetJson::HasDistinctFileIds({Low, Repeated}));
		});
	});

	Describe("Listing detail", [this]()
	{
		It("keeps a surrogate pair whole where a description is cut without a space", [this]()
		{
			// Text with no space near the limit keeps the hard cut, and the first half of a pair alone
			// is not a character. The limit is read back from a description that has to be cut rather
			// than repeated here.
			FFabListingDetail Probe;
			Probe.Uid = TEXT("9d3f2a1b-4c5e-4f70-8a1b-2c3d4e5f6a7b");
			Probe.Description = FString::ChrN(4000, TEXT('a'));
			const TSharedPtr<FJsonObject> ProbeRoot = ParseObject(FabToolsetJson::SerializeListingDetail(Probe));
			if (!ProbeRoot)
			{
				AddError(TEXT("The listing detail was not readable JSON."));
				return;
			}
			const int32 Limit = ProbeRoot->GetStringField(TEXT("description")).Len();

			FString Pair;
			Pair.AppendChar(static_cast<TCHAR>(0xD83D));
			Pair.AppendChar(static_cast<TCHAR>(0xDE00));

			FFabListingDetail Detail = Probe;
			Detail.Description = FString::ChrN(Limit - 1, TEXT('a')) + Pair + FString::ChrN(100, TEXT('a'));

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeListingDetail(Detail));
			if (!Root)
			{
				AddError(TEXT("The listing detail was not readable JSON."));
				return;
			}

			TestEqual(TEXT("pair dropped when only half fits"),
				Root->GetStringField(TEXT("description")), FString::ChrN(Limit - 1, TEXT('a')));
			TestTrue(TEXT("marked as cut"), Root->GetBoolField(TEXT("descriptionTruncated")));
		});

		It("prices each license on its own, and only a paid one Fab priced in a named currency", [this]()
		{
			FFabLicensePrice SalePrice;
			SalePrice.CurrencyCode = TEXT("EUR");
			SalePrice.Price = 11.35;
			SalePrice.DiscountedPrice = 9.08;
			SalePrice.DiscountPercentage = 20;
			SalePrice.EffectiveDiscountPercentage = 13;
			SalePrice.LowestPriorPrice = 10.5;
			SalePrice.DiscountEndDate = TEXT("2026-11-03T00:00:00Z");

			FFabLicensePrice ListPrice;
			ListPrice.CurrencyCode = TEXT("EUR");
			ListPrice.Price = 53.44;
			ListPrice.DiscountedPrice = 53.44;

			FFabLicensePrice ZeroPrice;
			ZeroPrice.CurrencyCode = TEXT("EUR");

			FFabLicensePrice NoCurrency = ListPrice;
			NoCurrency.CurrencyCode.Reset();

			FFabListingDetail Detail;
			Detail.Uid = TEXT("9d3f2a1b-4c5e-4f70-8a1b-2c3d4e5f6a7b");
			Detail.Licenses.SetNum(5);
			Detail.Licenses[0].Price = SalePrice;
			Detail.Licenses[1].Price = ListPrice;
			Detail.Licenses[2].bIsFree = true;
			Detail.Licenses[2].Price = ZeroPrice;
			Detail.Licenses[4].Price = NoCurrency;

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeListingDetail(Detail));
			const TArray<TSharedPtr<FJsonValue>>* Licenses = nullptr;
			if (!Root || !Root->TryGetArrayField(TEXT("licenses"), Licenses) || Licenses == nullptr)
			{
				AddError(TEXT("licenses missing."));
				return;
			}

			if (!TestEqual(TEXT("five licenses"), Licenses->Num(), 5))
			{
				return;
			}

			const TSharedPtr<FJsonObject> OnSale = (*Licenses)[0]->AsObject();
			TestFalse(TEXT("on sale: not free"), OnSale->GetBoolField(TEXT("free")));
			TestEqual(TEXT("on sale: price"), OnSale->GetNumberField(TEXT("price")), 11.35);
			TestEqual(TEXT("on sale: currency"), OnSale->GetStringField(TEXT("priceCurrency")), TEXT("EUR"));
			TestEqual(TEXT("on sale: discounted"), OnSale->GetNumberField(TEXT("discountedPrice")), 9.08);
			TestEqual(TEXT("on sale: discount"), OnSale->GetNumberField(TEXT("discountPercentage")), 20.0);
			TestEqual(TEXT("on sale: effective"), OnSale->GetNumberField(TEXT("effectiveDiscountPercentage")), 13.0);
			TestEqual(TEXT("on sale: lowest prior"), OnSale->GetNumberField(TEXT("lowestPriorPrice")), 10.5);
			TestEqual(TEXT("on sale: ends"), OnSale->GetStringField(TEXT("discountEndDate")), TEXT("2026-11-03T00:00:00Z"));

			const TSharedPtr<FJsonObject> FullPrice = (*Licenses)[1]->AsObject();
			TestEqual(TEXT("full price: price"), FullPrice->GetNumberField(TEXT("price")), 53.44);
			TestFalse(TEXT("full price: no sale"), FullPrice->HasField(TEXT("discountedPrice")));
			TestFalse(TEXT("full price: no discount"), FullPrice->HasField(TEXT("discountPercentage")));
			TestFalse(TEXT("full price: no end"), FullPrice->HasField(TEXT("discountEndDate")));

			const TSharedPtr<FJsonObject> Free = (*Licenses)[2]->AsObject();
			TestTrue(TEXT("free"), Free->GetBoolField(TEXT("free")));
			TestFalse(TEXT("free: no zero price"), Free->HasField(TEXT("price")));

			const TSharedPtr<FJsonObject> Unpriced = (*Licenses)[3]->AsObject();
			TestFalse(TEXT("unpriced: not free"), Unpriced->GetBoolField(TEXT("free")));
			TestFalse(TEXT("unpriced: no price"), Unpriced->HasField(TEXT("price")));

			TestFalse(TEXT("no currency: no price"), (*Licenses)[4]->AsObject()->HasField(TEXT("price")));
			TestFalse(TEXT("no listing price"), Root->HasField(TEXT("startingPrice")));
		});

		It("gives the listing's fabUrl", [this]()
		{
			FFabListingDetail Detail;
			Detail.Uid = TEXT("9d3f2a1b-4c5e-4f70-8a1b-2c3d4e5f6a7b");
			Detail.FabUrl = TEXT("https://www.fab.com/listings/9d3f2a1b-4c5e-4f70-8a1b-2c3d4e5f6a7b");

			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeListingDetail(Detail));
			TestTrue(TEXT("fabUrl"), Root.IsValid()
				&& Root->GetStringField(TEXT("fabUrl")) == TEXT("https://www.fab.com/listings/9d3f2a1b-4c5e-4f70-8a1b-2c3d4e5f6a7b"));
		});

		It("states a limited-time free offer and when it ends, and nothing otherwise", [this]()
		{
			// The only thing that tells a caller this listing will not install, in any format,
			// until the user adds it to their library.
			FFabListingDetail Detail;
			Detail.Uid = TEXT("e57ff036-fb84-4c86-af7d-8c2a75965c73");

			const TSharedPtr<FJsonObject> Priced = ParseObject(FabToolsetJson::SerializeListingDetail(Detail));
			if (!Priced)
			{
				AddError(TEXT("The listing detail was not readable JSON."));
				return;
			}

			TestFalse(TEXT("no flag without an offer"), Priced->HasField(TEXT("limitedTimeFree")));
			TestFalse(TEXT("no end without an offer"), Priced->HasField(TEXT("freeUntil")));

			Detail.bIsLimitedTimeFree = true;
			Detail.LimitedTimeFreeUntil = TEXT("2026-10-20T13:59:00Z");
			const TSharedPtr<FJsonObject> Limited = ParseObject(FabToolsetJson::SerializeListingDetail(Detail));
			if (!Limited)
			{
				AddError(TEXT("The listing detail was not readable JSON."));
				return;
			}

			TestTrue(TEXT("flagged"), Limited->GetBoolField(TEXT("limitedTimeFree")));
			TestEqual(TEXT("ends"), Limited->GetStringField(TEXT("freeUntil")), TEXT("2026-10-20T13:59:00Z"));
			TestFalse(TEXT("not free for good"), Limited->GetBoolField(TEXT("free")));
		});
	});

	Describe("Sign-in results", [this]()
	{
		It("reports an opened browser rather than a signed-in user", [this]()
		{
			// Sign-in finishes outside the editor and cannot be confirmed from here.
			const TSharedPtr<FJsonObject> Root = ParseObject(FabToolsetJson::SerializeSignInStarted());
			if (!Root)
			{
				AddError(TEXT("The sign-in result was not readable JSON."));
				return;
			}

			TestEqual(TEXT("status"), Root->GetStringField(TEXT("status")), TEXT("browser-opened"));
			TestTrue(TEXT("message names the follow-up call"),
				Root->GetStringField(TEXT("message")).Contains(TEXT("search_fab_my_library")));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS

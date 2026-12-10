// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FabToolsetJson.h"

#include "Algo/AnyOf.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	/**
	 * How much of a caller-supplied title is kept.
	 *
	 * The notification is one line in the editor's corner, so a longer string is cut off on screen
	 * anyway. Bounding it here means the result echoes back what the user will actually read.
	 */
	constexpr int32 MaxDisplayTitleLength = 120;

#if WITH_FAB
	// Inside the guard, with its callers. Every use is in a WITH_FAB block, so a build without Fab
	// would leave an unreferenced internal-linkage function and a -Wunused-function that Horde
	// treats as an error.
	FString SerializeObject(const TSharedRef<FJsonObject>& Object)
	{
		// Condensed because every byte of a result stays in the agent's context for the rest of the
		// conversation. The default pretty printer's newlines and indentation would spend much of
		// what the caps on entries and descriptions save.
		using FCondensedJsonWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
		FString Out;
		const TSharedRef<FCondensedJsonWriter> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	/**
	 * How much of a listing description is kept.
	 *
	 * Fab descriptions are seller-written marketing copy and routinely run past ten thousand
	 * characters. All of it would stay in the agent's context for the rest of the conversation, to
	 * answer a question that the first paragraph or two settles.
	 */
	constexpr int32 MaxDescriptionLength = 1500;

	/** The description, cut at a word boundary when it is too long to emit whole. */
	FString TruncateDescription(const FString& Description, bool& bOutTruncated)
	{
		bOutTruncated = Description.Len() > MaxDescriptionLength;
		if (!bOutTruncated)
		{
			return Description;
		}

		FString Truncated = Description.Left(MaxDescriptionLength);

		// Cut back to whitespace so the text ends on a whole word. A partial word reads as a
		// corrupted value rather than as a shortened one, and a caller relaying it would repeat the
		// fragment. Any whitespace counts: seller copy breaks lines with newlines and tabs as often
		// as it separates words with spaces.
		const int32 LastSpace = Truncated.FindLastCharByPredicate([](TCHAR Char) { return FChar::IsWhitespace(Char); });
		if (LastSpace != INDEX_NONE && LastSpace > MaxDescriptionLength / 2)
		{
			Truncated.LeftInline(LastSpace);
		}
		else if (StringConv::IsHighSurrogate(Truncated[Truncated.Len() - 1]))
		{
			// Text written without spaces keeps the hard cut, which can split a surrogate pair. Its
			// first half alone is not a character, as in SanitizeDisplayTitle, so it goes too.
			Truncated.LeftChopInline(1);
		}

		return Truncated.TrimEnd();
	}

	/** Adds an array field, or nothing at all when there is nothing to say. */
	void AddStringArray(const TSharedRef<FJsonObject>& Json, const FString& Field, const TArray<FString>& Values)
	{
		if (Values.IsEmpty())
		{
			return;
		}

		TArray<TSharedPtr<FJsonValue>> Array;
		Array.Reserve(Values.Num());
		for (const FString& Value : Values)
		{
			Array.Add(MakeShared<FJsonValueString>(Value));
		}

		Json->SetArrayField(Field, Array);
	}

	/**
	 * Adds the price, and the currency it is quoted in.
	 *
	 * The two always travel together, and neither goes out without the other. Search quotes USD for
	 * every caller while listing detail localises and names the currency only when it knows it, so
	 * a bare number would mean different things in two results the caller sees side by side - and
	 * one with no currency at all cannot be quoted correctly. Free listings carry no price at all
	 * rather than a zero, which would invite a caller to describe something as reduced to nothing.
	 */
	void AddPrice(const TSharedRef<FJsonObject>& Json, double Price, const FString& Currency, bool bIsFree)
	{
		if (bIsFree || Price <= 0.0 || Currency.IsEmpty())
		{
			return;
		}

		Json->SetNumberField(TEXT("startingPrice"), Price);
		Json->SetStringField(TEXT("priceCurrency"), Currency);
	}

	/**
	 * Adds the rating and how many ratings it averages.
	 *
	 * Omitted entirely when nothing has rated the listing. A zero average over zero ratings is not
	 * a bad rating, and emitting it as a number invites exactly that reading.
	 */
	void AddRating(const TSharedRef<FJsonObject>& Json, double Average, int32 Count)
	{
		if (Count <= 0)
		{
			return;
		}

		Json->SetNumberField(TEXT("rating"), Average);
		Json->SetNumberField(TEXT("ratingCount"), Count);
	}

	/** Adds the first thumbnail, when there is one. */
	void AddThumbnail(const TSharedRef<FJsonObject>& Json, const TArray<FFabCatalogThumbnail>& Thumbnails)
	{
		// One, not all. A listing carries a gallery's worth, and the rest say nothing a caller can
		// act on that the first does not.
		if (!Thumbnails.IsEmpty())
		{
			Json->SetStringField(TEXT("thumbnailUrl"), Thumbnails[0].Url);
		}
	}

	/**
	 * Adds the format codes, and the Unreal format's engine support when there is an Unreal format.
	 *
	 * The engine versions are lifted out of the Unreal format rather than emitted per format,
	 * because they only exist there - the other formats have no engine to be compatible with, and
	 * nesting the answer inside an array the caller then has to search for the right element earns
	 * nothing.
	 */
	void AddAssetFormats(const TSharedRef<FJsonObject>& Json, const TArray<FFabCatalogAssetFormat>& Formats)
	{
		TArray<FString> Codes;
		Codes.Reserve(Formats.Num());
		for (const FFabCatalogAssetFormat& Format : Formats)
		{
			if (!Format.Code.IsEmpty())
			{
				Codes.Add(Format.Code);
			}
		}

		AddStringArray(Json, TEXT("assetFormats"), Codes);

		for (const FFabCatalogAssetFormat& Format : Formats)
		{
			if (!Format.IsUnrealEngine())
			{
				continue;
			}

			AddStringArray(Json, TEXT("engineVersions"), Format.EngineVersions);

			if (!Format.DistributionMethod.IsEmpty())
			{
				Json->SetStringField(TEXT("distributionMethod"), Format.DistributionMethod);
			}

			return;
		}
	}

	/** The arguments one install option passes to install_fab_listing, with empty ones left out. */
	TSharedRef<FJsonObject> InstallOptionToJson(const FabToolsetJson::FInstallOption& Option)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("assetFormat"), Option.AssetFormat);

		if (!Option.EngineVersion.IsEmpty())
		{
			Json->SetStringField(TEXT("engineVersion"), Option.EngineVersion);
		}

		if (!Option.DistributionMethod.IsEmpty())
		{
			Json->SetStringField(TEXT("distributionMethod"), Option.DistributionMethod);
		}

		return Json;
	}

	TSharedRef<FJsonObject> CatalogListingToJson(const FFabCatalogListing& Listing, const FFabEngineVersion& RunningEngine)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();

		Json->SetStringField(TEXT("listingId"), Listing.Uid);
		Json->SetStringField(TEXT("title"), Listing.Title);
		Json->SetStringField(TEXT("seller"), Listing.SellerName);
		Json->SetStringField(TEXT("listingType"), Listing.ListingType);

		if (!Listing.CategoryName.IsEmpty())
		{
			Json->SetStringField(TEXT("category"), Listing.CategoryName);
		}

		Json->SetBoolField(TEXT("free"), Listing.bIsFree);
		AddPrice(Json, Listing.StartingPrice, Listing.PriceCurrency, Listing.bIsFree);

		if (Listing.bIsDiscounted)
		{
			Json->SetBoolField(TEXT("discounted"), true);
		}

		if (Listing.bIsMature)
		{
			Json->SetBoolField(TEXT("mature"), true);
		}

		AddRating(Json, Listing.AverageRating, Listing.RatingCount);
		AddAssetFormats(Json, Listing.AssetFormats);
		AddThumbnail(Json, Listing.Thumbnails);

		// Codes only. The engine version and distribution method an install needs are already in the
		// result, and whether it installs at all waits on ownership, which this route cannot see.
		FString Reason;
		TArray<FString> InstallableFormats;
		for (const FabToolsetJson::FInstallOption& Option : FabToolsetJson::GetInstallOptions(Listing.AssetFormats, Listing.bIsQuixel, RunningEngine, Reason))
		{
			InstallableFormats.Add(Option.AssetFormat);
		}

		// Emitted even when empty, unlike the other arrays here: "none of these formats installs" is
		// the answer a caller is looking for, and a missing field would leave it guessing.
		TArray<TSharedPtr<FJsonValue>> InstallableFormatValues;
		for (const FString& Format : InstallableFormats)
		{
			InstallableFormatValues.Add(MakeShared<FJsonValueString>(Format));
		}
		Json->SetArrayField(TEXT("installableFormats"), InstallableFormatValues);

		// No owned field. This route does not report ownership, and a false emitted here would be
		// read as one - search_fab_my_library is what answers that question.

		return Json;
	}
#endif // WITH_FAB
}

bool FabToolsetJson::IsSafeIdentifier(const FString& Id)
{
	if (Id.IsEmpty())
	{
		return false;
	}

	if (Id.StartsWith(TEXT("."), ESearchCase::CaseSensitive)
		|| Id.EndsWith(TEXT("."), ESearchCase::CaseSensitive)
		|| Id.Contains(TEXT(".."), ESearchCase::CaseSensitive))
	{
		return false;
	}

	for (const TCHAR Char : Id)
	{
		const bool bAllowed =
			(Char >= TEXT('a') && Char <= TEXT('z'))
			|| (Char >= TEXT('A') && Char <= TEXT('Z'))
			|| (Char >= TEXT('0') && Char <= TEXT('9'))
			|| Char == TEXT('-')
			|| Char == TEXT('_')
			|| Char == TEXT('.');

		if (!bAllowed)
		{
			return false;
		}
	}

	return true;
}

FabToolsetJson::EFabInstallKind FabToolsetJson::GetInstallKind(const FString& DistributionMethod)
{
	if (DistributionMethod.Equals(TEXT("asset_pack"), ESearchCase::IgnoreCase)
		|| DistributionMethod.Equals(TEXT("complete_project"), ESearchCase::IgnoreCase))
	{
		return EFabInstallKind::Content;
	}

	if (DistributionMethod.Equals(TEXT("code_plugin"), ESearchCase::IgnoreCase))
	{
		return EFabInstallKind::Plugin;
	}

	return EFabInstallKind::Unsupported;
}

FString FabToolsetJson::SanitizeDisplayTitle(const FString& Title, const FString& Fallback)
{
	FString Clean;
	Clean.Reserve(MaxDisplayTitleLength);

	for (const TCHAR Char : Title)
	{
		// A surrogate pair is kept whole or not at all. Its first half alone, left as the last
		// character, is not a character: it reaches the notification as a box and the import's
		// folder name as a '?'.
		const int32 Room = MaxDisplayTitleLength - Clean.Len();
		if (Room <= 0 || (Room == 1 && StringConv::IsHighSurrogate(Char)))
		{
			break;
		}

		// Turned into spaces rather than kept: the notification is a single line, and a control
		// character in it renders as a box or silently ends the line. The C1 controls and the
		// Unicode line and paragraph separators count as well, because Slate breaks a line on
		// those as it does on a newline. Unicode above that is kept - unlike an identifier, a title
		// is expected to be in the user's own language, so the ASCII allowlist IsSafeIdentifier
		// uses would be wrong here.
		const bool bIsControl = Char < TEXT(' ') || (Char >= 0x7F && Char <= 0x9F) || FChar::IsLinebreak(Char);
		const TCHAR Next = bIsControl ? TEXT(' ') : Char;

		// A run of whitespace collapses to one space, so a title broken across lines reads as a
		// title rather than as a gap.
		if (Next == TEXT(' ') && Clean.EndsWith(TEXT(" "), ESearchCase::CaseSensitive))
		{
			continue;
		}

		Clean.AppendChar(Next);
	}

	Clean.TrimStartAndEndInline();

	// Collapses a title that was only whitespace or only control characters, as well as one that was
	// never supplied. All three leave the install path with no name to show.
	return Clean.IsEmpty() ? Fallback : Clean;
}

bool FabToolsetJson::IsInstallableFormat(const FString& AssetFormat)
{
	static const TCHAR* const InstallableFormats[] =
	{
		TEXT("unreal-engine"),
		TEXT("glb"),
		TEXT("gltf"),
		TEXT("fbx"),
		TEXT("converted-files"),
		TEXT("metahuman"),
	};

	for (const TCHAR* Installable : InstallableFormats)
	{
		if (AssetFormat.Equals(Installable, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}

	return false;
}

FString FabToolsetJson::GetImportAssetType(const FString& AssetFormat, const FString& FileName)
{
	if (AssetFormat == TEXT("metahuman"))
	{
		return AssetFormat;
	}

	const bool bIsInterchangeFormat = AssetFormat == TEXT("glb") || AssetFormat == TEXT("gltf") || AssetFormat == TEXT("fbx");
	if (!bIsInterchangeFormat && AssetFormat != TEXT("converted-files"))
	{
		return FString();
	}

	const FString Extension = FPaths::GetExtension(FileName).ToLower();
	if (Extension == TEXT("glb") || Extension == TEXT("gltf") || Extension == TEXT("fbx"))
	{
		return Extension;
	}

	if (Extension == TEXT("zip"))
	{
		// glb, gltf and fbx all select the same Interchange workflow, which finds the model inside the
		// archive itself - so an archive of converted files needs only to be routed to it, and gltf
		// does that as well as either of the others.
		return bIsInterchangeFormat ? AssetFormat : FString(TEXT("gltf"));
	}

	return FString();
}

#if WITH_FAB

TArray<FabToolsetJson::FInstallOption> FabToolsetJson::GetInstallOptions(
	const TArray<FFabCatalogAssetFormat>& Formats,
	bool bIsQuixel,
	const FFabEngineVersion& RunningEngine,
	FString& OutReason)
{
	OutReason.Reset();

	TArray<FInstallOption> Options;
	for (const FFabCatalogAssetFormat& Format : Formats)
	{
		if (!IsInstallableFormat(Format.Code))
		{
			continue;
		}

		FInstallOption Option;
		Option.AssetFormat = Format.Code;

		if (Format.IsUnrealEngine())
		{
			if (GetInstallKind(Format.DistributionMethod) == EFabInstallKind::Unsupported)
			{
				if (Format.DistributionMethod.IsEmpty())
				{
					OutReason = TEXT("Fab reported no distribution method for its Unreal Engine format.");
				}
				else if (Format.DistributionMethod.Equals(TEXT("engine"), ESearchCase::IgnoreCase))
				{
					OutReason = TEXT("Its Unreal Engine format is an engine installation rather than an asset.");
				}
				else
				{
					OutReason = FString::Printf(
						TEXT("install_fab_listing does not install the '%ls' distribution method."), *Format.DistributionMethod);
				}

				continue;
			}

			if (Format.EngineVersions.IsEmpty())
			{
				OutReason = TEXT("Fab reported no engine versions for its Unreal Engine format.");
				continue;
			}

			Option.DistributionMethod = Format.DistributionMethod;
		}

		// MetaHuman builds per engine version as well, but Fab does not always list them. Without a
		// list there is nothing to select from and nothing to rule out, so the format is offered with
		// no version and download-info picks.
		if (!Format.EngineVersions.IsEmpty())
		{
			Option.EngineVersion = Format.SelectInstallEngineVersion(RunningEngine);
			if (Option.EngineVersion.IsEmpty())
			{
				// The selection skips spellings it cannot read as well as builds that are too new, so
				// an empty result alone does not mean every build is newer than this editor.
				const bool bHasReadableVersion = Algo::AnyOf(Format.EngineVersions, [](const FString& Version)
				{
					return FFabEngineVersion::Parse(Version).IsValid();
				});

				if (!bHasReadableVersion && !Format.IsUnrealEngine())
				{
					// Nothing to select from and nothing to rule out, as when Fab lists no versions,
					// so the format is offered with no version and download-info picks.
					Options.Add(MoveTemp(Option));
					continue;
				}

				if (Format.IsUnrealEngine() && !bHasReadableVersion)
				{
					// An Unreal build cannot be requested without a version, so this one has to be
					// skipped - but saying every build is too new would be the opposite of the truth.
					OutReason = FString::Printf(
						TEXT("Fab lists no engine version this editor can read for its Unreal Engine format (%ls)."),
						*FString::Join(Format.EngineVersions, TEXT(", ")));
				}
				else if (Format.IsUnrealEngine())
				{
					OutReason = FString::Printf(
						TEXT("Every Unreal Engine build is for an engine newer than this editor's UE_%d.%d, and none would load here."),
						RunningEngine.Major,
						RunningEngine.Minor);
				}
				else if (OutReason.IsEmpty())
				{
					// Without a reason of its own, a listing whose only installable format is MetaHuman
					// would be reported as having none of the formats this installs, which is untrue.
					OutReason = FString::Printf(
						TEXT("Every %ls build is for an engine newer than this editor's UE_%d.%d, and none would load here."),
						Format.Code == TEXT("metahuman") ? TEXT("MetaHuman") : *Format.Code,
						RunningEngine.Major,
						RunningEngine.Minor);
				}

				continue;
			}
		}

		// Compiled code loads only in the engine it was built for, unlike content, which loads in newer ones.
		if (GetInstallKind(Option.DistributionMethod) == EFabInstallKind::Plugin
			&& RunningEngine.IsNewerThan(FFabEngineVersion::Parse(Option.EngineVersion)))
		{
			OutReason = FString::Printf(
				TEXT("Its code plugin has no build for this editor's UE_%d.%d, and a build for an older engine would not load."),
				RunningEngine.Major,
				RunningEngine.Minor);
			continue;
		}

		Options.Add(MoveTemp(Option));
	}

	// Decided on the options rather than the formats, so the others go only once gltf is offered.
	if (bIsQuixel && Options.ContainsByPredicate([](const FInstallOption& Option) { return Option.AssetFormat == TEXT("gltf"); }))
	{
		Options.RemoveAll([](const FInstallOption& Option)
		{
			return Option.AssetFormat == TEXT("fbx") || Option.AssetFormat == TEXT("glb") || Option.AssetFormat == TEXT("converted-files");
		});
	}

	return Options;
}

FabToolsetJson::FInstallability FabToolsetJson::GetInstallability(const FFabOwnedListing& Owned, const FFabEngineVersion& RunningEngine)
{
	FInstallability Result;

	if (!Owned.bCanRequestDownloadUrl)
	{
		Result.Reason = TEXT("Fab does not offer a download for this entitlement.");
		return Result;
	}

	FString FormatReason;
	Result.Options = GetInstallOptions(Owned.AssetFormats, Owned.bIsQuixel, RunningEngine, FormatReason);
	if (Result.IsInstallable())
	{
		return Result;
	}

	// Most specific first. A listing that is no longer live reports no formats at all, which would
	// otherwise read as an asset in formats nobody can use.
	if (!Owned.bIsActiveInLive && Owned.AssetFormats.IsEmpty())
	{
		Result.Reason = TEXT("The listing is no longer live on Fab, and Fab reports no formats for it.");
	}
	else if (!FormatReason.IsEmpty())
	{
		Result.Reason = FormatReason;
	}
	else
	{
		Result.Reason = TEXT("It has none of the formats install_fab_listing installs: unreal-engine, glb, gltf, fbx, "
			"converted-files or metahuman.");
	}

	return Result;
}

FString FabToolsetJson::SerializeInstallStarted(
	const FString& ListingId,
	const FString& AssetFormat,
	const FString& EngineVersion,
	const FString& Title,
	EFabInstallKind Kind)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("listingId"), ListingId);
	Root->SetStringField(TEXT("assetFormat"), AssetFormat);
	if (!EngineVersion.IsEmpty())
	{
		Root->SetStringField(TEXT("engineVersion"), EngineVersion);
	}
	Root->SetStringField(TEXT("title"), Title);

	// Never "installed": the workflow reports nothing back once the download is handed over, so
	// claiming completion here would be a guess the caller would relay as fact.
	Root->SetStringField(TEXT("status"), TEXT("handed-to-editor"));

	const bool bIsPlugin = Kind == EFabInstallKind::Plugin;
	Root->SetStringField(TEXT("kind"), bIsPlugin ? TEXT("plugin") : TEXT("content"));

	// Two different unfinished states, and the difference is the user's to act on. Content finishes
	// on its own; a plugin stops and waits for a restart that only the user can agree to. A caller
	// told only "the download has started" would leave them waiting for something that never
	// arrives.
	Root->SetStringField(TEXT("message"), bIsPlugin
		? TEXT("The plugin download has started. When it finishes the editor asks to restart, and the "
			   "plugin does nothing until the user accepts. Tell them to expect that prompt. Progress "
			   "appears in the editor; the plugin is not usable yet.")
		: TEXT("The download has started. Import progress appears in the editor; the asset is not ready yet."));

	return SerializeObject(Root);
}

FString FabToolsetJson::SerializeInstallAlreadyRunning(const FString& ListingId, const FString& AssetFormat, const FString& Title)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("listingId"), ListingId);
	Root->SetStringField(TEXT("assetFormat"), AssetFormat);
	Root->SetStringField(TEXT("title"), Title);

	Root->SetStringField(TEXT("status"), TEXT("already-in-progress"));
	Root->SetStringField(TEXT("message"),
		TEXT("This asset is already downloading, started either by an earlier call or in the Fab tab. "
			 "Nothing new was started. Progress appears in the editor; do not install it again."));

	return SerializeObject(Root);
}

FString FabToolsetJson::SerializeChooseFile(
	const FString& ListingId,
	const FString& AssetFormat,
	const FString& Title,
	const TArray<FFabResolvedDownload>& Files)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("listingId"), ListingId);
	Root->SetStringField(TEXT("assetFormat"), AssetFormat);
	Root->SetStringField(TEXT("title"), Title);
	Root->SetStringField(TEXT("status"), TEXT("choose-file"));

	TArray<TSharedPtr<FJsonValue>> FileValues;
	FileValues.Reserve(Files.Num());
	for (const FFabResolvedDownload& File : Files)
	{
		const TSharedRef<FJsonObject> FileJson = MakeShared<FJsonObject>();
		FileJson->SetStringField(TEXT("fileId"), File.ArtifactId);
		FileJson->SetStringField(TEXT("fileName"), File.FileName);
		FileValues.Add(MakeShared<FJsonValueObject>(FileJson));
	}
	Root->SetArrayField(TEXT("files"), FileValues);

	Root->SetStringField(TEXT("message"),
		TEXT("Fab has several files for this format and nothing was downloaded. Ask the user which one they "
			 "want - the names usually say what differs - then call install_fab_listing again with the same "
			 "arguments and that file's fileId."));

	return SerializeObject(Root);
}

bool FabToolsetJson::HasDistinctFileIds(const TArray<FFabResolvedDownload>& Files)
{
	// FString hashes and compares without case, which is how install_fab_listing matches the
	// fileId it is given, so two ids this treats as distinct are ones that call can tell apart.
	TSet<FString> SeenIds;
	SeenIds.Reserve(Files.Num());

	for (const FFabResolvedDownload& File : Files)
	{
		bool bIsAlreadySeen = false;
		SeenIds.Add(File.ArtifactId, &bIsAlreadySeen);
		if (bIsAlreadySeen || !IsSafeIdentifier(File.ArtifactId))
		{
			return false;
		}
	}

	return true;
}

FString FabToolsetJson::SerializeSignInStarted()
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("status"), TEXT("browser-opened"));
	Root->SetStringField(TEXT("message"),
		TEXT("A browser window has been opened for Epic sign-in. The user must complete it there. "
			 "Sign-in cannot be confirmed from here - call search_fab_my_library afterwards to check."));

	return SerializeObject(Root);
}

FString FabToolsetJson::SerializeCatalogPage(const FString& Query, const FFabCatalogPage& Page, const FFabEngineVersion& RunningEngine)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("query"), Query);

	TArray<TSharedPtr<FJsonValue>> Results;
	Results.Reserve(Page.Listings.Num());
	for (const FFabCatalogListing& Listing : Page.Listings)
	{
		Results.Add(MakeShared<FJsonValueObject>(CatalogListingToJson(Listing, RunningEngine)));
	}
	Root->SetArrayField(TEXT("results"), Results);

	// Emitted only when there is one, so its absence is the end of the results rather than a field
	// the caller has to compare against an empty string.
	if (Page.HasMore())
	{
		Root->SetStringField(TEXT("nextCursor"), Page.NextCursor);
	}

	return SerializeObject(Root);
}

FString FabToolsetJson::SerializeListingDetail(const FFabListingDetail& Detail)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();

	Root->SetStringField(TEXT("listingId"), Detail.Uid);
	Root->SetStringField(TEXT("title"), Detail.Title);
	Root->SetStringField(TEXT("seller"), Detail.SellerName);
	Root->SetStringField(TEXT("listingType"), Detail.ListingType);

	if (!Detail.CategoryName.IsEmpty())
	{
		Root->SetStringField(TEXT("category"), Detail.CategoryName);
	}

	bool bDescriptionTruncated = false;
	Root->SetStringField(TEXT("description"), TruncateDescription(Detail.Description, bDescriptionTruncated));
	if (bDescriptionTruncated)
	{
		// Stated rather than left for the caller to infer from a sentence that stops mid-word. A
		// caller that knows the text was cut can say so instead of summarising a partial paragraph
		// as though it were the whole description.
		Root->SetBoolField(TEXT("descriptionTruncated"), true);
	}

	AddStringArray(Root, TEXT("tags"), Detail.Tags);
	AddStringArray(Root, TEXT("licenses"), Detail.Licenses);
	AddStringArray(Root, TEXT("assetFormats"), Detail.AssetFormatCodes);

	Root->SetBoolField(TEXT("free"), Detail.bIsFree);
	AddPrice(Root, Detail.StartingPrice, Detail.PriceCurrency, Detail.bIsFree);
	AddRating(Root, Detail.AverageRating, Detail.RatingCount);

	if (!Detail.PublishedAt.IsEmpty())
	{
		Root->SetStringField(TEXT("publishedAt"), Detail.PublishedAt);
	}

	if (!Detail.ExternalUrl.IsEmpty())
	{
		Root->SetStringField(TEXT("fabUrl"), Detail.ExternalUrl);
	}

	if (Detail.bIsMature)
	{
		Root->SetBoolField(TEXT("mature"), true);
	}

	// Surfaced only when set, and only these two of the several AI flags Fab carries. They bear on
	// what the user may do with the asset, which is worth saying unprompted; the rest are catalog
	// bookkeeping.
	if (Detail.bIsAiForbidden)
	{
		Root->SetBoolField(TEXT("aiTrainingForbidden"), true);
	}

	if (Detail.bIsAiGenerated)
	{
		Root->SetBoolField(TEXT("aiGenerated"), true);
	}

	// No engineVersions field at all - see the header. An empty array would read as "supports
	// nothing", which is a stronger claim than the route ever makes.
	return SerializeObject(Root);
}

FString FabToolsetJson::SerializeOwnedListingPage(const FString& Query, const FFabOwnedListingPage& Page, const FFabEngineVersion& RunningEngine)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("query"), Query);

	TArray<TSharedPtr<FJsonValue>> Results;
	Results.Reserve(Page.Listings.Num());
	for (const FFabOwnedListing& Owned : Page.Listings)
	{
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();

		Json->SetStringField(TEXT("listingId"), Owned.ListingUid);
		Json->SetStringField(TEXT("title"), Owned.Title);
		Json->SetStringField(TEXT("seller"), Owned.SellerName);
		Json->SetStringField(TEXT("listingType"), Owned.ListingType);

		if (!Owned.Source.IsEmpty())
		{
			Json->SetStringField(TEXT("acquiredVia"), Owned.Source);
		}

		if (!Owned.CreatedAt.IsEmpty())
		{
			Json->SetStringField(TEXT("addedAt"), Owned.CreatedAt);
		}

		AddAssetFormats(Json, Owned.AssetFormats);
		AddThumbnail(Json, Owned.Thumbnails);

		// Ownership is the whole point of this route, so it is stated rather than implied.
		Json->SetBoolField(TEXT("owned"), true);

		// The options and the reason are each emitted only in their own case, so that neither is
		// present empty for a caller to pass on or to read as a warning.
		const FInstallability Installability = GetInstallability(Owned, RunningEngine);
		Json->SetBoolField(TEXT("installable"), Installability.IsInstallable());
		if (Installability.IsInstallable())
		{
			TArray<TSharedPtr<FJsonValue>> OptionValues;
			OptionValues.Reserve(Installability.Options.Num());
			for (const FInstallOption& Option : Installability.Options)
			{
				OptionValues.Add(MakeShared<FJsonValueObject>(InstallOptionToJson(Option)));
			}
			Json->SetArrayField(TEXT("installOptions"), OptionValues);
		}
		else
		{
			Json->SetStringField(TEXT("notInstallableReason"), Installability.Reason);
		}

		Results.Add(MakeShared<FJsonValueObject>(Json));
	}
	Root->SetArrayField(TEXT("results"), Results);

	if (Page.HasMore())
	{
		Root->SetStringField(TEXT("nextCursor"), Page.NextCursor);
	}

	return SerializeObject(Root);
}

#endif // WITH_FAB

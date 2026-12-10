// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "FabToolset.generated.h"

/// Searches Fab, reads listing details, and installs the assets and code plugins the user owns.
///
/// These run over the user's own signed-in Fab session and do NOT require the Fab plugin tab to be
/// open. search_fab_listings and get_fab_listing_details work without a signed-in user;
/// search_fab_my_library and install_fab_listing need one, and say so when nobody is signed in.
/// fab_sign_in opens a browser to fix that.
///
/// install_fab_listing installs these formats into the editor: unreal-engine (asset packs, complete
/// projects and code plugins), glb, gltf, fbx, converted-files and metahuman. To install something,
/// find it with search_fab_my_library, pick one of that result's installOptions, and pass the
/// option's fields with the result's listingId and title to install_fab_listing. Only results marked
/// installable have options.
///
/// Every tool here needs the Fab plugin, which is optional and can be absent. When it is, they all
/// report the same thing: the user must install or re-enable the Fab plugin and restart the editor.
/// Relay that instruction. Do not retry, and do not treat it as a sign-in problem.
UCLASS(BlueprintType, Hidden)
class UFabToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:
	/// Searches the whole Fab marketplace, as JSON: { query, results: [...], nextCursor }.
	///
	/// Use this when the user wants to find or buy something: "is there a X on Fab", "find me a
	/// medieval village pack", "what environment packs are there". To search what they already have,
	/// use search_fab_my_library, which reads their library directly.
	///
	/// Each result carries listingId, title, seller, listingType, free, startingPrice,
	/// priceCurrency, rating, assetFormats, installableFormats, engineVersions and
	/// distributionMethod. Pass listingId to get_fab_listing_details for the full description.
	///
	/// Rules for reporting these results:
	/// - This route does not report ownership, so a hit says nothing about whether the user already
	///   owns the listing. search_fab_my_library is what answers that.
	/// - installableFormats is which of assetFormats this editor can install once the user owns the
	///   listing. Empty means it can use none of them - say so when it matters to the user.
	/// - To install a listing the user owns, look its title up with search_fab_my_library and use
	///   that result: it says whether the listing installs, and gives the arguments to install it with.
	/// - Unreal Engine assets only, unless you ask for another format. That is the useful default in
	///   an editor, but it means a "nothing found" result only rules out Unreal content.
	/// - startingPrice is the lowest tier, not the price of any particular licence, and
	///   priceCurrency says what it is quoted in. Quote both or neither. free true means there is
	///   no price at all.
	/// - engineVersions is what the listing supports. Assets commonly support older engines than
	///   the running editor and still work.
	/// - THERE IS NO TOTAL COUNT. Never say how many results Fab has. nextCursor present means more
	///   results exist; pass it back as Cursor to continue. Absent means this is the end.
	/// - rating is absent when nothing has rated the listing. That is not a bad rating - say
	///   nothing about it rather than reporting zero.
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "Fab")
	static UAsyncFunctionResultString* SearchFabListings(
		UPARAM(meta = (ToolTip = "What to search for, e.g. \"medieval village\", \"sci-fi weapons\". Extract the nouns and adjectives from the request; do not pass a whole sentence. Omit to browse by sort order alone."))
		const FString& Keywords = TEXT(""),

		// A closed set mapped to the endpoint's own sort names in the implementation, rather than
		// the names passed through. The endpoint ignores a name it does not recognise, so a
		// misspelled one would come back in the default order with nothing to say so, and its
		// spellings - "-firstPublishedAt", "-ratings.averageRating" - are not ones a caller would
		// land on unprompted.
		UPARAM(meta = (ToolTip = "How to order results: \"relevance\" (default), \"newest\", \"rating\" (highest rated first), \"price_low\" or \"price_high\". Omit for relevance."))
		const FString& SortBy = TEXT(""),

		UPARAM(meta = (ToolTip = "True returns only listings that cost nothing. Use when the user asks for free assets; omit otherwise."))
		bool bFreeOnly = false,

		// No engine-version filter on purpose. The endpoint validates versions against its own
		// list of spellings and rejects anything else outright, and results already carry
		// engineVersions - so compatibility is answerable from a result without risking a search
		// that fails entirely.
		UPARAM(meta = (ToolTip = "Restrict to one asset format: \"unreal-engine\" (the default), \"unity\", \"fbx\", \"glb\", \"gltf\" or \"metahuman\". Omit unless the user specifically asks about a non-Unreal format."))
		const FString& AssetFormat = TEXT(""),

		UPARAM(meta = (ToolTip = "How many results to return, 1-24. Omit for the default of 12. Every result stays in context for the rest of the conversation, so ask for fewer when shortlisting.", ClampMin = "1", ClampMax = "24"))
		int32 Count = 12,

		UPARAM(meta = (ToolTip = "The 'nextCursor' from a previous search_fab_listings result, to fetch the next page. Pass it through unchanged - it is opaque and cannot be constructed. Omit for the first page."))
		const FString& Cursor = TEXT("")
	);

	/// Reads the full details of one Fab listing: description, tags, licences, rating, price.
	///
	/// Use this after search_fab_listings or search_fab_my_library, when the user asks what
	/// something actually is or does. The listingId comes from one of those results.
	///
	/// Reports description (possibly shortened - descriptionTruncated says so), tags, licenses,
	/// assetFormats, free, startingPrice, priceCurrency, rating, publishedAt and fabUrl.
	///
	/// Rules for reporting this:
	/// - It does NOT report supported engine versions. If the user asks about compatibility, read
	///   engineVersions from the search_fab_listings result instead. Do not say the listing supports
	///   no engine versions, and do not guess.
	/// - It does not report ownership either. Use search_fab_my_library for that.
	/// - aiTrainingForbidden true means the seller forbids using it to train AI models.
	/// - fabUrl is the listing's page. Offer it when the user wants to buy or see more.
	/// - startingPrice and priceCurrency come together or not at all. If free is false and both are
	///   absent, Fab did not say what currency the price is in, so quote no price from this result.
	/// - A "no such listing" failure can also mean the listing is no longer public, so do not tell
	///   the user it never existed.
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "Fab")
	static UAsyncFunctionResultString* GetFabListingDetails(
		UPARAM(meta = (ToolTip = "The 'listingId' from a search_fab_listings or search_fab_my_library result, passed through unchanged."))
		const FString& ListingId
	);

	/// Searches everything the user owns on Fab, across every asset format, as JSON:
	/// { query, results: [...], nextCursor }.
	///
	/// Use this whenever the user refers to assets they have - "my library", "what I own", "that
	/// pack I bought" - and before installing anything.
	///
	/// Each result carries listingId, title, seller, listingType, assetFormats, engineVersions,
	/// distributionMethod and installable. An installable result also carries installOptions: one
	/// entry per format this editor can install, each holding assetFormat and, where that format
	/// needs them, engineVersion and distributionMethod. To install, pick one option and pass its
	/// fields unchanged, with listingId and title, to install_fab_listing.
	///
	/// Rules for reporting these results:
	/// - owned is always true. These cost the user nothing further - never quote a price or offer
	///   to buy one.
	/// - When a result has several installOptions, prefer unreal-engine: it arrives as ready-made
	///   Unreal content. The others are imported through Interchange or the MetaHuman importer. If
	///   the user asked for a specific format, use that one.
	/// - installable false comes with notInstallableReason, which says what install_fab_listing
	///   lacks - no format it installs, no build for this engine, an engine installation, a listing
	///   no longer on Fab. It is a fact about that tool, NOT about the asset: relay the reason, and
	///   do not tell the user the asset cannot be used.
	/// - distributionMethod says what installing the unreal-engine option will do, so read it before
	///   offering to install: asset_pack adds assets to the project, complete_project installs a
	///   whole project structure rather than a handful of assets, and code_plugin installs an editor
	///   plugin that needs an editor restart. Say which of the three it is.
	/// - engineVersions is what the asset supports, which is often below the running editor. That is
	///   normal: an option's engineVersion is the newest of them this editor can load.
	/// - Results are eventually consistent. Something bought moments ago may not appear yet; if the
	///   user insists they own it, say it may not have synced and suggest trying again.
	/// - THERE IS NO TOTAL COUNT. nextCursor present means more results; pass it back as Cursor.
	///
	/// If this reports that nobody is signed in, call fab_sign_in and then try again.
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "Fab")
	static UAsyncFunctionResultString* SearchFabMyLibrary(
		UPARAM(meta = (ToolTip = "Terms to search the user's library for, e.g. \"medieval\", \"cat tree\". Extract the nouns and adjectives; do not pass a whole sentence. Omit to list everything."))
		const FString& Keywords = TEXT(""),

		// Defaults to every format, unlike the listing search: "what do I own" is a question about
		// everything, and narrowing to Unreal by default would hide the rest without saying so.
		UPARAM(meta = (ToolTip = "Restrict to one asset format: \"unreal-engine\", \"unity\", \"fbx\", \"glb\", \"gltf\", \"converted-files\" or \"metahuman\". Omit to search every format the user owns, which is usually what you want here."))
		const FString& AssetFormat = TEXT(""),

		UPARAM(meta = (ToolTip = "How to order results: \"newest\" (default, most recently added first), \"relevance\" or \"title\"."))
		const FString& SortBy = TEXT(""),

		UPARAM(meta = (ToolTip = "How many results to return, 1-24. Omit for the default of 12. Every result stays in context for the rest of the conversation, so ask for fewer when shortlisting.", ClampMin = "1", ClampMax = "24"))
		int32 Count = 12,

		UPARAM(meta = (ToolTip = "The 'nextCursor' from a previous search_fab_my_library result, to fetch the next page. Pass it through unchanged - it is opaque and cannot be constructed. Omit for the first page."))
		const FString& Cursor = TEXT("")
	);

	/// Installs an owned Fab asset into the running editor. Returns JSON:
	/// { listingId, assetFormat, title, status, message }. "handed-to-editor" adds kind, and
	/// engineVersion when one was used; "choose-file" adds files, each { fileId, fileName }.
	///
	/// Installs these formats: unreal-engine (asset packs, complete projects and code plugins), glb,
	/// gltf, fbx, converted-files and metahuman. Pass listingId and title from a search_fab_my_library
	/// result marked installable, and the fields of one of its installOptions - assetFormat always,
	/// engineVersion and distributionMethod when the option has them - exactly as returned. Values are
	/// checked for form, not for where they came from: a missing required value, a malformed one or
	/// an engineVersion newer than this editor is rejected, but any other valid value is used as
	/// given, so an edited one installs something other than the option the user saw. Pass title as
	/// well: the editor's download notification shows it, and glb, gltf, fbx and converted-files are
	/// imported into a folder named after it.
	///
	/// CRITICAL - this is fire-and-forget. status is "handed-to-editor", "already-in-progress" or
	/// "choose-file", NEVER "installed". A successful result means a download is running, not that the
	/// asset is imported and usable. Tell the user the download has begun and that progress appears in
	/// the editor. Do NOT tell them it is ready, and do not offer to place or use the asset immediately
	/// afterwards.
	///
	/// kind says what was started, and the two finish differently:
	/// - "content" imports into the project on its own.
	/// - "plugin" installs into the project's Plugins directory and then stops. The editor asks to
	///   restart, and the plugin does nothing until the user accepts. Warn them about the restart
	///   prompt when you report a plugin install, and do not claim the plugin is available.
	///
	/// "choose-file" means the format has several files - often quality tiers or variants - and
	/// nothing was downloaded. Show the user the fileName of each, ask which they want, and call this
	/// again with the same arguments plus that file's fileId. Do not pick one yourself unless the user
	/// already said which.
	///
	/// "already-in-progress" means this asset was already downloading, from an earlier call or from
	/// the Fab tab, and this call started nothing. Say so rather than reporting a fresh download,
	/// and do not call this again for the same asset.
	///
	/// Failure cases worth relaying accurately:
	/// - "you don't appear to own this" means exactly that. Fab reports an unowned asset much the
	///   same way it reports a missing one, so do NOT tell the user the asset does not exist.
	/// - if it reports that nobody is signed in, call fab_sign_in and then try again.
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Fab")
	static UAsyncFunctionResultString* InstallFabListing(
		UPARAM(meta = (ToolTip = "The 'listingId' from a search_fab_my_library result, passed through unchanged."))
		const FString& ListingId,

		UPARAM(meta = (ToolTip = "The 'assetFormat' of one of that result's installOptions: unreal-engine, glb, gltf, fbx, converted-files or metahuman. Required - it selects what downloads and how it is imported."))
		const FString& AssetFormat,

		// Taken from the option rather than chosen here, so that the result the user saw and the
		// build that downloads are the same one. search_fab_my_library has already applied the
		// selection rule.
		UPARAM(meta = (ToolTip = "The 'engineVersion' of the same option, passed through unchanged, e.g. \"UE_5.6\". Required when the option has one - unreal-engine always does, metahuman usually does. Omit it for the other formats."))
		const FString& EngineVersion = TEXT(""),

		// Required for unreal-engine rather than defaulted, because there is no safe default. An
		// asset pack and a code plugin resolve to the same kind of download and install to different
		// places, so a guess here would not fail - it would install the wrong way round and leave
		// plugin source under the project's Content directory.
		UPARAM(meta = (ToolTip = "The 'distributionMethod' of the same option, passed through unchanged: asset_pack, complete_project or code_plugin. Required for unreal-engine - it selects how the asset is installed and cannot be inferred. Omit it for the other formats."))
		const FString& DistributionMethod = TEXT(""),

		// Display and folder name only, so a defaulted empty value is safe: the install path falls
		// back to the listing id.
		UPARAM(meta = (ToolTip = "The 'title' from the same result. Shown in the editor's download notification and used to name the import folder; omitting it shows the listing id there instead. Not used to find the asset."))
		const FString& Title = TEXT(""),

		UPARAM(meta = (ToolTip = "The 'fileId' of one entry from a previous \"choose-file\" result for this listing and format, passed through unchanged. Omit on the first call, and always for unreal-engine, which never returns \"choose-file\"."))
		const FString& FileId = TEXT("")
	);

	/// Starts Fab sign-in by opening the Epic account portal in the user's system browser.
	///
	/// Only needed when another tool reports that nobody is signed in. Sign-in normally persists
	/// across editor restarts, so this is usually a one-time step per machine.
	///
	/// This does NOT wait for the user to finish. It returns as soon as the browser has been asked
	/// to open, with status "browser-opened". Tell the user a browser window has opened and they
	/// need to complete sign-in there. Do NOT claim they are signed in - call search_fab_my_library
	/// afterwards to find out.
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Fab")
	static UAsyncFunctionResultString* FabSignIn();
};

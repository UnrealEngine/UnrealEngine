// Copyright Epic Games, Inc. All Rights Reserved.

#include "FabToolset.h"

#include "FabToolsetJson.h"

#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

#include "FabCatalogTypes.h"
#include "FabModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FabToolset)

namespace
{
	// The Fab module loads this toolset and shuts down before it, so this is reachable only during
	// editor shutdown.
	const FString FabUnavailableMessage = TEXT(
		"Fab is not available because the editor is shutting down. Do not retry this call.");

	// Results returned when the model does not ask for a number. The whole result set stays in the
	// agent's context for the rest of the conversation, so this is a context budget rather than a
	// page size. The search routes cap a page at 24 regardless.
	constexpr int32 ListingDefaultResultCount = 12;

	/**
	 * Maps a caller's sort word onto the listing search route's own name.
	 *
	 * Translated rather than passed through. The endpoint ignores a sort_by it does not recognise
	 * and answers in its default order, so a misspelling would fail with nothing to say so, and its
	 * spellings are not ones a caller lands on unprompted. An unrecognised word here is left empty,
	 * which asks for the endpoint's default openly.
	 */
	FString ResolveListingSort(const FString& SortBy)
	{
		if (SortBy.Equals(TEXT("relevance"), ESearchCase::IgnoreCase))
		{
			return TEXT("-relevance");
		}

		if (SortBy.Equals(TEXT("newest"), ESearchCase::IgnoreCase))
		{
			return TEXT("-firstPublishedAt");
		}

		if (SortBy.Equals(TEXT("rating"), ESearchCase::IgnoreCase))
		{
			// The '-' asks for descending order, as for newest: best rated first.
			return TEXT("-ratings.averageRating");
		}

		if (SortBy.Equals(TEXT("title"), ESearchCase::IgnoreCase))
		{
			return TEXT("title");
		}

		return FString();
	}

	/** Maps a caller's sort word onto the library search route's own name. Its vocabulary differs. */
	FString ResolveLibrarySort(const FString& SortBy)
	{
		if (SortBy.Equals(TEXT("newest"), ESearchCase::IgnoreCase))
		{
			return TEXT("-created_at");
		}

		if (SortBy.Equals(TEXT("oldest"), ESearchCase::IgnoreCase))
		{
			return TEXT("created_at");
		}

		if (SortBy.Equals(TEXT("relevance"), ESearchCase::IgnoreCase))
		{
			return TEXT("-relevance");
		}

		if (SortBy.Equals(TEXT("title"), ESearchCase::IgnoreCase))
		{
			return TEXT("title");
		}

		if (SortBy.Equals(TEXT("title-desc"), ESearchCase::IgnoreCase))
		{
			return TEXT("-title");
		}

		// The website library's "Last Updated": when the seller last published the listing.
		if (SortBy.Equals(TEXT("last-updated"), ESearchCase::IgnoreCase))
		{
			return TEXT("-publishedAt");
		}

		return FString();
	}

	/** A caller's comma-separated filter values, without empty entries. The route strips each value itself. */
	TArray<FString> SplitFilterValues(const FString& Values)
	{
		TArray<FString> Split;
		Values.ParseIntoArray(Split, TEXT(","), /*InCullEmpty*/ true);
		return Split;
	}

	const FString UnknownFormatMessage = TEXT(
		"An asset format in AssetFormats is not one Fab recognises. Use only unreal-engine, unity, fbx, glb, "
		"gltf, converted-files, metahuman, blender or usd, separated by commas - or omit AssetFormats entirely.");

	const FString IndistinctFileIdsMessage = TEXT(
		"Fab listed several files for this format without ids to tell them apart, so one cannot be "
		"chosen. Try another of the listing's installOptions, or install it from the Fab tab.");

	int32 ResolveListingCount(int32 Count)
	{
		return Count > 0 ? Count : ListingDefaultResultCount;
	}
}

/*static*/ UAsyncFunctionResultString* UFabToolset::SearchFabListings(
	const FString& Keywords,
	const FString& SortBy,
	bool bFreeOnly,
	const FString& AssetFormats,
	int32 Count,
	const FString& Cursor,
	const FString& ListingTypes,
	const FString& Categories,
	const FString& Sellers,
	const FString& ExcludedSellers,
	const FString& Licenses)
{
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	TArray<FString> Formats;
	if (!FabToolsetJson::ResolveAssetFormatFilter(AssetFormats, Formats))
	{
		AsyncResult->SetError(UnknownFormatMessage);
		return AsyncResult;
	}

	// GetPtr rather than Get: see IFabModule::GetPtr.
	IFabModule* const FabModule = IFabModule::GetPtr();
	if (!FabModule)
	{
		AsyncResult->SetError(FabUnavailableMessage);
		return AsyncResult;
	}

	FFabCatalogSearchFilter Filter;
	Filter.Query = Keywords;
	Filter.SortBy = ResolveListingSort(SortBy);
	Filter.bFreeOnly = bFreeOnly;
	Filter.MaxResults = ResolveListingCount(Count);
	Filter.Cursor = Cursor;

	// Passed through unchecked, as in SearchFabMyLibrary: the route names the filter it rejects.
	Filter.ListingTypes = SplitFilterValues(ListingTypes);
	Filter.Categories = SplitFilterValues(Categories);
	Filter.Sellers = SplitFilterValues(Sellers);
	Filter.ExcludedSellers = SplitFilterValues(ExcludedSellers);
	Filter.Licenses = SplitFilterValues(Licenses);

	// No engine-version filter on purpose. The endpoint validates versions against its own list of
	// spellings and rejects anything else outright, and results already carry engineVersions - so
	// compatibility is answerable from a result without risking a search that fails entirely.
	Filter.AssetFormats = MoveTemp(Formats);

	// Held by a strong reference for the duration of the query: the completion runs on a later
	// tick, and nothing else in this scope keeps the result object reachable by the collector.
	const TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	FabModule->SearchCatalog(
		Filter,
		FFabCatalogSearchDelegate::CreateLambda(
			[ResultRef, Keywords](bool bOk, const FFabCatalogPage& Page, const FString& Error)
			{
				if (bOk)
				{
					ResultRef->SetValue(FabToolsetJson::SerializeCatalogPage(Keywords, Page, FFabEngineVersion::Running()));
				}
				else
				{
					ResultRef->SetError(Error);
				}
			}
		)
	);

	return AsyncResult;
}

/*static*/ UAsyncFunctionResultString* UFabToolset::GetFabListingDetails(const FString& ListingId)
{
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	// Argument errors ahead of module availability, as in InstallFabListing: they are the caller's
	// to fix either way, and reporting Fab unavailable would send it off retrying the wrong thing.
	if (ListingId.IsEmpty())
	{
		AsyncResult->SetError(TEXT(
			"listingId is required. Call search_fab_listings or search_fab_my_library and pass back "
			"the listingId from a result."));
		return AsyncResult;
	}

	// A malformed id means the caller built one instead of copying one. Rejected rather than sent:
	// this reaches a url path, and a fabricated id would come back as a 404 that reads like a
	// listing that does not exist.
	if (!FabToolsetJson::IsSafeIdentifier(ListingId))
	{
		AsyncResult->SetError(TEXT(
			"listingId must be copied unchanged from a search result, and that one was not. Call "
			"search_fab_listings and pass back the listingId it returns."));
		return AsyncResult;
	}

	IFabModule* const FabModule = IFabModule::GetPtr();
	if (!FabModule)
	{
		AsyncResult->SetError(FabUnavailableMessage);
		return AsyncResult;
	}

	const TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	FabModule->GetListingDetail(
		ListingId,
		FFabListingDetailDelegate::CreateLambda(
			[ResultRef](bool bOk, const FFabListingDetail& Detail, const FString& Error)
			{
				if (bOk)
				{
					ResultRef->SetValue(FabToolsetJson::SerializeListingDetail(Detail));
				}
				else
				{
					ResultRef->SetError(Error);
				}
			}
		)
	);

	return AsyncResult;
}

/*static*/ UAsyncFunctionResultString* UFabToolset::SearchFabMyLibrary(
	const FString& Keywords,
	const FString& AssetFormats,
	const FString& SortBy,
	int32 Count,
	const FString& Cursor,
	const FString& ListingTypes,
	const FString& Categories,
	const FString& Sellers,
	const FString& ExcludedSellers,
	const FString& Licenses)
{
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	TArray<FString> Formats;
	if (!FabToolsetJson::ResolveAssetFormatFilter(AssetFormats, Formats))
	{
		AsyncResult->SetError(UnknownFormatMessage);
		return AsyncResult;
	}

	IFabModule* const FabModule = IFabModule::GetPtr();
	if (!FabModule)
	{
		AsyncResult->SetError(FabUnavailableMessage);
		return AsyncResult;
	}

	FFabOwnedListingFilter Filter;
	Filter.Query = Keywords;
	Filter.SortBy = ResolveLibrarySort(SortBy);
	Filter.MaxResults = ResolveListingCount(Count);
	Filter.Cursor = Cursor;

	// Passed through unchecked: the route validates each against its own data and names the filter it
	// rejects, which is the error a caller can act on.
	Filter.ListingTypes = SplitFilterValues(ListingTypes);
	Filter.Categories = SplitFilterValues(Categories);
	Filter.Sellers = SplitFilterValues(Sellers);
	Filter.ExcludedSellers = SplitFilterValues(ExcludedSellers);
	Filter.Licenses = SplitFilterValues(Licenses);

	Filter.AssetFormats = MoveTemp(Formats);

	const TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	FabModule->SearchLibrary(
		Filter,
		FFabOwnedListingDelegate::CreateLambda(
			[ResultRef, Keywords](bool bOk, const FFabOwnedListingPage& Page, const FString& Error)
			{
				if (bOk)
				{
					ResultRef->SetValue(
						FabToolsetJson::SerializeOwnedListingPage(Keywords, Page, FFabEngineVersion::Running()));
				}
				else
				{
					ResultRef->SetError(Error);
				}
			}
		)
	);

	return AsyncResult;
}

/*static*/ UAsyncFunctionResultString* UFabToolset::InstallFabListing(
	const FString& ListingId,
	const FString& AssetFormat,
	const FString& EngineVersion,
	const FString& DistributionMethod,
	const FString& Title,
	const FString& FileId)
{
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	// Argument errors are reported ahead of module availability: they are the caller's to fix
	// either way, and "Fab is unavailable" would send it off retrying the wrong thing. Every
	// argument check sits here so that none of them depends on the module being loaded.
	if (ListingId.IsEmpty())
	{
		AsyncResult->SetError(TEXT(
			"listingId is required. Call search_fab_my_library, or search_fab_listings for a free listing, and pass back "
			"the listingId from a result with installOptions."));
		return AsyncResult;
	}

	// A malformed id means the caller built one instead of copying one. Rejected rather than
	// repaired, because a repaired id would quietly name something other than what was asked for -
	// and this one reaches a url path.
	if (!FabToolsetJson::IsSafeIdentifier(ListingId))
	{
		AsyncResult->SetError(TEXT(
			"listingId must be copied unchanged from a search result, and that one was not. Call search_fab_my_library, "
			"or search_fab_listings for a free listing, and pass back the listingId it returns."));
		return AsyncResult;
	}

	if (!FabToolsetJson::IsInstallableFormat(AssetFormat))
	{
		AsyncResult->SetError(TEXT(
			"assetFormat must be unreal-engine, glb, gltf, fbx, converted-files or metahuman, copied from one of "
			"the installOptions of a search_fab_my_library or search_fab_listings result. Those are the formats this "
			"editor installs."));
		return AsyncResult;
	}

	const bool bIsUnrealEngine = AssetFormat == TEXT("unreal-engine");

	// The Unreal format builds separately per engine version, so without one there is no build to
	// ask for. The choice was already made in the option the caller is copying from.
	if (bIsUnrealEngine && EngineVersion.IsEmpty())
	{
		AsyncResult->SetError(TEXT(
			"engineVersion is required for unreal-engine. Pass the engineVersion of the unreal-engine option "
			"in the search_fab_my_library or search_fab_listings result for this asset."));
		return AsyncResult;
	}

	// Optional for MetaHuman, whose versions Fab does not always list, and ignored by the formats
	// that have none - but held to the same rule wherever it is given.
	const bool bUsesEngineVersion = bIsUnrealEngine || AssetFormat == TEXT("metahuman");
	const FString RequestedVersion = bUsesEngineVersion ? EngineVersion : FString();
	const FFabEngineVersion RunningEngine = FFabEngineVersion::Running();
	if (!RequestedVersion.IsEmpty())
	{
		const FFabEngineVersion RequestedEngine = FFabEngineVersion::Parse(RequestedVersion);
		if (!RequestedEngine.IsValid())
		{
			AsyncResult->SetError(TEXT(
				"engineVersion must be copied unchanged from an installOptions entry of a search result, e.g. "
				"\"UE_5.6\", and that one was not."));
			return AsyncResult;
		}

		// Held to the rule the search results select with, so that a version picked out of
		// engineVersions by hand cannot fetch a build this editor would fail to load.
		if (RequestedEngine.IsNewerThan(RunningEngine))
		{
			AsyncResult->SetError(FString::Printf(
				TEXT("%ls is newer than this editor's UE_%d.%d, and content built for it would not load here. "
					 "Pass the engineVersion from the search result's installOptions instead."),
				*RequestedVersion,
				RunningEngine.Major,
				RunningEngine.Minor));
			return AsyncResult;
		}
	}

	// An asset pack and a code plugin resolve to the same kind of download and install to different
	// places, so this cannot be guessed or defaulted. A wrong value would not fail: it would unpack
	// a plugin's source and binaries into the project's Content directory, mount nothing, and report
	// a started install. Every other format installs as content.
	const FabToolsetJson::EFabInstallKind InstallKind = bIsUnrealEngine
		? FabToolsetJson::GetInstallKind(DistributionMethod)
		: FabToolsetJson::EFabInstallKind::Content;
	if (InstallKind == FabToolsetJson::EFabInstallKind::Unsupported)
	{
		AsyncResult->SetError(TEXT(
			"distributionMethod must be asset_pack or code_plugin for unreal-engine, copied unchanged from the "
			"unreal-engine option of the search_fab_my_library or search_fab_listings result for this asset. It decides "
			"how the asset is installed and cannot be worked out from the other values. complete_project is a whole "
			"project, which this tool does not install."));
		return AsyncResult;
	}

	// Compiled code loads only in the engine it was built for, so an older build is refused here too.
	if (InstallKind == FabToolsetJson::EFabInstallKind::Plugin
		&& RunningEngine.IsNewerThan(FFabEngineVersion::Parse(RequestedVersion)))
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("A code plugin must be built for this editor's UE_%d.%d, and %ls is older. Its compiled modules "
				 "would not load. Tell the user this listing has no build for this engine yet."),
			RunningEngine.Major,
			RunningEngine.Minor,
			*RequestedVersion));
		return AsyncResult;
	}

	// Rejected rather than ignored. unreal-engine installs as one build and never offers a choice, so
	// a fileId here usually means the file was chosen for another format - and ignoring it would
	// report a started install of something other than the file the user picked.
	if (bIsUnrealEngine && !FileId.IsEmpty())
	{
		AsyncResult->SetError(TEXT(
			"fileId does not apply to unreal-engine, which installs as one build and never returns \"choose-file\". "
			"Call again without fileId, or with the assetFormat whose \"choose-file\" result it came from."));
		return AsyncResult;
	}

	if (!FileId.IsEmpty() && !FabToolsetJson::IsSafeIdentifier(FileId))
	{
		AsyncResult->SetError(TEXT(
			"fileId must be copied unchanged from a \"choose-file\" result, and that one was not. Call again "
			"without fileId to list the files."));
		return AsyncResult;
	}

	// Bounded and stripped rather than rejected: this is the name the editor shows while downloading,
	// so an unusable one costs the user a nameless notification, not a failed install. The
	// Interchange import also names its folder after it, through a sanitizer that replaces every
	// path character, so it is held to display rules rather than to IsSafeIdentifier.
	const FString DisplayTitle = FabToolsetJson::SanitizeDisplayTitle(Title, ListingId);

	IFabModule* const FabModule = IFabModule::GetPtr();
	if (!FabModule)
	{
		AsyncResult->SetError(FabUnavailableMessage);
		return AsyncResult;
	}

	// Held by a strong reference for the duration of the resolve: the completion runs on a later
	// tick, and nothing else in this scope keeps the result object reachable by the garbage
	// collector.
	const TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	FFabDownloadInfoRequest Request;
	Request.ListingUid = ListingId;
	Request.AssetFormat = AssetFormat;
	Request.EngineVersion = RequestedVersion;

	FabModule->GetDownloadInfo(
		Request,
		FFabDownloadInfoDelegate::CreateLambda(
			[ResultRef, ListingId, AssetFormat, RequestedVersion, FileId, DisplayTitle, InstallKind, bIsUnrealEngine](
				bool bOk, const FFabDownloadInfo& Info, const FString& Error)
			{
				if (!bOk)
				{
					ResultRef->SetError(Error);
					return;
				}

				// Declared out here because Download may point into it, and is read after the branch
				// that fills it.
				TArray<FFabResolvedDownload> Importable;
				const FFabResolvedDownload* Download = nullptr;
				FString AssetType;

				if (bIsUnrealEngine)
				{
					// A manifest is what the Unreal format resolves to. A plain file handed to the pack
					// or plugin workflow would be fetched as though it were a chunked pack and fail inside
					// BuildPatchServices, with nothing to tell the user.
					Download = Info.Downloads.FindByPredicate(
						[](const FFabResolvedDownload& Candidate) { return Candidate.IsManifest(); });
					if (!Download)
					{
						ResultRef->SetError(TEXT(
							"Fab resolved this listing to files rather than to an Unreal Engine build, which this tool does not install."));
						return;
					}

					// The download's shape rather than the asset's category: a code plugin and an
					// asset pack are both BuildPatchServices manifests, and this is what selects the
					// pack workflow inside InstallAsset. The plugin path does not read it at all.
					AssetType = TEXT("unreal-engine");
				}
				else
				{
					// Only the files an import workflow can take. A converted-files download mixes
					// formats, and offering a usdz as a choice would lead to an import that brings in
					// nothing.
					TArray<FString> SkippedNames;
					for (const FFabResolvedDownload& Candidate : Info.Downloads)
					{
						if (!Candidate.IsManifest() && !FabToolsetJson::GetImportAssetType(AssetFormat, Candidate.FileName).IsEmpty())
						{
							Importable.Add(Candidate);
						}
						else
						{
							SkippedNames.Add(Candidate.FileName);
						}
					}

					if (Importable.IsEmpty())
					{
						// MetaHuman takes a file of any name, so for it an empty list can only mean every
						// download was a manifest, and advice about file types would point the wrong way.
						if (AssetFormat == TEXT("metahuman"))
						{
							ResultRef->SetError(TEXT(
								"Fab resolved this MetaHuman format to an Unreal Engine build manifest rather than a file, "
								"which this tool does not install. Try another of the listing's installOptions, or install "
								"it from the Fab tab."));
							return;
						}

						ResultRef->SetError(FString::Printf(
							TEXT("Fab resolved this format to files the editor does not import (%ls). glb, gltf, fbx and "
								 "zip files are imported for these formats."),
							*FString::Join(SkippedNames, TEXT(", "))));
						return;
					}

					if (!FileId.IsEmpty())
					{
						// Held to the same rule as the choice that hands fileIds out. Where Fab repeats an
						// id, the first match could be a file other than the one the user picked.
						if (Importable.Num() > 1 && !FabToolsetJson::HasDistinctFileIds(Importable))
						{
							ResultRef->SetError(IndistinctFileIdsMessage);
							return;
						}

						Download = Importable.FindByPredicate(
							[&FileId](const FFabResolvedDownload& Candidate) { return Candidate.ArtifactId == FileId; });
						if (!Download)
						{
							ResultRef->SetError(TEXT(
								"That fileId is not one of this format's files. Call again without fileId to list them."));
							return;
						}
					}
					else if (Importable.Num() == 1)
					{
						Download = &Importable[0];
					}
					else
					{
						// A choice whose fileIds cannot be passed back would send the caller round the
						// same choice on every answer, so it is refused rather than offered.
						if (!FabToolsetJson::HasDistinctFileIds(Importable))
						{
							ResultRef->SetError(IndistinctFileIdsMessage);
							return;
						}

						// Several files and no way to tell which one the user wants from anything but
						// their names, so nothing starts until the caller has asked.
						ResultRef->SetValue(FabToolsetJson::SerializeChooseFile(ListingId, AssetFormat, DisplayTitle, Importable));
						return;
					}

					AssetType = FabToolsetJson::GetImportAssetType(AssetFormat, Download->FileName);
				}

				// Copies what it needs, because Info and Importable end with this callback and the gltf path
				// below installs on a later tick.
				const auto Install = [ResultRef, ListingId, AssetFormat, RequestedVersion, DisplayTitle, InstallKind, AssetType,
					Namespace = Info.Namespace, Chosen = *Download](bool bIsQuixel)
				{
					// Re-fetched rather than captured: this runs on a later tick, by which point the
					// module may have been torn down.
					IFabModule* const InstallModule = IFabModule::GetPtr();
					if (!InstallModule)
					{
						ResultRef->SetError(FabUnavailableMessage);
						return;
					}

					// Asked before handing over, because the install entry points drop a duplicate with
					// only a log line and return void. Without this, a second call - or a call for
					// something the user already started in the Fab tab - would report a download that
					// never began.
					if (InstallModule->IsAssetOperationInProgress(ListingId))
					{
						ResultRef->SetValue(
							FabToolsetJson::SerializeInstallAlreadyRunning(ListingId, AssetFormat, DisplayTitle));
						return;
					}

					// The signed url expires within minutes: long enough to wait out one detail request,
					// not to be kept, so nothing holds it past this hand-over.
					FFabAssetMetadata Metadata;

					// The listing uid, as the Fab tab passes it. It keys the in-flight table, so the two
					// cannot start the same asset at once, and the record that View in Fab opens as a
					// listing page. It reaches a directory name too, but only now that download-info has
					// resolved it, so it is one Fab issued.
					Metadata.AssetId = ListingId;
					Metadata.AssetNamespace = Namespace;

					// What the editor's download notification shows, and the Interchange import's folder
					// name. The download response carries no title, so the caller's copy of the one its
					// search returned is the only one that reaches here.
					Metadata.AssetName = DisplayTitle;
					Metadata.AssetType = AssetType;
					Metadata.DistributionPointBaseUrls = Chosen.DistributionPointBaseUrls;
					Metadata.IsQuixel = bIsQuixel;

					if (InstallKind == FabToolsetJson::EFabInstallKind::Plugin)
					{
						// Project rather than engine, and not the caller's choice. An engine install
						// writes into the shared engine directory and then needs the plugin enabling in
						// the .uproject; a project install is discovered on the next restart and is
						// undone by deleting a directory. The web app offers both because a person is
						// choosing.
						InstallModule->InstallPlugin(Chosen.DownloadUrl, Metadata, /*bInstallToEngine*/ false);
					}
					else
					{
						InstallModule->InstallAsset(Chosen.DownloadUrl, Metadata);
					}

					// Both return nothing, and a workflow leaves the in-flight table only on a later tick, so
					// an asset missing from it here is one whose install never started.
					if (!InstallModule->IsAssetOperationInProgress(ListingId))
					{
						ResultRef->SetError(TEXT(
							"The editor did not start this install, and its log says why. Tell the user it did not start. "
							"They can try installing it from the Fab tab."));
						return;
					}

					ResultRef->SetValue(FabToolsetJson::SerializeInstallStarted(
						ListingId, AssetFormat, RequestedVersion, DisplayTitle, InstallKind));
				};

				// Only a gltf zip reaches the Megascans import, which unzips whatever it is given, so only that
				// needs to know whether the listing is one. download-info does not say; listing detail does,
				// through its seller. Asked only once one file is chosen, so a "choose-file" answer costs no
				// detail request.
				if (AssetFormat != TEXT("gltf") || !FPaths::GetExtension(Download->FileName).Equals(TEXT("zip"), ESearchCase::IgnoreCase))
				{
					Install(false);
					return;
				}

				IFabModule* const DetailModule = IFabModule::GetPtr();
				if (!DetailModule)
				{
					ResultRef->SetError(FabUnavailableMessage);
					return;
				}

				DetailModule->GetListingDetail(
					ListingId,
					FFabListingDetailDelegate::CreateLambda(
						[Install](bool bOk, const FFabListingDetail& Detail, const FString& /*Error*/)
						{
							// A failed lookup installs through the generic import rather than failing the install:
							// detail refuses a listing that is no longer public, which its owner can still download.
							Install(bOk && Detail.bIsQuixel);
						}
					)
				);
			}
		)
	);

	return AsyncResult;
}

/*static*/ UAsyncFunctionResultString* UFabToolset::FabSignIn()
{
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	IFabModule* const FabModule = IFabModule::GetPtr();
	if (!FabModule)
	{
		AsyncResult->SetError(FabUnavailableMessage);
		return AsyncResult;
	}

	// SignIn fails before any network request, when this editor has no EOS platform - Emporium
	// editors and commandlets - and that lasts for the session. So the message names no network
	// cause, says a retry cannot help, and points at the tools that work without sign-in.
	if (!FabModule->SignIn())
	{
		AsyncResult->SetError(TEXT(
			"Fab sign-in cannot be started in this editor session, and calling fab_sign_in again will fail the same "
			"way. Tell the user that Fab sign-in is not available in this editor, so search_fab_my_library and "
			"install_fab_listing cannot be used here. search_fab_listings and get_fab_listing_details do not need "
			"sign-in and still work."));
		return AsyncResult;
	}

	AsyncResult->SetValue(FabToolsetJson::SerializeSignInStarted());
	return AsyncResult;
}

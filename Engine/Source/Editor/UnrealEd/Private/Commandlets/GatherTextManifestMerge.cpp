// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GatherTextManifestMerge.h"

#include "GatherTextLocRecord.h"
#include "Internationalization/InternationalizationManifest.h"
#include "LocTextHelper.h"
#include "Logging/StructuredLog.h"

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextManifestMerge, Log, All);

namespace GatherTextManifestMerge
{
	static constexpr int32 LocalizationLogIdentifier = 304;
}

namespace UE::GatherText
{
	void MergePreviousManifest(const FLocTextHelper& InPreviousManifestHelper, const FTextSites& InPreviousSites, const FString& InSourceBasePath, const FPreviousManifestOwners& InOwners,
		FLocTextHelper& InOutManifestHelper, FTextSites& InOutSites, FMergePreviousManifestStats& OutStats)
	{
		OutStats = FMergePreviousManifestStats();

		// The files that can't be resolved, but were gathered again: what writes them gathers them in full (eg, a string table imported again
		// has all its rows), so their previous text is replaced. They're found in the Sites gathered again, as the gather steps can't tell them.
		TSet<FString> GatheredUnresolvedFiles;
		for (const TPair<FTextSite, TSet<FManifestTextId>>& SitePair : InOutSites.GetSites())
		{
			if (SitePair.Key.Type == FTextSite::EType::UnresolvedFile)
			{
				GatheredUnresolvedFiles.Add(SitePair.Key.Path);
			}
		}

		auto ShouldKeepSite = [&InSourceBasePath, &InOwners, &GatheredUnresolvedFiles](const FTextSite& InSite)
		{
			switch (InSite.Type)
			{
			case FTextSite::EType::Package:
				// An external package (eg, an actor) is checked by itself, so its text is dropped when it's deleted even if its world didn't change
				return InOwners.FilteredPackages.Contains(InSite.GetOwnerPath()) && !InOwners.GatheredPackages.Contains(InSite.GetOwnerPath());

			case FTextSite::EType::File:
			{
				const FString Filename = ResolveSiteFilePath(InSite.Path, InSourceBasePath);
				return InOwners.FilteredFiles.Contains(Filename) && !InOwners.GatheredFiles.Contains(Filename);
			}

			default:
				// Kept unless gathered again, as its file can't be checked (its text may be stale until then, or the next full gather)
				return !GatheredUnresolvedFiles.Contains(InSite.Path);
			}
		};

		// The texts that a kept previous Site has, and those that any previous Site has
		TSet<FManifestTextId> KeptTextIds;
		TSet<FManifestTextId> PreviousTextIds;
		for (const TPair<FTextSite, TSet<FManifestTextId>>& SitePair : InPreviousSites.GetSites())
		{
			PreviousTextIds.Append(SitePair.Value);
			if (!ShouldKeepSite(SitePair.Key))
			{
				++OutStats.NumDroppedSites;
				continue;
			}

			++OutStats.NumKeptSites;
			KeptTextIds.Append(SitePair.Value);
			InOutSites.Append(SitePair.Key, SitePair.Value);
		}

		// The source locations that are logged as having no Site, so that each is only logged once
		TSet<FString> LoggedSourceLocations;

		// Dependencies don't need checking here: the previous manifest was trimmed of their entries when it was saved, and the merged manifest is
		// trimmed again when it's saved (see FLocTextHelper::TrimManifest), and its Sites with it
		InPreviousManifestHelper.EnumerateSourceTexts([&InOutManifestHelper, &KeptTextIds, &PreviousTextIds, &LoggedSourceLocations, &OutStats](TSharedRef<FManifestEntry> InEntry)
		{
			for (const FManifestContext& Context : InEntry->Contexts)
			{
				const FManifestTextId TextId(InEntry->Namespace, Context);
				if (!KeptTextIds.Contains(TextId))
				{
					if (PreviousTextIds.Contains(TextId))
					{
						++OutStats.NumDroppedContexts;
						continue;
					}

					// No previous Site has it (eg, its source location isn't one that a gather step writes), so it can't be told whether its Site
					// changed: it's kept, as before Sites were recorded
					++OutStats.NumContextsWithoutSite;
					bool bIsAlreadyLogged = false;
					LoggedSourceLocations.Add(Context.SourceLocation, &bIsAlreadyLogged);
					if (!bIsAlreadyLogged)
					{
						UE_LOGFMT(LogGatherTextManifestMerge, Warning, "The text for namespace '{locNamespace}' and key '{locKey}' at '{location}' has no Site in the previous localization record file, so the package or file it comes from is unknown and its text is kept.",
							("locNamespace", *InEntry->Namespace.GetString()),
							("locKey", *Context.Key.GetString()),
							("location", *Context.SourceLocation),
							("id", GatherTextManifestMerge::LocalizationLogIdentifier)
						);
					}
				}

				++OutStats.NumKeptContexts;
				InOutManifestHelper.AddSourceText(InEntry->Namespace, InEntry->Source, Context, &Context.SourceLocation);
			}
			return true;
		}, /*InCheckDependencies*/false);
	}
}

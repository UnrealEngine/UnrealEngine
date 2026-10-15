// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogVerbosity.h"
#include "ULangUEUtils.h"
#include "uLang/Diagnostics/Diagnostics.h"

namespace uLang
{
class CAstNode;
}

namespace Verse
{
// NOTE: (yiliang.siew) This can't just be a using declaration for `uLang::SBuildStatistics` because it would introduce ADL issues
// since `uLang::Swap`/`uLang::Invoke` interfere with a bunch of things being used.
struct AUTORTFM_ENABLE FBuildStatistics
{
	FBuildStatistics()
	{
	}

	FBuildStatistics(const uLang::SBuildStatistics& Other)
		: NumEntitlementSubclasses(Other.NumEntitlementSubclasses)
		, NumFunctions(Other.NumFunctions)
		, NumClasses(Other.NumClasses)
		, NumTopLevelDefinitions(Other.NumTopLevelDefinitions)
		, NumUsesOfExperimentalDefinitions(Other.UsesOfExperimentalDefinitions.Num())
		, NumUsesOfDeprecatedDefinitions(Other.UsesOfDeprecatedDefinitions.Num())
		, NumUsesOfDiscontinuedDefinitions(Other.UsesOfDiscontinuedDefinitions.Num())
	{
		for (const uLang::CUTF8String& UseOfExperimentalDefinition : Other.UsesOfExperimentalDefinitions)
		{
			UsedExperimentalDefinitions.Emplace(FULangConversionUtils::ULangStrToFUtf8StringView(UseOfExperimentalDefinition));
		}
		for (const uLang::CUTF8String& UseOfDeprecatedDefinition : Other.UsesOfDeprecatedDefinitions)
		{
			UsedDeprecatedDefinitions.Emplace(FULangConversionUtils::ULangStrToFUtf8StringView(UseOfDeprecatedDefinition));
		}
		for (const uLang::CUTF8String& UseOfDiscontinuedDefinition : Other.UsesOfDiscontinuedDefinitions)
		{
			UsedDiscontinuedDefinitions.Emplace(FULangConversionUtils::ULangStrToFUtf8StringView(UseOfDiscontinuedDefinition));
		}
		MissingEntitlements.Reserve(Other.MissingEntitlements.Num());
		for (const uLang::CUTF8String& MissingEntitlement : Other.MissingEntitlements)
		{
			MissingEntitlements.Emplace(FULangConversionUtils::ULangStrToFUtf8StringView(MissingEntitlement));
		}
		ExportedMetadata.Reserve(Other.ExportedMetadata.Num());
		for (const uLang::SExportedMetadata& Entry : Other.ExportedMetadata)
		{
			ExportedMetadata.Add({FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Entry.Category)),
				FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Entry.Key)),
				FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Entry.Value)),
				FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Entry.SourceFilePath))});
		}
		DeprecatedTypeMarkers.Reserve(Other.DeprecatedTypeMarkers.Num());
		for (const uLang::SDeprecatedTypeMarker& Marker : Other.DeprecatedTypeMarkers)
		{
			DeprecatedTypeMarkers.Add({FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Marker.PackageName)),
				FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Marker.PackageRelativePath)),
				FUtf8String(FULangConversionUtils::ULangStrToFUtf8StringView(Marker.QualifiedName)),
				Marker.bPackageAllowsNative,
				Marker.bDiscontinued});
		}
	}

	/// The module-scoped persistent `var`s each package declares, by full Verse path, keyed by Verse package name,
	/// and their totals.
	uint32 NumPersistentWeakMaps = 0;
	uint32 NumPersistentExternalWriteWeakMaps = 0;
	TMap<FString, TArray<FName>> PersistentWeakMapsByPackage;
	TMap<FString, TArray<FName>> PersistentExternalWriteWeakMapsByPackage;

	uint32 NumEntitlementSubclasses = 0;
	uint32 NumFunctions = 0;
	uint32 NumClasses = 0;
	uint32 NumTopLevelDefinitions = 0;
	uint32 NumUsesOfExperimentalDefinitions = 0;
	uint32 NumUsesOfDeprecatedDefinitions = 0;
	uint32 NumUsesOfDiscontinuedDefinitions = 0;
	TSet<FUtf8String> UsedExperimentalDefinitions;
	TSet<FUtf8String> UsedDeprecatedDefinitions;
	TSet<FUtf8String> UsedDiscontinuedDefinitions;
	TArray<FUtf8String> MissingEntitlements;

	struct FExportedMetadataEntry
	{
		FUtf8String Category;
		FUtf8String Key;
		FUtf8String Value;
		FUtf8String SourceFilePath;
	};
	TArray<FExportedMetadataEntry> ExportedMetadata;

	/// Mirror of uLang::SDeprecatedTypeMarker; see its documentation.
	struct FDeprecatedTypeMarkerEntry
	{
		FUtf8String PackageName;
		FUtf8String PackageRelativePath;
		FUtf8String QualifiedName;
		bool bPackageAllowsNative = false;
		bool bDiscontinued = false;
	};
	TArray<FDeprecatedTypeMarkerEntry> DeprecatedTypeMarkers;
};

struct AUTORTFM_ENABLE FDiagnosticInfo
{
	uint16_t ReferenceCode = 0;
	ELogVerbosity::Type Severity = ELogVerbosity::NoLogging;
	FString Message;

	bool operator==(const FDiagnosticInfo& Other) const { return ReferenceCode == Other.ReferenceCode && Severity == Other.Severity && Message == Other.Message; }
	bool operator!=(const FDiagnosticInfo& Other) const { return !(*this == Other); }

	VERSEVMCODEGEN_API FString ToString() const;
};

/**
 * The position of a diagnostic, as intended to be shown to an end user.
 * The row and column values are one-indexed, since traditional editors show line and column values starting from one.
 * (Internally, other locus classes generally use zero-indexed row and columns.)
 */
struct AUTORTFM_ENABLE FDiagnosticLocus
{
	AUTORTFM_DISABLE VERSEVMCODEGEN_API static FDiagnosticLocus Make(const uLang::CAstNode* AstNode);

	FString FilePath;
	FIntPoint RowSpan = FIntPoint::ZeroValue;
	FIntPoint ColSpan = FIntPoint::ZeroValue;
	FString OptionalAssetLocus;

	bool operator==(const FDiagnosticLocus& Other) const { return FilePath == Other.FilePath && RowSpan == Other.RowSpan && ColSpan == Other.ColSpan; }
	bool operator!=(const FDiagnosticLocus& Other) const { return !(*this == Other); }

	VERSEVMCODEGEN_API FString ToString() const;
};

struct AUTORTFM_ENABLE FDiagnostic
{
	FDiagnosticInfo Info;
	FDiagnosticLocus Location;

	bool operator==(const FDiagnostic& Other) const { return Info == Other.Info && Location == Other.Location; }
	bool operator!=(const FDiagnostic& Other) const { return !(*this == Other); }

	bool IsBuildFailure() const { return Info.Severity == ELogVerbosity::Error || Info.Severity == ELogVerbosity::Fatal; }

	VERSEVMCODEGEN_API FString ToString() const;
};

} // namespace Verse

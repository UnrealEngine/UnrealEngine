// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Object.h"
#include "MetaHumanVerificationReport.generated.h"

/** The status returned by running a set of MetaHuman compatibility tests against an asset */
UENUM(BlueprintType)
enum class EMetaHumanVerificationResult : uint8
{
	Pass,
	Fail
};

// TODO: I think we need to have report entries rather than just FText here as we want to handle links and asset
//   references in the entries, and the report might need to be deconstructed by the UI to present differently.

/** A report generated when an asset is tested for MetaHuman compatibility */
UCLASS(BlueprintType)
class METAHUMANSDKEDITOR_API UMetaHumanVerificationReport : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Set the subject for the report, typically the name of the asset being tested
	 *
	 * @param InSubject The Name to appear in the title of the report
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	void SetSubject(const FString& InSubject);

	/**
	 * Adds a user-facing message to appear in the report. This will not flag the report as containing warnings or as
	 * having failed.
	 *
	 * @param Message The localized informational message
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	void AddInfo(const FText& Message);

	/**
	 * Adds a user-facing message to appear in the report. This will flag the report as containing warnings but will
	 * not flag it as having failed.
	 *
	 * @param Message The localized warning message
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	void AddWarning(const FText& Message);

	/**
	 * Adds a user-facing message to appear in the report. This will flag the report as containing warnings and as
	 * having failed.
	 *
	 * @param Message The localized error message
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	void AddError(const FText& Message);

	/** Generates an HTML representation of the report */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	FString GenerateHtmlReport() const;

	/** Generates a JSON representation of the report */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	FString GenerateJsonReport() const;

	/** Generates a plain text representation of the report */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	FString GenerateRawReport() const ;

	/** Determine whether the report represents a successful verification or not */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	EMetaHumanVerificationResult GetReportResult() const;

	/** Determine whether the report contains non-informational messages */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman SDK | Verification ")
	bool HasWarnings() const;

private:
	UPROPERTY()
	FString Subject;

	UPROPERTY()
	TArray<FText> Infos;

	UPROPERTY()
	TArray<FText> Warnings;

	UPROPERTY()
	TArray<FText> Errors;
};

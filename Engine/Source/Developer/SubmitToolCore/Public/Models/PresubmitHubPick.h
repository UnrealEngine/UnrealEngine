// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/// One preflight a Presubmit Hub suggestion offers for a changelist.
struct FPresubmitHubPick
{
	int32 Rank = 0;
	FString Template;
	FString Name;
	FString Confidence;
	FString Reason;

	/// Why the hub offers it: "submittool-default", "knowledgebase" or "team-rule".
	FString Source;

	/// The file pattern that best predicts the template, such as "extpath:.cpp@Engine/Source/Programs". Empty when the hub gave none.
	FString Signal;

	/// Past shelves with the same signal, how many of them ran the template, and on how many of those it failed. 0 when unknown.
	int32 SimilarShelves = 0;
	int32 RanShelves = 0;
	int32 FailedShelves = 0;

	/// True once the hub's full detail for the pick was read, which holds the fields below.
	bool bHasDetail = false;

	/// How well the counts back SubmitTool's own pick: "strong", "moderate", "weak" or "disagree". Empty when there is no data.
	FString AgreementLevel;

	/// The smoothed share of similar shelves that ran the template. The agreement's for the first pick, the evidence's for the rest.
	double Score = -1.0;

	/// The template's usual share, to compare Score against.
	double BaseRate = 0.0;

	/// "strong", "moderate" or "weak" for a pick the data backs. Empty when there is no evidence.
	FString EvidenceStrength;

	/// False when the data alone would not suggest the pick, such as a team rule that forces it.
	bool bCounted = true;

	/// How much likelier shelves with that pattern fail than the template's baseline. 0 when unknown.
	double Lift = 0.0;

	/// How many shelved files SubmitTool's rule matched, for a "submittool-default" pick. 0 when unknown.
	int32 MatchedFileCount = 0;

	/// What differs from the template's defaults, in words.
	TArray<FString> Changes;

	/// Horde's New Job page with the template and options filled in, relative to the Horde address. Empty when the hub gave none.
	FString LaunchUrl;

	/// Template options such as "additional-tasks.localization-preview" -> "true".
	TMap<FString, FString> Parameters;
};

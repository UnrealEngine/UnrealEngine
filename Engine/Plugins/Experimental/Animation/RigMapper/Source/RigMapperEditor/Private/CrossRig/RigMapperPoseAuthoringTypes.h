// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CrossRig/RigMapperCrossRigPose.h"
#include "RigMapperDefinition.h"
#include "UObject/SoftObjectPath.h"

enum class ERigMapperAuthoringProvider : uint8
{
	RawCurves,
	ControlCurves,
	AnimationFrame
};

enum class ERigMapperAuthoringRule : uint8
{
	Independent,
	CombinedExpression
};

/** Authored scalar channel. Inclusion in a mapping is independent of its displayed value. */
struct FRigMapperAuthoringChannel
{
	FString Name;
	FString Origin;
	double Value = 0.0;
	double NeutralValue = 0.0;
	double SliderMin = 0.0;
	double SliderMax = 1.0;
	double MixerWeight = 1.0;
	bool bIncluded = false;
	bool bEditable = true;
};

struct FRigMapperAuthoringRigSettings
{
	FSoftObjectPath Mesh;
	FSoftObjectPath ControlRig;
	FSoftObjectPath PostProcessAnimBlueprint;
	FSoftObjectPath PoseAsset;
	FSoftObjectPath Animation;
	ERigMapperAuthoringProvider Provider = ERigMapperAuthoringProvider::RawCurves;
	double TimeSeconds = 0.0;
	bool bFrozenFrame = false;
};

struct FRigMapperAuthoringSide
{
	FRigMapperAuthoringRigSettings Settings;
	TArray<FRigMapperAuthoringChannel> Channels;
	FRigMapperPoseSnapshot Neutral;
};

/** Complete replay state is separate from the selected values used as fitting evidence. */
struct FRigMapperAuthoringExampleReplay
{
	FString Label;
	FRigMapperAuthoringRigSettings SourceSettings;
	FRigMapperAuthoringRigSettings TargetSettings;
	FRigMapperPoseSnapshot SourcePose;
	FRigMapperPoseSnapshot TargetPose;
};

/** Persisted separately from the runtime definition. Preview objects never belong to this data. */
struct FRigMapperPoseAuthoringSession
{
	static constexpr int32 SchemaVersion = 1;

	FGuid GroupId = FGuid::NewGuid();
	FString DefinitionPath;
	FString Label = TEXT("Pose mapping");
	ERigMapperAuthoringRule Rule = ERigMapperAuthoringRule::Independent;
	FRigMapperAuthoringSide Source;
	FRigMapperAuthoringSide Target;
	TArray<FRigMapperPosePair> Examples;
	TArray<FRigMapperAuthoringExampleReplay> ExampleReplays;
};

/** Validated runtime primitives to add to a live graph; no live graph objects are held here. */
struct FRigMapperPoseMappingProposal
{
	FGuid GroupId;
	TArray<FString> Inputs;
	FRigMapperFeatureDefinitions Features;
	TMap<FString, FString> Outputs;
	FString Summary;
};

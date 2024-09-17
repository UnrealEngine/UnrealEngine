// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifdef __cplusplus

#include "HLSLTypeAliases.h"

namespace UE::HLSL
{
#endif

struct FBankRecordHeader
{
	uint BoneCount;
	uint FrameCount;

	float SampleRate;
	float PlayRate;

	float CurrentTime;
	float PreviousTime;

	uint TransformOffset	: 29;
	uint Playing			: 1;
	uint Interpolating		: 1;
	uint HasScale			: 1;
};

struct FBankBlockHeader
{
	uint BlockLocalIndex;
	uint BlockBoneCount;
	uint BlockTransformOffset;
	uint BankRecordOffset;
};

struct FBankScatterHeader
{
	uint BlockLocalIndex;
	uint BlockSrcTransformOffset;
	uint BlockDstTransformOffset;
	uint BlockTransformCount : 8;
	uint TotalTransformCount : 24;
};

#define ANIM_BANK_FLAG_NONE			0x0
#define ANIM_BANK_FLAG_LOOPING		0x1
#define ANIM_BANK_FLAG_AUTOSTART	0x2

#ifdef __cplusplus
} // namespace UE::HLSL

#define REF_POSE_TRANSFORM_PROVIDER_GUID 0x665207E7, 0x449A4FB1, 0xA298F7AD, 0x8F989B11
#define ANIM_RUNTIME_TRANSFORM_PROVIDER_GUID 0xF1508490, 0xFCC24BB9, 0xA9F277B3, 0x1AF766F0

#endif

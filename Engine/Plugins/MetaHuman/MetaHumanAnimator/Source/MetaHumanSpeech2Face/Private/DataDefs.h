// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

struct RigControlLimits
{
	float Min;
	float Max;
};

struct RigControlInfo
{
	FString Name;
	RigControlLimits ModelLimits;
	RigControlLimits RigLimits;
};

static inline const TArray<FString> BlinkRigControlNames = {
	"CTRL_L_eye_blink.ty",
	"CTRL_R_eye_blink.ty"
};

static inline const TArray<FString> RigControlNames = {
	"CTRL_L_brow_down.ty",
	"CTRL_R_brow_down.ty",
	"CTRL_L_brow_lateral.ty",
	"CTRL_R_brow_lateral.ty",
	"CTRL_L_brow_raiseIn.ty",
	"CTRL_R_brow_raiseIn.ty",
	"CTRL_L_brow_raiseOut.ty",
	"CTRL_R_brow_raiseOut.ty",
	"CTRL_L_eye_blink.ty",
	"CTRL_R_eye_blink.ty",
	"CTRL_L_eye_squintInner.ty",
	"CTRL_R_eye_squintInner.ty",
	"CTRL_L_eye_cheekRaise.ty",
	"CTRL_R_eye_cheekRaise.ty",
	"CTRL_L_nose.ty",
	"CTRL_R_nose.ty",
	"CTRL_L_nose.tx",
	"CTRL_R_nose.tx",
	"CTRL_L_nose_nasolabialDeepen.ty",
	"CTRL_R_nose_nasolabialDeepen.ty",
	"CTRL_C_mouth.tx",
	"CTRL_L_mouth_upperLipRaise.ty",
	"CTRL_R_mouth_upperLipRaise.ty",
	"CTRL_L_mouth_lowerLipDepress.ty",
	"CTRL_R_mouth_lowerLipDepress.ty",
	"CTRL_L_mouth_cornerPull.ty",
	"CTRL_R_mouth_cornerPull.ty",
	"CTRL_L_mouth_stretch.ty",
	"CTRL_R_mouth_stretch.ty",
	"CTRL_L_mouth_dimple.ty",
	"CTRL_R_mouth_dimple.ty",
	"CTRL_L_mouth_cornerDepress.ty",
	"CTRL_R_mouth_cornerDepress.ty",
	"CTRL_L_mouth_purseU.ty",
	"CTRL_R_mouth_purseU.ty",
	"CTRL_L_mouth_purseD.ty",
	"CTRL_R_mouth_purseD.ty",
	"CTRL_L_mouth_towardsU.ty",
	"CTRL_R_mouth_towardsU.ty",
	"CTRL_L_mouth_towardsD.ty",
	"CTRL_R_mouth_towardsD.ty",
	"CTRL_L_mouth_funnelU.ty",
	"CTRL_R_mouth_funnelU.ty",
	"CTRL_L_mouth_funnelD.ty",
	"CTRL_R_mouth_funnelD.ty",
	"CTRL_L_mouth_lipsTogetherU.ty",
	"CTRL_R_mouth_lipsTogetherU.ty",
	"CTRL_L_mouth_lipsTogetherD.ty",
	"CTRL_R_mouth_lipsTogetherD.ty",
	"CTRL_L_mouth_lipBiteU.ty",
	"CTRL_R_mouth_lipBiteU.ty",
	"CTRL_L_mouth_lipBiteD.ty",
	"CTRL_R_mouth_lipBiteD.ty",
	"CTRL_L_mouth_sharpCornerPull.ty",
	"CTRL_R_mouth_sharpCornerPull.ty",
	"CTRL_L_mouth_pushPullU.ty",
	"CTRL_R_mouth_pushPullU.ty",
	"CTRL_L_mouth_pushPullD.ty",
	"CTRL_R_mouth_pushPullD.ty",
	"CTRL_L_mouth_cornerSharpnessU.ty",
	"CTRL_R_mouth_cornerSharpnessU.ty",
	"CTRL_L_mouth_cornerSharpnessD.ty",
	"CTRL_R_mouth_cornerSharpnessD.ty",
	"CTRL_L_mouth_lipsRollU.ty",
	"CTRL_R_mouth_lipsRollU.ty",
	"CTRL_L_mouth_lipsRollD.ty",
	"CTRL_R_mouth_lipsRollD.ty",
	"CTRL_C_jaw.ty",
	"CTRL_C_jaw.tx",
	"CTRL_C_jaw_fwdBack.ty",
	"CTRL_L_jaw_ChinRaiseD.ty",
	"CTRL_R_jaw_ChinRaiseD.ty",
	"CTRL_C_tongue_move.ty",
	"CTRL_C_tongue_move.tx",
	"CTRL_C_tongue_inOut.ty",
	"CTRL_C_tongue_tipMove.ty",
	"CTRL_C_tongue_tipMove.tx",
	"CTRL_C_tongue_wideNarrow.ty",
	"CTRL_C_tongue_press.ty",
	"CTRL_C_tongue_roll.ty",
	"CTRL_C_tongue_thickThin.ty"
};

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/ControlRigPoseMirrorTable.h"
#include "Tools/ControlRigPoseMirrorSettings.h"
#include "ControlRig.h"
#include "Tools/ControlRigPose.h"
#include "RigVMFunctions/Math/RigVMMathLibrary.h"
#include "Animation/AnimationSettings.h"
#include "Animation/MirrorDataTable.h"
#include "Internationalization/Regex.h"

namespace UE::ControlRigPoseMirrorTable
{
FString GetMirrorString(const FString& InNameString, const TArray<FMirrorFindReplaceExpression>& MirrorFindReplaceExpressions)
{
	
	for (const FMirrorFindReplaceExpression& RegExStr : MirrorFindReplaceExpressions)
	{
		FString FindString = RegExStr.FindExpression.ToString();
		FString ReplaceString = RegExStr.ReplaceExpression.ToString();
		if (RegExStr.FindReplaceMethod == EMirrorFindReplaceMethod::Prefix)
		{
			// convert prefix expression to regex that matches start of string, prefix, and any number of characters
			FindString = FindString + TEXT("([^}]*)");
			FindString = TEXT("^") + FindString;
			ReplaceString = ReplaceString + TEXT("$1");

		}
		else if (RegExStr.FindReplaceMethod == EMirrorFindReplaceMethod::Suffix)
		{
			// convert suffix expression to regex that matches any number of characters start, the suffix, and end of string
			FindString = TEXT("([^}]*)") + FindString + TEXT("$");
			ReplaceString = TEXT("$1") + ReplaceString;
		}

		FRegexPattern MatherPatter(FindString);
		FRegexMatcher Matcher(MatherPatter, InNameString);
		bool bFound = false;
		while (Matcher.FindNext())
		{
			for (int32 CaptureIndex = 1; CaptureIndex < 10; CaptureIndex++)
			{
				FString CaptureResult = Matcher.GetCaptureGroup(CaptureIndex);
				int32 CaptureBegin = Matcher.GetCaptureGroupBeginning(CaptureIndex);
				int32 CaptureEnd = Matcher.GetCaptureGroupEnding(CaptureIndex);
				FString CaptureRegion = CaptureResult.Mid(CaptureBegin, CaptureEnd - CaptureBegin);
				if (CaptureResult.IsEmpty())
				{
					break;
				}
				FString MatchString = FString::Printf(TEXT("$%i"), CaptureIndex);
				ReplaceString = ReplaceString.Replace(*MatchString, *CaptureResult);
			}
			bFound = true;
		}
		if (bFound)
		{
			return ReplaceString;
		}
	}
	return FString();
}
}
void FControlRigPoseMirrorTable::SetUpMirrorTable(const UControlRig* ControlRig)
{
	MatchedControls.Reset();
	if (ControlRig)
	{
		TArray<FRigControlElement*> CurrentControls = ControlRig->AvailableControls();
		if (UAnimationSettings* AnimSettings = UAnimationSettings::Get())
		{
			for (FRigControlElement* ControlElement : CurrentControls)
			{
				FString CurrentString = ControlElement->GetName();
				FString NewString = UE::ControlRigPoseMirrorTable::GetMirrorString(CurrentString, AnimSettings->MirrorFindReplaceExpressions);
				if (NewString.IsEmpty() == false && CurrentString != NewString)
				{
					FName CurrentName(*CurrentString);
					FName NewName(*NewString);
					MatchedControls.Add(NewName, CurrentName);
				}
			}
		}
	}
}

FRigControlCopy* FControlRigPoseMirrorTable::GetControl(FControlRigControlPose& Pose, FName Name)
{
	TArray<FRigControlCopy> CopyOfControls;
	
	if (MatchedControls.Num() > 0) 
	{
		if (const FName* MatchedName = MatchedControls.Find(Name))
		{
			int32* Index = Pose.CopyOfControlsNameToIndex.Find(*MatchedName);
			if (Index != nullptr && (*Index) >= 0 && (*Index) < Pose.CopyOfControls.Num())
			{
				return &(Pose.CopyOfControls[*Index]);
			}
		}
	}
	//okay not matched so just find it.
	int32* Index = Pose.CopyOfControlsNameToIndex.Find(Name);
	if (Index != nullptr && (*Index) >= 0 && (*Index) < Pose.CopyOfControls.Num())
	{
		return &(Pose.CopyOfControls[*Index]);
	}

	return nullptr;
}

bool FControlRigPoseMirrorTable::IsMatched(const FName& Name) const
{
	if (MatchedControls.Num() > 0)
	{
		if (const FName* MatchedName = MatchedControls.Find(Name))
		{
			return true;
		}
	}
	return false;
}

//Now returns mirrored global and local unmirrored
void FControlRigPoseMirrorTable::GetMirrorTransform(const FRigControlCopy& ControlCopy, bool bDoLocal, bool bIsMatched, FTransform& OutGlobalTransform,
	FTransform& OutLocalTransform) const
{
	const UControlRigPoseMirrorSettings* Settings = GetDefault<UControlRigPoseMirrorSettings>();
	FTransform GlobalTransform = ControlCopy.GlobalTransform;
	OutGlobalTransform = GlobalTransform;
	FTransform LocalTransform = ControlCopy.LocalTransform;
	OutLocalTransform = LocalTransform;
	if (Settings)
	{
		if (!bIsMatched) //still do it if not a matching, need to mirror translation
		{
			FRigVMMirrorSettings MirrorSettings;
			MirrorSettings.MirrorAxis = Settings->MirrorAxis;
			MirrorSettings.AxisToFlip = Settings->AxisToFlip;
			FTransform NewTransform = MirrorSettings.MirrorTransform(GlobalTransform);
			OutGlobalTransform.SetTranslation(NewTransform.GetTranslation());
			OutGlobalTransform.SetRotation(NewTransform.GetRotation());

			FTransform NewLocalTransform = MirrorSettings.MirrorTransform(LocalTransform);
			OutLocalTransform.SetTranslation(NewLocalTransform.GetTranslation());
			OutLocalTransform.SetRotation(NewLocalTransform.GetRotation());
			return;
		}
	}
}

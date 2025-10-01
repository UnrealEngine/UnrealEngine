// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/AnimNode_RemoveCurve.h"
#include "Animation/AnimInstanceProxy.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_RemoveCurve)

FAnimNode_RemoveCurve::FAnimNode_RemoveCurve()
{	
	bEnabled = true;
	Curves = {};
	RemoveMode = ERemoveCurveMode::RemoveSpecifiedCurves;
	bAffectMorphTargetCurves = true;
	bAffectMaterialCurves = true;
	bAffectRegularCurves = true;
	NumCurvesOnSkeleton = 0;
}

void FAnimNode_RemoveCurve::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread)
	Super::Initialize_AnyThread(Context);
	SourcePose.Initialize(Context);

	if (!bEnabled)
	{
		return;
	}

	// reserve expected amount
	int ExcludedCurvesAmount = 0;
	const bool bRemoveAllCurves = RemoveMode == ERemoveCurveMode::KeepOnlySpecifiedCurves ? true : false;

	if (bRemoveAllCurves)
	{
		// technically, it's possible that pose has more curves than those that are specified on skeleton, but afaik unreal will allocate more automaticaally if that happens.
		ExcludedCurvesAmount = NumCurvesOnSkeleton;
	}
	else
	{
		ExcludedCurvesAmount = Curves.Num();
	}
	
	CurvesForRemoval.Reserve(ExcludedCurvesAmount);
}

void FAnimNode_RemoveCurve::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread)
	Super::CacheBones_AnyThread(Context);
	SourcePose.CacheBones(Context);

	if (!bEnabled)
	{
		return;
	}
	
	// Store curve types on the skel to look up in Eval state
	MorphTargetCurveNames.Reset();
	MaterialCurveNames.Reset();

	// get skeleton's curves and store curves of different types to different lists
	const USkeleton* Skel = Context.AnimInstanceProxy ? Context.AnimInstanceProxy->GetSkeleton() : nullptr;
	if (!Skel)
	{
		return;
	}
	
	TArray<FName> MetaNames;
	Skel->GetCurveMetaDataNames(MetaNames);
	for (const FName& N : MetaNames)
	{
		if (const FCurveMetaData* Meta = Skel->GetCurveMetaData(N))
		{
			if (Meta->Type.bMorphtarget)
			{
				MorphTargetCurveNames.Add(N);
			}

			if (Meta->Type.bMaterial)
			{
				MaterialCurveNames.Add(N);
			}			
		}
	}

	NumCurvesOnSkeleton = MetaNames.Num();
}

void FAnimNode_RemoveCurve::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread)
	SourcePose.Update(Context);
	GetEvaluateGraphExposedInputs().Execute(Context);

}

void FAnimNode_RemoveCurve::Evaluate_AnyThread(FPoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Evaluate_AnyThread)
	ANIM_MT_SCOPE_CYCLE_COUNTER_VERBOSE(RemoveCurve, !IsInGameThread());

	// Evaluate upstream pose first
	SourcePose.Evaluate(Output);

	if (!bEnabled)
	{
		return;
	}

	const bool bRemoveAllCurves = RemoveMode == ERemoveCurveMode::KeepOnlySpecifiedCurves ? true : false;

	if (!bRemoveAllCurves && Curves.Num() == 0)
	{
		return;
	}
	
	CurvesForRemoval = {};

	// helper func to check if curve is not allowed to be removed	
	auto CurveIsOfAllowedToRemoveType = [this](const FName& CurveName) -> bool
	{
		// not allowed to be removed cause the type is checked off on the node
		bool bAllowedIfMorphTargetCurve = bAffectMorphTargetCurves ? true : !MorphTargetCurveNames.Contains(CurveName);
		bool bAllowedIfMaterialCurve = bAffectMaterialCurves ? true : !MaterialCurveNames.Contains(CurveName);
		bool bAllowedIfRegularCurve = bAffectRegularCurves ? true : (MorphTargetCurveNames.Contains(CurveName) || MaterialCurveNames.Contains(CurveName));

		return bAllowedIfMorphTargetCurve && bAllowedIfMaterialCurve && bAllowedIfRegularCurve;
	};

	// If Removal of all curves is requested
	if (bRemoveAllCurves)
	{
		CurvesForRemoval.Reserve(Output.Curve.Num());
		
		Output.Curve.ForEachElement([this, CurveIsOfAllowedToRemoveType](const UE::Anim::FCurveElement& Elem)
		{	
			
			// is in exceptions list
			bool bIsInExceptions = Curves.Contains(Elem.Name);

			if (CurveIsOfAllowedToRemoveType(Elem.Name) && !bIsInExceptions)
			{
				CurvesForRemoval.Add(Elem.Name);
			}
		});
	}
	else
	{
		CurvesForRemoval.Reserve(Curves.Num());

		// iterate through user provided list of curve names and remove
		for (const FName& CurveName : Curves)
		{	
			
			if (CurveIsOfAllowedToRemoveType(CurveName))
			{
				CurvesForRemoval.Add(CurveName);
			}
		}			
	}

	// Remove each collected and aproved curve from this pose's curve container	
	UE::Anim::FNamedValueArrayUtils::RemoveByPredicate(
		Output.Curve,
		CurvesForRemoval,
		[](const UE::Anim::FCurveElement& OutputCurve, const UE::Anim::FCurveElement& CurveToRemove)
		{			
			return true;
		}
	);

}

void FAnimNode_RemoveCurve::GatherDebugData(FNodeDebugData& DebugData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(GatherDebugData)
	FString DebugLine = DebugData.GetNodeName(this);

	DebugLine += bEnabled ? TEXT("True") : TEXT("False");
	DebugData.AddDebugItem(DebugLine);

	DebugLine = TEXT("Affects MorphTarget Type curves: ");
	DebugLine += bAffectMorphTargetCurves ? TEXT("True") : TEXT("False");
	DebugData.AddDebugItem(DebugLine);

	DebugLine = TEXT("Affects Material Type curves: ");
	DebugLine += bAffectMaterialCurves ? TEXT("True") : TEXT("False");
	DebugData.AddDebugItem(DebugLine);

	DebugLine = TEXT("Affects Regular Type curves: ");
	DebugLine += bAffectMaterialCurves ? TEXT("True") : TEXT("False");
	DebugData.AddDebugItem(DebugLine);

	DebugLine = TEXT(" Removed=[");
	CurvesForRemoval.ForEachElement([&DebugLine](const UE::Anim::FCurveElement& Elem)
		{
			DebugLine += Elem.Name.ToString();
			DebugLine += TEXT(", ");
		}
	);

	DebugLine += TEXT("]");
	DebugData.AddDebugItem(DebugLine);

	SourcePose.GatherDebugData(DebugData);
}
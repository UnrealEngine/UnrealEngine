// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowColorRamp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowColorRamp)

TArray<FRichCurveEditInfoConst> FDataflowColorCurveOwner::GetCurves() const
{
	return ConstCurves;
}

void FDataflowColorCurveOwner::GetCurves(TAdderReserverRef<FRichCurveEditInfoConst> OutCurves) const
{
	check(OutCurves.Num() == 0);
	OutCurves.Reserve(ConstCurves.Num());
	for (const FRichCurveEditInfoConst& ConstCurve : ConstCurves)
	{
		OutCurves.Add(ConstCurve);
	}
}

TArray<FRichCurveEditInfo> FDataflowColorCurveOwner::GetCurves()
{
	return Curves;
}

void FDataflowColorCurveOwner::ModifyOwner()
{}

TArray<const UObject*> FDataflowColorCurveOwner::GetOwners() const
{
	return Owners;
}

void FDataflowColorCurveOwner::MakeTransactional()
{}

void FDataflowColorCurveOwner::OnCurveChanged(const TArray<FRichCurveEditInfo>& ChangedCurveEditInfos)
{
	TArray<FRichCurve*> ChangedCurves;
	for (const FRichCurveEditInfo& ChangedCurveEditInfo : ChangedCurveEditInfos)
	{
		ChangedCurves.Add((FRichCurve*)ChangedCurveEditInfo.CurveToEdit);
	}
	if (ChangedCurves.Num() > 0)
	{
		OnColorCurveChangedDelegate.Broadcast(ChangedCurves);
	}
}

bool FDataflowColorCurveOwner::IsLinearColorCurve() const
{
	return true;
}

FLinearColor FDataflowColorCurveOwner::GetLinearColorValue(float InTime) const
{
	return FLinearColor(
		Curves[0].CurveToEdit->Eval(InTime),
		Curves[1].CurveToEdit->Eval(InTime),
		Curves[2].CurveToEdit->Eval(InTime),
		Curves[3].CurveToEdit->Eval(InTime));
}

bool FDataflowColorCurveOwner::HasAnyAlphaKeys() const
{
	return Curves[3].CurveToEdit->GetNumKeys() != 0;
}

bool FDataflowColorCurveOwner::IsValidCurve(FRichCurveEditInfo CurveInfo)
{
	return Curves.Contains(CurveInfo);
}

FLinearColor FDataflowColorCurveOwner::GetCurveColor(FRichCurveEditInfo CurveInfo) const
{
	return FLinearColor::White;
}


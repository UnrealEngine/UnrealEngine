// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintsViewModels.h"

#include "ConstraintsDetailsViewModel.h"
#include "Creation/ActorPickingViewModel.h"
#include "Creation/ConstraintCreationViewModel.h"
#include "Creation/ConstraintTargetAutoPickerModel.h"
#include "Creation/ConstraintsAutoModeViewModel.h"
#include "Creation/SelectionOrderViewModel.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "Editor/Constraints/Models/ConstrainableShapeActorRebindModel.h"
#include "List/ConstraintsListViewModel.h"

namespace UE::ControlRigEditor
{
FConstraintsViewModels::FConstraintsViewModels(FControlRigEditMode& InEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel)
	: OptionsObject(NewObject<UControlRig_ConstraintCreationMainOptionsObject>(GetTransientPackageAsObject(), UControlRig_ConstraintCreationMainOptionsObject::StaticClass(), NAME_None, EObjectFlags::RF_Transactional))
	, SelectionViewModel(InSelectionViewModel)
	, SelectionOrderViewModel(MakeShared<FSelectionOrderViewModel>(SelectionViewModel))
	, ActorPickingViewModel(MakeShared<FActorPickingViewModel>(OptionsObject, SelectionOrderViewModel))
	, CreationViewModel(MakeShared<FConstraintCreationViewModel>(OptionsObject))
	, AutoModeViewModel(MakeShared<FConstraintsAutoModeViewModel>())
	, TargetAutoPicker(MakeShared<FConstraintTargetAutoPickerModel>(OptionsObject, AutoModeViewModel, SelectionOrderViewModel))
	, ShapeActorRebindModel(MakeShared<FConstrainableShapeActorRebindModel>(OptionsObject))
	, ListViewModel(MakeShared<FConstraintsListViewModel>(InEditMode, SelectionViewModel))
	, DetailsViewModel(MakeShared<FConstraintsDetailsViewModel>(CreationViewModel))
{}

void FConstraintsViewModels::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(OptionsObject);
}

FString FConstraintsViewModels::GetReferencerName() const
{
	return TEXT("FConstraintsViewModels");
}
}

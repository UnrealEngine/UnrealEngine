// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraLightweightCollisionModuleDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailGroup.h"
#include "NiagaraCommon.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraDistributionPropertyCustomization.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraLightweightCollisionModuleDetails"

TSharedRef<IDetailCustomization> FNiagaraLightweightCollisionModuleDetails::MakeInstance()
{
	return MakeShared<FNiagaraLightweightCollisionModuleDetails>();
}

namespace NSMSolveWithCollisionDetailsPrivate
{
	template <typename TVector>
	TSharedRef<SWidget> MakeVectorEntry(TVector* Storage, bool bHasW = false)
	{
		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
		const int32 NumChannels = bHasW ? 4 : 3;
		const FText Labels[4] = { LOCTEXT("X", "X"), LOCTEXT("Y", "Y"), LOCTEXT("Z", "Z"), LOCTEXT("W", "W") };
		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			Box->AddSlot()
				.FillWidth(1.0f)
				.Padding(2.0f, 0.0f)
				[
					SNew(SNumericEntryBox<float>)
					.AllowSpin(true)
					.MinDesiredValueWidth(60.0f)
					.Label()
					[
						SNew(STextBlock).Text(Labels[Channel])
					]
					.Value_Lambda([Storage, Channel]() -> TOptional<float> { return (*Storage)[Channel]; })
					.OnValueChanged_Lambda([Storage, Channel](float NewValue) { (*Storage)[Channel] = NewValue; })
				];
		}
		return Box;
	}

	TSharedRef<SWidget> MakeRotatorEntry(FRotator3f* Storage)
	{
		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
		const FText Labels[3] = { LOCTEXT("Roll", "R"), LOCTEXT("Pitch", "P"), LOCTEXT("Yaw", "Y") };
		float* Components[3] = { &Storage->Roll, &Storage->Pitch, &Storage->Yaw };
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			float* Component = Components[Channel];
			Box->AddSlot()
				.FillWidth(1.0f)
				.Padding(2.0f, 0.0f)
				[
					SNew(SNumericEntryBox<float>)
					.AllowSpin(true)
					.MinDesiredValueWidth(60.0f)
					.Label()
					[
						SNew(STextBlock).Text(Labels[Channel])
					]
					.Value_Lambda([Component]() -> TOptional<float> { return *Component; })
					.OnValueChanged_Lambda([Component](float NewValue) { *Component = NewValue; })
				];
		}
		return Box;
	}
}

void FNiagaraLightweightCollisionModuleDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	using namespace NSMSolveWithCollisionDetailsPrivate;

	TArray<TWeakObjectPtr<UObject>> SelectedObjects;
	DetailBuilder.GetObjectsBeingCustomized(SelectedObjects);
	for (const TWeakObjectPtr<UObject>& Object : SelectedObjects)
	{
		if (UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision* Module = Cast<UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision>(Object.Get()))
		{
			WeakModule = Module;
			break;
		}
	}

	// Scope the Vec4 distribution widget to this details view, mirroring how the Niagara stack registers the
	// other Vec/Color variants per stack object rather than globally.
	DetailBuilder.RegisterInstancedCustomPropertyTypeLayout(
		FNiagaraDistributionRangeVector4::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FNiagaraDistributionPropertyCustomization::MakeVector4Instance));

	// Bottom-anchored section (Uncommon) with a visual separator above the first row to break it off from the planes.
	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Box Generation"), FText::GetEmpty(), ECategoryPriority::Uncommon);

	Category.AddCustomRow(LOCTEXT("BoxOriginRowFilter", "Origin"))
		.NameContent() [ SNew(STextBlock).Text(LOCTEXT("BoxOriginLabel", "Origin")).Font(IDetailLayoutBuilder::GetDetailFont()) ]
		.ValueContent().MinDesiredWidth(220.0f) [ MakeVectorEntry(&BoxOrigin) ];

	Category.AddCustomRow(LOCTEXT("BoxExtentRowFilter", "Extent"))
		.NameContent() [ SNew(STextBlock).Text(LOCTEXT("BoxExtentLabel", "Extent")).Font(IDetailLayoutBuilder::GetDetailFont()) ]
		.ValueContent().MinDesiredWidth(220.0f) [ MakeVectorEntry(&BoxExtent) ];

	Category.AddCustomRow(LOCTEXT("BoxRotationRowFilter", "Rotation"))
		.NameContent() [ SNew(STextBlock).Text(LOCTEXT("BoxRotationLabel", "Rotation")).Font(IDetailLayoutBuilder::GetDetailFont()) ]
		.ValueContent().MinDesiredWidth(220.0f) [ MakeRotatorEntry(&BoxRotation) ];

	// ToggleButtonCheckBox styled checkboxes — show the current Inside/Outside state visibly.
	const FCheckBoxStyle* const ToggleStyle = &FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckBox");
	Category.AddCustomRow(LOCTEXT("BoxSideRowFilter", "Side"))
		.NameContent() [ SNew(STextBlock).Text(LOCTEXT("BoxSideLabel", "Side")).Font(IDetailLayoutBuilder::GetDetailFont()) ]
		.ValueContent().MinDesiredWidth(220.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				SNew(SCheckBox)
				.Style(ToggleStyle)
				.IsChecked_Lambda([this]() { return BoxSide == ENiagaraLightweightCollisionSide::Inside ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState) { BoxSide = ENiagaraLightweightCollisionSide::Inside; })
				.Padding(FMargin(8, 2))
				[
					SNew(STextBlock).Text(LOCTEXT("InsideLabel", "Inside"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SCheckBox)
				.Style(ToggleStyle)
				.IsChecked_Lambda([this]() { return BoxSide == ENiagaraLightweightCollisionSide::Outside ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState) { BoxSide = ENiagaraLightweightCollisionSide::Outside; })
				.Padding(FMargin(8, 2))
				[
					SNew(STextBlock).Text(LOCTEXT("OutsideLabel", "Outside"))
				]
			]
		];

	Category.AddCustomRow(LOCTEXT("BoxGenerateRowFilter", "Generate"))
		.WholeRowContent()
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.Text(LOCTEXT("GenerateBoxPlanes", "Generate Box Planes"))
			.OnClicked(this, &FNiagaraLightweightCollisionModuleDetails::OnGenerateBoxClicked)
		];
}

FReply FNiagaraLightweightCollisionModuleDetails::OnGenerateBoxClicked()
{
	UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision* Module = WeakModule.Get();
	if (!Module)
	{
		return FReply::Handled();
	}

	const FVector3f Extent = BoxExtent.GetAbs();
	const float Sign = BoxSide == ENiagaraLightweightCollisionSide::Inside ? 1.0f : -1.0f;
	const FQuat4f Rotation = BoxRotation.Quaternion();

	const FVector3f InwardNormals[6] =
	{
		FVector3f(-1.0f, 0.0f, 0.0f), FVector3f( 1.0f, 0.0f, 0.0f),
		FVector3f(0.0f, -1.0f, 0.0f), FVector3f(0.0f,  1.0f, 0.0f),
		FVector3f(0.0f, 0.0f, -1.0f), FVector3f(0.0f, 0.0f,  1.0f),
	};
	const FVector3f FaceOffsets[6] =
	{
		FVector3f( Extent.X, 0.0f, 0.0f), FVector3f(-Extent.X, 0.0f, 0.0f),
		FVector3f(0.0f,  Extent.Y, 0.0f), FVector3f(0.0f, -Extent.Y, 0.0f),
		FVector3f(0.0f, 0.0f,  Extent.Z), FVector3f(0.0f, 0.0f, -Extent.Z),
	};

	const FScopedTransaction Transaction(LOCTEXT("GenerateBoxPlanesTxn", "Generate Box Planes"));
	Module->Modify();

	// The owning system needs to restart so the new module data feeds into the build pipeline.
	// UpdateContext does the heavy lifting: pre-destroy snapshots running instances, destructor reinits them after we mutate.
	UNiagaraSystem* OwnerSystem = Module->GetTypedOuter<UNiagaraSystem>();
	FNiagaraSystemUpdateContext UpdateContext;
	if (OwnerSystem)
	{
		UpdateContext.Add(OwnerSystem, true);
	}

	for (int32 Face = 0; Face < 6; ++Face)
	{
		const FVector3f Normal = Rotation.RotateVector(Sign * InwardNormals[Face]);
		const FVector3f Point  = BoxOrigin + Rotation.RotateVector(FaceOffsets[Face]);
		const float Distance   = FVector3f::DotProduct(Normal, Point);
		Module->SetPlaneEnabled(Face, true);
		Module->GetPlane(Face) = FNiagaraDistributionRangeVector4(FVector4f(Normal.X, Normal.Y, Normal.Z, Distance));
	}

	Module->PostEditChange();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

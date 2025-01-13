// Copyright Epic Games, Inc. All Rights Reserved.

#include "DMMediaStreamStageSourceMenuExtender.h"

#include "Components/DMMaterialStage.h"
#include "Components/DMMaterialStageBlend.h"
#include "Components/DMMaterialStageThroughputLayerBlend.h"
#include "Components/DMMaterialSubStage.h"
#include "Components/MaterialStageExpressions/DMMSETextureSample.h"
#include "Components/MaterialStageInputs/DMMSIExpression.h"
#include "Components/MaterialStageInputs/DMMSIValue.h"
#include "DMMaterialValueMediaStream.h"
#include "ScopedTransaction.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "UI/Menus/DMMenuContext.h"

#define LOCTEXT_NAMESPACE "DMMEdiaStreamStageSourceMenuExtender"

void FDMMEdiaStreamStageSourceMenuExtender::Integrate()
{
	if (bIntegrated)
	{
		return;
	}

	UToolMenus* ToolMenus = UToolMenus::Get();

	if (!ToolMenus)
	{
		return;
	}

	UToolMenu* SourceMenu = ToolMenus->ExtendMenu(TEXT("MaterialDesigner.MaterialStage.ChangeSource.Advanced"));

	if (!SourceMenu)
	{
		return;
	}

	SourceMenu->AddDynamicSection(
		TEXT("Advanced"), 
		FNewToolMenuDelegate::CreateRaw(this, &FDMMEdiaStreamStageSourceMenuExtender::ExtendMenu)
	);

	bIntegrated = true;
}

void FDMMEdiaStreamStageSourceMenuExtender::ExtendMenu(UToolMenu* InMenu)
{
	UDMMenuContext* MenuContext = InMenu->FindContext<UDMMenuContext>();

	if (!ensure(MenuContext))
	{
		return;
	}

	FToolMenuSection& AdvancedSection = InMenu->AddSection(NAME_None);

	AdvancedSection.AddMenuEntry("MediaStream",
		LOCTEXT("ChangeSourceMediaStream", "Media Stream"),
		LOCTEXT("ChangeSourceMediaStreamTooltip", "Change the source of this stage to a Media Stream."),
		GetDefault<UDMMaterialValueMediaStream>()->GetComponentIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(
				this,
				&FDMMEdiaStreamStageSourceMenuExtender::ChangeSourceToMediaStreamFromContext,
				MenuContext
			)
		)
	);
}

void FDMMEdiaStreamStageSourceMenuExtender::ChangeSourceToMediaStreamFromContext(UDMMenuContext* InMenuContext)
{
	if (!IsValid(InMenuContext))
	{
		return;
	}

	UDMMaterialStage* const Stage = InMenuContext->GetStage();

	if (!Stage)
	{
		return;
	}

	UDMMaterialStageSource* const StageSource = Stage->GetSource();

	if (!StageSource)
	{
		return;
	}

	UDMMaterialStageInputExpression* InputExpression = nullptr;

	if (StageSource->IsA<UDMMaterialStageBlend>())
	{
		FScopedTransaction Transaction(LOCTEXT("SetStageInputBase", "Set Material Designer Base Source"));
		Stage->Modify();

		InputExpression = UDMMaterialStageInputExpression::ChangeStageInput_Expression(
			Stage,
			UDMMaterialStageExpressionTextureSample::StaticClass(),
			UDMMaterialStageBlend::InputB,
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
			0,
			FDMMaterialStageConnectorChannel::THREE_CHANNELS
		);
	}
	else if (StageSource->IsA<UDMMaterialStageThroughputLayerBlend>())
	{
		FScopedTransaction Transaction(LOCTEXT("SetStageInputMask", "Set Material Designer Mask Source"));
		Stage->Modify();

		InputExpression = UDMMaterialStageInputExpression::ChangeStageInput_Expression(
			Stage,
			UDMMaterialStageExpressionTextureSample::StaticClass(),
			UDMMaterialStageThroughputLayerBlend::InputMaskSource,
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
			0,
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL
		);
	}
	else
	{
		ensureMsgf(false, TEXT("Invalid stage type (%s)"), *StageSource->GetClass()->GetName());
	}

	if (!InputExpression)
	{
		return;
	}

	UDMMaterialSubStage* SubStage = InputExpression->GetSubStage();

	UDMMaterialStageInputValue::ChangeStageInput_NewLocalValue(
		SubStage,
		/* Texture input */ 0,
		FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
		UDMMaterialValueMediaStream::StaticClass(),
		FDMMaterialStageConnectorChannel::WHOLE_CHANNEL
	);
}

FDMMEdiaStreamStageSourceMenuExtender& FDMMEdiaStreamStageSourceMenuExtender::Get()
{
	static FDMMEdiaStreamStageSourceMenuExtender MenuExtension;
	return MenuExtension;
}

#undef LOCTEXT_NAMESPACE

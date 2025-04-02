// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"

namespace UE::CaptureManager
{

struct FPipelineDetails
{
	FText DisplayName;
	FText ToolTip;
};

class FIngestPipelineManager
{
public:
	FIngestPipelineManager();

	const TArray<FPipelineDetails>& GetPipelines() const;
	TOptional<FPipelineDetails> SelectPipelineByDisplayName(const FText& DisplayName);
	const FPipelineDetails& GetSelectedPipeline() const;

private:
	FPipelineDetails SelectedPipeline;
	TArray<FPipelineDetails> Pipelines;
};

}
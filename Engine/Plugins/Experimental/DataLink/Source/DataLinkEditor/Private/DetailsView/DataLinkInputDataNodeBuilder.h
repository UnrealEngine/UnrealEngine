// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InstancedStructDetails.h"

class FDataLinkInputDataNodeBuilder : public FInstancedStructDataDetails
{
public:
	explicit FDataLinkInputDataNodeBuilder(const TSharedRef<IPropertyHandle>& InInputDataElementHandle);

	//~ Begin IDetailCustomNodeBuilder
	virtual void GenerateHeaderRowContent(FDetailWidgetRow& InNodeRow) override;
	virtual void Tick(float InDeltaTime) override;
	//~ End IDetailCustomNodeBuilder

private:
	TSharedRef<IPropertyHandle> InputDataElementHandle;
	TSharedRef<IPropertyHandle> InputNameHandle;
};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshDescriptorOverrides.h"

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Utils/PCGLogErrors.h"

#include "Algo/Transform.h"

#define LOCTEXT_NAMESPACE "PCGMeshDescriptorOverrides"

void FPCGMeshDescriptorOverrides::Initialize(
	const FPCGMeshDescriptorWrapperBase& InTemplateWrapper,
	TConstArrayView<FPCGObjectPropertyOverrideDescription> InOverrideDescriptions,
	const UPCGData* InSourceData,
	FPCGContext* InOptionalContext)
{
	SingleOverrides.Reset();

	DescriptorStruct = InTemplateWrapper.GetDescriptorStruct();
	if (!DescriptorStruct)
	{
		return;
	}

	SingleOverrides.Reserve(InOverrideDescriptions.Num());

	for (const FPCGObjectPropertyOverrideDescription& OverrideDescription : InOverrideDescriptions)
	{
		const FPCGAttributePropertyInputSelector InputSelector = OverrideDescription.InputSource.CopyAndFixLast(InSourceData);

		FPCGObjectSingleOverride SingleOverride;
		SingleOverride.Initialize(FPCGObjectSingleOverride::FInitializeParams
		{
			.InputSelector = &InputSelector,
			.OutputProperty = OverrideDescription.PropertyTarget,
			.TemplateClass = DescriptorStruct,
			.SourceData = InSourceData,
			.OptionalContext = InOptionalContext
		});

		if (SingleOverride.IsValid())
		{
			SingleOverrides.Emplace(MoveTemp(SingleOverride));
		}
		else
		{
			PCGLog::LogErrorOnGraph(
				FText::Format(
					LOCTEXT("InitializeOverrideFailed", "Failed to initialize override '{0}' for property '{1}' on descriptor '{2}'."),
					InputSelector.GetDisplayText(),
					FText::FromString(OverrideDescription.PropertyTarget),
					FText::FromName(DescriptorStruct->GetFName())),
				InOptionalContext);
		}
	}
}

TArray<FPCGAttributePropertySelector> FPCGMeshDescriptorOverrides::GetInputSelectors() const
{
	TArray<FPCGAttributePropertySelector> Selectors;
	Selectors.Reserve(SingleOverrides.Num());
	Algo::Transform(SingleOverrides, Selectors, [](const FPCGObjectSingleOverride& SingleOverride) { return SingleOverride.GetInputSelector(); });

	return Selectors;
}

void FPCGMeshDescriptorOverrides::Apply(FPCGMeshDescriptorWrapperBase& InOutWrapper, int32 InSourceIndex)
{
	if (SingleOverrides.IsEmpty())
	{
		return;
	}

	const UScriptStruct* WrapperDescriptorStruct = InOutWrapper.GetDescriptorStruct();
	if (!ensureMsgf(
		WrapperDescriptorStruct == DescriptorStruct,
		TEXT("Descriptor overrides built for '%s' were applied to a '%s' descriptor."),
		DescriptorStruct ? *DescriptorStruct->GetName() : TEXT("None"),
		WrapperDescriptorStruct ? *WrapperDescriptorStruct->GetName() : TEXT("None")))
	{
		return;
	}

	void* DescriptorPtr = InOutWrapper.GetMutableDescriptorPtr();
	if (!DescriptorPtr)
	{
		return;
	}

	// The output accessors were built against the descriptor's UScriptStruct, so they only need its address.
	FPCGAttributeAccessorKeysGenericPtrs OutputKey(MakeArrayView(&DescriptorPtr, 1));

	for (FPCGObjectSingleOverride& SingleOverride : SingleOverrides)
	{
		SingleOverride.Apply(InSourceIndex, OutputKey);
	}
}

#undef LOCTEXT_NAMESPACE

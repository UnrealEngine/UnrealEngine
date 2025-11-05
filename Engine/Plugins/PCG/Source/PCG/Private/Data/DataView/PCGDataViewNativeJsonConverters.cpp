// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/DataView/PCGDataViewNativeJsonConverters.h"

#include "Data/DataView/PCGDataView.h"
#include "Data/DataView/PCGDataViewNativePropertySelectors.h"

#define LOCTEXT_NAMESPACE "PCGDataViewNativeJsonConverters"

TValueOrError<FInstancedStruct, FText> UPCGDataViewJsonConverter::SerializeToTargetStruct(const FPCGDataView& InDataView, const FInstancedStruct& Parameters) const
{
	using namespace PCG::IO;

	TSharedPtr<FJsonObject> RootJsonObject = MakeShared<FJsonObject>();

	// Overridable
	BuildJsonHeader(InDataView, RootJsonObject);

	const TArray<FPCGAttributePropertySelector> Selection = InDataView.GetResolvedSelection();
	if (!Selection.IsEmpty())
	{
		const UPCGData* ViewedData = InDataView.ViewedData;

		if (!ensure(ViewedData))
		{
			return MakeError(LOCTEXT("InvalidViewedData", "Viewed data was invalid"));
		}

		// @todo_pcg: Currently only support Data Domain and Elements domain, but should be extended eventually to handle any domain.

		if (ViewedData->IsSupportedMetadataDomainID(PCGMetadataDomainID::Data))
		{
			// Serialize Data Domain attributes first, immediately after the header.
			const bool bDataIsDefaultDomain = InDataView.ViewedData->GetDefaultMetadataDomainID() == PCGMetadataDomainID::Data;
			const TArray<FPCGAttributePropertySelector> DataDomainAttributes = Selection.FilterByPredicate([ViewedData, bDataIsDefaultDomain](const FPCGAttributePropertySelector& Selector)
			{
				const FPCGMetadataDomainID DomainID = ViewedData->GetMetadataDomainIDFromSelector(Selector);
				return (DomainID == PCGMetadataDomainID::Data) || (bDataIsDefaultDomain && DomainID == PCGMetadataDomainID::Default);
			});
			Json::Helpers::AppendSelectionByAttribute(RootJsonObject, ViewedData, DataDomainAttributes);
		}

		// If this data supports the element domain, catalogue the elements and serialize them based on the provided layout.
		if (InDataView.ViewedData->IsSupportedMetadataDomainID(PCGMetadataDomainID::Elements))
		{
			const bool bElementsAreDefaultDomain = InDataView.ViewedData->GetDefaultMetadataDomainID() == PCGMetadataDomainID::Elements;
			const TArray<FPCGAttributePropertySelector> ElementsDomainAttributes = Selection.FilterByPredicate([&ViewedData = InDataView.ViewedData, bElementsAreDefaultDomain](const FPCGAttributePropertySelector& Selector)
			{
				const FPCGMetadataDomainID DomainID = ViewedData->GetMetadataDomainIDFromSelector(Selector);
				return (DomainID == PCGMetadataDomainID::Elements) || (bElementsAreDefaultDomain && DomainID == PCGMetadataDomainID::Default);
			});

			if (InDataView.AttributeLayout == EPCGDataViewAttributeLayout::ByElement)
			{
				Json::Helpers::AppendSelectionByElement(RootJsonObject, InDataView.ViewedData, ElementsDomainAttributes);
			}
			else if (InDataView.AttributeLayout == EPCGDataViewAttributeLayout::ByAttribute)
			{
				Json::Helpers::AppendSelectionByAttribute(RootJsonObject, InDataView.ViewedData, ElementsDomainAttributes);
			}
		}
	}

	FInstancedStruct InstancedStruct;
	InstancedStruct.InitializeAs<FPCGDataViewJsonOutput>(MoveTemp(RootJsonObject));
	return MakeValue(InstancedStruct);
}

TValueOrError<FString, FText> UPCGDataViewJsonConverter::SerializeToString(const FPCGDataView& InDataView, const FInstancedStruct& Parameters) const
{
	TValueOrError<FInstancedStruct, FText> Result = SerializeToTargetStruct(InDataView, Parameters);
	if (Result.HasError())
	{
		return MakeError(Result.StealError());
	}

	const FInstancedStruct DataStruct = Result.GetValue();
	if (!ensure(DataStruct.GetScriptStruct() == FPCGDataViewJsonOutput::StaticStruct()))
	{
		return MakeError(LOCTEXT("DataStructTypesMismatch", "Struct types between result and FPCGDataViewJsonOutput."));
	}

	if (DataStruct.IsValid() && Parameters.IsValid())
	{
		const FPCGDataViewJsonOutput& JsonData = DataStruct.Get<FPCGDataViewJsonOutput>();
		if (!ensure(Parameters.GetScriptStruct() == FPCGDataViewJsonParameters::StaticStruct()))
		{
			return MakeError(LOCTEXT("ParamStructTypesMismatch", "Struct types between parameters and FPCGDataViewJsonParameters."));
		}

		const FPCGDataViewJsonParameters& JsonParams = Parameters.Get<FPCGDataViewJsonParameters>();
		return MakeValue(PCG::IO::Json::Helpers::ToJsonString(JsonData.JsonObject, JsonParams.bPrettyJson));
	}

	return MakeError(LOCTEXT("DataInvalid", "The Data View data or parameters were invalid."));
}

TValueOrError<UPCGData*, FText> UPCGDataViewJsonConverter::ConstructDataFromTarget(const FInstancedStruct& InTargetStruct, UObject* Outer) const
{
	/** @todo_pcg: Construct a PCG Data from a Json object. Revisit serialization options.
	 * Property Bag Option: Serialize the bag description first as a schema and the payload as a Json string
	 * Use the bag description to construct the property bag, and then de-serialize Json->UObject on the payload string
	 */
	return MakeError(LOCTEXT("DataConstructionNotYetImplemented", "Data construction from Json not yet implemented."));
}

void UPCGDataViewJsonConverter::BuildJsonHeader(const FPCGDataView& InDataView, TSharedPtr<FJsonObject>& InOutJsonObject) const
{
	using namespace PCG::IO;
	// Append data header. Add it directly to the root object
	Json::Helpers::AppendVersionToHeader(InOutJsonObject, PCGDataView::Constants::FDataViewVersion::LatestVersion);
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/DataView/PCGDataViewNativePropertySelectors.h"

#include "Data/PCGSplineStruct.h"
#include "Data/DataView/PCGDataView.h"

namespace PCGDataView
{
	namespace Constants
	{
		/** @todo_pcg: It would be ideal if each data could handle this individually, but must also account for
		 * the distinction of only adding non-overlapping properties if there are redundancies. For now, pick
		 * by hand.
		 */
		// A selection of all PCG Point properties that avoid redundancies, i.e. $Transform and $Position.
		static constexpr EPCGPointProperties AllPointProperties[]
		{
			EPCGPointProperties::Transform,
			EPCGPointProperties::Density,
			EPCGPointProperties::BoundsMin,
			EPCGPointProperties::BoundsMax,
			EPCGPointProperties::Color,
			EPCGPointProperties::Steepness,
			EPCGPointProperties::Seed
		};

		// A selection of all Spline properties.
		static constexpr EPCGSplineStructProperties AllSplineProperties[]
		{
			EPCGSplineStructProperties::Transform,
			EPCGSplineStructProperties::ArriveTangent,
			EPCGSplineStructProperties::LeaveTangent,
			EPCGSplineStructProperties::InterpType,
			EPCGSplineStructProperties::LocalTransform
		};
	} // namespace Constants

	namespace Helpers
	{
		void AppendAllAttributeSelectors(const UPCGData* InData, TArray<FPCGAttributePropertySelector>& InOutSelectors)
		{
			check(InData);
			check(InData->ConstMetadata());

			TArray<FPCGAttributeIdentifier> AttributeNames;
			TArray<EPCGMetadataTypes> AttributeTypes;
			InData->ConstMetadata()->GetAllAttributes(AttributeNames, AttributeTypes);

			for (int32 Index = 0; Index < AttributeNames.Num(); ++Index)
			{
				const bool bIsDefaultDomain = AttributeNames[Index].MetadataDomain.IsDefault();
				InOutSelectors.Add(FPCGAttributePropertySelector::CreateAttributeSelector(AttributeNames[Index].Name, bIsDefaultDomain ? NAME_None : AttributeNames[Index].MetadataDomain.DebugName));
			}
		}

		void AppendAllPointPropertySelectors(TArray<FPCGAttributePropertySelector>& InOutSelectors)
		{
			for (const EPCGPointProperties Property : Constants::AllPointProperties)
			{
				InOutSelectors.Add(FPCGAttributePropertySelector::CreatePointPropertySelector(Property));
			}
		}

		void AppendAllSplinePropertySelectors(TArray<FPCGAttributePropertySelector>& InOutSelectors)
		{
			if (const UEnum* SplinePropertiesEnum = StaticEnum<EPCGSplineStructProperties>())
			{
				for (const EPCGSplineStructProperties Attribute : Constants::AllSplineProperties)
				{
					const FName DisplayName = FName(SplinePropertiesEnum->GetNameStringByValue(static_cast<int32>(Attribute)));
					InOutSelectors.Add(FPCGAttributePropertySelector::CreatePropertySelector(DisplayName));
				}
			}
		}
	} // namespace Helpers
} // namespace PCGDataView

TArray<FPCGAttributePropertySelector> FPCGDataViewBasePointDataPropertySelector::GetSelection(const FPCGDataView& InDataView) const
{
	TArray<FPCGAttributePropertySelector> Selectors;
	PCGDataView::Helpers::AppendAllPointPropertySelectors(Selectors);
	return Selectors;
}

TArray<FPCGAttributePropertySelector> FPCGDataViewSplinePropertySelector::GetSelection(const FPCGDataView& InDataView) const
{
	TArray<FPCGAttributePropertySelector> Selectors;
	PCGDataView::Helpers::AppendAllSplinePropertySelectors(Selectors);
	return Selectors;
}

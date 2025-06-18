// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/IO/PCGJsonHelpers.h"

#include "Serialization/CustomVersion.h"

#define LOCTEXT_NAMESPACE "PCGJson"

namespace PCG::Json
{
	namespace Constants
	{
		const FGuid FCustomExportVersion::GUID = FGuid(0x04E74488, 0x4BAC8717, 0xBBB18694, 0x39F8F3CE);
		FCustomVersionRegistration GRegisterPCGExportSelectedAttributesCustomVersion(FCustomExportVersion::GUID, FCustomExportVersion::LatestVersion, TEXT("PCGExportSelectedAttributes"));
	}

	namespace Helpers
	{
		TSharedPtr<FJsonObject> CreateJsonHeaderObject(const bool bAddCustomDataVersion, const int32 CustomDataVersion)
		{
			TSharedPtr<FJsonObject> JsonHeaderObject = MakeShared<FJsonObject>();
			JsonHeaderObject->SetNumberField(LOCTEXT("JsonFieldExportVersionNumber", "Export Version").ToString(), Constants::FCustomExportVersion::LatestVersion);

			if (bAddCustomDataVersion)
			{
				JsonHeaderObject->SetNumberField(LOCTEXT("JsonFieldCustomVersionNumber", "Custom Data Version").ToString(), CustomDataVersion);
			}

			return JsonHeaderObject;
		}

		TSharedPtr<FJsonValueArray> ToJsonArray(const TConstArrayView<double> ArrayView)
		{
			TArray<TSharedPtr<FJsonValue>> JsonArray;
			for (double Value : ArrayView)
			{
				JsonArray.Emplace(MakeShared<FJsonValueNumber>(Value));
			}

			return MakeShared<FJsonValueArray>(JsonArray);
		}
	}
}

#undef LOCTEXT_NAMESPACE
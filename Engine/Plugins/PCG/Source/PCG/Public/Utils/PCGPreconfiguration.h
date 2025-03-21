// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGPreconfiguration.generated.h"

/**
* Pre-configured info
* Utility struct for use with any type of PCG preconfiguration.
* Example: A set of user actions available on a specific node or predefined settings configuration for a node element.
*/
USTRUCT(BlueprintType)
struct PCG_API FPCGPreconfiguredInfo
{
	GENERATED_BODY()

	FPCGPreconfiguredInfo() = default;

	explicit FPCGPreconfiguredInfo(int32 InIndex, FText InLabel = FText{})
		: PreconfiguredIndex(InIndex)
		, Label(std::move(InLabel))
	{}

#if WITH_EDITOR
	explicit FPCGPreconfiguredInfo(int32 InIndex, FText InLabel, FText InTooltip)
		: PreconfiguredIndex(InIndex)
		, Label(std::move(InLabel))
		, Tooltip(std::move(InTooltip))
	{}
#endif // WITH_EDITOR

	/**
	* Automatically fill all preconfigured settings depending on the provided enum.
	* Can also specify explicitly values that should not be included, i.e. cases that may not be available in non-editor builds.
	* Can pass in an optional function or lambda for filtering or finer control over the results, for things like metadata.
	* @param InValuesToSkip A set of enum values that should be skipped during population, like counts or hidden values.
	* @param InOptionalPrefix An optional string prefix to the name of the action as it appears in the contextual search.
	* @param ProcessFunc A post-process or filtering callback for each enum value. Returns false if the enum should be filtered.
	* @returns An array of preconfigured info for schema actions or conversion, etc.
	*/
	template <typename EnumType, typename SubclassType = FPCGPreconfiguredInfo>
	static TArray<SubclassType> PopulateFromEnum(const TSet<EnumType>& InValuesToSkip = {}, const FText& InOptionalPrefix = FText(), TFunction<bool(SubclassType& InOutInfo, const UEnum* EnumPtr, int32 ValueIndex)> ProcessFunc = nullptr)
	{
		static_assert(std::is_base_of_v<FPCGPreconfiguredInfo, SubclassType>, "SubclassType must be a subclass of FPCGPreconfiguredInfo");

		TArray<SubclassType> PreconfiguredInfo;

		if (const UEnum* EnumPtr = StaticEnum<EnumType>())
		{
			PreconfiguredInfo.Reserve(EnumPtr->NumEnums());
			for (int32 i = 0; i < EnumPtr->NumEnums(); ++i)
			{
				int64 Value = EnumPtr->GetValueByIndex(i);

				if (Value != EnumPtr->GetMaxEnumValue() && !InValuesToSkip.Contains(EnumType(Value)))
				{
					FText DisplayName = EnumPtr->GetDisplayNameTextByValue(Value);
					if (!DisplayName.IsEmpty())
					{
						SubclassType Info(Value, FText::Format(FText::FromString(TEXT("{0}{1}")), InOptionalPrefix, std::move(DisplayName)));
						if (!ProcessFunc || ProcessFunc(Info, EnumPtr, i))
						{
							PreconfiguredInfo.Emplace(std::move(Info));
						}
					}
				}
			}
		}

		return PreconfiguredInfo;
	}

	/* Index used by the settings to know which preconfigured settings it needs to set. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "")
	int32 PreconfiguredIndex = -1;

	/* Label for the exposed asset. Can also be used instead of the index, if it is easier to deal with strings. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "")
	FText Label;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "")
	FText Tooltip;
#endif // WITH_EDITORONLY_DATA
};

/**
* Pre-configured settings info
* Will be passed to the settings to pre-configure the settings on creation. Also used for pre-configured node elements.
* Example: Maths operations: Add, Mul, Div etc...
*/
USTRUCT(BlueprintType)
struct PCG_API FPCGPreConfiguredSettingsInfo : public FPCGPreconfiguredInfo
{
	GENERATED_BODY()

	static constexpr TCHAR SearchHintMetadataKey[] = TEXT("SearchHints");

	FPCGPreConfiguredSettingsInfo() = default;

	explicit FPCGPreConfiguredSettingsInfo(int32 InIndex, FText InLabel = FText{})
		: FPCGPreconfiguredInfo(InIndex, InLabel)
	{}

#if WITH_EDITOR
	FPCGPreConfiguredSettingsInfo(int32 InIndex, FText InLabel, FText InTooltip, FText InSearchHints = {})
		: FPCGPreconfiguredInfo(InIndex, InLabel, InTooltip)
		, SearchHints(InSearchHints)
	{}
#endif // WITH_EDITOR

	template <typename EnumType>
	static TArray<FPCGPreConfiguredSettingsInfo> PopulateFromEnum(const TSet<EnumType>& InValuesToSkip = {}, const FText& InOptionalPrefix = FText())
	{
#if WITH_EDITOR
		return FPCGPreconfiguredInfo::PopulateFromEnum<EnumType, FPCGPreConfiguredSettingsInfo>(InValuesToSkip, InOptionalPrefix, [](FPCGPreConfiguredSettingsInfo& InOutInfo, const UEnum* EnumPtr, const int32 ValueIndex) -> bool
		{
			if (EnumPtr && EnumPtr->HasMetaData(SearchHintMetadataKey, ValueIndex))
			{
				InOutInfo.SearchHints = FText::FromString(EnumPtr->GetMetaData(SearchHintMetadataKey, ValueIndex));
			}

			return true;
		});
#else
		return FPCGPreconfiguredInfo::PopulateFromEnum<EnumType, FPCGPreConfiguredSettingsInfo>(InValuesToSkip, InOptionalPrefix);
#endif // WITH_EDITOR
	}

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "")
	FText SearchHints;
#endif // WITH_EDITORONLY_DATA
};
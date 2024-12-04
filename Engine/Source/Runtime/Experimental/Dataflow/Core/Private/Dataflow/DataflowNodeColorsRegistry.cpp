// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowNodeColorsRegistry.h"

#include "Dataflow/DataflowNode.h"
#include "Misc/LazySingleton.h"

namespace UE::Dataflow
{
	FNodeColorsRegistry::FNodeColorsRegistry()
	{
		UDataflowSettings* DataflowSettings = GetMutableDefault<UDataflowSettings>();
		DataflowSettingsChangedDelegateHandle = DataflowSettings->GetOnDataflowSettingsChangedDelegate().AddRaw(this, &FNodeColorsRegistry::NodeColorsChangedInSettings);

		const FNodeColorsMap NodeColorsMap = DataflowSettings->GetNodeColorsMap();

		for (auto& Elem : NodeColorsMap)
		{
			ColorsMap.FindOrAdd(Elem.Key) = Elem.Value;
		}
	}

	FNodeColorsRegistry::~FNodeColorsRegistry()
	{
		if (UObjectInitialized())
		{
			if (IsClassLoaded<UDataflowSettings>())
			{
				UDataflowSettings* DataflowSettings = GetMutableDefault<UDataflowSettings>();
				DataflowSettings->GetOnDataflowSettingsChangedDelegate().Remove(DataflowSettingsChangedDelegateHandle);
			}
		}
	}

	FNodeColorsRegistry& FNodeColorsRegistry::Get()
	{
		return TLazySingleton<FNodeColorsRegistry>::Get();
	}

	void FNodeColorsRegistry::TearDown()
	{
		return TLazySingleton<FNodeColorsRegistry>::TearDown();
	}

	void FNodeColorsRegistry::RegisterNodeColors(const FName& Category, const FNodeColors& NodeColors)
	{
		if (!ColorsMap.Contains(Category))
		{
			ColorsMap.Add(Category, NodeColors);
		}

		// Register colors in DataflowSettings
		GetMutableDefault<UDataflowSettings>()->RegisterColors(Category, NodeColors);
	}

	FLinearColor FNodeColorsRegistry::GetNodeTitleColor(const FName& Category)
	{
		if (ColorsMap.Contains(Category))
		{
			return ColorsMap[Category].NodeTitleColor;
		}
		else
		{
			// Check if any of the parent category registered
			FString CategoryString = Category.ToString();
			if (CategoryString.Contains(TEXT("|")))
			{
				do {
					FString LfString, RtString;
					if (CategoryString.Split(TEXT("|"), &LfString, &RtString, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
					{
						if (ColorsMap.Contains(FName(*LfString)))
						{
							return ColorsMap[FName(*LfString)].NodeTitleColor;
						}

						CategoryString = LfString;
					}
				} while (CategoryString.Contains(TEXT("|")));
			}
		}
		return FNodeColors().NodeTitleColor;
	}

	FLinearColor FNodeColorsRegistry::GetNodeBodyTintColor(const FName& Category)
	{
		if (ColorsMap.Contains(Category))
		{
			return ColorsMap[Category].NodeBodyTintColor;
		}
		else
		{
			// Check if any of the parent category registered
			FString CategoryString = Category.ToString();
			if (CategoryString.Contains(TEXT("|")))
			{
				do {
					FString LfString, RtString;
					if (CategoryString.Split(TEXT("|"), &LfString, &RtString, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
					{
						if (ColorsMap.Contains(FName(*LfString)))
						{
							return ColorsMap[FName(*LfString)].NodeBodyTintColor;
						}

						CategoryString = LfString;
					}
				} while (CategoryString.Contains(TEXT("|")));
			}
		}
		return FNodeColors().NodeBodyTintColor;
	}

	void FNodeColorsRegistry::NodeColorsChangedInSettings(const FNodeColorsMap& NodeColorsMap)
	{
		for (auto& Elem : NodeColorsMap)
		{
			ColorsMap.FindOrAdd(Elem.Key) = Elem.Value;
		}
	}

	/* --------------------------------------------------------------------------------------------------------------- */

	FPinColorRegistry::FPinColorRegistry()
	{
		UDataflowSettings* DataflowSettings = GetMutableDefault<UDataflowSettings>();
		DataflowSettingsChangedDelegateHandle = DataflowSettings->GetOnDataflowSettingsChangedPinColorDelegate().AddRaw(this, &FPinColorRegistry::PinColorChangedInSettings);

		const FPinColorMap PinColorMap = DataflowSettings->GetPinColorMap();

		for (auto& Elem : PinColorMap)
		{
			ColorMap.FindOrAdd(Elem.Key) = Elem.Value;
		}
	}

	FPinColorRegistry::~FPinColorRegistry()
	{
		if (UObjectInitialized())
		{
			if (IsClassLoaded<UDataflowSettings>())
			{
				UDataflowSettings* DataflowSettings = GetMutableDefault<UDataflowSettings>();
				DataflowSettings->GetOnDataflowSettingsChangedDelegate().Remove(DataflowSettingsChangedDelegateHandle);
			}
		}
	}

	FPinColorRegistry& FPinColorRegistry::Get()
	{
		return TLazySingleton<FPinColorRegistry>::Get();
	}

	void FPinColorRegistry::TearDown()
	{
		return TLazySingleton<FPinColorRegistry>::TearDown();
	}

	void FPinColorRegistry::RegisterPinColor(const FName& PinType, const FLinearColor& PinColor)
	{
		if (!ColorMap.Contains(PinType))
		{
			ColorMap.Add(PinType, PinColor);
		}

		// Register colors in DataflowSettings
		GetMutableDefault<UDataflowSettings>()->RegisterPinColor(PinType, PinColor);
	}

	FLinearColor FPinColorRegistry::GetPinColor(const FName& PinType)
	{
		if (ColorMap.Contains(PinType))
		{
			return ColorMap[PinType];
		}

		return FLinearColor(0.f, 0.f, 0.f);
	}

	void FPinColorRegistry::PinColorChangedInSettings(const FPinColorMap& PinColorMap)
	{
		for (auto& Elem : PinColorMap)
		{
			ColorMap.FindOrAdd(Elem.Key) = Elem.Value;
		}
	}

	bool FPinColorRegistry::IsPinTypeRegistered(const FName& PinType)
	{
		if (ColorMap.Contains(PinType))
		{
			return true;
		}

		return false;
	}

}
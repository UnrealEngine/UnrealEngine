// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowSettings.h"
#include "ChaosLog.h"

struct FDataflowNode;
struct FDataflowConnection;
	
class FLazySingleton;

namespace UE::Dataflow
{
	//
	// Registry for custom Node colors
	//
	class FNodeColorsRegistry
	{
	public:
		static DATAFLOWCORE_API FNodeColorsRegistry& Get();
		static DATAFLOWCORE_API void TearDown();

		DATAFLOWCORE_API void RegisterNodeColors(const FName& Category, const FNodeColors& NodeColors);
		DATAFLOWCORE_API FLinearColor GetNodeTitleColor(const FName& Category);
		DATAFLOWCORE_API FLinearColor GetNodeBodyTintColor(const FName& Category);
		DATAFLOWCORE_API void NodeColorsChangedInSettings(const FNodeColorsMap& NodeColorsMap);

	private:
		DATAFLOWCORE_API FNodeColorsRegistry();
		DATAFLOWCORE_API ~FNodeColorsRegistry();

		FNodeColorsMap ColorsMap;					// [Category] -> Colors
		FDelegateHandle DataflowSettingsChangedDelegateHandle;

		friend FLazySingleton;
	};

	//
	// Registry for custom Pin colors
	//
	class FPinColorRegistry
	{
	public:
		static DATAFLOWCORE_API FPinColorRegistry& Get();
		static DATAFLOWCORE_API void TearDown();

		DATAFLOWCORE_API void RegisterPinColor(const FName& PinType, const FLinearColor& PinColor);
		DATAFLOWCORE_API FLinearColor GetPinColor(const FName& PinType);
		DATAFLOWCORE_API void PinColorChangedInSettings(const FPinColorMap& PinColorMap);
		DATAFLOWCORE_API bool IsPinTypeRegistered(const FName& PinType);

	private:
		DATAFLOWCORE_API FPinColorRegistry();
		DATAFLOWCORE_API ~FPinColorRegistry();

		FPinColorMap ColorMap;					// [PinType] -> Color
		FDelegateHandle DataflowSettingsChangedDelegateHandle;

		friend FLazySingleton;
	};
}


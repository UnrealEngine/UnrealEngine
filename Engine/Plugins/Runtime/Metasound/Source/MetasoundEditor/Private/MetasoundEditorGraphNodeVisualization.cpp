// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundEditorGraphNodeVisualization.h"

#include "Misc/LazySingleton.h"

namespace Metasound::Editor
{
	FGraphNodeVisualizationRegistry& FGraphNodeVisualizationRegistry::Get()
	{
		return TLazySingleton<FGraphNodeVisualizationRegistry>::Get();
	}

	void FGraphNodeVisualizationRegistry::TearDown()
	{
		TLazySingleton<FGraphNodeVisualizationRegistry>::TearDown();
	}

	void FGraphNodeVisualizationRegistry::RegisterVisualization(FName Key, FOnCreateGraphNodeVisualizationWidget OnCreateGraphNodeVisualizationWidget)
	{
		RegisteredVisualizationDelegates.Add(Key, OnCreateGraphNodeVisualizationWidget);
	}

	void FGraphNodeVisualizationRegistry::UnregisterVisualization(FName Key)
	{
		RegisteredVisualizationDelegates.Remove(Key);
	}

	bool FGraphNodeVisualizationRegistry::HasVisualization(FName Key) const
	{
		return RegisteredVisualizationDelegates.Contains(Key);
	}

	TSharedPtr<SWidget> FGraphNodeVisualizationRegistry::CreateVisualizationWidget(FName Key, const FCreateGraphNodeVisualizationWidgetParams& Params)
	{
		if (const FOnCreateGraphNodeVisualizationWidget* VisualizationDelegate = RegisteredVisualizationDelegates.Find(Key))
		{
			return VisualizationDelegate->Execute(Params);
		}

		return nullptr;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SlateIMWidgetBase.h"

#include "AudioMotorModelDebuggerParamGraph.h"
#include "AudioMotorSimTypes.h"
#include "StructUtils/InstancedStruct.h"

struct FInstancedStruct;
class UAudioMotorModelComponent;

namespace AudioMotorModelDebug
{
	struct FDebugContext
	{
		FDebugContext() = default;
		
		explicit FDebugContext(const TObjectPtr<const UObject>& InDebuggedObject)
			: DebuggedObject(InDebuggedObject)
		{}

		FDebugContext(const TObjectPtr<const UObject>& InDebuggedObject, const TArray<FInstancedStruct>& InDebugData, const TMap<FName, TSharedPtr<IParamGraph>>& InParamGraphs)
			: DebuggedObject(InDebuggedObject)
			, DebugData(InDebugData)
			, ParamGraphs(InParamGraphs)
		{}
				
		bool operator==(const FDebugContext& A) const
		{
			return DebuggedObject == A.DebuggedObject;
		}
		
		TObjectPtr<const UObject> DebuggedObject;
		TArray<FInstancedStruct> DebugData;
		TMap<FName, TSharedPtr<IParamGraph>> ParamGraphs;
	};
}

class FAudioMotorModelDebugWidget
{
public:
	void Draw();
	void RegisterMotorModelComponent(UAudioMotorModelComponent* Component);

private:
	void UpdateDebugContexts();
	
	void DrawMotorModelSelection();
	void DrawParameterSelection(AudioMotorModelDebug::FDebugContext& DebugContext);

	void InstantiateMotorModelDetails(const UAudioMotorModelComponent* Model);
	void DrawMotorSimComponentList(const UAudioMotorModelComponent* Model);
	AudioMotorModelDebug::FDebugContext* CreateMotorModelObjectDebugContext(const UObject* ObjectToTrack);
	
	void GenerateParamSelector(const FProperty& ParamProperty, void* PropertyContainer);
	void DrawParameterGraphs();
	void PollParameterGraphs();
	
	TSharedPtr<AudioMotorModelDebug::IParamGraph> CreateParamGraph(const FProperty& ParamProperty, void* PropertyContainer);
	TSharedPtr<AudioMotorModelDebug::IParamGraph> CreateParamGraph(const FName& GraphedPropertyName, const FProperty& ParamProperty, void* PropertyContainer);
	
	void RegisterTrackedObject(const AudioMotorModelDebug::FDebugContext& InTrackedObject);
	void UnregisterTrackedObject(TObjectPtr<UObject> DebuggedObject);
	
	TArray<TObjectPtr<UAudioMotorModelComponent>> RegisteredMotorModels;
	
	int32 SelectedMotorModel = 0;
	
	float ParamGraphScale = 1.0f;         
	float ParamGraphScaleMax = 5.0f;
	
	float ParamGraphNumFrames = 300.0f;         
	float ParamGraphNumFramesMax = 1000.0f;        
	
	TArray<AudioMotorModelDebug::FDebugContext>	MotorSimDebugContexts;
	TArray<const FProperty*> PropertiesToGraph;
	
};

class FAudioMotorModelSlateIMWindow : public FSlateIMWindowBase
{
public:
	FAudioMotorModelSlateIMWindow(const TCHAR* Command, const TCHAR* CommandHelp);

	virtual void DrawWindow(float DeltaTime) override;

	FAudioMotorModelDebugWidget DebugWidget;
};

class FAudioMotorModelSlateIMViewportWidget : public FSlateIMWidgetWithCommandBase              
{                                                                                    
public:                                                                              
	FAudioMotorModelSlateIMViewportWidget(const TCHAR* Command, const TCHAR* CommandHelp);

	virtual void DrawWidget(float DeltaTime) override;

	FAudioMotorModelDebugWidget DebugWidget;                                                   

private:                                                                             
	SlateIM::FViewportRootLayout Layout;                                             
};                                                                                   
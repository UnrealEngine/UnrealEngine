// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SlateIMWidgetBase.h"

#include "AudioMotorModelDebuggerParamGraph.h"
#include "AudioMotorSimTypes.h"

class UAudioMotorModelComponent;

class FAudioMotorModelDebugWidget
{
public:
	void Draw();
	void DrawMotorModelParameters(const UAudioMotorModelComponent* Model);

	void RegisterMotorModelComponent(UAudioMotorModelComponent* Component);

private:
	void InstantiateMotorModelDetails(const UAudioMotorModelComponent* Model);
	
	TArray<TObjectPtr<UAudioMotorModelComponent>> RegisteredMotorModels;

	TMap<FName, TSharedPtr<AudioMotorModelDebug::IParamGraph>> ParamGraphs;

	int32 SelectedMotorModel = 0;
	
	float ParamGraphScale = 1.0f;         
	float ParamGraphScaleMax = 5.0f;
	
	float ParamGraphNumFrames = 300.0f;         
	float ParamGraphNumFramesMax = 1000.0f;        

	template <typename ParamType>
	void GenerateParamSelector(const FName ParamName, const ParamType& ParamToDraw);
	
	FAudioMotorSimRuntimeContext CachedRuntimeInfo;
	FAudioMotorSimInputContext CachedInputContext;
	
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
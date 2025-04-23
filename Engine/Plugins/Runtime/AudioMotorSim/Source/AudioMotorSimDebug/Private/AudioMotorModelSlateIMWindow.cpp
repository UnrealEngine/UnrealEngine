// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMotorModelSlateIMWindow.h"

#include "AudioMotorModelComponent.h"
#include "GameFramework/Actor.h"
#include "SlateIM.h"

#if WITH_EDITOR
#include "SLevelViewport.h"
#endif
#if WITH_ENGINE
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#endif

namespace AudioMotorModelDebugWidgetPrivate
{
	FVector2f WindowSize(700, 900);
	
	template <typename ParamType>
	FString GenerateParamString(const FName ParamName, const ParamType Value)
	{
		static_assert(
		std::is_same_v<ParamType, float> ||
		std::is_same_v<ParamType, int32> ||
		std::is_same_v<ParamType, bool>,
		"Unsupported parameter type.");

		const FString ParamNameAsString = ParamName.ToString();
		FString Message;
				
		// NOTE: This currently only supports the parameter types currently being used. 
		// New cases will need to be added for new parameter types.
		if constexpr (std::is_same_v<ParamType, float>)
		{
			Message = FString::Printf(TEXT("%s: %f"), *ParamNameAsString, Value);
		}
		else if constexpr (std::is_same_v<ParamType, int32>)
		{
			Message =  FString::Printf(TEXT("%s: %d"), *ParamNameAsString, Value);
		}
		else if constexpr (std::is_same_v<ParamType, bool>)
		{
			Message =  FString::Printf(TEXT("%s: %s"), *ParamNameAsString, Value ? TEXT("True") : TEXT("False"));
		}
		else
		{
			Message = FString::Printf(TEXT("Could not create param string for param %s"), *ParamNameAsString);
		}

		return Message;
	}
}

void FAudioMotorModelDebugWidget::Draw()
{
	SlateIM::BeginBorder(FAppStyle::GetBrush("ToolPanel.GroupBorder"));
	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::Padding({ 5.f });
	SlateIM::BeginScrollBox();
	{
		SlateIM::BeginVerticalStack();
		{
			SlateIM::HAlign(HAlign_Center);
			SlateIM::MaxHeight(150.f);
			SlateIM::BeginScrollBox();
			{
				for (int32 i = 0; i < RegisteredMotorModels.Num(); ++i)
				{
					if(const UAudioMotorModelComponent* Model = RegisteredMotorModels[i])
					{
						if(!IsValid(Model))
						{
							RegisteredMotorModels.RemoveAtSwap(i);
						}
				
						SlateIM::BeginHorizontalStack();
						{
							bool CheckState = SelectedMotorModel == i;

							SlateIM::CheckBox(TEXT(""), CheckState);
					
							if(CheckState && SelectedMotorModel != i)
							{
								SelectedMotorModel = i;
							}
					
							SlateIM::VAlign(VAlign_Center);
							FString MotorModelOwnerName = Model->GetOwner() ? Model->GetOwner()->GetName() : FString("");
							const bool bIsBeingDriven = Model->GetCachedInputData().bDriving && Model->GetRuntimeInfo().Rpm > 0.f;
							SlateIM::Text(MotorModelOwnerName, bIsBeingDriven ? FColor::Green : FColor::Silver);
						}
						SlateIM::EndHorizontalStack();
					}
				}
			}
			SlateIM::EndScrollBox();
		}
		SlateIM::EndVerticalStack();
	}

	SlateIM::Spacer({ 1, 1 });

	if(RegisteredMotorModels.Num() > 0)
	{
		SelectedMotorModel = FMath::Clamp(SelectedMotorModel, 0, RegisteredMotorModels.Num() - 1);
		InstantiateMotorModelDetails(RegisteredMotorModels[SelectedMotorModel]);
	}
	SlateIM::EndScrollBox();
	SlateIM::EndBorder();

}

void FAudioMotorModelDebugWidget::InstantiateMotorModelDetails(const UAudioMotorModelComponent* Model)
{
	ensure(Model);
	DrawMotorModelParameters(Model);
}

void FAudioMotorModelDebugWidget::DrawMotorModelParameters(const UAudioMotorModelComponent* Model)
{
	CachedRuntimeInfo = Model->GetRuntimeInfo();
	CachedInputContext = Model->GetCachedInputData();
	
	SlateIM::BeginHorizontalStack();
	{
		SlateIM::BeginScrollBox();
		{
			SlateIM::Text(TEXT("Runtime Context"), FColorList::Green);

			GenerateParamSelector("RPM", CachedRuntimeInfo.Rpm);
			GenerateParamSelector("Gear", CachedRuntimeInfo.Gear);
			GenerateParamSelector("Volume", CachedRuntimeInfo.Volume);
			GenerateParamSelector("Is Shifting", CachedRuntimeInfo.bShifting);
			GenerateParamSelector("Pitch", CachedRuntimeInfo.Pitch);
		}
		SlateIM::EndScrollBox();

		SlateIM::Spacer({ 5, 1 });

		SlateIM::BeginScrollBox();
		{
			SlateIM::Text(TEXT("Input Context"), FColorList::Green);
	
			GenerateParamSelector("DeltaTime", CachedInputContext.DeltaTime);
			GenerateParamSelector("Throttle", CachedInputContext.Throttle);
			GenerateParamSelector("Brake", CachedInputContext.Brake);
			GenerateParamSelector("Speed", CachedInputContext.Speed);
			GenerateParamSelector("ForwardSpeed", CachedInputContext.ForwardSpeed);
			GenerateParamSelector("UpSpeed", CachedInputContext.UpSpeed);
			GenerateParamSelector("SurfaceFrictionModifier", CachedInputContext.SurfaceFrictionModifier);
			GenerateParamSelector("bDriving", CachedInputContext.bDriving);
			GenerateParamSelector("bGrounded", CachedInputContext.bGrounded);
			GenerateParamSelector("bCanShift", CachedInputContext.bCanShift);
			GenerateParamSelector("bClutchEngaged", CachedInputContext.bClutchEngaged);
		}
		SlateIM::EndScrollBox();
	}
	SlateIM::EndHorizontalStack();


	SlateIM::BeginVerticalStack();
	{
		SlateIM::Text(TEXT("Parameter Graphs"), FColorList::Green);
		SlateIM::Text(FString::Printf(TEXT("Scale: %f"), ParamGraphScale));
		SlateIM::Slider(ParamGraphScale, 0, ParamGraphScaleMax, 1);
		
		SlateIM::Text(FString::Printf(TEXT("NumFrames: %0.f"), ParamGraphNumFrames));
		SlateIM::Slider(ParamGraphNumFrames, 0, ParamGraphNumFramesMax, 1);
	}
	SlateIM::EndVerticalStack();
	
	for(const TPair<FName, TSharedPtr<AudioMotorModelDebug::IParamGraph>>& Pair : ParamGraphs)
	{
		if(Pair.Value)
		{
			Pair.Value->Draw();
			Pair.Value->SetScale(ParamGraphScale);
			Pair.Value->SetNumFrames(ParamGraphNumFrames);
		}
	}
}

template <typename ParamType>
void FAudioMotorModelDebugWidget::GenerateParamSelector(const FName ParamName, const ParamType& ParamToDraw)
{
	ensure(RegisteredMotorModels[SelectedMotorModel]);
	
	FName ParameterKey = FName(FString::Printf(TEXT("%s_%s"), *RegisteredMotorModels[SelectedMotorModel]->GetOwner()->GetName(), *ParamName.ToString()));
	
	const bool bIsParamDrawn = ParamGraphs.Find(ParamName) != nullptr;
	bool CheckState = bIsParamDrawn;

	SlateIM::BeginHorizontalStack();
	{
		SlateIM::CheckBox(TEXT(""), CheckState);

		if(CheckState != bIsParamDrawn)
		{
			if(!bIsParamDrawn)
			{
				TSharedPtr<AudioMotorModelDebug::FParamGraph<ParamType>> ParamGraph = MakeShared<AudioMotorModelDebug::FParamGraph<ParamType>>(ParamName, &ParamToDraw);
				ParamGraphs.Emplace(ParamName, ParamGraph);
			}
			else
			{
				ParamGraphs.FindAndRemoveChecked(ParamName);
			}
		}
		
		SlateIM::Text(AudioMotorModelDebugWidgetPrivate::GenerateParamString(ParamName, ParamToDraw));
	}
	SlateIM::EndHorizontalStack();		
}

void FAudioMotorModelDebugWidget::RegisterMotorModelComponent(UAudioMotorModelComponent* Component)
{
	RegisteredMotorModels.AddUnique(Component);
}

FAudioMotorModelSlateIMWindow::FAudioMotorModelSlateIMWindow(const TCHAR* Command, const TCHAR* CommandHelp)
	: FSlateIMWindowBase(TEXT("Audio Motor Model Slate IM Window"), FVector2f(700, 900), Command, CommandHelp)
{
}

void FAudioMotorModelSlateIMWindow::DrawWindow(float DeltaTime)
{
	DebugWidget.Draw();
}

FAudioMotorModelSlateIMViewportWidget::FAudioMotorModelSlateIMViewportWidget(const TCHAR* Command, const TCHAR* CommandHelp)
	: FSlateIMWidgetWithCommandBase(Command, CommandHelp)
{                                                                                
	Layout.Anchors = FAnchors(0.5f, 0);                                          
	Layout.Alignment = FVector2f(0.2f, 0);                                       
	Layout.Size = AudioMotorModelDebugWidgetPrivate::WindowSize;                                           
}

void FAudioMotorModelSlateIMViewportWidget::DrawWidget(float DeltaTime)
{
	if (GEngine && GEngine->GameViewport)
	{
		if (SlateIM::BeginViewportRoot("AudioMotorModelSlateIMViewportWidget", GEngine->GameViewport, Layout))
		{
			DebugWidget.Draw();
		}
		SlateIM::EndRoot();
	}
}
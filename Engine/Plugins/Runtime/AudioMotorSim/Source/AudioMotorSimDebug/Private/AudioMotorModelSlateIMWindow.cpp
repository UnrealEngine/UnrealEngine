// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMotorModelSlateIMWindow.h"

#include "AudioMotorModelComponent.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "IAudioMotorSim.h"
#include "Styling/AppStyle.h"
#include "SlateIM.h"

namespace AudioMotorModelDebugWidgetPrivate
{
	FVector2f WindowSize(700, 900);
	
	FString GenerateParamString(const FProperty& ParamProperty, void* ParamValuePtr)
	{
		check(ParamValuePtr);

		FString Message;
		FString ParamName = ParamProperty.GetName();
		
		if (const FIntProperty* IntProp = CastField<FIntProperty>(&ParamProperty))
		{
			const int32 Value = IntProp->GetPropertyValue(ParamValuePtr);
			Message = FString::Printf(TEXT("%s: %d"), *ParamName, Value);
		}
		else if (const FFloatProperty* FloatProp = CastField<FFloatProperty>(&ParamProperty))
		{
			const float Value = FloatProp->GetPropertyValue(ParamValuePtr);
			Message = FString::Printf(TEXT("%s: %f"), *ParamName, Value);
		}
		else if (const FBoolProperty* BoolProp = CastField<FBoolProperty>(&ParamProperty))
		{
			const bool Value = BoolProp->GetPropertyValue(ParamValuePtr);
			Message = FString::Printf(TEXT("%s: %d"), *ParamName, Value);
		}
		else
		{
			Message = FString::Printf(TEXT("Could not create param string for param %s"), *ParamName);
		}

		return Message;
	}
}


void FAudioMotorModelDebugWidget::Draw()
{
	UpdateDebugContexts();
	PollParameterGraphs();
	
	SlateIM::BeginBorder(FAppStyle::GetBrush("ToolPanel.GroupBorder"));
	SlateIM::Fill();
	SlateIM::HAlign(HAlign_Fill);
	SlateIM::VAlign(VAlign_Fill);
	SlateIM::Padding({ 5.f });

	SlateIM::BeginScrollBox();
	{
		DrawMotorModelSelection();
		DrawParameterGraphs();
	}
	SlateIM::EndScrollBox();
	
	SlateIM::EndBorder();
}

void FAudioMotorModelDebugWidget::DrawMotorModelSelection()
{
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
								MotorSimDebugContexts.Empty();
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
		//Number of vehicles could change because of gameplay, so we need to check our index is still valid
		if(SelectedMotorModel < 0 || SelectedMotorModel > RegisteredMotorModels.Num() - 1)
		{
			MotorSimDebugContexts.Empty();
		}
		
		SelectedMotorModel = FMath::Clamp(SelectedMotorModel, 0, RegisteredMotorModels.Num() - 1);
		
		InstantiateMotorModelDetails(RegisteredMotorModels[SelectedMotorModel]);
	}
	SlateIM::EndScrollBox();
}

void FAudioMotorModelDebugWidget::InstantiateMotorModelDetails(const UAudioMotorModelComponent* Model)
{
	ensure(Model);
	AudioMotorModelDebug::FDebugContext* MotorModelDebugContext = CreateMotorModelObjectDebugContext(Model);
	SlateIM::BeginHorizontalStack();
	{
		DrawParameterSelection(*MotorModelDebugContext);
		DrawMotorSimComponentList(Model);
	}
	SlateIM::EndHorizontalStack();
	
}

void FAudioMotorModelDebugWidget::DrawMotorSimComponentList(const UAudioMotorModelComponent* Model)
{
	if(!ensure(Model))
	{
		return;
	}
	
	SlateIM::BeginScrollBox();
	{
		SlateIM::Text(TEXT("Motor Sim Components"), FColorList::Green);

		for(const FMotorSimEntry& MotorSimComponent : Model->SimComponents)
		{
			if(const UObject* MotorSimObj = MotorSimComponent.Sim.GetObject())
			{
				SlateIM::BeginHorizontalStack();
				{
					auto FindMotorSimDebugContext = [MotorSimObj](const AudioMotorModelDebug::FDebugContext& DebugContext)
					{
							return MotorSimObj == DebugContext.DebuggedObject;
					};

					const AudioMotorModelDebug::FDebugContext* DebugContext = MotorSimDebugContexts.FindByPredicate(FindMotorSimDebugContext);

					const bool bIsMotorSimDrawn = DebugContext != nullptr;
					bool bCheckBox = bIsMotorSimDrawn;
					SlateIM::CheckBox(TEXT(""), bCheckBox);
					FString ComponentName = FString::Printf(TEXT("%s"), *MotorSimObj->GetName());
					SlateIM::Text(ComponentName);
					
					if(bIsMotorSimDrawn != bCheckBox)
					{
						if(bIsMotorSimDrawn)
						{
							const int32 DebugContextIndex = MotorSimDebugContexts.Find(*DebugContext);
							MotorSimDebugContexts.RemoveAtSwap(DebugContextIndex);
						}
						else 
						{
							CreateMotorModelObjectDebugContext(MotorSimObj);
						}
					}
				}
				SlateIM::EndHorizontalStack();
			}
		}
	}
	SlateIM::EndScrollBox();
	
}

void FAudioMotorModelDebugWidget::RegisterTrackedObject(const AudioMotorModelDebug::FDebugContext& InTrackedObject)
{
	MotorSimDebugContexts.AddUnique(InTrackedObject);
}

void FAudioMotorModelDebugWidget::UnregisterTrackedObject(TObjectPtr<UObject> DebuggedObject)
{
	if(!ensure(DebuggedObject))
	{
		return;
	}
	
	MotorSimDebugContexts.RemoveAllSwap([&](const AudioMotorModelDebug::FDebugContext& DebugContext)
	{
		return DebugContext.DebuggedObject == DebuggedObject;
	});
}

void FAudioMotorModelDebugWidget::GenerateParamSelector(const FProperty& ParamProperty, void* PropertyContainer)
{
	ensure(PropertyContainer);
	
	const bool bIsParamDrawn = PropertiesToGraph.Find(&ParamProperty) != INDEX_NONE;
	bool CheckState = bIsParamDrawn;
	
	SlateIM::BeginHorizontalStack();
	{
		SlateIM::CheckBox(TEXT(""), CheckState);

		if(CheckState != bIsParamDrawn)
		{
			if(!bIsParamDrawn)
			{
				PropertiesToGraph.AddUnique(&ParamProperty);
			}
			else
			{
				PropertiesToGraph.RemoveAllSwap([PropToRemoveName = ParamProperty.GetFName()](const FProperty* ArrayProperty)
				{
					return ArrayProperty->GetFName() == PropToRemoveName;
				});
			}
		}

		void* ValuePtr = ParamProperty.ContainerPtrToValuePtr<void>(PropertyContainer);
		
		SlateIM::Text(AudioMotorModelDebugWidgetPrivate::GenerateParamString(ParamProperty, ValuePtr));
	}
	SlateIM::EndHorizontalStack();		
}

TSharedPtr<AudioMotorModelDebug::IParamGraph> FAudioMotorModelDebugWidget::CreateParamGraph(const FProperty& ParamProperty, void* PropertyContainer)
{
	ensure(PropertyContainer);
	return MakeShared<AudioMotorModelDebug::FPropertyGraph>(ParamProperty.GetFName(), ParamProperty, PropertyContainer);
}

TSharedPtr<AudioMotorModelDebug::IParamGraph> FAudioMotorModelDebugWidget::CreateParamGraph(const FName& GraphedPropertyName, const FProperty& ParamProperty, void* PropertyContainer)
{
	ensure(PropertyContainer);
	return MakeShared<AudioMotorModelDebug::FPropertyGraph>(GraphedPropertyName, ParamProperty, PropertyContainer);
}

void FAudioMotorModelDebugWidget::RegisterMotorModelComponent(UAudioMotorModelComponent* Component)
{
	if(!ensureAlways(Component))
	{
		return;
	}
	
	RegisteredMotorModels.AddUnique(Component);
}

void FAudioMotorModelDebugWidget::UpdateDebugContexts()
{
	for (int32 i = MotorSimDebugContexts.Num() - 1; i >= 0; --i)
	{
		AudioMotorModelDebug::FDebugContext& MotorSimDebugContext = MotorSimDebugContexts[i];
		
		if(!MotorSimDebugContext.DebuggedObject || !MotorSimDebugContext.DebuggedObject->IsValidLowLevel())
		{
			MotorSimDebugContexts.RemoveAt(i);
			continue;
		}

		if(const UAudioMotorModelComponent* AsMotorModelComponent = Cast<UAudioMotorModelComponent>(MotorSimDebugContext.DebuggedObject))
		{
			for(FInstancedStruct& DebugData : MotorSimDebugContext.DebugData)
			{
				if(FAudioMotorSimInputContext* AsInputContext = DebugData.GetMutablePtr<FAudioMotorSimInputContext>())
				{
					*AsInputContext = AsMotorModelComponent->GetCachedInputData();
				}
				else if (FAudioMotorSimRuntimeContext* AsRuntimeContext = DebugData.GetMutablePtr<FAudioMotorSimRuntimeContext>())
				{
					*AsRuntimeContext = AsMotorModelComponent->GetRuntimeInfo();
				}
			}
		}
#if WITH_EDITORONLY_DATA
		else if(const UAudioMotorSimComponent* AsMotorSimComponent = Cast<UAudioMotorSimComponent>(MotorSimDebugContext.DebuggedObject))
		{
			for(FInstancedStruct& DebugData : MotorSimDebugContext.DebugData)
			{
				if(FAudioMotorSimInputContext* AsInputContext = DebugData.GetMutablePtr<FAudioMotorSimInputContext>())
				{
					*AsInputContext = AsMotorSimComponent->CachedInput;
				}
				else if (FAudioMotorSimRuntimeContext* AsRuntimeContext = DebugData.GetMutablePtr<FAudioMotorSimRuntimeContext>())
				{
					*AsRuntimeContext = AsMotorSimComponent->CachedRuntimeInfo;
				}
			}
		}
#endif
	}
}

void FAudioMotorModelDebugWidget::DrawParameterGraphs()
{
	SlateIM::BeginVerticalStack();
	{
		SlateIM::Text(TEXT("Parameter Graphs"), FColorList::Green);
		SlateIM::Text(FString::Printf(TEXT("Scale: %f"), ParamGraphScale));
		SlateIM::Slider(ParamGraphScale, 0, ParamGraphScaleMax, 1);
		
		SlateIM::Text(FString::Printf(TEXT("NumFrames: %0.f"), ParamGraphNumFrames));
		SlateIM::Slider(ParamGraphNumFrames, 1, ParamGraphNumFramesMax, 1);
	}
	SlateIM::EndVerticalStack();

	SlateIM::BeginHorizontalStack();
	{
		for(const FProperty* PropertyToGraph : PropertiesToGraph)
		{
			if(!PropertyToGraph)
			{
				continue;
			}

			SlateIM::BeginVerticalStack();
			{
				for(AudioMotorModelDebug::FDebugContext& DebugContext : MotorSimDebugContexts)
				{
		
					for(TPair<FName, TSharedPtr<AudioMotorModelDebug::IParamGraph>>& PropertyGraphPair : DebugContext.ParamGraphs)
					{
						if(PropertyToGraph->GetName() == PropertyGraphPair.Key && PropertyGraphPair.Value)
						{
							PropertyGraphPair.Value->Draw();
							PropertyGraphPair.Value->SetScale(ParamGraphScale);
							PropertyGraphPair.Value->SetNumFrames(ParamGraphNumFrames);
						}
					}
				}
			}
			SlateIM::EndVerticalStack();
		}
	}
	SlateIM::EndHorizontalStack();

}

void FAudioMotorModelDebugWidget::PollParameterGraphs()
{
	for (auto It = PropertiesToGraph.CreateIterator(); It; ++It)
    {
        const FProperty* Property = *It;
    
		if(!ensure(Property))
		{
			It.RemoveCurrent();
			continue;
		}
		
		for(AudioMotorModelDebug::FDebugContext& DebugContext : MotorSimDebugContexts)
		{
			if(!DebugContext.ParamGraphs.Find(Property->GetFName()))
			{
				TSharedPtr<AudioMotorModelDebug::IParamGraph> ParamGraphPtr = nullptr;

				for(FInstancedStruct& DebugData : DebugContext.DebugData)
				{
					if(DebugData.GetScriptStruct()->FindPropertyByName(Property->GetFName()))
					{
						const FString GraphName = FString::Printf(TEXT("%s (%s)"), *Property->GetName(), DebugContext.DebuggedObject ? *DebugContext.DebuggedObject->GetName() : TEXT("NULL"));
						ParamGraphPtr = CreateParamGraph(FName(GraphName), *Property, DebugData.GetMutableMemory());
					}
				}

				if(ParamGraphPtr)
				{
					DebugContext.ParamGraphs.Add(Property->GetFName(), ParamGraphPtr);	
				}

			}
		}
	}

	//Remove properties that no longer need to be graphed
	for(AudioMotorModelDebug::FDebugContext& DebugContext : MotorSimDebugContexts)
	{
		if(PropertiesToGraph.IsEmpty())
		{
			DebugContext.ParamGraphs.Empty();
		}
		else
		{
			TArray<FName> PropertiesToRemove;
			
			for(const TPair<FName, TSharedPtr<AudioMotorModelDebug::IParamGraph>>& PropertyGraphPair : DebugContext.ParamGraphs)
			{
				auto FindMatchingParamGraph = [GraphedPropertyName = PropertyGraphPair.Key](const FProperty* ArrayProperty)
				{
					return ArrayProperty && GraphedPropertyName == ArrayProperty->GetFName();
				};
				
				if(PropertiesToGraph.FindByPredicate(FindMatchingParamGraph) == nullptr)
				{
					PropertiesToRemove.AddUnique(PropertyGraphPair.Key);
				}
			}
			
			for(const FName& PropertyToRemove : PropertiesToRemove)
			{
				DebugContext.ParamGraphs.Remove(PropertyToRemove);
			}
			
		}
	}
}

void FAudioMotorModelDebugWidget::DrawParameterSelection(AudioMotorModelDebug::FDebugContext& DebugContext)
{
	SlateIM::BeginHorizontalStack();
	{
		SlateIM::BeginScrollBox();
		{
			SlateIM::Text(TEXT("Runtime Context"), FColorList::Green);
			
			auto FindRuntimeContextData = [](const FInstancedStruct& StoredStruct)
			{
				return StoredStruct.GetPtr<FAudioMotorSimRuntimeContext>() != nullptr;
			};
			
			if(FInstancedStruct* RuntimeContext = DebugContext.DebugData.FindByPredicate(FindRuntimeContextData))
			{
				for (TFieldIterator<FProperty> PropIt(FAudioMotorSimRuntimeContext::StaticStruct()); PropIt; ++PropIt)
				{
					const FProperty* Property = *PropIt;

					if(!Property)
					{
						continue;
					}
				
					GenerateParamSelector(*Property, RuntimeContext->GetMutableMemory());
				}
			}
		}
		SlateIM::EndScrollBox();

		SlateIM::Spacer({ 5, 1 });

		SlateIM::BeginScrollBox();
		{
			SlateIM::Text(TEXT("Input Context"), FColorList::Green);

			auto FindInputContextData = [](const FInstancedStruct& StoredStruct)
			{
				return StoredStruct.GetPtr<FAudioMotorSimInputContext>() != nullptr;
			};
			
			if(FInstancedStruct* InputContext = DebugContext.DebugData.FindByPredicate(FindInputContextData))
			{
				for (TFieldIterator<FProperty> PropIt(FAudioMotorSimInputContext::StaticStruct()); PropIt; ++PropIt)
				{
					const FProperty* Property = *PropIt;

					if(!Property)
					{
						continue;
					}
				
					GenerateParamSelector(*Property, InputContext->GetMutableMemory());
				}
			}
		}
		SlateIM::EndScrollBox();
	}
	SlateIM::EndHorizontalStack();
}

AudioMotorModelDebug::FDebugContext* FAudioMotorModelDebugWidget::CreateMotorModelObjectDebugContext(const UObject* ObjectToTrack)
{
	ensure(ObjectToTrack);

	uint32 Index = MotorSimDebugContexts.AddUnique(AudioMotorModelDebug::FDebugContext(ObjectToTrack));
	
	ensure(&MotorSimDebugContexts[Index]);

	MotorSimDebugContexts[Index].DebugData.Add(FInstancedStruct::Make<FAudioMotorSimInputContext>());
	MotorSimDebugContexts[Index].DebugData.Add(FInstancedStruct::Make<FAudioMotorSimRuntimeContext>());

	return &MotorSimDebugContexts[Index];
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
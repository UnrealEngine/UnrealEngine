// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Traits/LayerDataProviderTraitData.h"

namespace UE::UAF::Tests
{
	TEST_CASE("FUAFLayerProperties::EnableLayerViaEvent", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;
		LayerProperties.bLayerEnabled = false;

		Layering::FLayerStack_LayerEvent Event("TestLayer", FSoftObjectPath());
		Event.Action = Layering::ELayerEventAction::EnableLayer;
		
		LayerProperties.AddEvent(Event);
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.bLayerEnabled == true);
	}

	TEST_CASE("FUAFLayerProperties::DisableLayerViaEvent", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;
		
		Layering::FLayerStack_LayerEvent Event("TestLayer", FSoftObjectPath());
		Event.Action = Layering::ELayerEventAction::DisableLayer;
		
		LayerProperties.AddEvent(Event);
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.bLayerEnabled == false);
	}

	TEST_CASE("FUAFLayerProperties::UpdateLayerWeightViaEvent", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;
		
		Layering::FLayerStack_LayerEvent Event("TestLayer", FSoftObjectPath());
		Event.Action = Layering::ELayerEventAction::SetFloatValue;
		Event.PropertyToSet = Layering::FLayerStack_LayerEvent::LayerWeightProperty;
		Event.FloatValue = 0.5f;
		
		LayerProperties.AddEvent(Event);
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.DesiredLayerWeight == 0.5f);
	}
	
	TEST_CASE("FUAFLayerProperties::UpdateBlendInTimeViaEvent", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;

		Layering::FLayerStack_LayerEvent Event("TestLayer", FSoftObjectPath());
		Event.Action = Layering::ELayerEventAction::SetFloatValue;
		Event.PropertyToSet = Layering::FLayerStack_LayerEvent::BlendInTimeProperty;
		Event.FloatValue = 0.5f;
		
		LayerProperties.AddEvent(Event);
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.BlendInTime == 0.5f);
	}
	
	TEST_CASE("FUAFLayerProperties::UpdateBlendOutTimeViaEvent", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;

		Layering::FLayerStack_LayerEvent Event("TestLayer", FSoftObjectPath());
		Event.Action = Layering::ELayerEventAction::SetFloatValue;
		Event.PropertyToSet = Layering::FLayerStack_LayerEvent::BlendOutTimeProperty;
		Event.FloatValue = 0.5f;
		
		LayerProperties.AddEvent(Event);
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.BlendOutTime == 0.5f);
	}
	
	TEST_CASE("FUAFLayerProperties::ProcessingEventsEmptiesEventQueue", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;
		LayerProperties.bLayerEnabled = false;

		Layering::FLayerStack_LayerEvent Event("TestLayer", FSoftObjectPath());
		Event.Action = Layering::ELayerEventAction::EnableLayer;
		
		LayerProperties.AddEvent(Event);
		LayerProperties.ProcessEvents();

		// Second call must not re-apply the event
		LayerProperties.bLayerEnabled = false;
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.bLayerEnabled == false);
	}
	
	TEST_CASE("FUAFLayerProperties::CheckEventsAreProcessedInOrder", "[UAF][UAFLayering][unit][MustPass]")
	{
		FUAFLayerProperties LayerProperties;
		
		Layering::FLayerStack_LayerEvent SetWeightEventA("TestLayer", FSoftObjectPath()); 
		SetWeightEventA.Action = Layering::ELayerEventAction::SetFloatValue;
		SetWeightEventA.PropertyToSet = Layering::FLayerStack_LayerEvent::LayerWeightProperty;
		SetWeightEventA.FloatValue = 0.0f;
		
		Layering::FLayerStack_LayerEvent SetWeightEventB("TestLayer", FSoftObjectPath()); 
		SetWeightEventB.Action = Layering::ELayerEventAction::SetFloatValue;
		SetWeightEventB.PropertyToSet = Layering::FLayerStack_LayerEvent::LayerWeightProperty;
		SetWeightEventB.FloatValue = 0.5f;
		
		LayerProperties.AddEvent(SetWeightEventA);
		LayerProperties.AddEvent(SetWeightEventB);
		LayerProperties.ProcessEvents();

		REQUIRE(LayerProperties.DesiredLayerWeight == 0.5f);
	}
}

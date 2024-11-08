// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowRenderingFactory.h"
#include "Dataflow/DataflowRenderingViewMode.h"

namespace UE::Groom
{
/** Strands rendering callback for the dataflow editor */
class FGroomStrandsRenderingCallbacks : public Dataflow::FRenderingFactory::ICallbackInterface
{
public :
	static Dataflow::FRenderKey RenderKey;
	
private:

	//¬ Begin ICallbackInterface interface
	virtual Dataflow::FRenderKey GetRenderKey() const override
	{
		return RenderKey;
	}

	virtual bool CanRender(const Dataflow::IDataflowConstructionViewMode& ViewMode) const override
	{
		return (ViewMode.GetName() == Dataflow::FDataflowConstruction3DViewMode::Name);
	}

	virtual void Render(GeometryCollection::Facades::FRenderingFacade& RenderCollection, const Dataflow::FGraphRenderingState& State) override;
	//¬ End ICallbackInterface interface
};

/** Guides rendering callback for the dataflow editor */
class FGroomGuidesRenderingCallbacks : public Dataflow::FRenderingFactory::ICallbackInterface
{
	public :
		static Dataflow::FRenderKey RenderKey;
	
private:

	//¬ Begin ICallbackInterface interface
	virtual Dataflow::FRenderKey GetRenderKey() const override
	{
		return RenderKey;
	}

	virtual bool CanRender(const Dataflow::IDataflowConstructionViewMode& ViewMode) const override
	{
		return (ViewMode.GetName() == Dataflow::FDataflowConstruction3DViewMode::Name);
	}

	virtual void Render(GeometryCollection::Facades::FRenderingFacade& RenderCollection, const Dataflow::FGraphRenderingState& State) override;
	//¬ End ICallbackInterface interface
};

/** Register rendering callbacks */
void RegisterRenderingCallbacks();

/** Deregister rendering callbacks */
void DeregisterRenderingCallbacks();
	
}  // End namespace UE::Groom

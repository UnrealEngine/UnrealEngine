// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"
#include "SightPerceptionComponents.h"
#include "SightProxyRegistry.h"
#include "VersePerception.Perception.gen.h"

namespace verse
{
namespace Perception
{
	bool RegisterSightEmitter(TNonNullPtr<sight_emitter_component> Emitter)
	{
		if (USightProxyRegistry* Registry = USightProxyRegistry::Get(Emitter))
		{
			return Registry->RegisterEmitter(Emitter);
		}
		return false;
	}

	void UnregisterSightEmitter(TNonNullPtr<sight_emitter_component> Emitter)
	{
		if (USightProxyRegistry* Registry = USightProxyRegistry::Get(Emitter))
		{
			Registry->UnregisterEmitter(Emitter);
		}
	}

	bool RegisterSightDetector(TNonNullPtr<sight_detector_component> Detector)
	{
		if (USightProxyRegistry* Registry = USightProxyRegistry::Get(Detector))
		{
			return Registry->RegisterDetector(Detector);
		}
		return false;
	}

	void UnregisterSightDetector(TNonNullPtr<sight_detector_component> Detector)
	{
		if (USightProxyRegistry* Registry = USightProxyRegistry::Get(Detector))
		{
			Registry->UnregisterDetector(Detector);
		}
	}


}
}

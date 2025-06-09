// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class IPersonaToolkit;

namespace UE::Anim::SkelTemplates
{

	class IAbstractSkeletonEditor
	{
	public:
		virtual TSharedPtr<IPersonaToolkit> GetPersonaToolkit() const = 0;
	};

}